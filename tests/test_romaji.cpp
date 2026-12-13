#include "lightim/romaji.h"
#include "test.h"

using lightim::Composer;
using lightim::romaji_to_hiragana;

TEST(romaji_basic) {
    CHECK_EQ(romaji_to_hiragana("konnnichiha"), std::string("こんにちは"));
    CHECK_EQ(romaji_to_hiragana("kyouhaiitenkidesu"), std::string("きょうはいいてんきです"));
    CHECK_EQ(romaji_to_hiragana("shinbun"), std::string("しんぶん"));
    CHECK_EQ(romaji_to_hiragana("kitte"), std::string("きって"));
    CHECK_EQ(romaji_to_hiragana("tsukue"), std::string("つくえ"));
    CHECK_EQ(romaji_to_hiragana("xtu"), std::string("っ"));
    CHECK_EQ(romaji_to_hiragana("ltu"), std::string("っ"));
    CHECK_EQ(romaji_to_hiragana("fa"), std::string("ふぁ"));
    CHECK_EQ(romaji_to_hiragana("kon'ya"), std::string("こんや"));
    CHECK_EQ(romaji_to_hiragana("nn"), std::string("ん"));
    // "nn" is ん, as in sweet-ime and Mozc: konnichiha reads こんいちは.
    CHECK_EQ(romaji_to_hiragana("konnichiha"), std::string("こんいちは"));
    CHECK_EQ(romaji_to_hiragana("-"), std::string("ー"));
}

TEST(romaji_trailing_n_and_unknown) {
    CHECK_EQ(romaji_to_hiragana("hon"), std::string("ほん"));
    CHECK_EQ(romaji_to_hiragana("kakuynin"), std::string("かくyにん"));
    CHECK_EQ(romaji_to_hiragana("q"), std::string("q"));
}

TEST(romaji_numbers) {
    CHECK_EQ(romaji_to_hiragana("5.5"), std::string("5.5"));
    CHECK_EQ(romaji_to_hiragana("10:30"), std::string("10:30"));
    CHECK_EQ(romaji_to_hiragana("1,000"), std::string("1,000"));
    CHECK_EQ(romaji_to_hiragana("owari."), std::string("おわり。"));
}

TEST(composer_pending) {
    Composer c;
    c.push(U'k');
    CHECK_EQ(c.kana(), std::string());
    CHECK_EQ(c.preedit(), std::string("k"));
    c.push(U'a');
    CHECK_EQ(c.kana(), std::string("か"));
    c.push(U'n');
    CHECK_EQ(c.preedit(), std::string("かn"));
    c.flush();
    CHECK_EQ(c.kana(), std::string("かん"));
    CHECK(c.backspace());
    CHECK_EQ(c.preedit(), std::string("か"));
}

TEST(composer_uppercase_is_lowered) {
    Composer c;
    c.push("KA");
    CHECK_EQ(c.kana(), std::string("か"));
}
