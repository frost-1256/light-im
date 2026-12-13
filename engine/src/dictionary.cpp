#include "lightim/dictionary.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>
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

constexpr char kMagic[8] = {'L', 'I', 'M', 'D', 'I', 'C', '0', '1'};
constexpr std::uint32_t kByteOrder = 0x01020304;
constexpr std::size_t kHeaderSize = 80;
constexpr std::size_t kReadingSize = 16;
constexpr std::size_t kEntrySize = 12;

// Header fields (u32 at these offsets).
enum : std::size_t {
    kOffByteOrder = 8,
    kOffDim = 12,
    kOffUnk = 16,
    kOffReadingCount = 20,
    kOffEntryCount = 24,
    kOffBucketCount = 28,
    kOffMaxReading = 32,
    kOffFeatures = 36,
    kOffFeaturesLen = 40,
    kOffMeta = 44,
    kOffMatrix = 48,
    kOffBuckets = 52,
    kOffReadings = 56,
    kOffEntries = 60,
    kOffStrings = 64,
    kOffStringsLen = 68,
};

std::uint32_t hash(std::string_view s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

std::uint32_t rd32(const unsigned char* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

void wr32(std::string& out, std::size_t at, std::uint32_t v) { std::memcpy(&out[at], &v, 4); }

void align4(std::string& out) {
    while (out.size() % 4) out.push_back('\0');
}

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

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
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "cannot open " + path;
        return nullptr;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    d->owned_ = ss.str();
    d->data_ = reinterpret_cast<const unsigned char*>(d->owned_.data());
    d->size_ = d->owned_.size();
#endif
    if (!d->init(error)) return nullptr;
    return d;
}

std::unique_ptr<Dictionary> Dictionary::from_bytes(std::string bytes, std::string* error) {
    std::unique_ptr<Dictionary> d(new Dictionary());
    d->owned_ = std::move(bytes);
    d->data_ = reinterpret_cast<const unsigned char*>(d->owned_.data());
    d->size_ = d->owned_.size();
    if (!d->init(error)) return nullptr;
    return d;
}

bool Dictionary::init(std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = std::string("invalid dictionary: ") + why;
        return false;
    };
    if (size_ < kHeaderSize || std::memcmp(data_, kMagic, 8) != 0) return fail("bad magic");
    if (rd32(data_ + kOffByteOrder) != kByteOrder) return fail("byte order differs from this machine");
    const auto h = [&](std::size_t off) -> std::size_t { return rd32(data_ + off); };
    dim_ = h(kOffDim);
    reading_count_ = h(kOffReadingCount);
    entry_count_ = h(kOffEntryCount);
    std::size_t buckets = h(kOffBucketCount);
    max_reading_bytes_ = h(kOffMaxReading);
    if (dim_ == 0 || dim_ > 65535) return fail("POS count");
    if (h(kOffUnk) >= dim_) return fail("unknown POS id");
    unk_id_ = static_cast<std::uint16_t>(h(kOffUnk));
    if (buckets == 0 || (buckets & (buckets - 1)) != 0) return fail("bucket count");
    bucket_mask_ = buckets - 1;
    // Each section must lie inside the file and be 4-byte aligned.
    auto section = [&](std::size_t off, std::size_t len) {
        return off % 4 == 0 && off >= kHeaderSize && off <= size_ && len <= size_ - off;
    };
    std::size_t feat = h(kOffFeatures), feat_len = h(kOffFeaturesLen);
    std::size_t meta = h(kOffMeta), matrix = h(kOffMatrix), bucket_off = h(kOffBuckets);
    std::size_t readings = h(kOffReadings), entries = h(kOffEntries);
    std::size_t strings = h(kOffStrings), strings_len = h(kOffStringsLen);
    if (!section(feat, feat_len) || !section(meta, dim_ * 2) || !section(matrix, dim_ * dim_ * 2) ||
        !section(bucket_off, buckets * 4) || !section(readings, reading_count_ * kReadingSize) ||
        !section(entries, entry_count_ * kEntrySize) || !section(strings, strings_len))
        return fail("section out of range");
    std::string_view fs(reinterpret_cast<const char*>(data_ + feat), feat_len);
    std::size_t start = 0;
    while (start <= fs.size() && features_.size() < dim_) {
        std::size_t nl = fs.find('\n', start);
        if (nl == std::string_view::npos) nl = fs.size();
        features_.push_back(fs.substr(start, nl - start));
        start = nl + 1;
    }
    meta_ = reinterpret_cast<const std::uint16_t*>(data_ + meta);
    matrix_ = reinterpret_cast<const std::int16_t*>(data_ + matrix);
    buckets_ = reinterpret_cast<const std::uint32_t*>(data_ + bucket_off);
    readings_ = reinterpret_cast<const std::uint32_t*>(data_ + readings);
    entries_ = data_ + entries;
    strings_ = reinterpret_cast<const char*>(data_ + strings);
    strings_len_ = strings_len;
    return true;
}

