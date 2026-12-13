#include "lightim/learning.h"
#include "test.h"

#include <cstdio>
#include <fstream>
#include <unistd.h>

using namespace lightim;

TEST(learning_save_load) {
    char tmpl[] = "/tmp/lightim-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    CHECK(dir != nullptr);
    if (!dir) return;
    const std::string path = std::string(dir) + "/history.tsv";
    {
        UserHistory h;
        CHECK(h.load(path));  // missing file is fine
        h.learn("きしゃ", "記者", 1, 1);
        h.learn("きしゃ", "汽車", 1, 1);
        h.learn("きしゃ", "記者", 1, 1);
        CHECK(h.dirty());
        CHECK(h.save());
    }
    UserHistory h;
    CHECK(h.load(path));
    auto l = h.lookup("きしゃ");
    CHECK_EQ(l.size(), std::size_t(2));
    std::uint32_t count = 0;
    for (const auto& e : l)
        if (e.surface == "記者") count = e.count;
    CHECK_EQ(count, std::uint32_t(2));
    h.forget("きしゃ", "汽車");
    CHECK_EQ(h.lookup("きしゃ").size(), std::size_t(1));
    int prefixes = 0;
    h.common_prefix("きしゃのかいけん", [&](std::size_t, const Learned&) { ++prefixes; });
    CHECK_EQ(prefixes, 1);
    std::remove(path.c_str());
    rmdir(dir);
}

TEST(learning_bad_lines_are_skipped) {
    char tmpl[] = "/tmp/lightim-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) return;
    const std::string path = std::string(dir) + "/history.tsv";
    {
        std::ofstream f(path);
        f << "garbage\nかな\t仮名\t1\t1\t3\t100\n\t\t\n";
    }
    UserHistory h;
    CHECK(h.load(path));
    CHECK_EQ(h.size(), std::size_t(1));
    std::remove(path.c_str());
    rmdir(dir);
}

TEST(learning_unreadable_history_is_not_overwritten) {
    char tmpl[] = "/tmp/lightim-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) return;
    // A directory opens but cannot be read.
    UserHistory h;
    CHECK(!h.load(dir));
    h.learn("かな", "仮名", 1, 1);
    CHECK(!h.save());
    rmdir(dir);
}
