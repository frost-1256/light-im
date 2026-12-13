// Numbers read out in kana (さんぜんにひゃく) parsed into values, so the
// converter can offer 三千二百 and 3200 even when the dictionary has no
// entry for the whole reading. Ported from sweet-ime's number.rs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lightim {
namespace number {

struct Reading {
    std::size_t len;  // bytes of the reading
    std::uint64_t value;
};

// Every number reading at the start of `text` made of at least two parts
// (single words such as じゅう or まん are left to the dictionary), shortest
// first, one per length.
std::vector<Reading> parse_prefixes(std::string_view text);

// 三千二百, 十万, 一億二千万.
std::string to_kanji(std::uint64_t n);
// 10万, 1億2000万; empty below 10000 (where it equals the plain digits).
std::string to_arabic_big(std::uint64_t n);

// For a surface of one kanji digit (一..九) and a common counter (一人, 三階),
// the same with an Arabic digit (1人, 3階); otherwise empty.
std::string counter_variant(std::string_view surface);

}  // namespace number
}  // namespace lightim
