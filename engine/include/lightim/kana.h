// Kana and character-width conversions (F6-F10 and the like).
#pragma once

#include <string>
#include <string_view>

namespace lightim {

bool is_hiragana(char32_t c);
bool is_katakana(char32_t c);
// Hiragana, katakana or the prolonged sound mark.
bool is_kana(char32_t c);
bool is_kanji(char32_t c);

std::string hiragana_to_katakana(std::string_view s);
std::string katakana_to_hiragana(std::string_view s);
// Half-width katakana, with ASCII and full-width ASCII made half-width.
std::string to_halfwidth_katakana(std::string_view s);
std::string to_fullwidth_ascii(std::string_view s);
std::string to_halfwidth_ascii(std::string_view s);

}  // namespace lightim
