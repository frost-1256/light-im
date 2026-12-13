#include "lightim/dictionary.h"

#include "lightim/utf8.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_map>

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define LIGHTIM_HAVE_MMAP 1
#endif

namespace lightim {
namespace {

constexpr char kMagic[8] = {'L', 'I', 'M', 'D', 'I', 'C', '0', '2'};
constexpr std::uint32_t kByteOrder = 0x01020304;
constexpr std::size_t kHeaderSize = 128;
constexpr std::size_t kBlockKeys = 32;     // keys per front-coded block
constexpr std::size_t kBlockSize = 16;     // u8 head[8], u32 key_off, u32 entry_off
constexpr std::size_t kMaxCharset = 254;   // one-byte codes 1..254
constexpr unsigned char kEscape = 0xff;    // followed by the character's UTF-8
constexpr std::size_t kMaxReadingBytes = 255;
// A coded key is at most 1.5 times its reading: an escaped character takes
// one byte more than its UTF-8, which is two bytes or more.
constexpr std::size_t kMaxKeyBytes = kMaxReadingBytes * 3 / 2 + 1;

// Surface kinds (low two bits of the surface tag).
enum : std::uint32_t { kSameAsReading = 0, kKatakana = 1, kStemAndTail = 2 };

// Header fields (u32 at these offsets).
enum : std::size_t {
    kOffByteOrder = 8,
    kOffDim = 12,
    kOffUnk = 16,
    kOffKeyCount = 20,
    kOffEntryCount = 24,
    kOffMaxReading = 28,
    kOffFeatures = 32,
    kOffFeaturesLen = 36,
    kOffMeta = 40,
    kOffCharset = 44,
    kOffCharsetCount = 48,
    kOffPairs = 52,
    kOffPairCount = 56,
    kOffWordsPerRow = 60,
    kOffMatRow = 64,
    kOffMatMode = 68,
    kOffMatBits = 72,
    kOffMatRank = 76,
    kOffMatValues = 80,
    kOffMatValueCount = 84,
    kOffBlocks = 88,
    kOffBlockCount = 92,
    kOffKeys = 96,
    kOffKeysLen = 100,
    kOffEntries = 104,
    kOffEntriesLen = 108,
};

std::uint32_t rd32(const unsigned char* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

void wr32(std::string& out, std::size_t at, std::uint32_t v) { std::memcpy(&out[at], &v, 4); }

void align(std::string& out, std::size_t n) {
    while (out.size() % n) out.push_back('\0');
}

template <typename T>
void put(std::string& out, T v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof v);
}

void put_varint(std::string& out, std::uint32_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<char>((v & 0x7f) | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<char>(v));
}

// Reads a varint from [p, end); returns false when it runs past the end.
bool get_varint_long(const unsigned char*& p, const unsigned char* end, std::uint32_t* v) {
    std::uint32_t r = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (p >= end) return false;
        unsigned char b = *p++;
        r |= static_cast<std::uint32_t>(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            *v = r;
            return true;
        }
    }
    return false;
}

inline bool get_varint(const unsigned char*& p, const unsigned char* end, std::uint32_t* v) {
    if (p < end && *p < 0x80) {
        *v = *p++;
        return true;
    }
    return get_varint_long(p, end, v);
}

std::uint32_t zigzag(std::int32_t v) {
    return (static_cast<std::uint32_t>(v) << 1) ^ static_cast<std::uint32_t>(v >> 31);
}
std::int32_t unzigzag(std::uint32_t v) { return static_cast<std::int32_t>(v >> 1) ^ -static_cast<std::int32_t>(v & 1); }

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

// Hiragana -> katakana for the "katakana of the reading" surfaces, into
// `out`, which holds at least s.size() bytes (both are three bytes long in
// UTF-8). Returns the length.
std::size_t to_katakana(std::string_view s, char* out) {
    std::size_t n = 0, i = 0;
    while (i < s.size()) {
        const std::size_t at = i;
        char32_t c = utf8::next(s, i);
        if (((c >= U'ぁ' && c <= U'ゖ') || c == U'ゝ' || c == U'ゞ') && i - at == 3) {
            c += 0x60;
            out[n++] = static_cast<char>(0xe0 | (c >> 12));
            out[n++] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            out[n++] = static_cast<char>(0x80 | (c & 0x3f));
        } else {
            std::memcpy(out + n, s.data() + at, i - at);
            n += i - at;
        }
    }
    return n;
}

// The last `chars` characters of `s`.
std::string_view tail_chars(std::string_view s, std::size_t chars) {
    std::size_t i = s.size();
    while (chars > 0 && i > 0) {
        --i;
        while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80) --i;
        --chars;
    }
    return s.substr(i);
}

