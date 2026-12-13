#include "lightim/kana.h"

#include "lightim/utf8.h"

#include <unordered_map>

namespace lightim {

bool is_hiragana(char32_t c) { return c >= 0x3041 && c <= 0x309f; }
bool is_katakana(char32_t c) { return (c >= 0x30a1 && c <= 0x30ff) || (c >= 0xff66 && c <= 0xff9f); }
bool is_kana(char32_t c) { return is_hiragana(c) || is_katakana(c) || c == U'ー'; }
bool is_kanji(char32_t c) {
    return (c >= 0x4e00 && c <= 0x9fff) || (c >= 0x3400 && c <= 0x4dbf) || c == U'々' ||
           (c >= 0xf900 && c <= 0xfaff) || (c >= 0x20000 && c <= 0x2ffff);
}

std::string hiragana_to_katakana(std::string_view s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (c >= 0x3041 && c <= 0x3096) c += 0x60;
        else if (c == U'ゝ' || c == U'ゞ') c += 0x60;
        utf8::append(out, c);
    }
    return out;
}

std::string katakana_to_hiragana(std::string_view s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (c >= 0x30a1 && c <= 0x30f6) c -= 0x60;
        else if (c == U'ヽ' || c == U'ヾ') c -= 0x60;
        utf8::append(out, c);
    }
    return out;
}

namespace {

const std::unordered_map<char32_t, const char*>& halfwidth_kana() {
    static const std::unordered_map<char32_t, const char*> m = [] {
        std::unordered_map<char32_t, const char*> t;
        const char* full =
            "ァアィイゥウェエォオカガキギクグケゲコゴサザシジスズセゼソゾタダチヂッツヅテデトドナニヌネノ"
            "ハバパヒビピフブプヘベペホボポマミムメモャヤュユョヨラリルレロヮワヰヱヲンヴヵヶ";
        const char* half[] = {
            "ｧ", "ｱ", "ｨ", "ｲ", "ｩ", "ｳ", "ｪ", "ｴ", "ｫ", "ｵ", "ｶ", "ｶﾞ", "ｷ", "ｷﾞ", "ｸ", "ｸﾞ",
            "ｹ", "ｹﾞ", "ｺ", "ｺﾞ", "ｻ", "ｻﾞ", "ｼ", "ｼﾞ", "ｽ", "ｽﾞ", "ｾ", "ｾﾞ", "ｿ", "ｿﾞ", "ﾀ", "ﾀﾞ",
            "ﾁ", "ﾁﾞ", "ｯ", "ﾂ", "ﾂﾞ", "ﾃ", "ﾃﾞ", "ﾄ", "ﾄﾞ", "ﾅ", "ﾆ", "ﾇ", "ﾈ", "ﾉ", "ﾊ", "ﾊﾞ",
            "ﾊﾟ", "ﾋ", "ﾋﾞ", "ﾋﾟ", "ﾌ", "ﾌﾞ", "ﾌﾟ", "ﾍ", "ﾍﾞ", "ﾍﾟ", "ﾎ", "ﾎﾞ", "ﾎﾟ", "ﾏ", "ﾐ", "ﾑ",
            "ﾒ", "ﾓ", "ｬ", "ﾔ", "ｭ", "ﾕ", "ｮ", "ﾖ", "ﾗ", "ﾘ", "ﾙ", "ﾚ", "ﾛ", "ﾜ", "ﾜ", "ｲ",
            "ｴ", "ｦ", "ﾝ", "ｳﾞ", "ｶ", "ｹ"};
        std::u32string f = utf8::decode(full);
        for (std::size_t k = 0; k < f.size() && k < sizeof(half) / sizeof(half[0]); ++k) t[f[k]] = half[k];
        t[U'ー'] = "ｰ";
        t[U'。'] = "｡";
        t[U'「'] = "｢";
        t[U'」'] = "｣";
        t[U'、'] = "､";
        t[U'・'] = "･";
        return t;
    }();
    return m;
}

}  // namespace

std::string to_halfwidth_katakana(std::string_view s) {
    std::string kata = hiragana_to_katakana(to_halfwidth_ascii(s));
    std::string out;
    std::size_t i = 0;
    const auto& m = halfwidth_kana();
    while (i < kata.size()) {
        char32_t c = utf8::next(kata, i);
        auto it = m.find(c);
        if (it != m.end()) out += it->second;
        else utf8::append(out, c);
    }
    return out;
}

std::string to_fullwidth_ascii(std::string_view s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (c == U' ') c = 0x3000;
        else if (c > 0x20 && c < 0x7f) c += 0xfee0;
        utf8::append(out, c);
    }
    return out;
}

std::string to_halfwidth_ascii(std::string_view s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (c == 0x3000) c = U' ';
        else if (c > 0xff00 && c < 0xff5f) c -= 0xfee0;
        utf8::append(out, c);
    }
    return out;
}

}  // namespace lightim
