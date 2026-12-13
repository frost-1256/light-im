#include "dict_fixture.h"
#include "lightim/learning.h"
#include "lightim/session.h"
#include "lightim/utf8.h"

using namespace lightim;

namespace {

void type(Session& s, const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) s.process(Key::character(utf8::next(text, i)));
}

void press(Session& s, KeyCode code, bool shift = false) { s.process(Key::of(code, shift)); }

}  // namespace

TEST(session_empty_passes_keys) {
    Converter c(tiny_dict());
    Session s(c);
    CHECK(!s.process(Key::of(KeyCode::Enter)));
    CHECK(!s.process(Key::of(KeyCode::Space)));
    CHECK(!s.process(Key::of(KeyCode::Backspace)));
    CHECK(s.empty());
}

TEST(session_compose_and_commit_kana) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kyouh");
    CHECK_EQ(s.preedit().text, std::string("きょうh"));
    type(s, "a");
    press(s, KeyCode::Enter);
    CHECK_EQ(s.take_commit(), std::string("きょうは"));
    CHECK(s.empty());
}

TEST(session_backspace_and_escape) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::Backspace);
    CHECK_EQ(s.preedit().text, std::string("か"));
    press(s, KeyCode::Backspace);
    CHECK(s.empty());
    type(s, "kana");
    press(s, KeyCode::Escape);
    CHECK(s.empty());
    CHECK_EQ(s.take_commit(), std::string());
}

TEST(session_cursor_editing) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::Left);
    type(s, "ki");
    CHECK_EQ(s.preedit().text, std::string("かきな"));
    press(s, KeyCode::End);
    press(s, KeyCode::Enter);
    CHECK_EQ(s.take_commit(), std::string("かきな"));
}

TEST(session_convert_cycle_and_commit) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::Space);
    CHECK(s.converting());
    CHECK_EQ(s.preedit().text, std::string("仮名"));
    CHECK(!s.candidates().visible);
    press(s, KeyCode::Space);  // opens the window on the next candidate
    auto cl = s.candidates();
    CHECK(cl.visible);
    CHECK_EQ(cl.selected, std::size_t(1));
    CHECK(cl.items.size() >= 3);
    press(s, KeyCode::Up);
    CHECK_EQ(s.preedit().text, std::string("仮名"));
    press(s, KeyCode::Escape);  // closes the window
    CHECK(s.converting());
    press(s, KeyCode::Escape);  // back to kana
    CHECK(!s.converting());
    CHECK_EQ(s.preedit().text, std::string("かな"));
    press(s, KeyCode::Space);
    press(s, KeyCode::Enter);
    CHECK_EQ(s.take_commit(), std::string("仮名"));
}

TEST(session_digit_selects_and_learns) {
    UserHistory h;
    Converter c(tiny_dict(), &h);
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::Space);
    press(s, KeyCode::Space);
    auto cl = s.candidates();
    std::size_t at = 0;
    for (std::size_t k = 0; k < cl.items.size(); ++k)
        if (cl.items[k] == "金") at = k;
    CHECK(at > 0);
    s.process(Key::character(static_cast<char32_t>(U'1' + at)));
    CHECK_EQ(s.take_commit(), std::string("金"));
    CHECK(s.empty());
    // Learned: comes first next time.
    type(s, "kana");
    press(s, KeyCode::Space);
    CHECK_EQ(s.preedit().text, std::string("金"));
}

TEST(session_typing_after_conversion_commits) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::Space);
    type(s, "ha");
    CHECK_EQ(s.take_commit(), std::string("仮名"));
    CHECK_EQ(s.preedit().text, std::string("は"));
}

TEST(session_transliteration) {
    Converter c(tiny_dict());
    Session s(c);
    type(s, "kana");
    press(s, KeyCode::F7);
    CHECK_EQ(s.preedit().text, std::string("カナ"));
    press(s, KeyCode::F10);
    CHECK_EQ(s.preedit().text, std::string("kana"));
    press(s, KeyCode::F9);
    CHECK_EQ(s.preedit().text, std::string("ｋａｎａ"));
    press(s, KeyCode::F8);
    CHECK_EQ(s.preedit().text, std::string("ｶﾅ"));
    press(s, KeyCode::Enter);
    CHECK_EQ(s.take_commit(), std::string("ｶﾅ"));
}

DICT_TEST(session_real_bunsetsu) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    Session s(c);
    type(s, "watashihagakkouniikimasu");
    press(s, KeyCode::Space);
    auto p = s.preedit();
    CHECK_EQ(p.text, std::string("私は学校に行きます"));
    CHECK_EQ(p.spans.size(), std::size_t(3));
    // Move to the second bunsetsu and shrink it to がっこう.
    press(s, KeyCode::Right);
    press(s, KeyCode::Left, true);
    p = s.preedit();
    CHECK(p.spans.size() >= 3);
    if (p.spans.size() >= 2) {
        CHECK(p.spans[1].focused);
        CHECK_EQ(p.text.substr(p.spans[1].start, p.spans[1].end - p.spans[1].start), std::string("学校"));
    }
    press(s, KeyCode::Enter);
    CHECK_EQ(s.take_commit(), std::string("私は学校に行きます"));
}

DICT_TEST(session_real_typo) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    SessionOptions o;
    o.typo_budget = std::chrono::milliseconds(2000);
    Session s(c, o);
    type(s, "kakuynin");
    press(s, KeyCode::Space);
    CHECK_EQ(s.preedit().text, std::string("確認"));
    // Escape and Space again converts as typed.
    press(s, KeyCode::Escape);
    CHECK_EQ(s.preedit().text, std::string("かくyにん"));
    press(s, KeyCode::Space);
    CHECK(s.preedit().text != std::string("確認"));
    press(s, KeyCode::Escape);
    press(s, KeyCode::Escape);
    CHECK(s.empty());
}