// Eight bytes read as a big-endian number, so that numbers compare as the
// bytes do.
std::uint64_t be64(const unsigned char* p) {
    std::uint64_t v;
    std::memcpy(&v, p, 8);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    v = __builtin_bswap64(v);
#endif
    return v;
}

int compare(const unsigned char* a, std::size_t al, const unsigned char* b, std::size_t bl) {
    int c = std::memcmp(a, b, std::min(al, bl));
    if (c) return c;
    return al < bl ? -1 : al > bl ? 1 : 0;
}

std::atomic<std::uint64_t> g_serial{1};

// Per-thread state of the last lookup. The converter looks up
// text[pos, pos+1], text[pos, pos+2], ... and each reading extends the one
// before, so the coding is extended rather than redone, the scan of the
// sorted keys carries on from where the last one stopped, and once no key
// starts with the coded reading every longer one is answered at once.
struct Cursor {
    std::uint64_t serial = 0;
    char raw[kMaxReadingBytes];  // the last reading
    std::size_t raw_len = 0;
    unsigned char key[kMaxKeyBytes];  // its coding
    std::size_t key_len = 0;
    bool dead = false;  // no key starts with `key`
    // Where the scan for `key` stopped: block, key index in the block (the
    // first key >= `key`, or the block size when all were smaller), and the
    // key and entry offsets of that key.
    bool scan = false;
    std::size_t block = 0, index = 0;
    std::uint32_t key_off = 0, entry_off = 0;
};
thread_local Cursor t_cursor;

}  // namespace

PosClass classify_pos(std::string_view feature) {
    std::string_view f[3];
    std::size_t start = 0;
    for (int k = 0; k < 3; ++k) {
        if (start > feature.size()) break;
        std::size_t comma = feature.find(',', start);
        f[k] = feature.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
        if (comma == std::string_view::npos) {
            start = feature.size() + 1;
        } else {
            start = comma + 1;
        }
    }
    const auto p0 = f[0], p1 = f[1], p2 = f[2];
    if (p0 == "BOS/EOS") return PosClass::Boundary;
    if (p0 == "助詞" || p0 == "助動詞") return PosClass::Functional;
    if (p0 == "その他" && p1 == "間投") return PosClass::Functional;
    if (p0 == "記号" && (p1 == "読点" || p1 == "句点" || p1 == "括弧閉")) return PosClass::Functional;
    if (p0 == "接頭詞") return PosClass::Prefix;
    if (p0 == "記号" && p1 == "括弧開") return PosClass::Prefix;
    if ((p0 == "名詞" || p0 == "動詞" || p0 == "形容詞") && (p1 == "接尾" || p1 == "接尾可能"))
        return PosClass::Functional;
    if ((p0 == "動詞" || p0 == "形容詞") && p1 == "非自立") return PosClass::Functional;
    if (p0 == "名詞" && (p1 == "特殊" || p1 == "非自立") && p2 == "助動詞語幹") return PosClass::Functional;
    if (p0 == "名詞" && p1 == "動詞非自立的") return PosClass::Functional;
    if (p0 == "名詞" && !(p1 == "非自立" || p1 == "代名詞" || p1 == "副詞可能" || p1 == "接続詞的" ||
                          p1 == "ナイ形容詞語幹" || p1 == "引用文字列"))
        return PosClass::Noun;
    return PosClass::Content;
}

std::uint16_t classify_meta(std::string_view feature) {
    std::uint16_t meta = static_cast<std::uint16_t>(classify_pos(feature));
    if (!starts_with(feature, "名詞")) meta |= PosMeta::kNonNoun;
    if (starts_with(feature, "名詞,非自立")) meta |= PosMeta::kNounHijiritsu;
    if (starts_with(feature, "名詞,形容動詞語幹")) meta |= PosMeta::kKeiyodoshiGokan;
    if (starts_with(feature, "名詞,副詞可能")) meta |= PosMeta::kFukushiKanou;
    if (starts_with(feature, "動詞,自立")) meta |= PosMeta::kDoushiJiritsu;
    if (starts_with(feature, "名詞,サ変接続")) meta |= PosMeta::kSahenSetsuzoku;
    return meta;
}

Dictionary::Dictionary()
    : serial_(g_serial.fetch_add(1)), cache_(new std::atomic<std::uint64_t>[std::size_t(1) << kCacheBits]) {
    for (std::size_t i = 0; i < (std::size_t(1) << kCacheBits); ++i) cache_[i].store(0, std::memory_order_relaxed);
}

Dictionary::~Dictionary() {
#ifdef LIGHTIM_HAVE_MMAP
    if (map_) munmap(map_, map_len_);
#endif
}

