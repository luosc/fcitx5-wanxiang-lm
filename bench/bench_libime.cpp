#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

#include "libime/core/languagemodel.h"
#include "libime/core/userlanguagemodel.h"
#include "libime/pinyin/pinyincontext.h"
#include "libime/pinyin/pinyincorrectionprofile.h"
#include "libime/pinyin/pinyindictionary.h"
#include "libime/pinyin/pinyinime.h"

struct TestCase {
    std::string cat;
    std::string pinyin;
    std::string expected;
};

static const std::vector<TestCase> kBuiltinTests = {
    // Category 1: Wanxiang showcase & daily colloquial spoken Chinese
    {"colloquial", "niquzhaoguoshiba", "你去找过是吧"},
    {"colloquial", "tazhuzailiwuli", "他住在里屋里"},
    {"colloquial", "zhuzailiwu", "住在里屋"},
    {"colloquial", "beiziliduojiabing", "杯子里多加冰"},
    {"colloquial", "ganglianwantuihaolei", "刚练完腿好累"},
    {"colloquial", "zaoshangjiangejidan", "早上煎个鸡蛋"},
    {"colloquial", "zuixuanminzufeng", "最炫民族风"},
    {"colloquial", "tianqingsedengyanyu", "天青色等烟雨"},
    {"colloquial", "zhegewentiwoquchayixia", "这个问题我去查一下"},
    {"colloquial", "nibielaoshizheyangshuo", "你别老是这样说"},
    {"colloquial", "womenxiawuquhebeinaicha", "我们下午去喝杯奶茶"},
    {"colloquial", "nibanagewenjianfawokankan", "你把那个文件发我看看"},
    {"colloquial", "zuotianwanshangshuidebutaihao", "昨天晚上睡得不太好"},
    {"colloquial", "tashuomingtianbulaishangbanle", "他说明天不来上班了"},
    {"colloquial", "nijuedezhegefanganzenmeyang", "你觉得这个方案怎么样"},
    {"colloquial", "wodengyixiahuiquchifan", "我等一下回去吃饭"},
    {"colloquial", "zhejianshiqinghaimeidingxialai", "这件事情还没定下来"},
    {"colloquial", "nixianbiezhaojimanmanlai", "你先别着急慢慢来"},
    {"colloquial", "zheyanggaoxiaqubushibanfa", "这样搞下去不是办法"},
    {"colloquial", "nimenzhebiantianqizenmeyang", "你们这边天气怎么样"},
    {"colloquial", "tagangcaigeiwodadianhuale", "他刚才给我打电话了"},
    {"colloquial", "womenyaobuyaohuanyigedifang", "我们要不要换一个地方"},
    {"colloquial", "zhegedongxiyongqilaihenshunshou", "这个东西用起来很顺手"},
    {"colloquial", "niyoumeiyoukandaowodeshouji", "你有没有看到我的手机"},
    {"colloquial", "jintianjiabandaohenwancaihuijia", "今天加班到很晚才回家"},
    {"colloquial", "woxiangqumaiyidianshuiguohuilai", "我想去买一点水果回来"},
    {"colloquial", "jintianzhongwuchishenmehao", "今天中午吃什么好"},
    {"colloquial", "nibuyaozongshiaoyewanshouji", "你不要总是熬夜玩手机"},
    {"colloquial", "wozuijinzhengzaikanyibenxiaoshuo", "我最近正在看一本小说"},
    {"colloquial", "tamenlianggerenguanxihaihaoma", "他们两个人关系还好吗"},

    // Category 2: Tech / AI / Work sentences
    {"tech", "damoxingtuilisuduhenkuai", "大模型推理速度很快"},
    {"tech", "zhegeshangxiawenchuangkougoudama", "这个上下文窗口够大吗"},
    {"tech", "siweilianduifuzarenwuhenyoubangzhu", "思维链对复杂任务很有帮助"},
    {"tech", "womenxuyaoyouhuaneicunzhanyong", "我们需要优化内存占用"},
    {"tech", "zhegejiekoufanhuideshujuyouwenti", "这个接口返回的数据有问题"},
    {"tech", "xianzaiyongkaiyuanmoxingbushuhenfangbian", "现在用开源模型部署很方便"},
    {"tech", "shujukuchaxunxingnengxiajiangle", "数据库查询性能下降了"},
    {"tech", "zhegebudingxiufuleneicunxielou", "这个补丁修复了内存泄漏"},
    {"tech", "qingbangwojianchayixiadaimaluoji", "请帮我检查一下代码逻辑"},
    {"tech", "bendibushuxuyaoduoshaoxiancun", "本地部署需要多少显存"},
    {"tech", "ceshiyongliquanbutongguole", "测试用例全部通过了"},
    {"tech", "zhegesuanfadeshijianfuzadutaigao", "这个算法的时间复杂度太高"},
    {"tech", "woyongqianwenxieleyiduanjiaoben", "我用千问写了一段脚本"},
    {"tech", "duomotaimoxingzhichitupianheshipin", "多模态模型支持图片和视频"},
    {"tech", "qianghuaxuexikeyitishengtuilinengli", "强化学习可以提升推理能力"},

    // Category 3: Short Jianpin regression guard
    {"jianpin", "wm", "我们"},
    {"jianpin", "zmy", "怎么样"},
    {"jianpin", "sm", "什么"},
    {"jianpin", "bzd", "不知道"},
    {"jianpin", "wsm", "为什么"},
    {"jianpin", "yyd", "有一点"},
    {"jianpin", "jnt", "今天"},
    {"jianpin", "mgt", "明天"},
    {"jianpin", "zgd", "这个的"},
    {"jianpin", "nmy", "你没有"},

    // Category 4: QWERTY neighbor typo correction guard
    {"qwerty", "zhwge", "这个"},
    {"qwerty", "womwn", "我们"},
    {"qwerty", "shenmw", "什么"},
    {"qwerty", "xianzsi", "现在"},
    {"qwerty", "meiyoy", "没有"},
    {"qwerty", "keyo", "可以"},
    {"qwerty", "yigw", "一个"},
    {"qwerty", "zhidso", "知道"},
    {"qwerty", "shijisn", "时间"},
    {"qwerty", "wentu", "问题"},
};

