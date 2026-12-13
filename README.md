# fcitx5-wanxiang-lm

[![License: MIT](https://img.shields.io/badge/Code_License-MIT-blue.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/luosc/fcitx5-wanxiang-lm)](https://github.com/luosc/fcitx5-wanxiang-lm/releases)
[![Build Release](https://github.com/luosc/fcitx5-wanxiang-lm/actions/workflows/release.yml/badge.svg)](https://github.com/luosc/fcitx5-wanxiang-lm/actions/workflows/release.yml)

## 让 Fcitx5 原生拼音（LibIME）直接用上[万象语言大模型](https://github.com/amzxyz/rime-wanxiang-data)——去 [Releases](https://github.com/luosc/fcitx5-wanxiang-lm/releases) 下载 `zh_CN.lm` 替换原文件即可生效，不用切到 Rime，也无需修改客户端代码，支持 Linux / macOS (`fcitx5-macos`) / Android (`fcitx5-android`)。

### 为什么需要这个项目？

- **前提：为什么留在 Fcitx5 原生（LibIME）而不是直接切 Rime？**
  最核心的原因是 **LibIME 原生支持 QWERTY 邻键纠错**（例如高速盲打或手机误触打出 `wentu -> 问题`、`zhwge -> 这个`），而 Rime 引擎原生不支持基于键盘几何布局的邻键动态容错；再加上 Fcitx5 原生配置轻量、响应快、跨端易同步，很多用户并不想放弃 LibIME。
- **痛点：就算配了雾凇词库，原生语言模型短板依然无解**
  Fcitx5 自带的 `zh_CN.lm`（33 MB）体量小、语料偏旧。**即使已经叠加了雾凇词库（`rime_ice`）**，雾凇本质上只是 1-gram 词表，并不包含词与词之间的上下文 N-gram 概率——日常口语长句依然容易切偏（「你去找过十八」「钢炼弯腿好累」），现代科技语境也照样接不上（「创口钩大妈 / 够大骂」「复杂度抬高」）。实测纯原生与「原生 + 雾凇」在 65 句回归集上同为 `49 / 65`。
- **本项目的解法：鱼与熊掌兼得**
  把万象大模型的上下文搭配能力低权重融入原生 `zh_CN.lm`，**在完整保留 LibIME 邻键纠错与简拼习惯的前提下**，直接补齐整句口语与现代语境准确率（`49 / 65 → 55~56 / 65`，单键延迟增加不到 `0.1 ms`）。

### 效果对比 Demo（仅替换 `zh_CN.lm`，纯原生 `sc.dict`，无任何个人/第三方词库）

| 场景 | 输入拼音 | Fcitx5 原生 (`33 MB`) | 万象增强 (`standard 112 MB`) |
| :--- | :--- | :--- | :--- |
| 日常口语 | `niquzhaoguoshiba` | 你去找过十八 | **你去找过是吧** |
| 日常口语 | `zhuzailiwu` | 主宰礼物 | **住在里屋** |
| 日常口语 | `tazhuzailiwuli` | 他住在离物理 | **他住在里屋里** |
| 日常口语 | `ganglianwantuihaolei` | 钢炼弯腿好累 | **刚练完腿好累** |
| 科技 / AI | `zhegeshangxiawenchuangkougoudama` | 这个上下文窗口够大骂 | **这个上下文窗口够大吗** |
| 科技 / AI | `zhegesuanfadeshijianfuzadutaigao` | 这个算法的时间复杂度抬高 | **这个算法的时间复杂度太高** |
| 邻键纠错 | `wentu`（QWERTY 容错） | 文图 | **问题** |

## 一、为什么不能直接用 `.gram`？核心原理是什么？

Fcitx5 原生拼音（`libime`）与 Rime 万象语法模型（`librime-octagram`）底层结构完全不互通：

| 组件 | `libime` (`zh_CN.lm`) | 万象大模型 (`wanxiang-lts-zh-hans.gram`) |
| :--- | :--- | :--- |
| 数据结构 | 词级 KenLM 量化 Trie（最高 3-gram） | Darts Double-Array Trie |
| 存储内容 | 词级条件概率 $\log_{10} P(w_n \mid w_{n-1}\dots)$ 与 backoff 权重 | 无词边界的连续 2–5 字汉字片段频次对数 $\lfloor \ln(\text{count}) \times 10000 \rfloor$ |

本工具链用纯 C++17 离线管线桥接两者：

```
wanxiang-lts-zh-hans.gram ──(dump_gram)──▶ 连续汉字片段 + 频次对数
                                                    │
lm_sc.arpa (1-gram 词表)  ──(project_wanxiang)──────┴──▶ Top-2/3 多切分概率投影 (2g / 3g)
                                                                 │
lm_sc.arpa (完整基线模型) ──(blend_arpa, α=0.16~0.18)────────────┴──▶ 混合 ARPA (含 KenLM 闭包与 backoff 重归一化)
                                                                             │
                                             (libime_slm_build_binary + libime_prediction)
                                                                             ▼
                                                              zh_CN.lm + zh_CN.lm.predict
```

关键设计细节：
1. **Top-2/3 多切分投影（`project_wanxiang.cpp`）**：针对「住在里屋」「多加冰」等存在歧义切分的连续汉字片段，按 unigram 得分保留 Top-K（最多 2~3 条）合理切分并按权重分配，避免单切分赢者通吃导致丢搭配。
2. **低权重保守融合（`blend_arpa.cpp`）**：采用 $\alpha = 0.16 \sim 0.18$ 插值与上下文平滑常数（$k_2=15, k_3=8$），既吸收万象丰富的口语、长尾搭配，又守住原生 `libime` 的简拼排序与 QWERTY 邻键纠错能力。
3. **严格 KenLM 闭包与 Backoff 重归一化**：自动补齐所有 3-gram 的前缀 `(w1, w2)` 与后缀 `(w2, w3)` 必选 2-gram，并重算每个 1-gram / 2-gram 的合法 backoff 权重。
4. **适度剪枝优于全量无过滤**：实测表明，把 5,500 万条尾部低频 N-gram 全部塞进模型（203 MB）反而会引入冷门长尾噪声（如 `yigw -> 医古文`），拉低容错与科技句准确率；**`87 MB balanced` 与 `112 MB standard` 处于精度与体量的最佳甜点区**。

---

## 二、2×2 控制变量消融评测（无个人 `user.dict`，100% 可复现）

为把**词库（1-gram 词汇覆盖）**与**语言模型（2-gram / 3-gram 上下文搭配）**的贡献严格拆开，本机 Apple Silicon 使用 `bench_libime --cases bench/cases.tsv` 在**不加载任何个人 `user.dict`** 的条件下跑了完整 2×2 对照实验（开启 QWERTY 邻键纠错，共 65 条用例）。

### 对照组 1：纯原生词库（仅官方 `sc.dict`）

| 模型档位 | 文件大小 | 总 N-gram 条数（1g+2g+3g） | 逐键平均耗时 | 整句平均耗时 | Exact Top-1 总分 | 口语 (`colloquial`) | 科技 (`tech`) | 简拼 (`jianpin`) | 容错 (`qwerty`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 官方原版 `zh_CN.lm` | 33 MB | 725 万（1×） | 0.53 ms | 10.49 ms | 49 / 65 | 24 / 30 | 11 / 15 | 6 / 10 | 8 / 10 |
| `balanced`（`α=0.16`, `6M+6M`） | 87 MB | 2,268 万（3.13×） | 0.58 ms | 11.37 ms | **56 / 65** | **27 / 30** | **13 / 15** | 6 / 10 | **10 / 10** |
| `standard`（`α=0.18`, `9M+9M`） | 112 MB | 2,975 万（4.10×） | 0.59 ms | 11.68 ms | 55 / 65 | **27 / 30** | **13 / 15** | 6 / 10 | 9 / 10 |
| `xl`（`α=0.18`, `15M+15M`） | 157 MB | 4,312 万（5.95×） | 0.61 ms | 11.92 ms | 55 / 65 | **27 / 30** | **13 / 15** | 6 / 10 | 9 / 10 |

### 对照组 2：叠加雾凇词库（`sc.dict` + `rime_ice.dict`）

| 模型档位 | 文件大小 | 总 N-gram 条数（1g+2g+3g） | 逐键平均耗时 | 整句平均耗时 | Exact Top-1 总分 | 口语 (`colloquial`) | 科技 (`tech`) | 简拼 (`jianpin`) | 容错 (`qwerty`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 官方原版 `zh_CN.lm` | 33 MB | 725 万（1×） | 0.56 ms | 10.98 ms | 49 / 65 | 24 / 30 | 11 / 15 | 6 / 10 | 8 / 10 |
| `balanced`（`α=0.16`, `6M+6M`） | 87 MB | 2,268 万（3.13×） | 0.63 ms | 12.45 ms | **56 / 65** | **27 / 30** | **13 / 15** | 6 / 10 | **10 / 10** |
| `standard`（`α=0.18`, `9M+9M`） | 112 MB | 2,975 万（4.10×） | 0.64 ms | 12.48 ms | 55 / 65 | **27 / 30** | **13 / 15** | 6 / 10 | 9 / 10 |
| `xl`（`α=0.18`, `15M+15M`） | 157 MB | 4,312 万（5.95×） | 0.67 ms | 13.10 ms | 55 / 65 | **27 / 30** | **13 / 15** | 6 / 10 | 9 / 10 |

### 消融结论

1. **雾凇词库替代不了语言模型**：仅在官方 `zh_CN.lm` 上叠加 `rime_ice.dict` 时，整句准确率仍为 **`49 / 65`**——词库管「生僻词/新词有没有」，但解决不了「你去找过十八 / 钢炼弯腿好累 / 复杂度抬高」这类跨词上下文切分问题；
2. **不装第三方词库也能立竿见影**：仅在纯 `sc.dict` 下把 `zh_CN.lm` 换成万象增强版，Top-1 直接从 **`49 / 65` 跳升到 `55~56 / 65`**（口语 `+3`、科技 `+2`、容错 `+1~2`），且单键延迟仅增加 **0.05–0.08 ms**；
3. **`balanced` vs `standard` 怎么选**：
   - **`balanced`（87 MB，`α=0.16`）**：在干净无个人词库评测中总分最高（`56 / 65`），QWERTY 邻键容错满分（`10 / 10`，能守住 `zhwge -> 这个`），风格最稳健；
   - **`standard`（112 MB，`α=0.18`）**：覆盖了更多口语高频搭配（例如能独立拿下 `tazhuzailiwuli -> 他住在里屋里`，而 `balanced` 仍输出 `离物理`），适合偏重日常长句与口语表达的用户；
   - **未发布全量版（203 MB / 5,543 万条）**：早先实测显示无剪枝吞入全部尾部低频 N-gram 会引入 `医古文` 等冷门噪声，反而不如 `balanced` / `standard`。

---

## 三、下载与三端安装指南

直接前往 [Releases](https://github.com/luosc/fcitx5-wanxiang-lm/releases) 下载对应档位的压缩包（稳健首选 `fcitx5-wanxiang-lm-balanced-*.zip` 或口语加强 `fcitx5-wanxiang-lm-standard-*.zip`），解压后包含 `zh_CN.lm` 和 `zh_CN.lm.predict`。

> **提示**：本项目只替换语言模型（管上下文组句），与 `rime_ice`、`fcitx5-pinyin-zhwiki` 等扩展词库（管专有名词与新词覆盖）完全正交，搭配使用效果最佳。

### 1. Linux

无需覆盖系统 `/usr/lib/libime/`，推荐放到用户目录并通过环境变量加载（方便随时回滚）：

```bash
mkdir -p ~/.local/share/libime
cp zh_CN.lm zh_CN.lm.predict ~/.local/share/libime/
```

在 `~/.config/environment.d/fcitx5-libime.conf`（或 `~/.pam_environment` / 启动脚本）中加入：

```ini
LIBIME_MODEL_DIRS=${HOME}/.local/share/libime:/usr/lib/libime:/usr/lib/x86_64-linux-gnu/libime
```

注销重登或重启 `fcitx5 -r` 生效。回滚只需删掉 `~/.local/share/libime/zh_CN.lm*` 并重启 Fcitx5。

### 2. macOS（`fcitx5-macos`）

建议先备份原文件，并在 Fcitx5 停止状态下原子替换：

```bash
LIBIME_DIR="${HOME}/Library/fcitx5/lib/libime"
mkdir -p "${LIBIME_DIR}/backup-orig"
cp -n "${LIBIME_DIR}/zh_CN.lm" "${LIBIME_DIR}/backup-orig/"
cp -n "${LIBIME_DIR}/zh_CN.lm.predict" "${LIBIME_DIR}/backup-orig/"

# 临时切回英文输入法并退出 Fcitx5，避免 macOS IMK 进程异常
"/Library/Input Methods/Fcitx5.app/Contents/Resources/switch_im" com.apple.keylayout.US || true
pkill -f '/Library/Input Methods/Fcitx5.app/Contents/MacOS/Fcitx5' || true
sleep 0.5
rm -f /tmp/fcitx5.sock

cp -f zh_CN.lm zh_CN.lm.predict "${LIBIME_DIR}/"
open -g "/Library/Input Methods/Fcitx5.app"
sleep 1
"/Library/Input Methods/Fcitx5.app/Contents/Resources/switch_im" org.fcitx.inputmethod.Fcitx5.zhHans || true
```

回滚：退出 Fcitx5 后把 `backup-orig/zh_CN.lm*` 拷回 `${LIBIME_DIR}/` 即可。

### 3. Android（`fcitx5-android`）

通过 ADB 推送到应用数据目录（包名按正式版 `org.fcitx.fcitx5.android` 或调试版 `.debug` 调整）：

```bash
PKG="org.fcitx.fcitx5.android"
adb shell "mkdir -p /sdcard/Android/data/${PKG}/files/data/libime"
adb push zh_CN.lm "/sdcard/Android/data/${PKG}/files/data/libime/zh_CN.lm"
adb push zh_CN.lm.predict "/sdcard/Android/data/${PKG}/files/data/libime/zh_CN.lm.predict"
```

推送完成后在手机上强行停止并重新打开 Fcitx5-Android 即可生效；回滚只需删除该目录内的两个文件并重启应用。

---

## 四、本地自行构建与评测

### 依赖准备
- C++17 编译器（`g++` 或 `clang++`）、`make`、`curl`、`zstd`、`tar`
- `libime_slm_build_binary` 与 `libime_prediction`：
  - Ubuntu / Debian：`sudo apt install g++ make zstd curl libime-bin`
  - Arch Linux：`sudo pacman -S base-devel zstd curl libime`
  - macOS：已安装 `Fcitx5.app` 即可（脚本会自动探测 `~/Library/fcitx5/bin` 与 `/Library/Input Methods/Fcitx5.app/Contents/bin`）

### 一键构建

```bash
# 编译 C++ 工具并自动下载上游数据，构建 standard 档位（112 MB）
./scripts/build.sh --presets standard

# 同时构建全部三档（87 MB / 112 MB / 157 MB）
./scripts/build.sh --presets "balanced standard xl"

# 如果不想混入 dicts/extra_1g_ai.txt 通用 AI/科技新词，或想用自己的词表：
./scripts/build.sh --no-extra-1g
./scripts/build.sh --extra-1g /path/to/my_words.txt
```

产物位于 `out/release/<preset>/zh_CN.lm` 与 `zh_CN.lm.predict`。

### 运行回归评测（可选）

```bash
# 需要 libime 开发头文件（Ubuntu: sudo apt install libimecore-dev libimepinyin-dev libfcitx5utils-dev libboost-dev）
make bench
SC_DICT="$(find /usr/share/libime -name sc.dict | head -n 1)"
ORIG_LM="$(find /usr/lib /usr/share -name zh_CN.lm | head -n 1)"
./build/bench_libime --cases bench/cases.tsv "${SC_DICT}" - - "${ORIG_LM}" out/release/standard/zh_CN.lm
```

---

## 五、开源协议与致谢（Licenses & Attribution）

- **本仓库源码与脚本**：采用 [MIT License](LICENSE)。
- **预编译模型与衍生数据声明（重要）**：通过本工具链生成或通过 GitHub Releases 分发的 `zh_CN.lm` / `zh_CN.lm.predict` 二进制模型，融合了以下两个上游项目的数据，分发或二次使用预编译模型时须同时遵守两者的许可条款（详见 [NOTICE](NOTICE)）：
  1. **[amzxyz/rime-wanxiang-data](https://github.com/amzxyz/rime-wanxiang-data)**（`wanxiang-lts-zh-hans.gram`）— **[CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/)**。本项目对其 `.gram` 进行了离线解包、多切分投影与低权重融合修改。本项目为非官方独立转换工具，与上游项目无从属或背书关系。
  2. **[fcitx/libime](https://github.com/fcitx/libime)**（`lm_sc.arpa` 及 `libime_slm_build_binary` / `libime_prediction`）— **[LGPL-2.1-or-later](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html)**。
