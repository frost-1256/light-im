// System dictionary: readings -> words (POS ids, cost, surface) and the
// connection cost matrix between POS ids.
//
// File layout (little-endian, every section 4-byte aligned):
//   header (kHeaderSize bytes, see dictionary.cpp)
//   features   '\n'-separated id.def feature strings
//   meta       u16[dim]     POS class and flags (see PosMeta)
//   matrix     i16[dim*dim] connection cost, row = right id, col = left id
//   buckets    u32[bucket_count]  open-addressing hash of readings -> record
//   readings   {u32 key_off, u32 key_len, u32 first_entry, u32 count}[]
//   entries    {u16 lid, u16 rid, i16 cost, u16 surface_len, u32 surface_off}[]
//   strings    reading and surface bytes
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lightim {

// Coarse part of speech used for bunsetsu segmentation.
enum class PosClass : std::uint8_t {
    Content = 0,     // starts a new bunsetsu (verbs, adjectives, adverbs, ...)
    Functional = 1,  // attaches to the previous bunsetsu (particles, auxiliaries, suffixes)
    Prefix = 2,      // starts a bunsetsu that the next content word joins
    Boundary = 3,    // BOS/EOS
    Noun = 4,        // content noun; consecutive nouns form one bunsetsu
};

namespace PosMeta {
constexpr std::uint16_t kClassMask = 0x0007;
constexpr std::uint16_t kNounHijiritsu = 0x0020;
constexpr std::uint16_t kKeiyodoshiGokan = 0x0040;
constexpr std::uint16_t kFukushiKanou = 0x0080;
constexpr std::uint16_t kDoushiJiritsu = 0x0100;
constexpr std::uint16_t kSahenSetsuzoku = 0x0200;
constexpr std::uint16_t kNonNoun = 0x0010;
}  // namespace PosMeta

PosClass classify_pos(std::string_view feature);
std::uint16_t classify_meta(std::string_view feature);

struct SourceEntry {
    std::string reading;
    std::string surface;
    std::uint16_t lid = 0;
    std::uint16_t rid = 0;
    std::int16_t cost = 0;
};

struct Entry {
    std::uint16_t lid;
    std::uint16_t rid;
    std::int16_t cost;
    std::string_view surface;
};

class Dictionary {
public:
    ~Dictionary();
    Dictionary(const Dictionary&) = delete;
    Dictionary& operator=(const Dictionary&) = delete;

    // Opens a compiled dictionary. Returns null and sets `error` on failure.
    static std::unique_ptr<Dictionary> open(const std::string& path, std::string* error);
    // Same, from bytes in memory (copied).
    static std::unique_ptr<Dictionary> from_bytes(std::string bytes, std::string* error);

    // Writes a dictionary. `matrix` is dim*dim, row = right id.
    static bool build(const std::string& path, std::vector<SourceEntry> entries,
                      const std::vector<std::string>& features, const std::vector<std::int16_t>& matrix,
                      std::string* error);
    static std::string build_bytes(std::vector<SourceEntry> entries, const std::vector<std::string>& features,
                                   const std::vector<std::int16_t>& matrix);

    std::size_t pos_count() const { return dim_; }
    std::uint16_t unknown_id() const { return unk_id_; }
    std::size_t entry_count() const { return entry_count_; }
    std::size_t max_reading_bytes() const { return max_reading_bytes_; }

    int connection(std::uint16_t rid, std::uint16_t lid) const {
        if (rid >= dim_ || lid >= dim_) return 0;
        return matrix_[static_cast<std::size_t>(rid) * dim_ + lid];
    }
    std::uint16_t meta(std::uint16_t id) const { return id < dim_ ? meta_[id] : 0; }
    PosClass pos_class(std::uint16_t id) const {
        return static_cast<PosClass>(meta(id) & PosMeta::kClassMask);
    }
    std::string_view feature(std::uint16_t id) const;
    // The first POS id whose feature is exactly `feature`, or -1.
    int pos_id(std::string_view feature) const;

    // Calls f(Entry) for every word whose reading is exactly `reading`.
    template <typename F>
    void lookup(std::string_view reading, F&& f) const {
        std::uint32_t first = 0, count = 0;
        if (!find(reading, &first, &count)) return;
        for (std::uint32_t i = first; i < first + count; ++i) {
            Entry e;
            if (entry(i, &e)) f(e);
        }
    }
    std::vector<Entry> lookup(std::string_view reading) const;

private:
    Dictionary() = default;
    bool init(std::string* error);
    bool find(std::string_view reading, std::uint32_t* first, std::uint32_t* count) const;
    bool entry(std::uint32_t index, Entry* out) const;

    // Either a private mapping or an owned buffer.
    void* map_ = nullptr;
    std::size_t map_len_ = 0;
    std::string owned_;
    const unsigned char* data_ = nullptr;
    std::size_t size_ = 0;

    std::size_t dim_ = 0;
    std::uint16_t unk_id_ = 0;
    std::size_t reading_count_ = 0;
    std::size_t entry_count_ = 0;
    std::size_t bucket_mask_ = 0;
    std::size_t max_reading_bytes_ = 0;
    std::vector<std::string_view> features_;
    const std::uint16_t* meta_ = nullptr;
    const std::int16_t* matrix_ = nullptr;
    const std::uint32_t* buckets_ = nullptr;
    const std::uint32_t* readings_ = nullptr;
    const unsigned char* entries_ = nullptr;
    const char* strings_ = nullptr;
    std::size_t strings_len_ = 0;
};

}  // namespace lightim