struct RunResult {
    double load_ms = 0.0;
    double mean_key_us = 0.0;
    double p95_key_us = 0.0;
    double mean_sent_ms = 0.0;
    std::vector<std::string> top1;
    std::vector<std::string> top3;
};

static std::vector<TestCase> load_cases_tsv(const char *path) {
    std::ifstream ifs(path);
    if (!ifs) {
        std::fprintf(stderr, "Failed to open cases TSV: %s\n", path);
        std::exit(1);
    }
    std::vector<TestCase> out;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream iss(line);
        std::string cat, py, exp;
        if (!std::getline(iss, cat, '\t')) continue;
        if (!std::getline(iss, py, '\t')) continue;
        if (!std::getline(iss, exp, '\t')) continue;
        if (cat.empty() || py.empty()) continue;
        out.push_back({std::move(cat), std::move(py), std::move(exp)});
    }
    return out;
}

RunResult run_model(const char *lm_path, const char *sc_dict, const char *extra_dict, const char *user_dict,
                    const std::vector<TestCase> &tests) {
    RunResult res;
    auto t0 = std::chrono::steady_clock::now();
    auto lm_file = std::make_shared<libime::StaticLanguageModelFile>(lm_path);
    auto t1 = std::chrono::steady_clock::now();
    res.load_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    auto dict = std::make_unique<libime::PinyinDictionary>();
    dict->load(libime::PinyinDictionary::SystemDict, sc_dict, libime::PinyinDictFormat::Binary);
    if (extra_dict && extra_dict[0] && std::strcmp(extra_dict, "-") != 0) {
        dict->addEmptyDict();
        dict->load(2, extra_dict, libime::PinyinDictFormat::Binary);
    }
    if (user_dict && user_dict[0] && std::strcmp(user_dict, "-") != 0) {
        dict->load(libime::PinyinDictionary::UserDict, user_dict, libime::PinyinDictFormat::Binary);
    }

    auto model = std::make_unique<libime::UserLanguageModel>(lm_file);
    libime::PinyinIME ime(std::move(dict), std::move(model));
    ime.setNBest(2);
    ime.setBeamSize(20);
    ime.setFrameSize(50);
    ime.setCorrectionProfile(std::make_shared<libime::PinyinCorrectionProfile>(
        libime::BuiltinPinyinCorrectionProfile::Qwerty));
    ime.setFuzzyFlags(libime::PinyinFuzzyFlag::Correction);

    libime::PinyinContext ctx(&ime);

    // Warmup + collect outputs
    res.top1.resize(tests.size());
    res.top3.resize(tests.size());
    for (size_t i = 0; i < tests.size(); ++i) {
        ctx.clear();
        for (const char *p = tests[i].pinyin.c_str(); *p; ++p) {
            ctx.type(p, 1);
        }
        const auto &cands = ctx.candidates();
        res.top1[i] = cands.empty() ? "" : cands[0].toString();
        std::string s3;
        for (size_t k = 0; k < std::min<size_t>(3, cands.size()); ++k) {
            if (k) s3 += " / ";
            s3 += cands[k].toString();
        }
        res.top3[i] = std::move(s3);
    }

    // Timed benchmark (5 rounds, incremental key-by-key)
    std::vector<double> key_us;
    std::vector<double> sent_ms;
    key_us.reserve(5000);
    sent_ms.reserve(tests.size() * 5);

    for (int r = 0; r < 5; ++r) {
        for (const auto &tc : tests) {
            ctx.clear();
            auto s0 = std::chrono::steady_clock::now();
            for (const char *p = tc.pinyin.c_str(); *p; ++p) {
                auto k0 = std::chrono::steady_clock::now();
                ctx.type(p, 1);
                auto k1 = std::chrono::steady_clock::now();
                key_us.push_back(std::chrono::duration<double, std::micro>(k1 - k0).count());
            }
            auto s1 = std::chrono::steady_clock::now();
            sent_ms.push_back(std::chrono::duration<double, std::milli>(s1 - s0).count());
        }
    }

    std::sort(key_us.begin(), key_us.end());
    res.mean_key_us = std::accumulate(key_us.begin(), key_us.end(), 0.0) / key_us.size();
    res.p95_key_us = key_us[static_cast<size_t>(key_us.size() * 0.95)];
    res.mean_sent_ms = std::accumulate(sent_ms.begin(), sent_ms.end(), 0.0) / sent_ms.size();
    return res;
}

