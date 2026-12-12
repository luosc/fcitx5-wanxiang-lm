#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint32_t HASH_BITS = 20;
constexpr uint32_t HASH_SIZE = 1U << HASH_BITS;
constexpr uint32_t HASH_MASK = HASH_SIZE - 1U;
constexpr uint32_t INVALID_ID = 0xFFFFFFFFU;

struct FlatVocabMap {
    std::vector<uint64_t> keys;
    std::vector<uint32_t> vals;

    FlatVocabMap() : keys(HASH_SIZE, 0), vals(HASH_SIZE, INVALID_ID) {}

    static inline uint32_t hash64(uint64_t x) {
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebULL;
        x ^= x >> 31;
        return static_cast<uint32_t>(x) & HASH_MASK;
    }

    void insert(uint64_t k, uint32_t v) {
        uint32_t idx = hash64(k);
        while (vals[idx] != INVALID_ID && keys[idx] != k) {
            idx = (idx + 1U) & HASH_MASK;
        }
        keys[idx] = k;
        vals[idx] = v;
    }

    inline uint32_t find(uint64_t k) const {
        uint32_t idx = hash64(k);
        while (true) {
            uint32_t v = vals[idx];
            if (v == INVALID_ID) return INVALID_ID;
            if (keys[idx] == k) return v;
            idx = (idx + 1U) & HASH_MASK;
        }
    }
};

inline uint64_t pack_cjk_span(const uint16_t *cjk, int start, int len) {
    uint64_t k = static_cast<uint64_t>(len) << 60;
    for (int i = 0; i < len; ++i) {
        k |= static_cast<uint64_t>(cjk[start + i]) << (15 * i);
    }
    return k;
}