std::unique_ptr<Dictionary> Dictionary::open(const std::string& path, std::string* error) {
    std::unique_ptr<Dictionary> d(new Dictionary());
#ifdef LIGHTIM_HAVE_MMAP
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (error) *error = "cannot open " + path + ": " + std::strerror(errno);
        return nullptr;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        if (error) *error = "cannot read " + path;
        return nullptr;
    }
    void* p = mmap(nullptr, static_cast<std::size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) {
        if (error) *error = "cannot map " + path;
        return nullptr;
    }
    d->map_ = p;
    d->map_len_ = static_cast<std::size_t>(st.st_size);
    d->data_ = static_cast<const unsigned char*>(p);
    d->size_ = d->map_len_;
#else
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (error) *error = "cannot open " + path;
        return nullptr;
    }
    char buf[65536];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d->owned_.append(buf, n);
    std::fclose(f);
    d->data_ = reinterpret_cast<const unsigned char*>(d->owned_.data());
    d->size_ = d->owned_.size();
#endif
    if (!d->init(error)) return nullptr;
    return d;
}

std::unique_ptr<Dictionary> Dictionary::from_bytes(std::string bytes, std::string* error) {
    std::unique_ptr<Dictionary> d(new Dictionary());
    // Keep the buffer 8-byte aligned for the matrix bitmap.
    d->owned_ = std::move(bytes);
    d->data_ = reinterpret_cast<const unsigned char*>(d->owned_.data());
    d->size_ = d->owned_.size();
    if (reinterpret_cast<std::uintptr_t>(d->data_) % 8 != 0) {
        if (error) *error = "dictionary buffer is not aligned";
        return nullptr;
    }
    if (!d->init(error)) return nullptr;
    return d;
}

bool Dictionary::init(std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = std::string("invalid dictionary: ") + why;
        return false;
    };
    if (size_ >= 8 && std::memcmp(data_, kMagic, 6) == 0 && std::memcmp(data_, kMagic, 8) != 0)
        return fail("old format, rebuild it with light-dictc");
    if (size_ < kHeaderSize || std::memcmp(data_, kMagic, 8) != 0) return fail("bad magic");
    if (rd32(data_ + kOffByteOrder) != kByteOrder) return fail("byte order differs from this machine");
    const auto h = [&](std::size_t off) -> std::size_t { return rd32(data_ + off); };
    dim_ = h(kOffDim);
    key_count_ = h(kOffKeyCount);
    entry_count_ = h(kOffEntryCount);
    max_reading_bytes_ = h(kOffMaxReading);
    charset_count_ = h(kOffCharsetCount);
    pair_count_ = h(kOffPairCount);
    words_per_row_ = h(kOffWordsPerRow);
    block_count_ = h(kOffBlockCount);
    keys_len_ = h(kOffKeysLen);
    entries_len_ = h(kOffEntriesLen);
    const std::size_t value_count = h(kOffMatValueCount);
    if (dim_ == 0 || dim_ > 65535) return fail("POS count");
    if (max_reading_bytes_ > kMaxReadingBytes) return fail("reading length");
    if (h(kOffUnk) >= dim_) return fail("unknown POS id");
    unk_id_ = static_cast<std::uint16_t>(h(kOffUnk));
    if (charset_count_ > kMaxCharset) return fail("charset");
    if (words_per_row_ != (dim_ + 63) / 64) return fail("matrix width");
    if (block_count_ != (key_count_ + kBlockKeys - 1) / kBlockKeys) return fail("block count");
    auto section = [&](std::size_t off, std::size_t len, std::size_t al) {
        return off % al == 0 && off >= kHeaderSize && off <= size_ && len <= size_ - off;
    };
    const std::size_t words = dim_ * words_per_row_;
    if (!section(h(kOffFeatures), h(kOffFeaturesLen), 1) || !section(h(kOffMeta), dim_ * 2, 2) ||
        !section(h(kOffCharset), charset_count_ * 4, 4) || !section(h(kOffPairs), pair_count_ * 4, 2) ||
        !section(h(kOffMatRow), dim_ * 4, 4) || !section(h(kOffMatMode), dim_ * 2, 2) ||
        !section(h(kOffMatBits), words * 8, 8) || !section(h(kOffMatRank), words * 2, 2) ||
        !section(h(kOffMatValues), value_count * 2, 2) || !section(h(kOffBlocks), block_count_ * kBlockSize, 4) ||
        !section(h(kOffKeys), keys_len_, 1) || !section(h(kOffEntries), entries_len_, 1))
        return fail("section out of range");
    std::string_view fs(reinterpret_cast<const char*>(data_ + h(kOffFeatures)), h(kOffFeaturesLen));
    std::size_t start = 0;
    while (start <= fs.size() && features_.size() < dim_) {
        std::size_t nl = fs.find('\n', start);
        if (nl == std::string_view::npos) nl = fs.size();
        features_.push_back(fs.substr(start, nl - start));
        start = nl + 1;
    }
    meta_ = reinterpret_cast<const std::uint16_t*>(data_ + h(kOffMeta));
    charset_ = reinterpret_cast<const std::uint32_t*>(data_ + h(kOffCharset));
    for (std::size_t i = 0; i < charset_count_; ++i)
        if (charset_[i] >= 0x3000 && charset_[i] <= 0x30ff) kana_code_[charset_[i] - 0x3000] = static_cast<unsigned char>(1 + i);
    pairs_ = reinterpret_cast<const std::uint16_t*>(data_ + h(kOffPairs));
    mat_row_ = reinterpret_cast<const std::uint32_t*>(data_ + h(kOffMatRow));
    mat_mode_ = reinterpret_cast<const std::int16_t*>(data_ + h(kOffMatMode));
    mat_bits_ = reinterpret_cast<const std::uint64_t*>(data_ + h(kOffMatBits));
    mat_rank_ = reinterpret_cast<const std::uint16_t*>(data_ + h(kOffMatRank));
    mat_values_ = reinterpret_cast<const std::int16_t*>(data_ + h(kOffMatValues));
    blocks_ = data_ + h(kOffBlocks);
    keys_ = data_ + h(kOffKeys);
    entries_ = data_ + h(kOffEntries);
    // Checks that keep connection() inside the value array: every row's
    // values must fit. A full check of each cell would touch the whole
    // matrix, so only the row totals are checked here.
    for (std::size_t r = 0; r < dim_; ++r) {
        if (mat_row_[r] > value_count) return fail("matrix row");
        std::size_t last = r * words_per_row_ + words_per_row_ - 1;
        std::size_t count = mat_rank_[last] + static_cast<std::size_t>(popcount64(mat_bits_[last]));
        if (count > value_count - mat_row_[r]) return fail("matrix values");
    }
    for (std::size_t b = 0; b < block_count_; ++b) {
        const unsigned char* p = blocks_ + b * kBlockSize;
        if (rd32(p + 8) > keys_len_ || rd32(p + 12) > entries_len_) return fail("block offsets");
    }
    return true;
}

