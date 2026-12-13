#include "lightim/kana.h"
#include "test.h"

using namespace lightim;

TEST(kana_conversions) {
    CHECK_EQ(hiragana_to_katakana("きょうは"), std::string("キョウハ"));
    CHECK_EQ(katakana_to_hiragana("キョウハー"), std::string("きょうはー"));
    CHECK_EQ(to_halfwidth_katakana("がっこう"), std::string("ｶﾞｯｺｳ"));
    CHECK_EQ(to_halfwidth_katakana("パーティー"), std::string("ﾊﾟｰﾃｨｰ"));
    CHECK_EQ(to_fullwidth_ascii("abc1"), std::string("ａｂｃ１"));
    CHECK_EQ(to_halfwidth_ascii("ａｂｃ１"), std::string("abc1"));
}

TEST(kana_classes) {
    CHECK(is_hiragana(U'あ'));
    CHECK(!is_hiragana(U'ア'));
    CHECK(is_katakana(U'ア'));
    CHECK(is_kana(U'ー'));
    CHECK(is_kanji(U'漢'));
    CHECK(!is_kanji(U'あ'));
}

TEST(halfwidth_covers_all_kana) {
    // Every hiragana from ぁ to ゔ has a half-width form (ゎ ゐ ゑ fall back).
    for (char32_t c = U'ぁ'; c <= U'ゔ'; ++c) {
        if (c == U'ゎ' || c == U'ゐ' || c == U'ゑ') continue;
        std::string s;
        // encode
        if (c < 0x10000) {
            s.push_back(static_cast<char>(0xE0 | (c >> 12)));
            s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        std::string half = to_halfwidth_katakana(s);
        CHECK(half != s);
    }
}