// Decode pure BMP CJK (U+4E00..U+9FFF) UTF-8 string into uint16_t offsets (cp - 0x4E00).
// Returns character count, or -1 if any non-CJK char or > max_len.
inline int decode_pure_cjk(const char *s, size_t byte_len, uint16_t *out, int max_len) {
    if (byte_len == 0 || (byte_len % 3) != 0) return -1;
    int n = static_cast<int>(byte_len / 3);
    if (n > max_len) return -1;
    const auto *p = reinterpret_cast<const uint8_t *>(s);
    for (int i = 0; i < n; ++i) {
        uint8_t b0 = p[0], b1 = p[1], b2 = p[2];
        if ((b0 & 0xF0) != 0xE0 || (b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return -1;
        uint32_t cp = ((b0 & 0x0FU) << 12) | ((b1 & 0x3FU) << 6) | (b2 & 0x3FU);
        if (cp < 0x4E00 || cp > 0x9FFF) return -1;
        out[i] = static_cast<uint16_t>(cp - 0x4E00);
        p += 3;
    }
    return n;
}

struct Seg {
    float score;
    uint8_t count;
    uint32_t ids[6];
};

struct AggEntry {
    uint64_t key;
    float weight;
};

void compact_entries(std::vector<AggEntry> &vec) {
    if (vec.empty()) return;
    std::sort(vec.begin(), vec.end(), [](const AggEntry &a, const AggEntry &b) {
        return a.key < b.key;
    });
    size_t write_idx = 0;
    for (size_t i = 1; i < vec.size(); ++i) {
        if (vec[i].key == vec[write_idx].key) {
            vec[write_idx].weight += vec[i].weight;
        } else {
            ++write_idx;
            vec[write_idx] = vec[i];
        }
    }
    vec.resize(write_idx + 1);
}

inline double wanxiang_weight(int L, int val) {
    double w = 1.0;
    if (L == 2) {
        w = std::exp((val - 103000.0) / 7000.0);
        return 3.0 * std::clamp(w, 0.5, 25.0);
    } else if (L == 3) {
        w = std::exp((val - 133000.0) / 7000.0);
        return 3.5 * std::clamp(w, 0.5, 25.0);
    } else if (L == 4) {
        if (val <= 165000) return 0.0;  // Drop bottom-tier noisy 4-char floor (~15.7M entries)
        w = std::exp((val - 165000.0) / 7000.0);
        return 1.0 * std::clamp(w, 0.5, 25.0);
    } else if (L == 5) {
        if (val <= 223327) return 1.5;
        w = 1.5 * std::exp((val - 223327.0) / 7000.0);
        return std::clamp(w, 1.5, 10.0);
    } else {
        w = std::exp((val - 180000.0) / 7000.0);
        return 2.0 * std::clamp(w, 1.0, 20.0);
    }
}

void enumerate_segs(int pos, int L, const uint16_t *cjk, const FlatVocabMap &vocab,
                    const std::vector<float> &p1, uint32_t *cur_ids, int cur_cnt,
                    float cur_score, std::vector<Seg> &out) {
    if (pos == L) {
        if (cur_cnt >= 2 && cur_cnt <= 4) {
            Seg s{};
            s.score = cur_score;
            s.count = static_cast<uint8_t>(cur_cnt);
            for (int i = 0; i < cur_cnt; ++i) s.ids[i] = cur_ids[i];
            out.push_back(s);
        }
        return;
    }
    if (cur_cnt >= 4) return;
    int max_span = std::min(4, L - pos);
    for (int span = 1; span <= max_span; ++span) {
        uint32_t wid = vocab.find(pack_cjk_span(cjk, pos, span));
        if (wid != INVALID_ID) {
            cur_ids[cur_cnt] = wid;
            enumerate_segs(pos + span, L, cjk, vocab, p1, cur_ids, cur_cnt + 1,
                           cur_score + p1[wid] - 1.2f, out);
        }
    }
}

inline uint64_t pack_2g(uint32_t w1, uint32_t w2) {
    return (static_cast<uint64_t>(w1) << 20) | static_cast<uint64_t>(w2);
}

inline uint64_t pack_3g(uint32_t w1, uint32_t w2, uint32_t w3) {
    return (static_cast<uint64_t>(w1) << 40) | (static_cast<uint64_t>(w2) << 20) | static_cast<uint64_t>(w3);
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 5) {
        std::fprintf(stderr, "Usage: %s <lm_sc.arpa> <wanxiang_dump.tsv> <out_2g.bin> <out_3g.bin>\n", argv[0]);
        return 1;
    }

    // 1. Read 1-grams from lm_sc.arpa
    FILE *afp = std::fopen(argv[1], "rb");
    if (!afp) { std::perror("fopen arpa"); return 1; }
    static char abuf[1 << 20];
    std::setvbuf(afp, abuf, _IOFBF, sizeof(abuf));

    FlatVocabMap vocab;
    std::vector<float> p1;
    std::vector<std::string> words;
    p1.reserve(300000);
    words.reserve(300000);

    char line[4096];
    bool in_1g = false;
    uint32_t cjk_words = 0;
    while (std::fgets(line, sizeof(line), afp)) {
        if (std::strncmp(line, "\\1-grams:", 9) == 0) { in_1g = true; continue; }
        if (std::strncmp(line, "\\2-grams:", 9) == 0) break;
        if (!in_1g) continue;
        char *tab1 = std::strchr(line, '\t');
        if (!tab1) continue;
        float lp = std::strtof(line, nullptr);
        char *wstart = tab1 + 1;
        char *wend = wstart;
        while (*wend && *wend != '\t' && *wend != '\n' && *wend != '\r') ++wend;
        size_t wlen = static_cast<size_t>(wend - wstart);
        if (wlen == 0) continue;
        uint32_t id = static_cast<uint32_t>(p1.size());
        p1.push_back(lp);
        words.emplace_back(wstart, wlen);
        uint16_t cjk[4];
        int clen = decode_pure_cjk(wstart, wlen, cjk, 4);
        if (clen >= 1 && clen <= 4) {
            vocab.insert(pack_cjk_span(cjk, 0, clen), id);
            cjk_words++;
        }
    }
    std::fclose(afp);
    std::printf("Loaded %zu 1-grams from lm_sc.arpa (%u pure-CJK 1..4 char words)\n",
                p1.size(), cjk_words);

    // 2. Stream wanxiang_dump.tsv and project with Top-2/3 multi-segmentation
    FILE *wfp = std::fopen(argv[2], "rb");
    if (!wfp) { std::perror("fopen wanxiang"); return 1; }
    static char wbuf[1 << 20];
    std::setvbuf(wfp, wbuf, _IOFBF, sizeof(wbuf));

    std::vector<AggEntry> vec2, vec3;
    vec2.reserve(60000000);
    vec3.reserve(60000000);
    size_t next_compact2 = 60000000;
    size_t next_compact3 = 60000000;

    std::vector<Seg> segs;
    segs.reserve(32);
    uint32_t cur_ids[6];
    uint16_t cjk[8];

    uint64_t total_lines = 0, used_lines = 0, unsegmented = 0, multi_seg_lines = 0;

    // Showcase probe phrases to print how they get segmented
    const char *probes[] = {"住在里屋", "找过是吧", "多加冰", "练完腿", "煎个鸡蛋", "最炫民族风", "青花瓷", nullptr};

    while (std::fgets(line, sizeof(line), wfp)) {
        total_lines++;
        char *tab1 = std::strchr(line, '\t');
        if (!tab1) continue;
        char *tab2 = std::strchr(tab1 + 1, '\t');
        if (!tab2) continue;
        int is_rear = std::atoi(tab2 + 1);
        if (is_rear) continue;

        size_t slen = static_cast<size_t>(tab1 - line);
        int L = decode_pure_cjk(line, slen, cjk, 6);
        if (L < 2 || L > 6) continue;

        int val = std::atoi(tab1 + 1);
        double base_w = wanxiang_weight(L, val);
        if (base_w <= 0.0) continue;

        segs.clear();
        enumerate_segs(0, L, cjk, vocab, p1, cur_ids, 0, 0.0f, segs);
        if (segs.empty()) {
            unsegmented++;
            continue;
        }
        used_lines++;

        std::sort(segs.begin(), segs.end(), [](const Seg &a, const Seg &b) {
            return a.score > b.score;
        });

        int max_k = (L <= 3) ? 2 : 3;
        float top_score = segs[0].score;
        int keep_k = 1;
        for (int k = 1; k < std::min<int>(max_k, static_cast<int>(segs.size())); ++k) {
            if (top_score - segs[k].score <= 3.0f) {
                keep_k++;
            } else {
                break;
            }
        }
        if (keep_k >= 2) multi_seg_lines++;

        // Diagnostic print for showcase probes
        for (int pi = 0; probes[pi]; ++pi) {
            if (slen == std::strlen(probes[pi]) && std::memcmp(line, probes[pi], slen) == 0) {
                std::printf("  [PROBE] %.*s (val=%d, w=%.2f) -> %d segs:",
                            (int)slen, line, val, base_w, keep_k);
                for (int k = 0; k < keep_k; ++k) {
                    std::printf(" [");
                    for (int t = 0; t < segs[k].count; ++t) {
                        if (t) std::printf("|");
                        std::printf("%s", words[segs[k].ids[t]].c_str());
                    }
                    std::printf("](%.2f)", segs[k].score);
                }
                std::printf("\n");
            }
        }

        static constexpr double kWeights2[2] = {0.65, 0.35};
        static constexpr double kWeights3[3] = {0.55, 0.28, 0.17};
        double wsum = 0.0;
        double sw[3] = {1.0, 0.0, 0.0};
        if (keep_k == 2) {
            sw[0] = kWeights2[0]; sw[1] = kWeights2[1];
            wsum = sw[0] + sw[1];
        } else if (keep_k == 3) {
            sw[0] = kWeights3[0]; sw[1] = kWeights3[1]; sw[2] = kWeights3[2];
            wsum = sw[0] + sw[1] + sw[2];
        } else {
            wsum = 1.0;
        }

        for (int k = 0; k < keep_k; ++k) {
            float wk = static_cast<float>(base_w * (sw[k] / wsum));
            const auto &s = segs[k];
            if (s.count == 2) {
                vec2.push_back({pack_2g(s.ids[0], s.ids[1]), wk});
            } else if (s.count == 3) {
                vec3.push_back({pack_3g(s.ids[0], s.ids[1], s.ids[2]), wk});
                vec2.push_back({pack_2g(s.ids[0], s.ids[1]), wk * 0.35f});
                vec2.push_back({pack_2g(s.ids[1], s.ids[2]), wk * 0.35f});
            } else if (s.count == 4) {
                vec3.push_back({pack_3g(s.ids[0], s.ids[1], s.ids[2]), wk * 0.60f});
                vec3.push_back({pack_3g(s.ids[1], s.ids[2], s.ids[3]), wk * 0.60f});
                vec2.push_back({pack_2g(s.ids[0], s.ids[1]), wk * 0.25f});
                vec2.push_back({pack_2g(s.ids[1], s.ids[2]), wk * 0.25f});
                vec2.push_back({pack_2g(s.ids[2], s.ids[3]), wk * 0.25f});
            }
        }

        if (vec2.size() >= next_compact2) {
            compact_entries(vec2);
            next_compact2 = vec2.size() + 40000000;
            std::printf("  [compacted vec2 -> %zu unique at line %lluM, next=%zu]\n",
                        vec2.size(), (unsigned long long)(total_lines / 1000000ULL), next_compact2);
            std::fflush(stdout);
        }
        if (vec3.size() >= next_compact3) {
            compact_entries(vec3);
            next_compact3 = vec3.size() + 40000000;
            std::printf("  [compacted vec3 -> %zu unique at line %lluM, next=%zu]\n",
                        vec3.size(), (unsigned long long)(total_lines / 1000000ULL), next_compact3);
            std::fflush(stdout);
        }
    }
    std::fclose(wfp);

    compact_entries(vec2);
    compact_entries(vec3);

    std::printf("Done projecting %llu lines: used=%llu (%.2f%%), multi_seg=%llu (%.2f%%), unsegmented=%llu\n",
                (unsigned long long)total_lines,
                (unsigned long long)used_lines,
                100.0 * used_lines / std::max<uint64_t>(1, total_lines),
                (unsigned long long)multi_seg_lines,
                100.0 * multi_seg_lines / std::max<uint64_t>(1, used_lines),
                (unsigned long long)unsegmented);
    std::printf("Unique projected 2-grams: %zu, unique projected 3-grams: %zu\n",
                vec2.size(), vec3.size());

    auto write_bin = [](const char *path, const std::vector<AggEntry> &v) {
        FILE *fp = std::fopen(path, "wb");
        if (!fp) { std::perror("fopen out bin"); std::exit(1); }
        uint64_t n = v.size();
        std::fwrite(&n, sizeof(n), 1, fp);
        if (n) std::fwrite(v.data(), sizeof(AggEntry), n, fp);
        std::fclose(fp);
    };
    write_bin(argv[3], vec2);
    write_bin(argv[4], vec3);
    std::printf("Wrote %s and %s\n", argv[3], argv[4]);
    return 0;
}
