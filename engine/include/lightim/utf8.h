// UTF-8 helpers shared by the engine.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lightim::utf8 {

// Length in bytes of the UTF-8 sequence that starts with `lead` (1 for an
// invalid lead byte, so that loops always advance).
inline std::size_t seq_len(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead >> 5) == 0x6) return 2;
    if ((lead >> 4) == 0xe) return 3;
    if ((lead >> 3) == 0x1e) return 4;
    return 1;
}

// Decodes the code point at `s[i]` and advances `i` past it. Invalid bytes
// decode as U+FFFD.
inline char32_t next(std::string_view s, std::size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t n = seq_len(c);
    if (i + n > s.size()) {
        ++i;
        return 0xfffd;
    }
    char32_t cp;
    switch (n) {
    case 1: cp = c; break;
    case 2: cp = c & 0x1f; break;
    case 3: cp = c & 0x0f; break;
    default: cp = c & 0x07; break;
    }
    for (std::size_t k = 1; k < n; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xc0) != 0x80) {
            ++i;
            return 0xfffd;
        }
        cp = (cp << 6) | (cc & 0x3f);
    }
    i += n;
    return cp;
}

inline void append(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}

inline std::string encode(char32_t cp) {
    std::string s;
    append(s, cp);
    return s;
}

inline std::u32string decode(std::string_view s) {
    std::u32string out;
    std::size_t i = 0;
    while (i < s.size()) out.push_back(next(s, i));
    return out;
}

inline std::string encode(std::u32string_view s) {
    std::string out;
    for (char32_t c : s) append(out, c);
    return out;
}

// Byte offsets of every character boundary in `s`, including 0 and s.size().
inline std::vector<std::size_t> boundaries(std::string_view s) {
    std::vector<std::size_t> out;
    std::size_t i = 0;
    out.push_back(0);
    while (i < s.size()) {
        next(s, i);
        out.push_back(i);
    }
    return out;
}

inline std::size_t count(std::string_view s) {
    std::size_t n = 0, i = 0;
    while (i < s.size()) {
        next(s, i);
        ++n;
    }
    return n;
}

// Removes the last character of `s`; returns false when it was empty.
inline bool pop_back(std::string& s) {
    if (s.empty()) return false;
    std::size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80) --i;
    s.erase(i);
    return true;
}

}  // namespace lightim::utf8
