#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct AggEntry {
    uint64_t key;
    float weight;
};

struct Orig2G {
    uint64_t key;
    float lp;
    float lbo;
};

struct Orig3G {
    uint64_t key;
    float lp;
};

struct Cand {
    uint64_t key;
    float p_mix;
    float rank;
};

struct Final2G {
    uint64_t key;
    float p;
    float lbo;
    bool modified;
};

struct Final3G {
    uint64_t key;
    float p;
};

inline uint64_t pack_2g(uint32_t w1, uint32_t w2) {
    return (static_cast<uint64_t>(w1) << 20) | static_cast<uint64_t>(w2);
}
inline uint32_t g2_w1(uint64_t k) { return static_cast<uint32_t>((k >> 20) & 0xFFFFFU); }
inline uint32_t g2_w2(uint64_t k) { return static_cast<uint32_t>(k & 0xFFFFFU); }

inline uint64_t pack_3g(uint32_t w1, uint32_t w2, uint32_t w3) {
    return (static_cast<uint64_t>(w1) << 40) | (static_cast<uint64_t>(w2) << 20) | static_cast<uint64_t>(w3);
}
inline uint32_t g3_w1(uint64_t k) { return static_cast<uint32_t>((k >> 40) & 0xFFFFFU); }
inline uint32_t g3_w2(uint64_t k) { return static_cast<uint32_t>((k >> 20) & 0xFFFFFU); }
inline uint32_t g3_w3(uint64_t k) { return static_cast<uint32_t>(k & 0xFFFFFU); }

std::vector<AggEntry> read_bin(const char *path) {
    FILE *fp = std::fopen(path, "rb");
    if (!fp) { std::perror(path); std::exit(1); }
    uint64_t n = 0;
    if (std::fread(&n, sizeof(n), 1, fp) != 1) { std::fprintf(stderr, "read count failed\n"); std::exit(1); }
    std::vector<AggEntry> v(n);
    if (n && std::fread(v.data(), sizeof(AggEntry), n, fp) != n) {
        std::fprintf(stderr, "read entries failed\n"); std::exit(1);
    }
    std::fclose(fp);
    return v;
}

template <typename T>
const T *bsearch_key(const std::vector<T> &vec, uint64_t key) {
    auto it = std::lower_bound(vec.begin(), vec.end(), key,
                               [](const T &e, uint64_t k) { return e.key < k; });
    if (it != vec.end() && it->key == key) return &(*it);
    return nullptr;
}

}  // namespace

