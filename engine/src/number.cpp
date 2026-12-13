#include "lightim/number.h"

#include <algorithm>

namespace lightim {
namespace number {
namespace {

enum class Kind { Digit, CounterDigit, Unit, Big };

struct Token {
    const char* kana;
    Kind kind;
    std::uint64_t v;
    bool sokuon;                      // いっ, じゅっ: a unit must follow, or the number ends
    const char* const* counters;      // CounterDigit: the counters it may precede
};

// よ (4) and く (9) are digits only right before a counter read that way.
const char* const kYoCounters[] = {"ねん", "にん", "じ",   "かげつ", "かい",       "まい",   "ほん",
                                   "ばん", "だい", "わり", "とう",   "ひき",       "けん",   "さつ",
                                   "せいき", "しゅうかん", "かこく", "ちょうめ", "めい", nullptr};
const char* const kKuCounters[] = {"にち", "がつ", "じ",   "にん",   "まい", "ほん",     "かい", "ばん", "だい",
                                   "わり", "とう", "ひき", "けん",   "さつ", "せいき", "ちょうめ", "めい", nullptr};

const Token kTokens[] = {
    {"いち", Kind::Digit, 1, false, nullptr},     {"いっ", Kind::Digit, 1, true, nullptr},
    {"に", Kind::Digit, 2, false, nullptr},       {"さん", Kind::Digit, 3, false, nullptr},
    {"よん", Kind::Digit, 4, false, nullptr},     {"よ", Kind::CounterDigit, 4, false, kYoCounters},
    {"ご", Kind::Digit, 5, false, nullptr},       {"ろく", Kind::Digit, 6, false, nullptr},
    {"ろっ", Kind::Digit, 6, true, nullptr},      {"なな", Kind::Digit, 7, false, nullptr},
    {"しち", Kind::Digit, 7, false, nullptr},     {"はち", Kind::Digit, 8, false, nullptr},
    {"はっ", Kind::Digit, 8, true, nullptr},      {"きゅう", Kind::Digit, 9, false, nullptr},
    {"く", Kind::CounterDigit, 9, false, kKuCounters},
    {"じゅう", Kind::Unit, 10, false, nullptr},   {"じゅっ", Kind::Unit, 10, true, nullptr},
    {"じっ", Kind::Unit, 10, true, nullptr},      {"ひゃく", Kind::Unit, 100, false, nullptr},
    {"びゃく", Kind::Unit, 100, false, nullptr},  {"ぴゃく", Kind::Unit, 100, false, nullptr},
    {"ひゃっ", Kind::Unit, 100, true, nullptr},   {"ぴゃっ", Kind::Unit, 100, true, nullptr},
    {"せん", Kind::Unit, 1000, false, nullptr},   {"ぜん", Kind::Unit, 1000, false, nullptr},
    {"まん", Kind::Big, 10000, false, nullptr},   {"おく", Kind::Big, 100000000, false, nullptr},
    {"ちょう", Kind::Big, 1000000000000ULL, false, nullptr},
};

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
bool ends_with(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

// Sound changes: さんびゃく, ろっぴゃく, さんぜん; the plain forms elsewhere.
bool unit_follows(const char* prev, std::string_view unit) {
    std::string_view p = prev ? prev : "";
    if (unit == "びゃく") return p == "さん";
    if (unit == "ぴゃく" || unit == "ぴゃっ") return p == "ろっ" || p == "はっ";
    if (unit == "ぜん") return p == "さん";
    if (unit == "ひゃく" || unit == "ひゃっ") return !(p == "さん" || p == "ろっ" || p == "はっ");
    if (unit == "せん") return p != "さん";
    return true;
}

struct State {
    std::uint64_t total = 0;   // completed 万/億/兆 groups
    std::uint64_t group = 0;   // the current group below 万
    std::uint64_t digit = 0;   // pending digit waiting for a unit
    bool has_digit = false;
    std::uint64_t last_unit = 0;
    std::uint64_t last_big = 0;
    int parts = 0;
    const char* prev = nullptr;
    bool closed = false;
};

bool prev_is_sokuon(const char* prev) { return prev && ends_with(prev, "っ"); }

void walk(std::string_view text, std::size_t pos, State& st, std::vector<Reading>& out) {
    if (st.parts >= 2) {
        std::uint64_t value = st.total + st.group + (st.has_digit ? st.digit : 0);
        if (value > 0) out.push_back({pos, value});
    }
    if (st.closed || st.parts >= 12) return;
    std::string_view rest = text.substr(pos);
    for (const Token& t : kTokens) {
        std::string_view kana = t.kana;
        if (!starts_with(rest, kana)) continue;
        const State saved = st;
        bool ok = false;
        switch (t.kind) {
        case Kind::Digit:
            if (!st.has_digit) {
                st.digit = t.v;
                st.has_digit = true;
                ok = true;
            }
            break;
        case Kind::CounterDigit: {
            std::string_view after = rest.substr(kana.size());
            bool counter = false;
            for (const char* const* c = t.counters; *c; ++c)
                if (starts_with(after, *c)) counter = true;
            if (!st.has_digit && st.parts > 0 && counter) {
                st.digit = t.v;
                st.has_digit = true;
                st.closed = true;
                ok = true;
            }
            break;
        }
        case Kind::Unit:
            ok = (st.last_unit == 0 || t.v < st.last_unit) && unit_follows(st.prev, kana);
            if (ok) {
                st.group += (st.has_digit ? st.digit : 1) * t.v;
                st.has_digit = false;
                st.last_unit = t.v;
                st.closed = t.sokuon;
            }
            break;
        case Kind::Big: {
            std::uint64_t group = st.group + (st.has_digit ? st.digit : 0);
            ok = group > 0 && (st.last_big == 0 || t.v < st.last_big) && !prev_is_sokuon(st.prev);
            if (ok) {
                st.has_digit = false;
                st.total += group * t.v;
                st.group = 0;
                st.last_unit = 0;
                st.last_big = t.v;
            }
            break;
        }
        }
        // A sokuon digit must be followed by a unit or end the number.
        const bool sokuon_digit_ok = !saved.has_digit || !prev_is_sokuon(saved.prev) || t.kind == Kind::Unit;
        if (ok && sokuon_digit_ok) {
            st.parts += 1;
            st.prev = t.kana;
            walk(text, pos + kana.size(), st, out);
        }
        st = saved;
    }
}

const char* const kKanjiDigits[] = {"〇", "一", "二", "三", "四", "五", "六", "七", "八", "九"};

std::string kanji_group(std::uint64_t n) {
    std::string s;
    const std::pair<std::uint64_t, const char*> units[] = {{1000, "千"}, {100, "百"}, {10, "十"}};
    for (const auto& u : units) {
        std::uint64_t d = (n / u.first) % 10;
        if (d > 0) {
            if (d > 1) s += kKanjiDigits[d];
            s += u.second;
        }
    }
    if (n % 10) s += kKanjiDigits[n % 10];
    return s;
}

const std::pair<std::uint64_t, const char*> kBig[] = {{1000000000000ULL, "兆"}, {100000000, "億"}, {10000, "万"}};

}  // namespace

std::vector<Reading> parse_prefixes(std::string_view text) {
    std::vector<Reading> out;
    State st;
    walk(text, 0, st, out);
    std::stable_sort(out.begin(), out.end(), [](const Reading& a, const Reading& b) { return a.len < b.len; });
    out.erase(std::unique(out.begin(), out.end(), [](const Reading& a, const Reading& b) { return a.len == b.len; }),
              out.end());
    return out;
}

std::string to_kanji(std::uint64_t n) {
    if (n == 0) return "〇";
    std::string s;
    for (const auto& b : kBig) {
        std::uint64_t g = n / b.first;
        if (g > 0) {
            s += kanji_group(g);
            s += b.second;
            n %= b.first;
        }
    }
    return s + kanji_group(n);
}

std::string to_arabic_big(std::uint64_t n) {
    if (n < 10000) return {};
    std::string s;
    for (const auto& b : kBig) {
        std::uint64_t g = n / b.first;
        if (g > 0) {
            s += std::to_string(g);
            s += b.second;
            n %= b.first;
        }
    }
    if (n > 0) s += std::to_string(n);
    return s;
}

std::string counter_variant(std::string_view surface) {
    static const char* const kCounters[] = {
        "人", "個", "本", "枚", "冊", "台", "回", "階", "年", "月", "日", "時", "分", "秒", "円",
        "歳", "才", "票", "位", "番", "件", "名", "つ", "度", "軒", "匹", "頭", "羽", "杯", "脚",
        "組", "点", "社", "校", "駅", "曲", "話", "章", "行", "列", "面", "勝", "敗", "倍", "割",
        "歩", "泊", "巻", "着", "足", "丁", "粒", "袋", "箱", "缶", "瓶", "皿", "玉", "つ目", "基",
        "隻", "機", "両", "種", "期", "版", "型", "層", "条", "項", "節", "段", "級", "号", "区"};
    if (surface.size() < 6 || surface.size() > 9) return {};
    for (int d = 1; d <= 9; ++d) {
        std::string_view k = kKanjiDigits[d];
        if (!starts_with(surface, k)) continue;
        std::string_view rest = surface.substr(k.size());
        for (const char* c : kCounters)
            if (rest == c) return std::to_string(d) + std::string(rest);
        return {};
    }
    return {};
}

}  // namespace number
}  // namespace lightim
