// Keystroke typo correction, ported from sweet-ime's typo.rs.
//
// Variants of the typed romaji within one edit (a dropped, extra, swapped or
// neighbouring key) are converted and compared with what was typed. A
// variant wins when its conversion is more natural than the original's by
// more than a per-edit penalty plus a margin.
#pragma once

#include "lightim/converter.h"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lightim {

struct Correction {
    std::string raw;      // corrected keystrokes
    std::string reading;  // their hiragana
    std::string surface;  // best conversion of the reading
    std::int64_t gain = 0;
};

namespace typo {

// Lattice cost charged for one edit.
constexpr std::int32_t kEditPenalty = 2500;
// Margin the session asks of a correction of fully valid kana.
constexpr std::int32_t kKanaMargin = 3200;
// Fewest keys before valid kana is corrected at all.
constexpr std::size_t kMinKanaKeys = 8;

bool has_unresolved_romaji(std::string_view reading);
// んお (from nn before o) or っ before a voiced, nasal or liquid kana.
bool has_unnatural_kana(std::string_view kana);

// Romaji strings one edit away from `raw`, with their hiragana (one per
// distinct reading). Mostly for tests and tuning.
std::vector<std::pair<std::string, std::string>> variants(std::string_view raw, std::size_t window = 16);

// The best correction of `raw` if it beats the typed text by more than the
// edit's penalty plus `margin`. Stops after `budget`.
std::optional<Correction> correct(const Converter& conv, std::string_view raw, std::int32_t margin,
                                  std::chrono::milliseconds budget = std::chrono::milliseconds(60));

}  // namespace typo
}  // namespace lightim