int Dictionary::connection_miss(std::atomic<std::uint64_t>& slot, std::uint32_t key, std::uint16_t rid,
                                std::uint16_t lid) const {
    const int cost = matrix_cost(rid, lid);
    slot.store((static_cast<std::uint64_t>(key + 1u) << 32) | static_cast<std::uint16_t>(cost),
               std::memory_order_relaxed);
    return cost;
}

std::string_view Dictionary::feature(std::uint16_t id) const {
    return id < features_.size() ? features_[id] : std::string_view();
}

int Dictionary::pos_id(std::string_view feature) const {
    for (std::size_t i = 0; i < features_.size(); ++i)
        if (features_[i] == feature) return static_cast<int>(i);
    return -1;
}

void Dictionary::encode(std::string_view reading, unsigned char* out, std::size_t* len) const {
    std::size_t n = *len;
    std::size_t i = 0;
    while (i < reading.size()) {
        std::size_t at = i;
        char32_t c = utf8::next(reading, i);
        if (c >= 0x3000 && c <= 0x30ff && kana_code_[c - 0x3000]) {
            out[n++] = kana_code_[c - 0x3000];
            continue;
        }
        const std::uint32_t* end = charset_ + charset_count_;
        const std::uint32_t* it = std::lower_bound(charset_, end, static_cast<std::uint32_t>(c));
        if (it != end && *it == c) {
            out[n++] = static_cast<unsigned char>(1 + (it - charset_));
        } else {
            out[n++] = kEscape;
            std::memcpy(out + n, reading.data() + at, i - at);
            n += i - at;
        }
    }
    *len = n;
}

