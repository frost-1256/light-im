// Collocation rules for common homophones: a dictionary word gets a lower
// cost when the reading around it makes the intended word clear (雨が|降る,
// 写真を|撮る, 髪|を切る). Ported from sweet-ime's context_bonus.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace lightim {
namespace context_rules {

struct Rule;

// Rules whose reading may start at the start of `rest` (the reading from a
// lattice position to its end). Cheap; call once per position.
void candidates(std::string_view rest, std::vector<const Rule*>* out);

// The bonus (cost reduction) for the word `surface` read as `reading`, with
// `before` and `after` the reading on either side, among `rules` from
// candidates(); 0 when none applies. The first matching rule wins.
std::int32_t bonus(const std::vector<const Rule*>& rules, std::string_view before, std::string_view reading,
                   std::string_view after, std::string_view surface);

}  // namespace context_rules
}  // namespace lightim