int main(int argc, char **argv) {
    const char *cases_path = nullptr;
    int argi = 1;
    if (argi + 1 < argc && std::strcmp(argv[argi], "--cases") == 0) {
        cases_path = argv[argi + 1];
        argi += 2;
    }
    if (argc - argi < 4) {
        std::fprintf(stderr,
                     "Usage: %s [--cases cases.tsv] <sc.dict> <extra.dict|-> <user.dict|-> <lm_A> [lm_B ...]\n",
                     argv[0]);
        return 1;
    }
    const char *sc_dict = argv[argi++];
    const char *extra_dict = argv[argi++];
    const char *user_dict = argv[argi++];

    std::vector<TestCase> tests = cases_path ? load_cases_tsv(cases_path) : kBuiltinTests;
    if (tests.empty()) {
        std::fprintf(stderr, "No test cases loaded\n");
        return 1;
    }

    std::vector<const char *> lm_paths;
    std::vector<RunResult> results;
    for (int i = argi; i < argc; ++i) {
        lm_paths.push_back(argv[i]);
        results.push_back(run_model(argv[i], sc_dict, extra_dict, user_dict, tests));
    }

    std::printf("\n=== SUMMARY (%zu cases) ===\n", tests.size());
    for (size_t m = 0; m < lm_paths.size(); ++m) {
        int exact_all = 0, exact_col = 0, exact_tech = 0, exact_jp = 0, exact_qw = 0;
        int tot_col = 0, tot_tech = 0, tot_jp = 0, tot_qw = 0;
        for (size_t i = 0; i < tests.size(); ++i) {
            bool ok = (results[m].top1[i] == tests[i].expected);
            if (ok) exact_all++;
            const std::string &cat = tests[i].cat;
            if (cat == "colloquial") { tot_col++; if (ok) exact_col++; }
            else if (cat == "tech") { tot_tech++; if (ok) exact_tech++; }
            else if (cat == "jianpin") { tot_jp++; if (ok) exact_jp++; }
            else if (cat == "qwerty") { tot_qw++; if (ok) exact_qw++; }
        }
        std::printf("Model [%zu] %s\n", m, lm_paths[m]);
        std::printf("  Load: %.1f ms | Key mean: %.1f us (P95: %.1f us) | Sent mean: %.2f ms\n",
                    results[m].load_ms, results[m].mean_key_us, results[m].p95_key_us, results[m].mean_sent_ms);
        std::printf("  Exact Top-1: ALL=%d/%zu | colloquial=%d/%d | tech=%d/%d | jianpin=%d/%d | qwerty=%d/%d\n",
                    exact_all, tests.size(), exact_col, tot_col, exact_tech, tot_tech, exact_jp, tot_jp, exact_qw, tot_qw);
    }

    if (results.size() >= 2) {
        std::printf("\n=== DIFFS (Model 0 vs others) ===\n");
        for (size_t i = 0; i < tests.size(); ++i) {
            bool any_diff = false;
            for (size_t m = 1; m < results.size(); ++m) {
                if (results[m].top1[i] != results[0].top1[i]) any_diff = true;
            }
            if (any_diff || results[0].top1[i] != tests[i].expected) {
                std::printf("[%s] %s (ref=%s)\n", tests[i].cat.c_str(), tests[i].pinyin.c_str(), tests[i].expected.c_str());
                for (size_t m = 0; m < results.size(); ++m) {
                    const char *mark = (results[m].top1[i] == tests[i].expected) ? "OK" : "  ";
                    std::printf("  M%zu [%s]: %s   (top3: %s)\n", m, mark, results[m].top1[i].c_str(), results[m].top3[i].c_str());
                }
            }
        }
    }
    return 0;
}