bool Dictionary::find(const unsigned char* q, std::size_t ql, bool resume, const unsigned char** entries,
                      std::uint32_t* count, bool* dead) const {
    Cursor& cs = t_cursor;
    *dead = false;
    const bool resumable = resume && cs.scan;
    cs.scan = false;
    if (block_count_ == 0) {
        *dead = true;
        return false;
    }
    unsigned char q8[8] = {0};
    std::memcpy(q8, q, std::min<std::size_t>(ql, 8));
    const std::uint64_t qhead = be64(q8);
    const unsigned char* kend = keys_ + keys_len_;
    const unsigned char* eend = entries_ + entries_len_;
    // The first key of block b, decoded in place (it is stored whole).
    auto head = [&](std::size_t b, const unsigned char** p, std::uint32_t* len) {
        const unsigned char* k = keys_ + rd32(blocks_ + b * kBlockSize + 8);
        if (k + 2 > kend) return false;
        *len = k[1];
        *p = k + 2;
        return *p + *len <= kend;
    };
    // Compares the query with block b's head: <0, 0 or >0.
    auto cmp_head = [&](std::size_t b) {
        const std::uint64_t h = be64(blocks_ + b * kBlockSize);
        if (qhead != h) return qhead < h ? -1 : 1;
        const unsigned char* hp;
        std::uint32_t hl;
        if (!head(b, &hp, &hl)) return -1;
        return compare(q, ql, hp, hl);
    };
    // Last block in [lo, hi) whose head <= query, given head(lo) <= query.
    auto last_le = [&](std::size_t lo, std::size_t hi) {
        while (hi - lo > 1) {
            std::size_t mid = (lo + hi) / 2;
            if (cmp_head(mid) >= 0) lo = mid;
            else hi = mid;
        }
        return lo;
    };
    std::size_t lo, i = 0;
    const unsigned char* p;
    const unsigned char* e;
    if (resumable && !(cs.block + 1 < block_count_ && cmp_head(cs.block + 1) >= 0)) {
        // Still in the block where the last scan stopped: carry on there.
        lo = cs.block;
        i = cs.index;
        p = keys_ + cs.key_off;
        e = entries_ + cs.entry_off;
    } else {
        if (resumable) {
            // Further on: gallop from the next block.
            std::size_t from = cs.block + 1, step = 1;
            while (from + step < block_count_ && cmp_head(from + step) >= 0) {
                from += step;
                step <<= 1;
            }
            lo = last_le(from, std::min(from + step, block_count_));
        } else {
            lo = cmp_head(0) >= 0 ? last_le(0, block_count_) : 0;
        }
        p = keys_ + rd32(blocks_ + lo * kBlockSize + 8);
        e = entries_ + rd32(blocks_ + lo * kBlockSize + 12);
    }
    const std::size_t n = std::min(kBlockKeys, key_count_ - lo * kBlockKeys);
    auto save = [&](std::size_t at, const unsigned char* kp, const unsigned char* ep) {
        cs.scan = true;
        cs.block = lo;
        cs.index = at;
        cs.key_off = static_cast<std::uint32_t>(kp - keys_);
        cs.entry_off = static_cast<std::uint32_t>(ep - entries_);
    };
    // Keys are sorted, so a key's place against the query mostly follows
    // from how much it shares with the key before it. `m` is how far the key
    // before agreed with the query, which it was smaller than: a key that
    // shares more is smaller too, one that shares less is past the query,
    // and only one that shares exactly `m` needs its own bytes compared. On
    // resuming, the key where the last scan stopped agrees with the last
    // query, a prefix of this one, as far as it shares with the key before.
    std::size_t m = i < n ? p[0] : 0;
    for (; i < n; ++i) {
        const unsigned char* kp = p;
        if (p + 2 > kend) return false;
        const std::size_t shared = p[0], suffix = p[1];
        const unsigned char* sfx = p + 2;
        p = sfx + suffix;
        if (p > kend) return false;
        std::uint32_t nent, nbytes;
        if (!get_varint(p, kend, &nent) || !get_varint(p, kend, &nbytes)) return false;
        int c;
        if (shared == m) {
            const std::size_t len = shared + suffix;
            std::size_t j = m;
            while (j < len && j < ql && sfx[j - shared] == q[j]) ++j;
            m = j;
            if (j == len) c = j == ql ? 0 : -1;
            else if (j == ql) c = 1;
            else c = sfx[j - shared] < q[j] ? -1 : 1;
        } else if (shared > m) {
            c = -1;
        } else {
            c = 1;
            m = shared;
        }
        if (c == 0) {
            if (nbytes > static_cast<std::size_t>(eend - e)) return false;
            save(i, kp, e);
            *entries = e;
            *count = nent;
            return true;
        }
        if (c > 0) {
            // The first key after the query: the query is a dead prefix
            // unless this key extends it.
            save(i, kp, e);
            *dead = m < ql;
            return false;
        }
        e += nbytes;
        if (e > eend) return false;
    }
    save(n, p, e);
    // Past the block: look at the next block's head.
    if (lo + 1 < block_count_) {
        const unsigned char* hp;
        std::uint32_t hl;
        if (head(lo + 1, &hp, &hl)) *dead = !(hl > ql && std::memcmp(hp, q, ql) == 0);
    } else {
        *dead = true;
    }
    return false;
}

