#include "context_rules.h"

namespace lightim {
namespace context_rules {

// A rule applies when the word's surface and reading match and any one of
// its conditions holds, unless one of its exceptions holds. A trailing '*'
// in `surface` or `reading` matches a prefix. Lists are '|'-separated:
//   prev_ends      the reading before the word ends with one of these
//                  ("#digit": with a digit)
//   next_starts    the reading after the word starts with one of these
//                  (a trailing '$' means it is exactly that)
//   prev_contains  the reading before the word contains one of these
//   unless_prev    exception: the reading before contains one of these
//   unless_next    exception: the reading after starts with one of these
struct Rule {
    const char* surface;
    const char* reading;
    std::int32_t bonus;
    const char* prev_ends;
    const char* next_starts;
    const char* prev_contains;
    const char* unless_prev;
    const char* unless_next;
};

namespace {

const char* const kKanaWords = "ひらがな|かたかな|ろーまじ|かなに|かなを|かなと";

const Rule kRules[] = {
    {"位置", "いち", 2200, "たいしょうの|げんざいの|ちゅうしんの", "をかくにん|をちょうせい", "", "", ""},
    {"信任", "しんにん", 2200, "", "をえ", "", "", ""},
    {"見当", "けんとう", 2200, "", "をつけ", "", "", ""},
    {"性格", "せいかく", 1800, "わがままな|おだやかな|まじめな|やさしい", "", "", "", ""},
    {"元", "もと", 1800, "", "にもど", "", "", ""},
    {"円", "えん", 1200, "#digit", "", "", "", ""},
    {"降*", "ふ*", 1200, "あめが|ゆきが", "", "", "", ""},
    {"止*", "や*", 1200, "あめが|ゆきが|かぜが", "", "", "", ""},
    {"やん*", "や*", 1200, "あめが|ゆきが|かぜが", "", "", "", ""},
    {"やむ*", "や*", 1200, "あめが|ゆきが|かぜが", "", "", "", ""},
    {"撮*", "と*", 1200, "しゃしんを|どうがを|えいがを", "", "", "", ""},
    {"髪", "かみ", 1200, "", "をき|がのび|をあら|をそめ|をかわか", "", "", ""},
    {"風邪", "かぜ", 1200, "", "をひ|がなお|ぐすり", "", "", ""},
    {"箸", "はし", 1200, "", "でたべ|をつか|をもつ|をおく", "", "", ""},
    {"渡*", "わた*", 1200, "はしを", "", "", "", ""},
    {"着*", "つく*", 1200, "えきに|なんじに|くうこうに|いえに|ほてるに", "", "", "", ""},
    {"着*", "つい*", 1200, "えきに|なんじに|くうこうに|いえに|ほてるに", "", "", "", ""},
    {"入*", "いれ*", 1200, "こーひーを|おちゃを|こうちゃを", "", "", "", ""},
    {"淹*", "いれ*", 1200, "こーひーを|おちゃを|こうちゃを", "", "", "", ""},
    {"機械", "きかい", 1200, "", "がこしょう|をしゅうり|をそうさ", "", "", ""},
    {"満車", "まんしゃ", 1500, "ちゅうしゃじょうが", "", "", "", ""},
    {"口座", "こうざ", 1200, "", "をかいせつ|にふりこ|からひきお", "", "", ""},
    {"開設", "かいせつ", 1200, "こうざを|ぎんこうこうざの|ふつうこうざの", "", "", "", ""},
    {"漢字", "かんじ", 1500, "", "のよみ|をけんさく|をかく|をおぼ", kKanaWords, "", ""},
    {"漢字", "かんじ", 1500, "にほんごの", "", "", "", "がする|がし"},
    {"感じ", "かんじ", 1200,
     "いい|よい|こんな|そんな|あんな|どんな|おなじ|へんな|いやな|すてきな|いう|みたいな|って",
     "がする|がし|がいい|がよい|がわる|になる|になっ|になり|にする|にし|かも|かな|だよね|なんだ|だけど|ですね|でした",
     "", "ひらがな|かたかな|ろーまじ|かなに|かなを|かなと|もじ", ""},
    {"ジム", "じむ", 1200, "", "にかよ|にいく", "", "", ""},
    {"仕様", "しよう", 1200, "", "をきめ|をかえ|をへんこう|しょ", "", "", ""},
    {"地震", "じしん", 1200, "", "があっ|がおき|がくる|そくほう", "", "", ""},
    {"異常", "いじょう", 1500, "", "がみつ|がはっせい|がない|がある", "", "", ""},
    {"法廷", "ほうてい", 1500, "", "のはんけつ|でしんり", "", "", ""},
    {"自信", "じしん", 1400, "", "がある|がない|がなかっ|をも|にな|をつけ|をなく|をうしな", "", "", ""},
    {"精度", "せいど", 1400, "",
     "をたか|をあげ|があが|がたか|がひく|がおち|をかいぜん|をこうじょう|がよ|がわる", "", "", ""},
    {"負*", "お*", 1400, "せきにんを|きずを|ふたんを|ぎむを|しゃっきんを|けがを", "", "", "", ""},
    {"応*", "こたえ*", 1400, "きたいに|ようぼうに|ようきゅうに|こえに|しんらいに|ねがいに", "", "", "", ""},
    {"効*", "き*", 1400,
     "くすりが|くすりも|くすりは|くーらーが|えあこんが|れいぼうが|だんぼうが|まほうが|こうかが", "", "", "", ""},
    {"利*", "き*", 2400, "ぶれーきが|ぶれーきも|ゆうずうが|きが", "", "", "", ""},
    {"聴*", "き*", 1600, "おんがくを|きょくを|らじおを|うたを", "", "", "", ""},
    {"計*", "はか*", 2400, "じかんを|おんどを|たいおんを|たいむを", "", "", "", ""},
    {"量*", "はか*", 2400, "たいじゅうを|おもさを|ぶんりょうを|ようりょうを", "", "", "", ""},
    {"測*", "はか*", 2400,
     "きょりを|たかさを|ながさを|めんせきを|すいしんを|しりょくを|けつあつを|しんちょうを", "", "", "", ""},
    {"収拾", "しゅうしゅう", 2600, "", "がつか|がつく|をはか", "", "", ""},
    {"納*", "おさめ*", 2000, "ぜいきんを|かいひを|がくひを|じゅぎょうりょうを|ねんぐを", "", "", "", ""},
    {"修*", "おさめ*", 2400, "がくもんを|かていを|たんいを", "", "", "", ""},
    {"精算", "せいさん", 2400, "かいけいを|こうつうひを|けいひを|りょうきんを|だいきんを",
     "き$|きを|きで|きに|きが|きは", "", "", ""},
    {"勘定", "かんじょう", 2600, "お", "をはら|をおねがい|をすま", "", "", ""},
    {"教会", "きょうかい", 1400, "", "にいく|にいっ|へいく|のかね|でけっこん", "", "", ""},
    {"字", "じ", 1500, "", "", "", "", ""},  // see kJiRule below
};

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
bool ends_with(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

// Calls f(item) for each '|'-separated item; returns true when f does.
template <typename F>
bool any_of(const char* list, F&& f) {
    std::string_view s = list;
    while (!s.empty()) {
        std::size_t bar = s.find('|');
        std::string_view item = s.substr(0, bar);
        if (!item.empty() && f(item)) return true;
        if (bar == std::string_view::npos) break;
        s.remove_prefix(bar + 1);
    }
    return false;
}

bool pattern_matches(std::string_view pattern, std::string_view s) {
    if (!pattern.empty() && pattern.back() == '*') return starts_with(s, pattern.substr(0, pattern.size() - 1));
    return s == pattern;
}

bool ends_with_digit(std::string_view s) {
    if (s.empty()) return false;
    unsigned char c = static_cast<unsigned char>(s.back());
    if (c >= '0' && c <= '9') return true;
    // Full-width digits ０..９ are EF BC 90..99.
    return s.size() >= 3 && static_cast<unsigned char>(s[s.size() - 3]) == 0xEF &&
           static_cast<unsigned char>(s[s.size() - 2]) == 0xBC && c >= 0x90 && c <= 0x99;
}

bool holds(const Rule& r, std::string_view before, std::string_view after) {
    // 字 after 読みにくい/読みやすい and before を書く.
    if (std::string_view(r.surface) == "字")
        return (starts_with(after, "をかく") || starts_with(after, "をかい") || starts_with(after, "をかき")) &&
               (ends_with(before, "よみにくい") || ends_with(before, "よみやすい"));
    if (any_of(r.unless_prev, [&](std::string_view w) { return before.find(w) != std::string_view::npos; }))
        return false;
    if (any_of(r.unless_next, [&](std::string_view w) { return starts_with(after, w); })) return false;
    return any_of(r.prev_ends,
                  [&](std::string_view w) { return w == "#digit" ? ends_with_digit(before) : ends_with(before, w); }) ||
           any_of(r.next_starts,
                  [&](std::string_view w) {
                      if (w.back() == '$') return after == w.substr(0, w.size() - 1);
                      return starts_with(after, w);
                  }) ||
           any_of(r.prev_contains, [&](std::string_view w) { return before.find(w) != std::string_view::npos; });
}

}  // namespace

void candidates(std::string_view rest, std::vector<const Rule*>* out) {
    out->clear();
    for (const Rule& r : kRules) {
        std::string_view reading = r.reading;
        if (reading.back() == '*') reading.remove_suffix(1);
        if (starts_with(rest, reading)) out->push_back(&r);
    }
}

std::int32_t bonus(const std::vector<const Rule*>& rules, std::string_view before, std::string_view reading,
                   std::string_view after, std::string_view surface) {
    for (const Rule* r : rules) {
        if (!pattern_matches(r->surface, surface) || !pattern_matches(r->reading, reading)) continue;
        if (holds(*r, before, after)) return r->bonus;
    }
    return 0;
}

}  // namespace context_rules
}  // namespace lightim
