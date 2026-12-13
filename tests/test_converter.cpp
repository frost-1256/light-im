#include "dict_fixture.h"
#include "lightim/learning.h"
#include "lightim/romaji.h"
#include "lightim/typo.h"

#include <chrono>

using namespace lightim;

namespace {

std::string best(const Converter& c, const std::string& romaji) {
    return c.convert_best(romaji_to_hiragana(romaji)).surface();
}

}  // namespace

TEST(converter_tiny) {
    Converter c(tiny_dict());
    auto r = c.convert_best("きょうは");
    CHECK_EQ(r.surface(), std::string("今日は"));
    CHECK_EQ(r.segments.size(), std::size_t(1));
    auto all = c.convert("きょうは", 5);
    CHECK(all.size() >= 2);
    // Unknown text still converts (as itself).
    CHECK_EQ(c.convert_best("ぬ").surface(), std::string("ぬ"));
    CHECK_EQ(c.convert_best("abc").surface(), std::string("abc"));
}

TEST(converter_learning_tiny) {
    UserHistory h;
    Converter c(tiny_dict(), &h);
    CHECK_EQ(c.convert_best("かな").surface(), std::string("仮名"));
    c.learn("かな", "金");
    CHECK_EQ(c.convert_best("かな").surface(), std::string("金"));
    auto cands = c.segment_candidates("かな", 10);
    CHECK(!cands.empty() && cands[0] == "金");
}

DICT_TEST(converter_real_sentences) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    CHECK_EQ(best(c, "kyouhaiitenkidesune"), std::string("今日はいい天気ですね"));
    CHECK_EQ(best(c, "watashihagakuseidesu"), std::string("私は学生です"));
    CHECK_EQ(best(c, "kakuninshimasu"), std::string("確認します"));
    CHECK_EQ(best(c, "nihongonyuuryoku"), std::string("日本語入力"));
}

DICT_TEST(converter_real_segments) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    auto r = c.convert_best(romaji_to_hiragana("watashihagakkouniikimasu"));
    std::string segs;
    for (const auto& s : r.segments) segs += s.surface + "|";
    CHECK_EQ(segs, std::string("私は|学校に|行きます|"));
}

DICT_TEST(converter_real_boundaries) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    const std::string reading = "きょうはいいてんき";
    // Force きょう | は... : the first bunsetsu must be exactly きょう.
    auto r = c.convert_best(reading, {std::string("きょう").size()});
    CHECK(!r.segments.empty() && r.segments[0].reading == "きょう");
}

DICT_TEST(converter_real_candidates) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    auto cands = c.segment_candidates("きしゃ", 20);
    bool reporter = false, train = false, kana = false;
    for (const auto& s : cands) {
        reporter = reporter || s == "記者";
        train = train || s == "汽車";
        kana = kana || s == "きしゃ";
    }
    CHECK(reporter);
    CHECK(train);
    CHECK(kana);
}

DICT_TEST(typo_real_corrections) {
    const Dictionary* d = real_dict();
    if (!d) return;
    Converter c(*d);
    struct Case {
        const char* raw;
        const char* reading;
    } cases[] = {
        {"kakuynin", "かくにん"},            // stray letter
        {"kakuninnshimasu", "かくにんします"},  // fine as typed: nn is ん
        {"arigatpou", "ありがとう"},          // neighbour key inserted
    };
    for (const auto& k : cases) {
        const std::string kana = romaji_to_hiragana(k.raw);
        auto corr = typo::correct(c, k.raw, typo::has_unresolved_romaji(kana) ? 0 : typo::kKanaMargin,
                                  std::chrono::milliseconds(2000));
        const std::string got = corr ? corr->reading : kana;
        CHECK_EQ(got, std::string(k.reading));
    }
    // Correct input is left alone.
    auto none = typo::correct(c, "kyouhaiitenkidesune", typo::kKanaMargin, std::chrono::milliseconds(2000));
    CHECK(!none.has_value());
}
