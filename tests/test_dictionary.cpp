#include "lightim/dictionary.h"
#include "test.h"

using namespace lightim;

namespace {

std::unique_ptr<Dictionary> tiny() {
    std::vector<std::string> features = {"BOS/EOS,*,*,*,*,*,*", "名詞,一般,*,*,*,*,*",
                                         "助詞,係助詞,*,*,*,*,は"};
    std::vector<std::int16_t> matrix(9, 0);
    matrix[1 * 3 + 2] = -100;  // noun -> particle is cheap
    std::vector<SourceEntry> entries = {
        {"きょう", "今日", 1, 1, 3000}, {"きょう", "京", 1, 1, 5000}, {"は", "は", 2, 2, 100},
        {"きょう", "今日", 1, 1, 3500},  // duplicate (same reading/surface/POS) keeps the cheaper
    };
    std::string error;
    auto d = Dictionary::from_bytes(Dictionary::build_bytes(entries, features, matrix), &error);
    CHECK(d != nullptr);
    return d;
}

}  // namespace

TEST(dictionary_roundtrip) {
    auto d = tiny();
    if (!d) return;
    CHECK_EQ(d->pos_count(), std::size_t(3));
    CHECK_EQ(d->entry_count(), std::size_t(3));
    auto e = d->lookup("きょう");
    CHECK_EQ(e.size(), std::size_t(2));
    if (e.size() == 2) {
        CHECK_EQ(std::string(e[0].surface), std::string("今日"));
        CHECK_EQ(int(e[0].cost), 3000);
        CHECK_EQ(std::string(e[1].surface), std::string("京"));
    }
    CHECK(d->lookup("きょ").empty());
    CHECK_EQ(d->connection(1, 2), -100);
    CHECK_EQ(d->pos_id("名詞,一般,*,*,*,*,*"), 1);
    CHECK_EQ(int(d->unknown_id()), 1);
}

TEST(dictionary_rejects_garbage) {
    std::string error;
    CHECK(Dictionary::from_bytes("not a dictionary", &error) == nullptr);
    CHECK(!error.empty());
}

DICT_TEST(real_dictionary_opens) {
    std::string error;
    auto d = Dictionary::open(lightim_test::dict_path(), &error);
    CHECK(d != nullptr);
    if (!d) return;
    CHECK(d->entry_count() > 1000000);
    bool found = false;
    d->lookup("かくにん", [&](const Entry& e) { found = found || e.surface == "確認"; });
    CHECK(found);
}