void Dictionary::for_each(std::string_view reading, void (*cb)(void*, const Entry&), void* ctx) const {
    if (reading.empty() || reading.size() > max_reading_bytes_) return;
    Cursor& cs = t_cursor;
    if (cs.serial != serial_) {
        cs.serial = serial_;
        cs.raw_len = 0;
        cs.key_len = 0;
        cs.dead = false;
        cs.scan = false;
    }
    // A reading that extends the last one: its key extends the last key.
    const std::size_t had = cs.raw_len;
    const bool extends = had > 0 && reading.size() >= had && std::memcmp(reading.data(), cs.raw, had) == 0 &&
                         (reading.size() == had || (static_cast<unsigned char>(reading[had]) & 0xc0) != 0x80);
    if (extends) {
        if (cs.dead) return;
        encode(reading.substr(had), cs.key, &cs.key_len);
    } else {
        cs.key_len = 0;
        encode(reading, cs.key, &cs.key_len);
        cs.dead = false;
    }
    std::memcpy(cs.raw, reading.data(), reading.size());
    cs.raw_len = reading.size();
    const unsigned char* p;
    std::uint32_t count;
    bool dead;
    if (!find(cs.key, cs.key_len, extends, &p, &count, &dead)) {
        cs.dead = dead;
        return;
    }
    // Copied: the callback may look up other readings. Readings are at most
    // max_reading_bytes_ (checked above) and the compiler keeps them short.
    char rbuf[kMaxReadingBytes];
    std::memcpy(rbuf, reading.data(), reading.size());
    const std::string_view reading_copy(rbuf, reading.size());
    const unsigned char* end = entries_ + entries_len_;
    std::int32_t cost = 0;
    char wbuf[512];
    std::string long_word;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t pair, c, tag;
        if (!get_varint(p, end, &pair) || !get_varint(p, end, &c) || !get_varint(p, end, &tag)) return;
        if (pair >= pair_count_) return;
        cost = i == 0 ? unzigzag(c) : cost + unzigzag(c);
        std::string_view s;
        switch (tag & 3) {
            case kSameAsReading:
                s = reading_copy;
                break;
            case kKatakana:
                s = std::string_view(wbuf, to_katakana(reading_copy, wbuf));
                break;
            case kStemAndTail: {
                std::uint32_t len;
                if (!get_varint(p, end, &len) || len > static_cast<std::size_t>(end - p)) return;
                const std::string_view stem(reinterpret_cast<const char*>(p), len);
                const std::string_view tail = tail_chars(reading_copy, tag >> 2);
                p += len;
                if (stem.size() + tail.size() <= sizeof wbuf) {
                    std::memcpy(wbuf, stem.data(), stem.size());
                    std::memcpy(wbuf + stem.size(), tail.data(), tail.size());
                    s = std::string_view(wbuf, stem.size() + tail.size());
                } else {
                    long_word.assign(stem.data(), stem.size());
                    long_word.append(tail.data(), tail.size());
                    s = long_word;
                }
                break;
            }
            default:
                return;
        }
        std::uint16_t lid = pairs_[pair * 2], rid = pairs_[pair * 2 + 1];
        if (lid >= dim_ || rid >= dim_) return;
        cb(ctx, Entry{lid, rid, static_cast<std::int16_t>(cost), s});
    }
}

std::vector<WordEntry> Dictionary::lookup(std::string_view reading) const {
    std::vector<WordEntry> out;
    lookup(reading, [&](const Entry& e) { out.push_back({e.lid, e.rid, e.cost, std::string(e.surface)}); });
    return out;
}

