# fcitx5-wanxiang-lm

[![License: MIT](https://img.shields.io/badge/Code_License-MIT-blue.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/luosc/fcitx5-wanxiang-lm)](https://github.com/luosc/fcitx5-wanxiang-lm/releases)
[![Build Release](https://github.com/luosc/fcitx5-wanxiang-lm/actions/workflows/release.yml/badge.svg)](https://github.com/luosc/fcitx5-wanxiang-lm/actions/workflows/release.yml)

## 让 Fcitx5 原生拼音（LibIME）直接用上[万象语言大模型](https://github.com/amzxyz/rime-wanxiang-data)——去 [Releases](https://github.com/luosc/fcitx5-wanxiang-lm/releases) 下载 `zh_CN.lm` 替换原文件即可生效，不用切到 Rime，也无需修改客户端代码，支持 Linux / macOS (`fcitx5-macos`) / Android (`fcitx5-android`)。

### 为什么需要这个项目？

- **前提：为什么留在 Fcitx5 原生（LibIME）而不是直接切 Rime？**
  最核心的原因是 **LibIME 原生支持 QWERTY 邻键纠错**（例如高速盲打或手机误触打出 `wentu -> 问题`、`zhwge -> 这个`），而 Rime 引擎原生不支持基于键盘几何布局的邻键动态容错；再加上 Fcitx5 原生配置轻量、响应快、跨端易同步，很多用户并不想放弃 LibIME。
- **痛点：就算配了雾凇词库，原生语言模型短板依然无解**
  Fcitx5 自带的 `zh_CN.lm`（33 MB）体量小、语料偏旧。**即使已经叠加了雾凇词库（`rime_ice`）**，雾凇本质上只是 1-gram 词表，并不包含词与词之间的上下文 N-gram 概率——日常口语长句依然容易切偏（「你去找过十八」「钢炼弯腿好累」），现代语境也照样接不上（「创口钩大妈 / 够大骂」「复杂度抬高」）。在来自万象上游的 **7,346 句**实测语料上，纯原生为 `67.32%`，仅叠雾凇词库也只到 `67.91%`（`+0.59%`）。
- **本项目的解法：鱼与熊掌兼得**
  把万象大模型的上下文搭配能力低权重融入原生 `zh_CN.lm`，**在完整保留 LibIME 邻键纠错与简拼习惯的前提下**，直接拉高整句准确率（7,346 句纯原生 `67.32% → 71.17%`，叠雾凇 `67.91% → 71.30%`，单键延迟增加不到 `0.1 ms`）。

### 效果对比 Demo（`sc.dict` + 雾凇词库 `rime_ice.dict`，仅替换 `zh_CN.lm`，无个人词库）

| 场景 | 输入拼音 | 雾凇 + 原生 `zh_CN.lm` (`33 MB`) | 雾凇 + 万象增强 (`xl 157 MB`) |
| :--- | :--- | :--- | :--- |
| 日常口语 | `niquzhaoguoshiba` | 你去找过十八 | **你去找过是吧** |
| 日常口语 | `zhuzailiwu` | 主宰礼物 | **住在里屋** |
| 日常口语 | `tazhuzailiwuli` | 他住在离物理 | **他住在里屋里** |
| 日常口语 | `ganglianwantuihaolei` | 钢炼弯腿好累 | **刚练完腿好累** |
| 科技 / AI | `zhegeshangxiawenchuangkougoudama` | 这个上下文创口钩大妈 | **这个上下文窗口够大吗** |
| 科技 / AI | `zhegesuanfadeshijianfuzadutaigao` | 这个算法的时间复杂度抬高 | **这个算法的时间复杂度太高** |
| 邻键纠错 | `zhwge`（QWERTY 容错） | 这五个 | **这个** |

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
4. **适度剪枝优于全量无过滤**：实测表明，把 5,500 万条尾部低频 N-gram 全部塞进模型（203 MB）反而会引入冷门长尾噪声（如 `yigw -> 医古文`），拉低容错与科技句准确率；因此发布 **`87 MB balanced`、`112 MB standard`、`157 MB xl`** 三档甜点模型。

---

## 二、大规模 2×2 控制变量消融评测（7,346 句，零 `user.dict`，100% 可复现）

为避免小样本偏差与个人词库污染，我们直接拉取了 [amzxyz/rime-wanxiang-data](https://github.com/amzxyz/rime-wanxiang-data) 与 [gaboolic/rime-schema-compare](https://github.com/gaboolic/rime-schema-compare) 的上游评测语料，并严格复刻 `text_pipeline.py` 的分句清洗规则与 **整句准确率（Sentence Exact Match %）/ 黄金字数加权字准确率（Levenshtein Char Accuracy %）** 指标，在 **零个人 `user.dict`** 条件下于 Apple Silicon 本机完成 2×2 消融（共 **7,346 句 / 81,477 个汉字**）：

- `wanxiang_curated`（354 句 / 3,888 字）：万象基准集 `base / news / novel / prose / tech` 全量
- `wanxiang_baidu_qa`（2,000 句 / 27,131 字）：万象 `baidu_questions_answers_10M.txt` 固定种子（`seed=42`）抽样
- `wanxiang_output_5m`（2,000 句 / 20,453 字）：万象 `output_5M.txt` 固定种子（`seed=42`）抽样
- `zhihu_2026_11`（2,784 句 / 27,951 字）：知乎热榜 `2026-11-18` 全量
- `articles_2026_12`（208 句 / 2,054 字）：《科技爱好者周刊》`2026-12-07` 整期正文全量（零时间泄漏，可直接对照 Rime 官方评测报告）

### 1. 默认开启 QWERTY 邻键纠错（`correction=on`）

#### 对照组 1：纯原生词库（仅官方 `sc.dict`）

| 模型档位 | 体积 | 整句总分（7,346 句） | 字准确率（81,477 字） | `curated` | `baidu_qa` | `output_5m` | `zhihu_2026_11` | `articles_2026_12` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 官方原版 `zh_CN.lm` | 33 MB | 67.32% (4945) | 94.06% | 57.63% | 76.85% | 59.20% | 67.06% | 73.56% |
| `balanced`（`α=0.16`, `6M+6M`） | 87 MB | 70.04% (5145) | 94.73% | **62.43%** | 80.00% | 62.15% | 69.11% | 75.48% |
| `standard`（`α=0.18`, `9M+9M`） | 112 MB | 70.38% (5170) | 94.90% | 61.58% | 80.45% | 63.60% | 68.93% | 73.08% |
| **`xl`（`α=0.18`, `15M+15M`，推荐）** | **157 MB** | **71.17% (5228)** | **95.08%** | 62.15% | 80.80% | **64.85%** | 69.61% | 75.48% |
| `full_a16`（`α=0.16`, 全量未剪枝，未发布对照） | 202 MB | 71.32% (5239) | 95.08% | 61.86% | **81.45%** | 64.10% | **70.01%** | **76.92%** |
| `full_a18`（`α=0.18`, 全量未剪枝，未发布对照） | 203 MB | 71.28% (5236) | **95.10%** | 61.58% | 81.30% | 64.75% | 69.65% | 75.96% |

#### 对照组 2：叠加雾凇词库（`sc.dict` + `rime_ice.dict`）

| 模型档位 | 体积 | 整句总分（7,346 句） | 字准确率（81,477 字） | `curated` | `baidu_qa` | `output_5m` | `zhihu_2026_11` | `articles_2026_12` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 官方原版 `zh_CN.lm` | 33 MB | 67.91% (4989) | 94.22% | 58.47% | 76.90% | 59.95% | 67.92% | 74.04% |
| `balanced`（`α=0.16`, `6M+6M`） | 87 MB | 70.30% (5164) | 94.80% | 62.71% | 79.95% | 62.30% | 69.68% | 75.48% |
| `standard`（`α=0.18`, `9M+9M`） | 112 MB | 70.69% (5193) | 94.97% | 62.15% | 80.40% | 64.00% | 69.40% | 73.56% |
| **`xl`（`α=0.18`, `15M+15M`，推荐）** | **157 MB** | **71.30% (5238)** | **95.12%** | **62.99%** | 80.65% | **65.15%** | 69.76% | 75.48% |
| `full_a16`（`α=0.16`, 全量未剪枝，未发布对照） | 202 MB | 71.59% (5259) | 95.15% | 62.43% | 81.35% | 64.65% | **70.40%** | **75.96%** |
| `full_a18`（`α=0.18`, 全量未剪枝，未发布对照） | 203 MB | 71.55% (5256) | **95.17%** | 61.86% | **81.50%** | 65.10% | 69.97% | 75.48% |

### 2. 关闭邻键纠错对照组（`correction=off`，纯全拼精确对比）

| 词典条件 | 官方原版 (`33 MB`) | `balanced` (`87 MB`) | `standard` (`112 MB`) | `xl` (`157 MB`) | `full_a16` (`202 MB`) | `full_a18` (`203 MB`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| 纯原生 `sc.dict` | 67.42% (字 94.09%) | 70.04% (字 94.75%) | 70.38% (字 94.91%) | 71.15% (字 95.09%) | 71.25% (字 95.07%) | **71.26% (字 95.11%)** |
| `sc.dict` + `rime_ice.dict` | 67.91% (字 94.23%) | 70.24% (字 94.81%) | 70.64% (字 94.97%) | 71.37% (字 95.14%) | **71.54% (字 95.15%)** | 71.43% (字 **95.17%**) |

> 注：以上 `full_a16` / `full_a18` 与 `xl` 同台对测时，`xl` 本身成绩分别为：纯 `sc.dict`（开/关纠错）`71.14%` / `71.24%`、`+ rime_ice`（开/关纠错）`71.33%` / `71.39%`，跨轮次差异 ≤ 0.09%。
>
> **与 `rime-schema-compare` 同语料横评参考（`articles_2026_12`，208 句，零时间泄漏）**：
> 在完全相同的 208 句 2026-12-07 语料上（`correction=off`），LibIME 仅用纯原生 `sc.dict` + 本项目 `xl (157 MB)` 达到 **整句 75.96% / 字准 96.20%**（`+ rime_ice` 为 **75.48% / 96.15%**）；作为背景参考，[rime-schema-compare 同期报告](https://github.com/gaboolic/rime-schema-compare/blob/main/report/latest.md)中 Rime 引擎的 `rime_ice`（无模型）为 `70.19% / 93.87%`、`rime_ice_with_gram` 为 `77.88% / 95.91%`、`rime_wanxiang_with_gram` 为 `78.85% / 96.20%`（两者解码器与词典不同，仅供参考数量级）。

### 3. 65 条专项回归守卫（QWERTY 邻键纠错、短简拼与逐键延迟）

纯全拼大语料不覆盖错键纠错与简拼，`bench/cases.tsv` 额外守卫这三项并测量逐键实时延迟（无论纯 `sc.dict` 还是 `sc.dict + rime_ice.dict`，六档模型在 65 句上的 Top-1 得分完全一致）：

| 模型档位 | 逐键平均 / P95（纯 `sc.dict`） | 逐键平均 / P95（`+ rime_ice`） | Exact Top-1 | 口语 (`30`) | 科技 (`15`) | 简拼 (`10`) | QWERTY 容错 (`10`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 官方原版 `zh_CN.lm` | 0.53 ms / 1.24 ms | 0.56 ms / 1.30 ms | 49 / 65 | 24 | 11 | 6 | 8 |
| `balanced`（87 MB） | 0.58 ms / 1.34 ms | 0.63 ms / 1.47 ms | **56 / 65** | **27** | **13** | 6 | **10** |
| `standard`（112 MB） | 0.59 ms / 1.39 ms | 0.64 ms / 1.48 ms | 55 / 65 | **27** | **13** | 6 | 9 |
| `xl`（157 MB） | 0.61 ms / 1.43 ms | 0.67 ms / 1.58 ms | 55 / 65 | **27** | **13** | 6 | 9 |
| `full_a16`（202 MB，未发布对照） | 0.63 ms / 1.48 ms | 0.62 ms / 1.49 ms | 53 / 65 | **27** | 12 | 6 | 8 |
| `full_a18`（203 MB，未发布对照） | 0.62 ms / 1.46 ms | 0.62 ms / 1.46 ms | 53 / 65 | **27** | 12 | 6 | 8 |

### 4. 横向对比：与 [WowType](https://github.com/Gloridust/WowType)（`v0.7.18`）同机控制变量实测

在同一台 Apple Silicon Mac 上，使用相同的 **7,346 句大语料**与 **65 条回归守卫集**，与近期热门的 Rust 原生 Fcitx5/macOS 输入法引擎 **WowType（`v0.7.18`）** 进行零个人词库/零历史学习的同机横评（WowType 通过其官方 `wowtype-eval` / `wowtype-bench` 的默认 `shell` 预设运行，`--max 1000`，使用安装包内置的 `words.lm` + `english.txt` + 自训字级神经语言模型 `nnlm.bin`，不含用户自行导出的第三方微信专有模型）：

#### 7,346 句多领域大语料对比（81,477 字）

| 方案（零 `user.dict` / 零历史学习） | 纠错 | 整句 Top-1 | 字准确率 | `curated` (`354`) | `baidu_qa` (`2000`) | `output_5m` (`2000`) | `zhihu_2026_11` (`2784`) | `articles_2026_12` (`208`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **LibIME `xl` + 雾凇** | 开 | 71.30% (5238) | 95.12% | **62.99%** | 80.65% | 65.15% | 69.76% | 75.48% |
| **LibIME `xl` + 雾凇 + 降权 `zhwiki (-1.0)`** | 开 | 71.45% (5249) | 95.19% | 62.71% | **81.00%** | 65.20% | 69.83% | **76.44%** |
| **LibIME `xl` + 雾凇 + 降权 `zhwiki (-1.0)`** | 关 | **71.54%** (5255) | **95.20%** | 62.71% | 80.85% | 65.30% | 70.08% | **76.44%** |
| WowType macOS 默认（`rime-ice` + `words.lm` + `nnlm.bin`） | 开 | 69.25% (5087) | 94.56% | 54.80% | 76.40% | 65.75% | 68.18% | 73.08% |
| WowType macOS 默认（`rime-ice` + `words.lm` + `nnlm.bin`） | 关 | 69.29% (5090) | 94.58% | 54.80% | 76.40% | 65.90% | 68.18% | 73.08% |
| WowType macOS 无 `nnlm.bin` 消融（仅 `words.lm`） | 开 | 61.86% (4544) | 93.11% | 49.72% | 66.95% | 58.45% | 61.75% | 67.79% |
| WowType + 万象词库（`174万词` + `words.lm` + `nnlm.bin`） | 开 | 70.73% (5196) | 94.93% | 55.08% | 76.60% | **68.25%** | **70.15%** | 72.60% |

#### 65 条专项回归、逐键延迟与内存占用（同机 `/usr/bin/time -l`）

| 方案 | Exact Top-1 | 口语 (`30`) | 科技 (`15`) | 简拼 (`10`) | QWERTY 容错 (`10`) | 逐键平均 / P95 | 最大常驻 RSS |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **LibIME `xl` + 雾凇** | 55 / 65 (84.62%) | **27** | 13 | 6 | **9** | **0.67 ms / 1.58 ms** | — |
| **LibIME `xl` + 雾凇 + 降权 `zhwiki (-1.0)`** | **56 / 65 (86.15%)** | **27** | **14** | 6 | **9** | **0.72 ms / 1.72 ms** | 266.8 MiB |
| WowType macOS 默认（含 `nnlm.bin`） | 45 / 65 (69.23%) | 25 | 11 | 5 | 4 | 1.71 ms / 4.05 ms | **163.4 MiB** |
| WowType macOS 无 `nnlm.bin` | 47 / 65 (72.31%) | 24 | **14** | 5 | 4 | — | — |
| WowType + 万象词库（`174万词` + `nnlm.bin`） | 47 / 65 (72.31%) | **27** | 10 | **7** | 3 | 2.21 ms / 4.94 ms | 223.0 MiB |

横评核心观察：
1. **整句准确率、速度与纠错仍是 `LibIME + 万象` 占优**：在 7,346 句大语料上，`LibIME xl + 雾凇` 领先 WowType macOS 默认版 **+2.05% ~ +2.20%**（也领先切换万象 174 万词库的 WowType **+0.57% ~ +0.72%**）；同机逐键平均延迟快 **2.4×**（`0.67~0.72 ms` vs `1.71 ms`）；QWERTY 邻键纠错大幅领先（**`9/10` vs `4/10`**，WowType 在 `zhwge`、`womwn`、`shenmw`、`keyo`、`yigw`、`wentu` 上易被常见词截胡）。
2. **WowType 的优势与取舍**：其内置字级神经语言模型 `nnlm.bin` 对网络/口语泛化帮助极大（贡献 `+7.39%`，使 `output_5m` 冲至 `68.25%`、内存仅 `163.4 MiB`），且自带半成品自动补全、Emoji 推荐、离线语音与翻译等桌面端交互特性；但在工程/科技词汇上 `nnlm.bin` 反而更容易误纠（65 句科技类加 `nnlm.bin` 后由 `14/15` 降至 `11/15`，例如将 `接口` 误改为 `借口`、`显存` 误改为 `现存`），且 WowType 目前仅覆盖桌面端（暂无 Android 客户端）。

### 5. 消融结论与选型建议

1. **雾凇词库替代不了语言模型**：在 7,346 句大语料上，仅靠在官方 `zh_CN.lm` 上叠加 `rime_ice.dict` 只带来 **+0.59%** 的整句提升（`67.32% → 67.91%`）；而不装任何第三方词库、仅把 `zh_CN.lm` 换成万象融合版就能直接提升 **+2.72% ~ +3.85%**（`output_5m` 单项最高提升 **+5.65%**）。
2. **开着 QWERTY 邻键纠错几乎零代价**：`correction=on` 与 `correction=off` 在 7,346 句纯全拼上相差不到 `0.1%`，证明 LibIME 的邻键纠错在日常正常全拼时几乎不误伤。
3. **为什么不发布 202–203 MB 的全量无剪枝版（`full`）？**：
   相比 `xl`（157 MB），`full` 多塞进了 1,231 万条尾部低频 N-gram、体积增加 46 MB，但在 7,346 句大语料上整句仅提升 **`+0.01% ~ +0.26%`**（字准确率仅多 `0.00% ~ +0.04%`），反而把冷门词噪声带进模型，导致 65 句专项测试中科技句跌 1 分、QWERTY 邻键纠错跌至 `8 / 10`（如将 `yigw` 错纠成 `医古文`、将 `wentu` 错纠成 `文图`）。
4. **三档怎么选**：
   - **`xl`（157 MB，桌面/旗舰手机首选）**：处于收益与噪声的最佳天花板，7,346 句大语料整句 `71.17% ~ 71.39%`、字准 `95.08% ~ 95.14%`，长尾搭配覆盖最广；
   - **`balanced`（87 MB，轻量/极致容错首选）**：体积最小，65 句专项容错 `10/10` 满分，大语料也有 `70.04% ~ 70.30%`；
   - **`standard`（112 MB，均衡折中）**：在体量与大语料准确率（`70.38% ~ 70.69%`）之间居中。

---

## 三、下载与三端安装指南

直接前往 [Releases](https://github.com/luosc/fcitx5-wanxiang-lm/releases) 下载对应档位的压缩包（准确率首选 `fcitx5-wanxiang-lm-xl-*.zip`，轻量稳健首选 `fcitx5-wanxiang-lm-balanced-*.zip`），解压后包含 `zh_CN.lm` 和 `zh_CN.lm.predict`。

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

### 运行回归与大规模语料评测（可选）

```bash
# 1. 编译评测工具（Ubuntu: sudo apt install libimecore-dev libimepinyin-dev libfcitx5utils-dev libboost-dev）
make bench
SC_DICT="$(find /usr/share/libime -name sc.dict | head -n 1)"
ORIG_LM="$(find /usr/lib /usr/share -name zh_CN.lm | head -n 1)"

# 2. 运行 65 条专项回归（含 QWERTY 容错、简拼与逐键耗时）
./build/bench_libime --cases bench/cases.tsv "${SC_DICT}" - - "${ORIG_LM}" out/release/xl/zh_CN.lm

# 3. 一键拉取万象 / rime-schema-compare 7,346 句上游语料并跑大规模对比
uv run --with pypinyin python3 scripts/fetch_benchmark.py
./build/bench_libime --cases data/bench/wanxiang_benchmark.tsv --rounds 0 --no-diffs "${SC_DICT}" - - "${ORIG_LM}" out/release/xl/zh_CN.lm
```

---

## 五、开源协议与致谢（Licenses & Attribution）

- **本仓库源码与脚本**：采用 [MIT License](LICENSE)。
- **预编译模型与衍生数据声明（重要）**：通过本工具链生成或通过 GitHub Releases 分发的 `zh_CN.lm` / `zh_CN.lm.predict` 二进制模型，融合了以下两个上游项目的数据，分发或二次使用预编译模型时须同时遵守两者的许可条款（详见 [NOTICE](NOTICE)）：
  1. **[amzxyz/rime-wanxiang-data](https://github.com/amzxyz/rime-wanxiang-data)**（`wanxiang-lts-zh-hans.gram`）— **[CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/)**。本项目对其 `.gram` 进行了离线解包、多切分投影与低权重融合修改。本项目为非官方独立转换工具，与上游项目无从属或背书关系。
  2. **[fcitx/libime](https://github.com/fcitx/libime)**（`lm_sc.arpa` 及 `libime_slm_build_binary` / `libime_prediction`）— **[LGPL-2.1-or-later](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html)**。
- **评测语料与方法致谢**：大规模评测流程与语料（`scripts/fetch_benchmark.py` 按需下载，不随 Git 分发）参考并使用了 **[gaboolic/rime-schema-compare](https://github.com/gaboolic/rime-schema-compare)** 的分句清洗规则与 **[amzxyz/rime-wanxiang-data](https://github.com/amzxyz/rime-wanxiang-data)** 发布的评测语料集。