std::string_view Dictionary::feature(std::uint16_t id) const {
    return id < features_.size() ? features_[id] : std::string_view();
}

int Dictionary::pos_id(std::string_view feature) const {
    for (std::size_t i = 0; i < features_.size(); ++i)
        if (features_[i] == feature) return static_cast<int>(i);
    return -1;
}

bool Dictionary::find(std::string_view reading, std::uint32_t* first, std::uint32_t* count) const {
    if (reading.empty() || reading.size() > max_reading_bytes_) return false;
    std::size_t slot = hash(reading) & bucket_mask_;
    for (std::size_t probes = 0; probes <= bucket_mask_; ++probes) {
        std::uint32_t r = buckets_[slot];
        if (r == 0xffffffffu) return false;
        if (r < reading_count_) {
            const std::uint32_t* rec = readings_ + static_cast<std::size_t>(r) * 4;
            std::size_t off = rec[0], len = rec[1];
            if (len == reading.size() && off <= strings_len_ && len <= strings_len_ - off &&
                std::memcmp(strings_ + off, reading.data(), len) == 0) {
                if (rec[2] > entry_count_ || rec[3] > entry_count_ - rec[2]) return false;
                *first = rec[2];
                *count = rec[3];
                return true;
            }
        }
        slot = (slot + 1) & bucket_mask_;
    }
    return false;
}

bool Dictionary::entry(std::uint32_t index, Entry* out) const {
    const unsigned char* p = entries_ + static_cast<std::size_t>(index) * kEntrySize;
    std::uint16_t lid, rid, len;
    std::int16_t cost;
    std::memcpy(&lid, p, 2);
    std::memcpy(&rid, p + 2, 2);
    std::memcpy(&cost, p + 4, 2);
    std::memcpy(&len, p + 6, 2);
    std::uint32_t off = rd32(p + 8);
    if (lid >= dim_ || rid >= dim_ || off > strings_len_ || len > strings_len_ - off) return false;
    *out = Entry{lid, rid, cost, std::string_view(strings_ + off, len)};
    return true;
}