std::string Dictionary::build_bytes(std::vector<SourceEntry> entries, const std::vector<std::string>& features,
                                    const std::vector<std::int16_t>& matrix) {
    const std::size_t dim = features.size();
    std::size_t unk = 0;
    for (std::size_t i = 0; i < dim; ++i)
        if (starts_with(features[i], "名詞,一般,")) {
            unk = i;
            break;
        }
    std::stable_sort(entries.begin(), entries.end(), [](const SourceEntry& a, const SourceEntry& b) {
        if (a.reading != b.reading) return a.reading < b.reading;
        return a.cost < b.cost;
    });
    // Drop duplicates (same reading, surface and POS), keeping the cheapest.
    {
        std::vector<SourceEntry> unique;
        unique.reserve(entries.size());
        std::size_t group = 0;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (unique.empty() || unique.back().reading != entries[i].reading) group = unique.size();
            bool dup = false;
            for (std::size_t k = group; k < unique.size(); ++k) {
                const auto& u = unique[k];
                if (u.surface == entries[i].surface && u.lid == entries[i].lid && u.rid == entries[i].rid) {
                    dup = true;
                    break;
                }
            }
            if (!dup) unique.push_back(std::move(entries[i]));
        }
        entries.swap(unique);
    }
    // Coded keys must fit a byte length (escaped characters take more than
    // one byte), so very long readings are dropped; Mozc's longest is 99.
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [](const SourceEntry& e) { return e.reading.empty() || e.reading.size() > 120; }),
                  entries.end());

    // Reading characters: the most frequent get one-byte codes.
    std::unordered_map<char32_t, std::size_t> freq;
    std::size_t max_reading = 0;
    for (const auto& e : entries) {
        std::size_t i = 0;
        while (i < e.reading.size()) ++freq[utf8::next(e.reading, i)];
        max_reading = std::max(max_reading, e.reading.size());
    }
    std::vector<std::pair<std::size_t, char32_t>> by_freq;
    for (auto& [c, n] : freq) by_freq.push_back({n, c});
    std::sort(by_freq.begin(), by_freq.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    if (by_freq.size() > kMaxCharset) by_freq.resize(kMaxCharset);
    std::vector<std::uint32_t> charset;
    for (auto& [n, c] : by_freq) charset.push_back(static_cast<std::uint32_t>(c));
    std::sort(charset.begin(), charset.end());
    auto code = [&](const std::string& r) {
        std::string out;
        std::size_t i = 0;
        while (i < r.size()) {
            std::size_t at = i;
            char32_t c = utf8::next(r, i);
            auto it = std::lower_bound(charset.begin(), charset.end(), static_cast<std::uint32_t>(c));
            if (it != charset.end() && *it == c) {
                out.push_back(static_cast<char>(1 + (it - charset.begin())));
            } else {
                out.push_back(static_cast<char>(kEscape));
                out.append(r, at, i - at);
            }
        }
        return out;
    };

    // POS pairs, most used first so that they get one-byte varints.
    std::map<std::pair<std::uint16_t, std::uint16_t>, std::size_t> pair_freq;
    for (const auto& e : entries) ++pair_freq[{e.lid, e.rid}];
    std::vector<std::pair<std::size_t, std::pair<std::uint16_t, std::uint16_t>>> pairs;
    for (auto& [p, n] : pair_freq) pairs.push_back({n, p});
    std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::map<std::pair<std::uint16_t, std::uint16_t>, std::uint32_t> pair_index;
    for (std::size_t i = 0; i < pairs.size(); ++i) pair_index[pairs[i].second] = static_cast<std::uint32_t>(i);

    // Group entries by reading and sort the readings by their codes.
    struct Group {
        std::string key;
        std::size_t first, count;
    };
    std::vector<Group> groups;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i == 0 || entries[i].reading != entries[i - 1].reading) groups.push_back({code(entries[i].reading), i, 0});
        groups.back().count++;
    }
    std::sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.key < b.key; });

    std::string keys, ents, blocks, kata;
    std::string prev;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const Group& gr = groups[g];
        std::string ebytes;
        std::int32_t prev_cost = 0;
        for (std::size_t k = 0; k < gr.count; ++k) {
            const SourceEntry& e = entries[gr.first + k];
            put_varint(ebytes, pair_index[{e.lid, e.rid}]);
            put_varint(ebytes, zigzag(k == 0 ? e.cost : e.cost - prev_cost));
            prev_cost = e.cost;
            kata.resize(e.reading.size());
            kata.resize(to_katakana(e.reading, &kata[0]));
            if (e.surface == e.reading) {
                put_varint(ebytes, kSameAsReading);
            } else if (e.surface == kata) {
                put_varint(ebytes, kKatakana);
            } else {
                // The longest common tail (in characters) of surface and reading.
                const std::u32string su = utf8::decode(e.surface), ru = utf8::decode(e.reading);
                std::size_t tail = 0;
                while (tail < su.size() && tail < ru.size() && su[su.size() - 1 - tail] == ru[ru.size() - 1 - tail])
                    ++tail;
                std::string_view stem(e.surface.data(), e.surface.size() - tail_chars(e.surface, tail).size());
                put_varint(ebytes, kStemAndTail | static_cast<std::uint32_t>(tail << 2));
                put_varint(ebytes, static_cast<std::uint32_t>(stem.size()));
                ebytes.append(stem.data(), stem.size());
            }
        }
        if (g % kBlockKeys == 0) {
            unsigned char head[8] = {0};
            std::memcpy(head, gr.key.data(), std::min<std::size_t>(gr.key.size(), 8));
            blocks.append(reinterpret_cast<const char*>(head), 8);
            put(blocks, static_cast<std::uint32_t>(keys.size()));
            put(blocks, static_cast<std::uint32_t>(ents.size()));
            prev.clear();
        }
        std::size_t shared = 0;
        while (shared < prev.size() && shared < gr.key.size() && shared < 255 && prev[shared] == gr.key[shared])
            ++shared;
        keys.push_back(static_cast<char>(shared));
        keys.push_back(static_cast<char>(gr.key.size() - shared));
        keys.append(gr.key, shared, std::string::npos);
        put_varint(keys, static_cast<std::uint32_t>(gr.count));
        put_varint(keys, static_cast<std::uint32_t>(ebytes.size()));
        ents += ebytes;
        prev = gr.key;
    }

    // Connection matrix: per row, the most common cost plus a bitmap of the
    // cells that differ, with a rank per 64-bit word, and their values.
    const std::size_t wpr = (dim + 63) / 64;
    std::vector<std::uint32_t> row_off(dim);
    std::vector<std::int16_t> modes(dim), values;
    std::vector<std::uint64_t> bits(dim * wpr, 0);
    std::vector<std::uint16_t> rank(dim * wpr, 0);
    for (std::size_t r = 0; r < dim; ++r) {
        auto row = [&](std::size_t c) { return matrix[r * dim + c]; };
        std::unordered_map<std::int16_t, std::size_t> count;
        for (std::size_t c = 0; c < dim; ++c) ++count[row(c)];
        std::int16_t mode = 0;
        std::size_t best = 0;
        for (auto& [v, n] : count)
            if (n > best || (n == best && v < mode)) {
                best = n;
                mode = v;
            }
        modes[r] = mode;
        row_off[r] = static_cast<std::uint32_t>(values.size());
        std::uint16_t in_row = 0;
        for (std::size_t w = 0; w < wpr; ++w) {
            rank[r * wpr + w] = in_row;
            for (std::size_t b = 0; b < 64 && w * 64 + b < dim; ++b) {
                std::int16_t v = row(w * 64 + b);
                if (v != mode) {
                    bits[r * wpr + w] |= std::uint64_t(1) << b;
                    values.push_back(v);
                    ++in_row;
                }
            }
        }
    }

    std::string out(kHeaderSize, '\0');
    std::memcpy(&out[0], kMagic, 8);
    wr32(out, kOffByteOrder, kByteOrder);
    wr32(out, kOffDim, static_cast<std::uint32_t>(dim));
    wr32(out, kOffUnk, static_cast<std::uint32_t>(unk));
    wr32(out, kOffKeyCount, static_cast<std::uint32_t>(groups.size()));
    wr32(out, kOffEntryCount, static_cast<std::uint32_t>(entries.size()));
    wr32(out, kOffMaxReading, static_cast<std::uint32_t>(max_reading));
    std::string feat;
    for (std::size_t i = 0; i < dim; ++i) {
        if (i) feat += '\n';
        feat += features[i];
    }
    auto section = [&](std::size_t off_field, std::size_t al) {
        align(out, al);
        wr32(out, off_field, static_cast<std::uint32_t>(out.size()));
    };
    section(kOffFeatures, 1);
    wr32(out, kOffFeaturesLen, static_cast<std::uint32_t>(feat.size()));
    out += feat;
    section(kOffMeta, 2);
    for (std::size_t i = 0; i < dim; ++i) put(out, classify_meta(features[i]));
    section(kOffCharset, 4);
    wr32(out, kOffCharsetCount, static_cast<std::uint32_t>(charset.size()));
    for (auto c : charset) put(out, c);
    section(kOffPairs, 2);
    wr32(out, kOffPairCount, static_cast<std::uint32_t>(pairs.size()));
    for (auto& p : pairs) {
        put(out, p.second.first);
        put(out, p.second.second);
    }
    wr32(out, kOffWordsPerRow, static_cast<std::uint32_t>(wpr));
    section(kOffMatRow, 4);
    for (auto v : row_off) put(out, v);
    section(kOffMatMode, 2);
    for (auto v : modes) put(out, v);
    section(kOffMatBits, 8);
    for (auto v : bits) put(out, v);
    section(kOffMatRank, 2);
    for (auto v : rank) put(out, v);
    section(kOffMatValues, 2);
    wr32(out, kOffMatValueCount, static_cast<std::uint32_t>(values.size()));
    for (auto v : values) put(out, v);
    section(kOffBlocks, 4);
    wr32(out, kOffBlockCount, static_cast<std::uint32_t>(blocks.size() / kBlockSize));
    out += blocks;
    section(kOffKeys, 1);
    wr32(out, kOffKeysLen, static_cast<std::uint32_t>(keys.size()));
    out += keys;
    section(kOffEntries, 1);
    wr32(out, kOffEntriesLen, static_cast<std::uint32_t>(ents.size()));
    out += ents;
    align(out, 8);
    return out;
}

bool Dictionary::build(const std::string& path, std::vector<SourceEntry> entries,
                       const std::vector<std::string>& features, const std::vector<std::int16_t>& matrix,
                       std::string* error) {
    if (matrix.size() != features.size() * features.size()) {
        if (error) *error = "matrix size does not match the POS count";
        return false;
    }
    std::string bytes = build_bytes(std::move(entries), features, matrix);
    std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f || std::fwrite(bytes.data(), 1, bytes.size(), f) != bytes.size() || std::fclose(f) != 0) {
        if (error) *error = "cannot write " + tmp;
        return false;
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        if (error) *error = "cannot rename " + tmp + " to " + path;
        return false;
    }
    return true;
}

}  // namespace lightim
