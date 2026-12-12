#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>
#include <array>

namespace {

inline bool has_leaf(uint32_t u) { return ((u >> 8) & 1U) != 0; }
inline int32_t leaf_value(uint32_t u) { return static_cast<int32_t>(u & ((1U << 31) - 1U)); }
inline uint32_t unit_label(uint32_t u) { return u & ((1U << 31) | 0xFFU); }
inline uint32_t unit_offset(uint32_t u) { return (u >> 10) << ((u & (1U << 9)) >> 6); }

inline void append_utf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool decode_gram_key(const uint8_t *buf, size_t len, std::string &out, int &char_count, bool &is_rear) {
    out.clear();
    char_count = 0;
    is_rear = false;
    size_t i = 0;
    while (i < len) {
        uint8_t b = buf[i];
        uint32_t cp = 0;
        if ((b & 0x80) == 0) {
            cp = b;
            i += 1;
        } else if ((b & 0xF0) == 0xE0) {
            int n = b & 0x0F;
            if (i + 1 + n > len) return false;
            if (n == 0) {
                cp = 0;
            } else if (n == 1) {
                uint8_t b1 = buf[i + 1];
                if (b1 < 0x80 || b1 >= 0xE0) return false;
                cp = static_cast<uint32_t>(b1 - 0x40) << 8;
            } else {
                uint64_t acc = 0;
                for (int k = 0; k < n; ++k) {
                    acc = (acc << 7) | (buf[i + 1 + k] & 0x7FU);
                }
                cp = static_cast<uint32_t>(acc >> 3);
            }
            i += 1 + n;
        } else {
            if (i + 2 > len) return false;
            uint8_t b1 = buf[i + 1];
            if (b < 0x80 || b >= 0xE0) return false;
            cp = (static_cast<uint32_t>(b - 0x40) << 8) | static_cast<uint32_t>(b1);
            i += 2;
        }
        if (cp == '$' && i == len) {
            is_rear = true;
            break;
        }
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        append_utf8(out, cp);
        char_count++;
    }
    return char_count > 0;
}

struct Stats {
    uint64_t total = 0;
    uint64_t rear_total = 0;
    uint64_t decode_errors = 0;
    std::array<uint64_t, 16> len_hist{};
};

void dfs(const uint32_t *arr, uint32_t arr_size, uint32_t id,
         std::vector<uint8_t> &key_buf, FILE *out_fp, Stats &st, std::string &decoded) {
    uint32_t u = arr[id];
    uint32_t base = id ^ unit_offset(u);
    if (has_leaf(u)) {
        if (base < arr_size) {
            int32_t val = leaf_value(arr[base]);
            int clen = 0;
            bool is_rear = false;
            if (decode_gram_key(key_buf.data(), key_buf.size(), decoded, clen, is_rear)) {
                st.total++;
                if (is_rear) st.rear_total++;
                int bucket = clen < 15 ? clen : 15;
                st.len_hist[bucket]++;
                if (out_fp) {
                    std::fprintf(out_fp, "%s\t%d\t%d\n", decoded.c_str(), val, is_rear ? 1 : 0);
                }
            } else {
                st.decode_errors++;
            }
        }
    }
    for (uint32_t c = 1; c <= 255; ++c) {
        uint32_t next_id = base ^ c;
        if (next_id < arr_size && unit_label(arr[next_id]) == c) {
            key_buf.push_back(static_cast<uint8_t>(c));
            dfs(arr, arr_size, next_id, key_buf, out_fp, st, decoded);
            key_buf.pop_back();
        }
    }
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <input.gram> [output.tsv]\n", argv[0]);
        return 1;
    }
    int fd = ::open(argv[1], O_RDONLY);
    if (fd < 0) {
        std::perror("open");
        return 1;
    }
    struct stat sb {};
    if (::fstat(fd, &sb) != 0) {
        std::perror("fstat");
        return 1;
    }
    void *mapped = ::mmap(nullptr, sb.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapped == MAP_FAILED) {
        std::perror("mmap");
        return 1;
    }
    const auto *raw = static_cast<const uint8_t *>(mapped);
    if (std::memcmp(raw, "Rime::Grammar/", 14) != 0) {
        std::fprintf(stderr, "Invalid gram format header\n");
        return 1;
    }
    uint32_t da_size = 0;
    int32_t da_offset = 0;
    std::memcpy(&da_size, raw + 36, sizeof(da_size));
    std::memcpy(&da_offset, raw + 40, sizeof(da_offset));
    const auto *arr = reinterpret_cast<const uint32_t *>(raw + 40 + da_offset);
    if (40 + da_offset + static_cast<uint64_t>(da_size) * 4 > static_cast<uint64_t>(sb.st_size)) {
        std::fprintf(stderr, "Array bounds exceed file size\n");
        return 1;
    }

    FILE *out_fp = nullptr;
    if (argc >= 3) {
        out_fp = std::fopen(argv[2], "wb");
        if (!out_fp) {
            std::perror("fopen out");
            return 1;
        }
        static char io_buf[1 << 20];
        std::setvbuf(out_fp, io_buf, _IOFBF, sizeof(io_buf));
    }

    std::vector<uint8_t> key_buf;
    key_buf.reserve(64);
    std::string decoded;
    decoded.reserve(64);
    Stats st;

    dfs(arr, da_size, 0, key_buf, out_fp, st, decoded);

    if (out_fp) std::fclose(out_fp);
    ::munmap(mapped, sb.st_size);
    ::close(fd);

    std::printf("Total entries: %llu (rear=$: %llu, decode_errors: %llu)\n",
                (unsigned long long)st.total,
                (unsigned long long)st.rear_total,
                (unsigned long long)st.decode_errors);
    for (int i = 1; i < 16; ++i) {
        if (st.len_hist[i]) {
            std::printf("  len=%d%s: %llu\n", i, i == 15 ? "+" : "", (unsigned long long)st.len_hist[i]);
        }
    }
    return 0;
}