std::vector<Entry> Dictionary::lookup(std::string_view reading) const {
    std::vector<Entry> out;
    lookup(reading, [&](const Entry& e) { out.push_back(e); });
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

    std::string strings;
    std::unordered_map<std::string, std::uint32_t> interned;
    auto intern = [&](const std::string& s) {
        auto it = interned.find(s);
        if (it != interned.end()) return it->second;
        auto off = static_cast<std::uint32_t>(strings.size());
        strings += s;
        interned.emplace(s, off);
        return off;
    };
    struct Reading {
        std::uint32_t key_off, key_len, first, count;
    };
    std::vector<Reading> readings;
    std::string entry_bytes;
    entry_bytes.reserve(entries.size() * kEntrySize);
    std::size_t max_reading = 0;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (i == 0 || e.reading != entries[i - 1].reading) {
            readings.push_back({intern(e.reading), static_cast<std::uint32_t>(e.reading.size()),
                                static_cast<std::uint32_t>(i), 0});
            max_reading = std::max(max_reading, e.reading.size());
        }
        readings.back().count++;
        char rec[kEntrySize];
        std::uint16_t len = static_cast<std::uint16_t>(std::min<std::size_t>(e.surface.size(), 65535));
        std::uint32_t off = intern(e.surface.substr(0, len));
        std::memcpy(rec, &e.lid, 2);
        std::memcpy(rec + 2, &e.rid, 2);
        std::memcpy(rec + 4, &e.cost, 2);
        std::memcpy(rec + 6, &len, 2);
        std::memcpy(rec + 8, &off, 4);
        entry_bytes.append(rec, kEntrySize);
    }
    std::size_t buckets = 1;
    while (buckets < readings.size() * 2 + 1) buckets <<= 1;
    std::vector<std::uint32_t> table(buckets, 0xffffffffu);
    for (std::size_t r = 0; r < readings.size(); ++r) {
        std::string_view key(strings.data() + readings[r].key_off, readings[r].key_len);
        std::size_t slot = hash(key) & (buckets - 1);
        while (table[slot] != 0xffffffffu) slot = (slot + 1) & (buckets - 1);
        table[slot] = static_cast<std::uint32_t>(r);
    }

    std::string out(kHeaderSize, '\0');
    std::memcpy(&out[0], kMagic, 8);
    wr32(out, kOffByteOrder, kByteOrder);
    wr32(out, kOffDim, static_cast<std::uint32_t>(dim));
    wr32(out, kOffUnk, static_cast<std::uint32_t>(unk));
    wr32(out, kOffReadingCount, static_cast<std::uint32_t>(readings.size()));
    wr32(out, kOffEntryCount, static_cast<std::uint32_t>(entries.size()));
    wr32(out, kOffBucketCount, static_cast<std::uint32_t>(buckets));
    wr32(out, kOffMaxReading, static_cast<std::uint32_t>(max_reading));

    std::string feat;
    for (std::size_t i = 0; i < dim; ++i) {
        if (i) feat += '\n';
        feat += features[i];
    }
    wr32(out, kOffFeatures, static_cast<std::uint32_t>(out.size()));
    wr32(out, kOffFeaturesLen, static_cast<std::uint32_t>(feat.size()));
    out += feat;
    align4(out);
    wr32(out, kOffMeta, static_cast<std::uint32_t>(out.size()));
    for (std::size_t i = 0; i < dim; ++i) {
        std::uint16_t m = classify_meta(features[i]);
        out.append(reinterpret_cast<const char*>(&m), 2);
    }
    align4(out);
    wr32(out, kOffMatrix, static_cast<std::uint32_t>(out.size()));
    out.append(reinterpret_cast<const char*>(matrix.data()), matrix.size() * 2);
    align4(out);
    wr32(out, kOffBuckets, static_cast<std::uint32_t>(out.size()));
    out.append(reinterpret_cast<const char*>(table.data()), table.size() * 4);
    wr32(out, kOffReadings, static_cast<std::uint32_t>(out.size()));
    out.append(reinterpret_cast<const char*>(readings.data()), readings.size() * kReadingSize);
    wr32(out, kOffEntries, static_cast<std::uint32_t>(out.size()));
    out += entry_bytes;
    align4(out);
    wr32(out, kOffStrings, static_cast<std::uint32_t>(out.size()));
    wr32(out, kOffStringsLen, static_cast<std::uint32_t>(strings.size()));
    out += strings;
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
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
            if (error) *error = "cannot write " + tmp;
            return false;
        }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        if (error) *error = "cannot rename " + tmp + " to " + path;
        return false;
    }
    return true;
}

}  // namespace lightim
