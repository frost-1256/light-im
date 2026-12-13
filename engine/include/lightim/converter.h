// Kana-kanji conversion: a word lattice over the reading, Viterbi for the
// best path, A* for the N best, and bunsetsu segmentation by part of speech.
#pragma once

#include "lightim/dictionary.h"
#include "lightim/learning.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lightim {

struct Word {
    std::string reading;
    std::string surface;
    std::uint16_t lid = 0;
    std::uint16_t rid = 0;
    bool learned = false;
};

struct Segment {
    std::string reading;
    std::string surface;
    std::vector<Word> words;
};

struct Conversion {
    std::vector<Segment> segments;
    std::int32_t cost = 0;

    std::string surface() const;
    std::string reading() const;
};

class Converter {
public:
    // Cost of a single kana with no dictionary word; keeps the lattice connected.
    static constexpr std::int32_t kUnknownCharCost = 12000;
    // Cost of a run of non-kana characters (letters, digits) kept as typed.
    static constexpr std::int32_t kUnknownRunCost = 4000;

    explicit Converter(const Dictionary& dict, UserHistory* history = nullptr);

    const Dictionary& dictionary() const { return dict_; }
    UserHistory* history() const { return history_; }
    void set_learning(bool on) { learning_ = on; }
    bool learning() const { return learning_ && history_ != nullptr; }

    // Up to `n` conversions of `reading`, best first, with distinct surfaces.
    // `boundaries` are byte offsets that no word may cross and where a
    // bunsetsu must start; bunsetsu up to the last boundary are kept as the
    // boundaries give them.
    std::vector<Conversion> convert(std::string_view reading, std::size_t n,
                                    const std::vector<std::size_t>& boundaries = {}) const;
    // The best conversion (empty segments for an empty reading).
    Conversion convert_best(std::string_view reading, const std::vector<std::size_t>& boundaries = {}) const;

    // Candidate surfaces for one bunsetsu reading, best first. Includes the
    // reading itself and its katakana.
    std::vector<std::string> segment_candidates(std::string_view reading, std::size_t n) const;

    // Cost of the best path (lower is more natural); INT32_MAX when the
    // reading is empty.
    std::int32_t path_cost(std::string_view reading) const;
    // Byte spans of `reading` on the best path whose step (connection + word
    // cost) is at least `min_step_cost`: likely typo damage.
    std::vector<std::pair<std::size_t, std::size_t>> suspicious_spans(std::string_view reading,
                                                                     std::int32_t min_step_cost) const;

    // Remembers that `surface` was chosen for `reading`.
    void learn(std::string_view reading, std::string_view surface);

    // Bunsetsu from words (used by convert; exposed for tests).
    std::vector<Segment> segment(std::vector<Word> words, const std::vector<std::size_t>& boundaries) const;

private:
    struct Node;
    struct Lattice;
    void build(Lattice& lat, std::string_view text, const std::vector<std::size_t>& boundaries) const;
    void viterbi(Lattice& lat) const;
    std::vector<std::uint32_t> best_path(const Lattice& lat) const;
    template <typename F>
    void for_each_nbest(const Lattice& lat, std::size_t max_paths, F&& f) const;
    std::vector<Word> to_words(const Lattice& lat, const std::vector<std::uint32_t>& path) const;

public:
    // POS ids and words looked up once for the cost adjustments (converter.cpp).
    struct Tables;

private:
    const Dictionary& dict_;
    UserHistory* history_;
    std::shared_ptr<const Tables> tables_;
    bool learning_ = true;
};

}  // namespace lightim