int main(int argc, char **argv) {
    const char *arpa_in = nullptr;
    const char *wx2_path = nullptr;
    const char *wx3_path = nullptr;
    const char *arpa_out = nullptr;
    const char *extra_1g_path = nullptr;
    double alpha = 0.16;
    double k2 = 15.0;
    double k3 = 8.0;
    double max_wx_p = 0.40;
    size_t max_new_2g = 5500000;
    size_t max_new_3g = 5500000;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--arpa") == 0 && i + 1 < argc) arpa_in = argv[++i];
        else if (std::strcmp(argv[i], "--wx2") == 0 && i + 1 < argc) wx2_path = argv[++i];
        else if (std::strcmp(argv[i], "--wx3") == 0 && i + 1 < argc) wx3_path = argv[++i];
        else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) arpa_out = argv[++i];
        else if (std::strcmp(argv[i], "--extra-1g") == 0 && i + 1 < argc) extra_1g_path = argv[++i];
        else if (std::strcmp(argv[i], "--alpha") == 0 && i + 1 < argc) alpha = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--k2") == 0 && i + 1 < argc) k2 = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--k3") == 0 && i + 1 < argc) k3 = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--max-wx-p") == 0 && i + 1 < argc) max_wx_p = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--max-new-2g") == 0 && i + 1 < argc) max_new_2g = std::strtoull(argv[++i], nullptr, 10);
        else if (std::strcmp(argv[i], "--max-new-3g") == 0 && i + 1 < argc) max_new_3g = std::strtoull(argv[++i], nullptr, 10);
    }
    if (!arpa_in || !wx2_path || !wx3_path || !arpa_out) {
        std::fprintf(stderr, "Usage: %s --arpa <in> --wx2 <bin> --wx3 <bin> --out <out> [--alpha 0.20] [--max-new-2g N] [--max-new-3g N]\n", argv[0]);
        return 1;
    }

    std::printf("Config: alpha=%.3f, k2=%.1f, k3=%.1f, max_wx_p=%.2f, max_new_2g=%zu, max_new_3g=%zu\n",
                alpha, k2, k3, max_wx_p, max_new_2g, max_new_3g);

    // 1. Read lm_sc.arpa
    FILE *afp = std::fopen(arpa_in, "rb");
    if (!afp) { std::perror("fopen arpa"); return 1; }
    static char abuf[1 << 20];
    std::setvbuf(afp, abuf, _IOFBF, sizeof(abuf));

    std::vector<std::string> words;
    std::vector<float> lp1, lbo1;
    std::vector<double> p1_prob, bo1_prob;
    std::unordered_map<std::string, uint32_t> word2id;
    words.reserve(300000);
    lp1.reserve(300000);
    lbo1.reserve(300000);
    word2id.reserve(400000);

    std::vector<Orig2G> orig2;
    std::vector<Orig3G> orig3;
    orig2.reserve(5000000);
    orig3.reserve(2500000);

    char line[4096];
    int sec = 0;
    while (std::fgets(line, sizeof(line), afp)) {
        if (line[0] == '\\') {
            if (std::strncmp(line, "\\1-grams:", 9) == 0) sec = 1;
            else if (std::strncmp(line, "\\2-grams:", 9) == 0) sec = 2;
            else if (std::strncmp(line, "\\3-grams:", 9) == 0) sec = 3;
            else if (std::strncmp(line, "\\end\\", 5) == 0) break;
            continue;
        }
        if (sec == 0 || line[0] == '\n' || line[0] == '\r') continue;

        char *t1 = std::strchr(line, '\t');
        if (!t1) continue;
        float lp = std::strtof(line, nullptr);
        char *gram = t1 + 1;
        char *t2 = std::strchr(gram, '\t');
        float lbo = 0.0f;
        char *gend = nullptr;
        if (t2) {
            gend = t2;
            lbo = std::strtof(t2 + 1, nullptr);
        } else {
            gend = gram + std::strlen(gram);
            while (gend > gram && (gend[-1] == '\n' || gend[-1] == '\r')) --gend;
        }
        if (gend <= gram) continue;

        if (sec == 1) {
            uint32_t id = static_cast<uint32_t>(words.size());
            std::string w(gram, gend - gram);
            word2id.emplace(w, id);
            words.push_back(std::move(w));
            lp1.push_back(lp);
            lbo1.push_back(lbo);
        } else if (sec == 2) {
            char *sp = static_cast<char *>(std::memchr(gram, ' ', gend - gram));
            if (!sp) continue;
            auto it1 = word2id.find(std::string(gram, sp - gram));
            auto it2 = word2id.find(std::string(sp + 1, gend - (sp + 1)));
            if (it1 == word2id.end() || it2 == word2id.end()) continue;
            orig2.push_back({pack_2g(it1->second, it2->second), lp, lbo});
        } else if (sec == 3) {
            char *sp1 = static_cast<char *>(std::memchr(gram, ' ', gend - gram));
            if (!sp1) continue;
            char *sp2 = static_cast<char *>(std::memchr(sp1 + 1, ' ', gend - (sp1 + 1)));
            if (!sp2) continue;
            auto it1 = word2id.find(std::string(gram, sp1 - gram));
            auto it2 = word2id.find(std::string(sp1 + 1, sp2 - (sp1 + 1)));
            auto it3 = word2id.find(std::string(sp2 + 1, gend - (sp2 + 1)));
            if (it1 == word2id.end() || it2 == word2id.end() || it3 == word2id.end()) continue;
            orig3.push_back({pack_3g(it1->second, it2->second, it3->second), lp});
        }
    }
    std::fclose(afp);

    // Optional extra modern OOV 1-grams (e.g. curated AI terms) so they escape -14 OOV penalty
    size_t added_1g = 0;
    if (extra_1g_path) {
        FILE *efp = std::fopen(extra_1g_path, "rb");
        if (efp) {
            while (std::fgets(line, sizeof(line), efp)) {
                char *p = line;
                while (*p == ' ' || *p == '\t') ++p;
                if (!*p || *p == '#' || *p == '\n' || *p == '\r') continue;
                char *end = p;
                while (*end && *end != ' ' && *end != '\t' && *end != '\n' && *end != '\r') ++end;
                std::string w(p, end - p);
                if (w.empty() || word2id.count(w)) continue;
                uint32_t id = static_cast<uint32_t>(words.size());
                word2id.emplace(w, id);
                words.push_back(std::move(w));
                lp1.push_back(-5.25f);  // Conservative modern vocab unigram (beats -14 OOV, won't hijack common words)
                lbo1.push_back(0.0f);
                added_1g++;
            }
            std::fclose(efp);
        }
    }

    const size_t N1 = words.size();
    p1_prob.resize(N1);
    bo1_prob.resize(N1);
    for (size_t i = 0; i < N1; ++i) {
        p1_prob[i] = std::pow(10.0, lp1[i]);
        bo1_prob[i] = std::pow(10.0, lbo1[i]);
    }

    std::sort(orig2.begin(), orig2.end(), [](const Orig2G &a, const Orig2G &b) { return a.key < b.key; });
    std::sort(orig3.begin(), orig3.end(), [](const Orig3G &a, const Orig3G &b) { return a.key < b.key; });
    std::printf("Loaded official ARPA: 1g=%zu (+%zu extra), 2g=%zu, 3g=%zu\n", N1, added_1g, orig2.size(), orig3.size());

    // 2. Load projected Wanxiang 2g & 3g
    auto wx2 = read_bin(wx2_path);
    auto wx3 = read_bin(wx3_path);
    std::printf("Loaded Wanxiang projected: 2g=%zu, 3g=%zu\n", wx2.size(), wx3.size());

    // 3. Process 3-grams: keep ALL orig3 (blended if present in wx3), plus top max_new_3g new 3-grams
    std::vector<Final3G> final3;
    final3.reserve(orig3.size() + max_new_3g);
    std::vector<Cand> new3_cands;
    new3_cands.reserve(10000000);

    size_t overlap3 = 0;

    // Pre-scan wx3 in contiguous (w1, w2) groups to know T3 = sum of weights for each context
    size_t wx3_n = wx3.size();
    size_t o3_n = orig3.size();
    size_t cur_o3 = 0;

    // Helper: push orig3 entries with key < limit
    auto flush_orig3_before = [&](uint64_t limit_key) {
        while (cur_o3 < o3_n && orig3[cur_o3].key < limit_key) {
            double p_orig = std::pow(10.0, orig3[cur_o3].lp);
            // Context had no wx3 match or this w3 had 0 wx3 weight -> keep (1-alpha)*p_orig only if context had wx3?
            // Simpler & cleaner: if context (w1,w2) has no wx3 entries at all, keep exact p_orig!
            final3.push_back({orig3[cur_o3].key, static_cast<float>(p_orig)});
            cur_o3++;
        }
    };

    for (size_t g_start = 0; g_start < wx3_n; ) {
        uint64_t ctx = wx3[g_start].key >> 20;  // (w1<<20)|w2
        size_t g_end = g_start;
        double T3 = 0.0;
        while (g_end < wx3_n && (wx3[g_end].key >> 20) == ctx) {
            T3 += wx3[g_end].weight;
            g_end++;
        }
        uint64_t ctx_min_key = ctx << 20;
        uint64_t ctx_max_key = ((ctx + 1ULL) << 20);
        // Any orig3 strictly before this context had NO Wanxiang 3-gram context -> keep untouched!
        flush_orig3_before(ctx_min_key);

        // Look up orig2 backoff for this context (w1, w2)
        const Orig2G *ctx_o2 = bsearch_key(orig2, ctx);
        double bo2_orig = ctx_o2 ? std::pow(10.0, ctx_o2->lbo) : 1.0;

        // Merge orig3 entries in [ctx_min_key, ctx_max_key) with wx3[g_start..g_end)
        size_t p_wx_idx = g_start;
        while (cur_o3 < o3_n && orig3[cur_o3].key < ctx_max_key && p_wx_idx < g_end) {
            uint64_t ko = orig3[cur_o3].key;
            uint64_t kw = wx3[p_wx_idx].key;
            if (ko < kw) {
                double p_orig = std::pow(10.0, orig3[cur_o3].lp);
                double p_mix = (1.0 - alpha) * p_orig;
                final3.push_back({ko, static_cast<float>(std::max(p_mix, 1e-10))});
                cur_o3++;
            } else if (ko == kw) {
                overlap3++;
                double p_orig = std::pow(10.0, orig3[cur_o3].lp);
                double p_wx = std::min(max_wx_p, wx3[p_wx_idx].weight / (T3 + k3));
                double p_mix = (1.0 - alpha) * p_orig + alpha * p_wx;
                final3.push_back({ko, static_cast<float>(std::min(p_mix, 0.90))});
                cur_o3++;
                p_wx_idx++;
            } else {
                // New Wanxiang-only 3-gram!
                if (wx3[p_wx_idx].weight >= 0.6f) {
                    uint32_t w2 = g3_w2(kw);
                    uint32_t w3 = g3_w3(kw);
                    const Orig2G *suf_o2 = bsearch_key(orig2, pack_2g(w2, w3));
                    double p2_back = suf_o2 ? std::pow(10.0, suf_o2->lp) : (bo1_prob[w2] * p1_prob[w3]);
                    double p_back3 = std::max(bo2_orig * p2_back, 1e-11);
                    double p_wx = std::min(max_wx_p, wx3[p_wx_idx].weight / (T3 + k3));
                    double p_mix = (1.0 - alpha) * p_back3 + alpha * p_wx;
                    if (p_mix > 1.35 * p_back3) {
                        double gain = std::log10(p_mix) - std::log10(p_back3);
                        float rank = static_cast<float>(wx3[p_wx_idx].weight * gain);
                        new3_cands.push_back({kw, static_cast<float>(std::min(p_mix, 0.90)), rank});
                    }
                }
                p_wx_idx++;
            }
        }
        while (cur_o3 < o3_n && orig3[cur_o3].key < ctx_max_key) {
            double p_orig = std::pow(10.0, orig3[cur_o3].lp);
            double p_mix = (1.0 - alpha) * p_orig;
            final3.push_back({orig3[cur_o3].key, static_cast<float>(std::max(p_mix, 1e-10))});
            cur_o3++;
        }
        while (p_wx_idx < g_end) {
            uint64_t kw = wx3[p_wx_idx].key;
            if (wx3[p_wx_idx].weight >= 0.6f) {
                uint32_t w2 = g3_w2(kw);
                uint32_t w3 = g3_w3(kw);
                const Orig2G *suf_o2 = bsearch_key(orig2, pack_2g(w2, w3));
                double p2_back = suf_o2 ? std::pow(10.0, suf_o2->lp) : (bo1_prob[w2] * p1_prob[w3]);
                double p_back3 = std::max(bo2_orig * p2_back, 1e-11);
                double p_wx = std::min(max_wx_p, wx3[p_wx_idx].weight / (T3 + k3));
                double p_mix = (1.0 - alpha) * p_back3 + alpha * p_wx;
                if (p_mix > 1.35 * p_back3) {
                    double gain = std::log10(p_mix) - std::log10(p_back3);
                    float rank = static_cast<float>(wx3[p_wx_idx].weight * gain);
                    new3_cands.push_back({kw, static_cast<float>(std::min(p_mix, 0.90)), rank});
                }
            }
            p_wx_idx++;
        }
        g_start = g_end;
    }
    flush_orig3_before(UINT64_MAX);

    std::printf("3-grams: orig=%zu (wx overlap=%zu), eligible new cands=%zu\n",
                orig3.size(), overlap3, new3_cands.size());
    if (new3_cands.size() > max_new_3g) {
        std::nth_element(new3_cands.begin(), new3_cands.begin() + max_new_3g, new3_cands.end(),
                         [](const Cand &a, const Cand &b) { return a.rank > b.rank; });
        new3_cands.resize(max_new_3g);
    }
    for (const auto &c : new3_cands) {
        final3.push_back({c.key, c.p_mix});
    }
    {
        std::vector<Cand>().swap(new3_cands);
        std::vector<AggEntry>().swap(wx3);
    }
    std::sort(final3.begin(), final3.end(), [](const Final3G &a, const Final3G &b) { return a.key < b.key; });
    std::printf("Final 3-grams kept: %zu\n", final3.size());

    // Collect mandatory lower-order 2-grams required by KenLM for every final3 entry:
    // both prefix (w1, w2) and suffix (w2, w3)!
    std::vector<uint64_t> req2;
    req2.reserve(final3.size() * 2);
    for (const auto &e : final3) {
        req2.push_back(pack_2g(g3_w1(e.key), g3_w2(e.key)));
        req2.push_back(pack_2g(g3_w2(e.key), g3_w3(e.key)));
    }
    std::sort(req2.begin(), req2.end());
    req2.erase(std::unique(req2.begin(), req2.end()), req2.end());
    std::printf("Mandatory 2-grams for 3-gram closure: %zu\n", req2.size());

    auto is_req2 = [&](uint64_t k) -> bool {
        return std::binary_search(req2.begin(), req2.end(), k);
    };

    // 4. Process 2-grams: keep ALL orig2 + ALL req2 + top max_new_2g new 2-grams
    std::vector<double> wx_ctx2_sum(N1, 0.0);
    for (const auto &e : wx2) {
        wx_ctx2_sum[g2_w1(e.key)] += e.weight;
    }

    std::vector<Final2G> final2;
    final2.reserve(orig2.size() + max_new_2g + 1000000);
    std::vector<Cand> new2_cands;
    new2_cands.reserve(10000000);

    size_t o2_n = orig2.size(), w2_n = wx2.size();
    size_t cur_o2 = 0, cur_w2 = 0;
    size_t overlap2 = 0, mandatory_added2 = 0;

    while (cur_o2 < o2_n || cur_w2 < w2_n) {
        uint64_t ko = (cur_o2 < o2_n) ? orig2[cur_o2].key : UINT64_MAX;
        uint64_t kw = (cur_w2 < w2_n) ? wx2[cur_w2].key : UINT64_MAX;
        if (ko < kw) {
            uint32_t w1 = g2_w1(ko);
            double p_orig = std::pow(10.0, orig2[cur_o2].lp);
            bool has_wx_ctx = wx_ctx2_sum[w1] > 0.0;
            double p_mix = has_wx_ctx ? ((1.0 - alpha) * p_orig) : p_orig;
            final2.push_back({ko, static_cast<float>(std::max(p_mix, 1e-10)), orig2[cur_o2].lbo, has_wx_ctx});
            cur_o2++;
        } else if (ko == kw) {
            overlap2++;
            uint32_t w1 = g2_w1(ko);
            double p_orig = std::pow(10.0, orig2[cur_o2].lp);
            double p_wx = std::min(max_wx_p, wx2[cur_w2].weight / (wx_ctx2_sum[w1] + k2));
            double p_mix = (1.0 - alpha) * p_orig + alpha * p_wx;
            final2.push_back({ko, static_cast<float>(std::min(p_mix, 0.90)), orig2[cur_o2].lbo, true});
            cur_o2++;
            cur_w2++;
        } else {
            uint32_t w1 = g2_w1(kw);
            uint32_t w2 = g2_w2(kw);
            double p_back2 = std::max(bo1_prob[w1] * p1_prob[w2], 1e-11);
            double p_wx = std::min(max_wx_p, wx2[cur_w2].weight / (wx_ctx2_sum[w1] + k2));
            double p_mix = (1.0 - alpha) * p_back2 + alpha * p_wx;
            if (is_req2(kw)) {
                final2.push_back({kw, static_cast<float>(std::min(p_mix, 0.90)), 0.0f, true});
                mandatory_added2++;
            } else if (wx2[cur_w2].weight >= 0.5f && p_mix > 1.35 * p_back2) {
                double gain = std::log10(p_mix) - std::log10(p_back2);
                float rank = static_cast<float>(wx2[cur_w2].weight * gain);
                new2_cands.push_back({kw, static_cast<float>(std::min(p_mix, 0.90)), rank});
            }
            cur_w2++;
        }
    }

    std::printf("2-grams: orig=%zu (wx overlap=%zu), mandatory_added=%zu, eligible new cands=%zu\n",
                orig2.size(), overlap2, mandatory_added2, new2_cands.size());
    if (new2_cands.size() > max_new_2g) {
        std::nth_element(new2_cands.begin(), new2_cands.begin() + max_new_2g, new2_cands.end(),
                         [](const Cand &a, const Cand &b) { return a.rank > b.rank; });
        new2_cands.resize(max_new_2g);
    }
    for (const auto &c : new2_cands) {
        final2.push_back({c.key, c.p_mix, 0.0f, true});
    }
    {
        std::vector<Cand>().swap(new2_cands);
        std::vector<AggEntry>().swap(wx2);
        std::vector<Orig2G>().swap(orig2);
        std::vector<Orig3G>().swap(orig3);
    }

    std::sort(final2.begin(), final2.end(), [](const Final2G &a, const Final2G &b) { return a.key < b.key; });

    // Ensure EVERY req2 is in final2 (catch rare suffix (w2, w3) that had neither orig2 nor wx2!)
    size_t missing_req2 = 0;
    std::vector<Final2G> extra_req2;
    for (uint64_t rk : req2) {
        if (!bsearch_key(final2, rk)) {
            uint32_t w1 = g2_w1(rk);
            uint32_t w2 = g2_w2(rk);
            double p_back2 = std::max(bo1_prob[w1] * p1_prob[w2], 1e-10);
            extra_req2.push_back({rk, static_cast<float>(p_back2), 0.0f, true});
            missing_req2++;
        }
    }
    if (!extra_req2.empty()) {
        final2.insert(final2.end(), extra_req2.begin(), extra_req2.end());
        std::sort(final2.begin(), final2.end(), [](const Final2G &a, const Final2G &b) { return a.key < b.key; });
    }
    std::printf("Added %zu closure-only 2-grams. Final 2-grams kept: %zu\n", missing_req2, final2.size());

    // 5. Re-normalize 1-gram backoff weights & rescale any over-1.0 2-gram distributions
    std::vector<float> new_lbo1 = lbo1;
    for (size_t i = 0; i < final2.size(); ) {
        uint32_t w1 = g2_w1(final2[i].key);
        size_t j = i;
        bool any_mod = false;
        double sum_p2 = 0.0;
        double sum_p1 = 0.0;
        while (j < final2.size() && g2_w1(final2[j].key) == w1) {
            if (final2[j].modified) any_mod = true;
            sum_p2 += final2[j].p;
            sum_p1 += p1_prob[g2_w2(final2[j].key)];
            j++;
        }
        if (any_mod) {
            if (sum_p2 > 0.95) {
                double scale = 0.95 / sum_p2;
                for (size_t t = i; t < j; ++t) final2[t].p = static_cast<float>(final2[t].p * scale);
                sum_p2 = 0.95;
            }
            double denom = std::max(1e-6, 1.0 - sum_p1);
            double bo = std::clamp((1.0 - sum_p2) / denom, 1e-5, 1.0);
            new_lbo1[w1] = static_cast<float>(std::log10(bo));
        }
        i = j;
    }

    // 6. Re-normalize 2-gram backoff weights & rescale any over-1.0 3-gram distributions
    for (size_t i = 0; i < final3.size(); ) {
        uint64_t ctx = final3[i].key >> 20;  // (w1<<20)|w2
        size_t j = i;
        double sum_p3 = 0.0;
        double sum_p2_back = 0.0;
        while (j < final3.size() && (final3[j].key >> 20) == ctx) {
            sum_p3 += final3[j].p;
            uint32_t w2 = g3_w2(final3[j].key);
            uint32_t w3 = g3_w3(final3[j].key);
            const Final2G *suf = bsearch_key(final2, pack_2g(w2, w3));
            sum_p2_back += suf ? static_cast<double>(suf->p) : (std::pow(10.0, new_lbo1[w2]) * p1_prob[w3]);
            j++;
        }
        if (sum_p3 > 0.95) {
            double scale = 0.95 / sum_p3;
            for (size_t t = i; t < j; ++t) final3[t].p = static_cast<float>(final3[t].p * scale);
            sum_p3 = 0.95;
        }
        double denom = std::max(1e-6, 1.0 - sum_p2_back);
        double bo = std::clamp((1.0 - sum_p3) / denom, 1e-5, 1.0);
        // Write back to final2 entry
        auto it = std::lower_bound(final2.begin(), final2.end(), ctx,
                                   [](const Final2G &e, uint64_t k) { return e.key < k; });
        if (it != final2.end() && it->key == ctx) {
            it->lbo = static_cast<float>(std::log10(bo));
        }
        i = j;
    }

    // Print diagnostics for showcase n-grams
    auto probe2 = [&](const char *a, const char *b) {
        auto ia = word2id.find(a), ib = word2id.find(b);
        if (ia == word2id.end() || ib == word2id.end()) return;
        const Final2G *e = bsearch_key(final2, pack_2g(ia->second, ib->second));
        if (e) std::printf("  [2G] %s %s -> log10P=%.3f (lbo=%.3f)\n", a, b, std::log10(e->p), e->lbo);
        else std::printf("  [2G] %s %s -> (backoff)\n", a, b);
    };
    auto probe3 = [&](const char *a, const char *b, const char *c) {
        auto ia = word2id.find(a), ib = word2id.find(b), ic = word2id.find(c);
        if (ia == word2id.end() || ib == word2id.end() || ic == word2id.end()) return;
        const Final3G *e = bsearch_key(final3, pack_3g(ia->second, ib->second, ic->second));
        if (e) std::printf("  [3G] %s %s %s -> log10P=%.3f\n", a, b, c, std::log10(e->p));
        else std::printf("  [3G] %s %s %s -> (backoff)\n", a, b, c);
    };
    probe2("住在", "里屋");
    probe2("住在", "礼物");
    probe3("住", "在", "里屋");
    probe2("找过", "是吧");
    probe3("找过", "是", "吧");
    probe3("找", "过", "是吧");
    probe2("多", "加冰");
    probe2("多加", "冰");
    probe3("多", "加", "冰");
    probe2("练完", "腿");
    probe2("里屋", "里");
    probe3("煎", "个", "鸡蛋");
    probe2("最炫", "民族风");

    // 7. Write ARPA
    FILE *ofp = std::fopen(arpa_out, "wb");
    if (!ofp) { std::perror("fopen out arpa"); return 1; }
    static char obuf[1 << 20];
    std::setvbuf(ofp, obuf, _IOFBF, sizeof(obuf));

    std::fprintf(ofp, "\\data\\\n");
    std::fprintf(ofp, "ngram 1=%zu\n", N1);
    std::fprintf(ofp, "ngram 2=%zu\n", final2.size());
    std::fprintf(ofp, "ngram 3=%zu\n\n", final3.size());

    std::fprintf(ofp, "\\1-grams:\n");
    for (size_t i = 0; i < N1; ++i) {
        if (new_lbo1[i] == 0.0f) {
            std::fprintf(ofp, "%.6g\t%s\t0\n", lp1[i], words[i].c_str());
        } else {
            std::fprintf(ofp, "%.6g\t%s\t%.6g\n", lp1[i], words[i].c_str(), new_lbo1[i]);
        }
    }

    std::fprintf(ofp, "\n\\2-grams:\n");
    for (const auto &e : final2) {
        double lp = std::min(-0.02, std::log10(std::max<double>(e.p, 1e-10)));
        if (e.lbo == 0.0f) {
            std::fprintf(ofp, "%.6g\t%s %s\t0\n", lp, words[g2_w1(e.key)].c_str(), words[g2_w2(e.key)].c_str());
        } else {
            std::fprintf(ofp, "%.6g\t%s %s\t%.6g\n", lp, words[g2_w1(e.key)].c_str(), words[g2_w2(e.key)].c_str(), e.lbo);
        }
    }

    std::fprintf(ofp, "\n\\3-grams:\n");
    for (const auto &e : final3) {
        double lp = std::min(-0.02, std::log10(std::max<double>(e.p, 1e-10)));
        std::fprintf(ofp, "%.6g\t%s %s %s\n", lp,
                     words[g3_w1(e.key)].c_str(),
                     words[g3_w2(e.key)].c_str(),
                     words[g3_w3(e.key)].c_str());
    }

    std::fprintf(ofp, "\n\\end\\\n");
    std::fclose(ofp);
    std::printf("Wrote blended ARPA: %s\n", arpa_out);
    return 0;
}
