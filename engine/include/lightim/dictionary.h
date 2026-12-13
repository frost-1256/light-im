// System dictionary: readings -> words (POS ids, cost, surface) and the
// connection cost matrix between POS ids.
//
// The file is mapped read-only and used in place; nothing is copied to the
// heap except the list of POS feature strings. It is laid out so that a
// conversion touches few pages (see docs/LIGHTWEIGHT.md):
//   header      (kHeaderSize bytes, see dictionary.cpp)
//   features    '\n'-separated id.def feature strings
//   meta        u16[dim]  POS class and flags (see PosMeta)
//   charset     u32[]     reading characters that get a one-byte code
//   pairs       {u16 lid, u16 rid}[]  POS pairs, most used first
//   matrix      connection costs, each row stored as its most common value
//               plus a bitmap of the other cells and their values
//   blocks      {u8 head[8], u32 key_off, u32 entry_off}[]  every 32nd key
//   keys        coded readings, sorted and front-coded in blocks of 32
//   entries     per reading: POS pair, cost (delta coded) and surface, where
//               the surface is "same as the reading", "its katakana" or a
//               stem followed by the reading's last characters
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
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

// A word passed to lookup()'s callback. `surface` is valid only during the
// call; copy it to keep it.
struct Entry {
    std::uint16_t lid;
    std::uint16_t rid;
    std::int16_t cost;
    std::string_view surface;
};

// A word returned by value.
struct WordEntry {
    std::uint16_t lid;
    std::uint16_t rid;
    std::int16_t cost;
    std::string surface;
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
        // A small cache in front of the compressed matrix, as Mozc's
        // connector has: the lattice asks for the same pairs again and
        // again, and a hit costs one load instead of four.
        const std::uint32_t key = (static_cast<std::uint32_t>(rid) << 16) | lid;
        auto& slot = cache_[(key * 2654435761u) >> (32 - kCacheBits)];
        const std::uint64_t v = slot.load(std::memory_order_relaxed);
        if ((v >> 32) == key + 1u) return static_cast<std::int16_t>(static_cast<std::uint16_t>(v));
        return connection_miss(slot, key, rid, lid);
    }
    std::uint16_t meta(std::uint16_t id) const { return id < dim_ ? meta_[id] : 0; }
    PosClass pos_class(std::uint16_t id) const {
        return static_cast<PosClass>(meta(id) & PosMeta::kClassMask);
    }
    std::string_view feature(std::uint16_t id) const;
    // The first POS id whose feature is exactly `feature`, or -1.
    int pos_id(std::string_view feature) const;

    // Calls f(Entry) for every word whose reading is exactly `reading`,
    // cheapest first.
    template <typename F>
    void lookup(std::string_view reading, F&& f) const {
        using Fn = typename std::remove_reference<F>::type;
        for_each(reading, [](void* ctx, const Entry& e) { (*static_cast<Fn*>(ctx))(e); },
                 const_cast<void*>(static_cast<const void*>(&f)));
    }
    std::vector<WordEntry> lookup(std::string_view reading) const;

private:
    Dictionary();
    bool init(std::string* error);
    int connection_miss(std::atomic<std::uint64_t>& slot, std::uint32_t key, std::uint16_t rid,
                        std::uint16_t lid) const;
    int matrix_cost(std::uint16_t rid, std::uint16_t lid) const {
        const std::size_t w = static_cast<std::size_t>(rid) * words_per_row_ + (lid >> 6);
        const std::uint64_t bits = mat_bits_[w];
        if (!((bits >> (lid & 63)) & 1)) return mat_mode_[rid];
        const std::uint64_t below = bits & ((std::uint64_t(1) << (lid & 63)) - 1);
        return mat_values_[mat_row_[rid] + mat_rank_[w] + popcount64(below)];
    }
    void for_each(std::string_view reading, void (*cb)(void*, const Entry&), void* ctx) const;
    // Codes `reading` as the keys are coded, at out[*len], and moves *len
    // on. `out` has room for 1.5 times the reading.
    void encode(std::string_view reading, unsigned char* out, std::size_t* len) const;
    // Finds the coded key; *dead is set when no key starts with it. With
    // `resume`, the key is >= the last one looked up on this thread and the
    // scan carries on from where that one stopped.
    bool find(const unsigned char* key, std::size_t len, bool resume, const unsigned char** entries,
              std::uint32_t* count, bool* dead) const;
    // Without -mpopcnt, __builtin_popcountll is a libgcc call; this is
    // faster on every x86-64 and needs no CPU feature.
    static int popcount64(std::uint64_t v) {
        v = v - ((v >> 1) & 0x5555555555555555ULL);
        v = (v & 0x3333333333333333ULL) + ((v >> 2) & 0x3333333333333333ULL);
        v = (v + (v >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
        return static_cast<int>((v * 0x0101010101010101ULL) >> 56);
    }

    // Either a private mapping or an owned buffer.
    void* map_ = nullptr;
    std::size_t map_len_ = 0;
    std::string owned_;
    const unsigned char* data_ = nullptr;
    std::size_t size_ = 0;
    std::uint64_t serial_ = 0;  // tells dictionaries apart in the lookup memo

    std::size_t dim_ = 0;
    std::uint16_t unk_id_ = 0;
    std::size_t key_count_ = 0;
    std::size_t entry_count_ = 0;
    std::size_t max_reading_bytes_ = 0;
    std::vector<std::string_view> features_;
    const std::uint16_t* meta_ = nullptr;
    const std::uint32_t* charset_ = nullptr;
    std::size_t charset_count_ = 0;
    unsigned char kana_code_[256] = {0};  // codes of U+3000..U+30FF, 0 if none
    const std::uint16_t* pairs_ = nullptr;
    std::size_t pair_count_ = 0;
    std::size_t words_per_row_ = 0;
    const std::uint32_t* mat_row_ = nullptr;
    const std::int16_t* mat_mode_ = nullptr;
    const std::uint64_t* mat_bits_ = nullptr;
    const std::uint16_t* mat_rank_ = nullptr;
    const std::int16_t* mat_values_ = nullptr;
    static constexpr int kCacheBits = 14;  // 16384 slots, 128 KiB
    std::unique_ptr<std::atomic<std::uint64_t>[]> cache_;
    const unsigned char* blocks_ = nullptr;
    std::size_t block_count_ = 0;
    const unsigned char* keys_ = nullptr;
    std::size_t keys_len_ = 0;
    const unsigned char* entries_ = nullptr;
    std::size_t entries_len_ = 0;
};

}  // namespace lightim
