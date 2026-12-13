#include "lightim/converter.h"

#include "context_rules.h"
#include "lightim/kana.h"
#include "lightim/number.h"
#include "lightim/utf8.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_set>

namespace lightim {
namespace {

constexpr std::uint32_t kNone = UINT32_MAX;
constexpr std::uint32_t kBos = 0;
constexpr std::uint32_t kEos = 1;
constexpr std::int32_t kInf = INT32_MAX;

std::int32_t sat_add(std::int32_t a, std::int32_t b) {
    std::int64_t s = static_cast<std::int64_t>(a) + b;
    if (s >= kInf) return kInf;
    if (s < INT32_MIN) return INT32_MIN;
    return static_cast<std::int32_t>(s);
}

bool crosses(const std::vector<std::size_t>& boundaries, std::size_t s, std::size_t e) {
    for (std::size_t b : boundaries)
        if (s < b && b < e) return true;
    return false;
}

bool kanji_or_katakana(std::string_view s) {
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (is_kanji(c) || is_katakana(c)) return true;
    }
    return false;
}

bool is_katakana_char(char32_t c) { return (c >= U'ァ' && c <= U'ヺ') || c == U'ー'; }

// The best way into one lattice position, per left POS id. Nodes that start
// at the same place with the same left id (most nouns share one) have the
// same best predecessor, so it is worked out once per id.
class LidMemo {
public:
    // Forgets every id; call when the position changes.
    void reset(std::size_t dim) {
        if (stamp_.size() < dim) {
            stamp_.assign(dim, 0);
            best_.resize(dim);
            prev_.resize(dim);
        }
        if (++gen_ == 0) {
            std::fill(stamp_.begin(), stamp_.end(), 0);
            gen_ = 1;
        }
    }
    bool get(std::uint16_t lid, std::int32_t* best, std::uint32_t* prev) const {
        if (lid >= stamp_.size() || stamp_[lid] != gen_) return false;
        *best = best_[lid];
        *prev = prev_[lid];
        return true;
    }
    void put(std::uint16_t lid, std::int32_t best, std::uint32_t prev) {
        if (lid >= stamp_.size()) return;
        stamp_[lid] = gen_;
        best_[lid] = best;
        prev_[lid] = prev;
    }

private:
    std::vector<std::uint32_t> stamp_;
    std::vector<std::int32_t> best_;
    std::vector<std::uint32_t> prev_;
    std::uint32_t gen_ = 0;
};

}  // namespace

std::string Conversion::surface() const {
    std::string s;
    for (const auto& seg : segments) s += seg.surface;
    return s;
}

std::string Conversion::reading() const {
    std::string s;
    for (const auto& seg : segments) s += seg.reading;
    return s;
}

struct Converter::Node {
    std::size_t start;
    std::size_t end;
    std::uint16_t lid;
    std::uint16_t rid;
    std::int32_t wcost;
    std::string surface;
    bool learned = false;
    bool unknown = false;
    std::int32_t best = kInf;
    std::uint32_t prev = kNone;
};

struct Converter::Lattice {
    std::string text;
    std::vector<Node> nodes;
    std::vector<std::vector<std::uint32_t>> begins;  // node ids by start
    std::vector<std::vector<std::uint32_t>> ends;    // node ids by end

    void push(Node n) {
        auto id = static_cast<std::uint32_t>(nodes.size());
        begins[n.start].push_back(id);
        ends[n.end].push_back(id);
        nodes.push_back(std::move(n));
    }
};


struct Converter::Tables {
    static constexpr std::uint8_t kBosAux = 1;      // 動詞,非自立 / 形容詞,非自立 (the くる of 持ってくる)
    static constexpr std::uint8_t kNounSuffix = 2;  // 名詞,接尾
    std::vector<std::uint8_t> flags;                // by POS id
    int number_kanji = -1;                          // 名詞,数
    int number_arabic = -1;                         // 名詞,数,アラビア数字
    std::uint16_t noun = 0;                         // 名詞,一般
    struct Ending {
        const char* lengthened;
        std::uint16_t lid, rid;
        std::int32_t cost;
    };
    std::vector<Ending> endings;  // わぁ, さー, ... as the sentence-ending particle

    explicit Tables(const Dictionary& dict) {
        flags.assign(dict.pos_count(), 0);
        for (std::size_t i = 0; i < dict.pos_count(); ++i) {
            std::string_view f = dict.feature(static_cast<std::uint16_t>(i));
            if (f.compare(0, std::strlen("動詞,非自立,"), "動詞,非自立,") == 0 ||
                f.compare(0, std::strlen("形容詞,非自立,"), "形容詞,非自立,") == 0)
                flags[i] |= kBosAux;
            if (f.compare(0, std::strlen("名詞,接尾"), "名詞,接尾") == 0) flags[i] |= kNounSuffix;
        }
        number_kanji = dict.pos_id("名詞,数,*,*,*,*,*");
        number_arabic = dict.pos_id("名詞,数,アラビア数字,*,*,*,*");
        int n = dict.pos_id("名詞,一般,*,*,*,*,*");
        noun = n >= 0 ? static_cast<std::uint16_t>(n) : dict.unknown_id();
        static const char* const kEndings[][2] = {{"わぁ", "わ"}, {"さぁ", "さ"}, {"さー", "さ"}, {"なぁ", "な"},
                                                  {"ねぇ", "ね"}, {"よぉ", "よ"}, {"ぞぉ", "ぞ"}, {"ぜぇ", "ぜ"}};
        for (const auto& pair : kEndings) {
            const Entry* best = nullptr;
            Entry found{};
            dict.lookup(pair[1], [&](const Entry& e) {
                if (e.surface != pair[1]) return;
                if (dict.feature(e.lid).compare(0, std::strlen("助詞,終助詞,"), "助詞,終助詞,") != 0) return;
                if (!best || e.cost < found.cost) {
                    found = e;
                    best = &found;
                }
            });
            if (best) endings.push_back({pair[0], found.lid, found.rid, found.cost});
        }
    }
    bool has(std::uint16_t id, std::uint8_t flag) const { return id < flags.size() && (flags[id] & flag); }
};

Converter::Converter(const Dictionary& dict, UserHistory* history)
    : dict_(dict), history_(history), tables_(std::make_shared<Tables>(dict)) {}

// Calls emit(start, end, lid, rid, wcost, surface, learned, unknown) for
// every word of the lattice over `text`.
namespace {

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
bool ends_with(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

// A word placed in the lattice besides the dictionary words: numbers read
// out in kana, colloquial endings and a few casual phrases.
struct Extra {
    std::size_t start, end;
    std::uint16_t lid, rid;
    std::int32_t cost;
    std::string surface;
};

constexpr std::int32_t kNumberCost = 2000;
// A number reading that is also an ordinary word (さんじゅう 三重) is more often that word.
constexpr std::int32_t kNumberWordPenalty = 800;
// A trailing に is more often the particle (三重に重なる).
constexpr std::int32_t kNumberParticlePenalty = 1500;
constexpr std::int32_t kNumberArabicExtra = 650;

bool numeral_surface(std::string_view s) {
    static const std::u32string kNumerals = U"〇一二三四五六七八九十百千万億兆";
    std::size_t i = 0;
    while (i < s.size()) {
        char32_t c = utf8::next(s, i);
        if (!(c >= U'0' && c <= U'9') && kNumerals.find(c) == std::u32string::npos) return false;
    }
    return true;
}

void number_extras(const Dictionary& dict, const Converter::Tables& t, std::string_view text,
                   std::vector<Extra>& out) {
    if (t.number_kanji < 0 || t.number_arabic < 0) return;
    const auto kid = static_cast<std::uint16_t>(t.number_kanji);
    const auto aid = static_cast<std::uint16_t>(t.number_arabic);
    const std::vector<std::size_t> cb = utf8::boundaries(text);
    for (std::size_t ci = 0; ci + 1 < cb.size(); ++ci) {
        const std::size_t start = cb[ci];
        for (const auto& n : number::parse_prefixes(text.substr(start))) {
            const std::size_t end = start + n.len;
            bool word = end - start <= 3;
            if (!word)
                dict.lookup(text.substr(start, end - start), [&](const Entry& e) {
                    if (!numeral_surface(e.surface)) word = true;
                });
            const bool particle = ends_with(text.substr(0, end), "に") && end - start > 3;
            const std::int32_t cost =
                kNumberCost + (word ? kNumberWordPenalty : 0) + (particle ? kNumberParticlePenalty : 0);
            // Multi-digit numbers are mostly written in Arabic digits; single
            // digits and standalone round units (一万, 一億) keep kanji.
            const bool standalone_unit = start == 0 && end == text.size() &&
                                         (n.value == 10000 || n.value == 100000000 || n.value == 1000000000000ULL);
            const std::int32_t arabic_extra = n.value >= 10 ? (word ? 700 : 610) : kNumberArabicExtra;
            const std::int32_t kanji_extra = n.value >= 10 && !standalone_unit ? 800 : 0;
            out.push_back({start, end, kid, kid, cost + kanji_extra, number::to_kanji(n.value)});
            // Days after a month (さんがつじゅうごにち) are written in digits.
            const bool day = n.value >= 11 && n.value <= 31 && starts_with(text.substr(end), "にち") &&
                             ends_with(text.substr(0, start), "がつ");
            out.push_back({start, end, aid, aid, cost + arabic_extra - (day ? 2000 : 0), std::to_string(n.value)});
            std::string big = number::to_arabic_big(n.value);
            if (!big.empty()) {
                out.push_back({start, end, aid, aid, cost + (standalone_unit ? arabic_extra : arabic_extra - 100),
                               std::move(big)});
            } else if (n.value >= 200 && n.value <= 900 && n.value % 100 == 0) {
                out.push_back({start, end, aid, aid, cost + arabic_extra + 200, std::to_string(n.value / 100) + "百"});
            } else if (n.value >= 2000 && n.value <= 9000 && n.value % 1000 == 0) {
                out.push_back({start, end, aid, aid, cost + arabic_extra + 200, std::to_string(n.value / 1000) + "千"});
            }
        }
    }
    // Irregular day readings (じゅうよっか, はつか).
    static const struct {
        const char* reading;
        const char* arabic;
        const char* kanji;
        bool after_month_only;
    } kDays[] = {{"じゅうよっか", "14日", "十四日", false},
                 {"にじゅうよっか", "24日", "二十四日", false},
                 {"はつか", "20日", "二十日", true}};
    for (const auto& d : kDays) {
        const std::string_view r = d.reading;
        for (std::size_t at = text.find(r); at != std::string_view::npos; at = text.find(r, at + 1)) {
            const std::size_t end = at + r.size();
            const bool after_month = ends_with(text.substr(0, at), "がつ");
            if (d.after_month_only && !after_month && !(at == 0 && end == text.size())) continue;
            const std::int32_t base = after_month ? 2400 : 2700;
            out.push_back({at, end, t.noun, t.noun, base, d.arabic});
            out.push_back({at, end, t.noun, t.noun, base + 200, d.kanji});
        }
    }
}

bool is_sentence_mark(char32_t c) {
    return c == U'、' || c == U'。' || c == U'，' || c == U'．' || c == U'！' || c == U'？' || c == U'…' ||
           c == U'!' || c == U'?' || c == U',' || c == U'.';
}

// The cheapest dictionary entry with exactly this surface for this reading.
bool cheapest(const Dictionary& dict, std::string_view key, Entry* out) {
    bool found = false;
    dict.lookup(key, [&](const Entry& e) {
        if (e.surface == key && (!found || e.cost < out->cost)) {
            *out = e;
            found = true;
        }
    });
    return found;
}

void phrase_extras(const Dictionary& dict, const Converter::Tables& t, std::string_view text,
                   std::vector<Extra>& out) {
    // Lengthened sentence-ending particles (来るわぁ, 行くさー). Without them
    // the small vowel becomes an unknown word and drags the verb into a
    // noun (戦ー, 尽くさぁ).
    std::string_view body = text;
    for (;;) {
        std::string tmp(body);
        if (!utf8::pop_back(tmp)) break;
        std::size_t i = tmp.size();
        char32_t c = utf8::next(body, i);
        if (c == U'ー' || !is_sentence_mark(c)) break;
        body = body.substr(0, tmp.size());
    }
    for (const auto& e : t.endings) {
        std::string_view l = e.lengthened;
        if (body.size() > l.size() && ends_with(body, l)) {
            out.push_back({body.size() - l.size(), body.size(), e.lid, e.rid, e.cost + 700, std::string(l)});
            break;
        }
    }
    // Casual words usually written in kana: まじか？ なしか？ (not 間近, 噺家)
    // take the part of speech of どうか, and もうそろ / りょ that of a reply.
    struct Casual {
        std::size_t start;
        std::string_view reading;
        const char* like;
    };
    std::vector<Casual> casual;
    static const char* const kOpenings[][2] = {{"もうそろ", "そろそろ"}, {"あーね", "ああ"}, {"りょ", "ああ"}, {"うん", "うん"}};
    for (const auto& o : kOpenings) {
        std::string_view r = o[0];
        if (!starts_with(text, r)) continue;
        std::string_view tail = text.substr(r.size());
        bool ok = tail.empty();
        if (!ok) {
            std::size_t i = 0;
            ok = is_sentence_mark(utf8::next(tail, i));
        }
        if (!ok && r == "もうそろ")
            for (const char* head : {"いこう", "いく", "かえ", "ねる", "でかけ", "はじめ", "おわ"})
                if (starts_with(tail, head)) ok = true;
        if (ok) {
            casual.push_back({0, r, o[1]});
            break;
        }
    }
    for (std::string_view q : {std::string_view("？"), std::string_view("?")}) {
        if (!ends_with(text, q)) continue;
        std::string_view qbody = text.substr(0, text.size() - q.size());
        for (std::string_view r : {"ありか", "なしか", "まだか", "まじか", "ほんとか"}) {
            if (!ends_with(qbody, r)) continue;
            std::string_view before = qbody.substr(0, qbody.size() - r.size());
            bool ok = before.empty();
            if (!ok) {
                std::string tmp(before);
                utf8::pop_back(tmp);
                std::size_t i = tmp.size();
                char32_t c = utf8::next(before, i);
                ok = c == U'は' || is_sentence_mark(c);
            }
            if (ok) {
                casual.push_back({before.size(), r, "どうか"});
                break;
            }
        }
    }
    for (const auto& c : casual) {
        Entry e{};
        if (!cheapest(dict, c.like, &e)) continue;
        out.push_back({c.start, c.start + c.reading.size(), e.lid, e.rid, std::min<std::int32_t>(e.cost, 1500),
                       std::string(c.reading)});
    }
    // こんにちわ -> こんにちは (the phonetic spelling stays a candidate).
    for (const auto& g : {std::make_pair("こんにちわ", "こんにちは"), std::make_pair("こんばんわ", "こんばんは")}) {
        std::string_view r = g.first;
        if (!starts_with(text, r)) continue;
        std::string_view rest = text.substr(r.size());
        std::size_t i = 0;
        if (!rest.empty() && !is_sentence_mark(utf8::next(rest, i))) continue;
        Entry e{};
        if (cheapest(dict, g.second, &e)) out.push_back({0, r.size(), e.lid, e.rid, e.cost - 700, g.second});
    }
}

// Typed punctuation that the dictionary spells otherwise (？ as ?), so its
// connection costs apply.
std::string_view punctuation_key(std::string_view literal) {
    if (literal == "！") return "!";
    if (literal == "？") return "?";
    if (literal == "，") return "、";
    if (literal == "．") return "。";
    return literal;
}

bool is_vowel(char32_t c) { return c == U'あ' || c == U'い' || c == U'う' || c == U'え' || c == U'お'; }

}  // namespace

// Calls emit(start, end, lid, rid, wcost, surface, learned, unknown) for
// every word of the lattice over `text`, in order of start.
template <typename Emit>
void enumerate_nodes(const Dictionary& dict, const Converter::Tables& t, const UserHistory* hist,
                     std::string_view text, const std::vector<std::size_t>& boundaries, Emit&& emit) {
    const std::uint16_t unk = dict.unknown_id();
    const std::vector<std::size_t> cb = utf8::boundaries(text);
    const std::size_t max_bytes = dict.max_reading_bytes();
    const std::size_t len = text.size();

    std::vector<Extra> extras;
    number_extras(dict, t, text, extras);
    phrase_extras(dict, t, text, extras);
    std::stable_sort(extras.begin(), extras.end(), [](const Extra& a, const Extra& b) { return a.start < b.start; });
    std::size_t next_extra = 0;
    auto emit_extras_until = [&](std::size_t pos) {
        for (; next_extra < extras.size() && extras[next_extra].start <= pos; ++next_extra) {
            const Extra& x = extras[next_extra];
            if (x.end > x.start && !crosses(boundaries, x.start, x.end))
                emit(x.start, x.end, x.lid, x.rid, x.cost, x.surface, false, false);
        }
    };

    // A lone し is usually a fragment, not 死.
    const bool shi_input = text == "し";
    // A trailing run of one vowel is emphasis (テストあああ): keep one-kana
    // kanji from taking it.
    std::size_t trailing_vowel_start = len;
    {
        std::u32string u = utf8::decode(text);
        if (!u.empty() && is_vowel(u.back())) {
            std::size_t k = u.size();
            while (k > 0 && u[k - 1] == u.back()) --k;
            trailing_vowel_start = len - (u.size() - k) * 3;
        }
    }
    // A final か after a na-adjective stem is the question particle
    // (大丈夫か), not the suffix 化, unless the whole reading is a 化 word.
    bool final_ka_question = false;
    if (len >= 9 && ends_with(text, "か")) {
        bool lexical = false;
        dict.lookup(text, [&](const Entry& e) {
            if (ends_with(e.surface, "化")) lexical = true;
        });
        if (!lexical) {
            std::int32_t min_kd = INT32_MAX, min_other = INT32_MAX;
            dict.lookup(text.substr(0, len - 3), [&](const Entry& e) {
                if (dict.meta(e.rid) & PosMeta::kKeiyodoshiGokan) min_kd = std::min<std::int32_t>(min_kd, e.cost);
                else min_other = std::min<std::int32_t>(min_other, e.cost);
            });
            final_ka_question = min_kd < INT32_MAX && min_other > min_kd + 400;
        }
    }
    std::vector<const context_rules::Rule*> rules;

    std::size_t ci = 0;  // index into cb
    while (ci + 1 < cb.size()) {
        const std::size_t pos = cb[ci];
        emit_extras_until(pos);
        std::size_t tmp = pos;
        const char32_t c = utf8::next(text, tmp);
        if (!is_kana(c)) {
            // A run of non-kana characters becomes one node, kept as typed,
            // unless the dictionary knows it (punctuation).
            std::size_t cj = ci + 1;
            while (cj + 1 < cb.size()) {
                std::size_t t2 = cb[cj];
                if (is_kana(utf8::next(text, t2))) break;
                ++cj;
            }
            std::size_t e = cb[cj];
            for (std::size_t b : boundaries)
                if (pos < b && b < e) e = std::min(e, b);
            std::string_view run = text.substr(pos, e - pos);
            std::uint16_t lid = unk, rid = unk;
            // A run of digits is a number.
            bool digits = true;
            for (char ch : run)
                if (ch < '0' || ch > '9') digits = false;
            if (digits && t.number_arabic >= 0) lid = rid = static_cast<std::uint16_t>(t.number_arabic);
            std::int32_t cost = Converter::kUnknownRunCost;
            bool unknown = !digits;
            const std::string_view key = punctuation_key(run);
            dict.lookup(key, [&](const Entry& entry) {
                if (entry.surface == key && entry.cost < cost) {
                    lid = entry.lid;
                    rid = entry.rid;
                    cost = entry.cost;
                    unknown = false;
                }
            });
            emit(pos, e, lid, rid, cost, run, false, unknown);
            // Other spellings of the run (全角 forms and the like).
            dict.lookup(run, [&](const Entry& entry) {
                if (entry.surface != run) emit(pos, e, entry.lid, entry.rid, entry.cost, entry.surface, false, false);
            });
            while (ci + 1 < cb.size() && cb[ci] < e) ++ci;
            continue;
        }
        const std::string_view rest = text.substr(pos);
        const std::string_view before = text.substr(0, pos);
        const std::size_t cl = cb[ci + 1] - pos;
        context_rules::candidates(rest, &rules);
        const bool repeated_vowel = pos >= trailing_vowel_start && rest.size() >= 3 * cl;
        // A dictionary compound starting with the particle hides the
        // boundary in 元に|戻して.
        const bool starts_with_nimodo = pos > 0 && starts_with(rest, "にもど");
        std::int32_t ka_suffix_penalty = 0;
        if (c == U'か') {
            std::string_view after_ka = rest.substr(cl);
            if (starts_with(after_ka, "のように") || starts_with(after_ka, "のような") ||
                starts_with(after_ka, "のようで"))
                ka_suffix_penalty = 1600;
            else if (final_ka_question && pos + cl == len)
                ka_suffix_penalty = 1400;
        }
        // Adjusts the cost of a word read as text[pos, pos+l).
        auto adjust = [&](std::size_t l, const Entry& entry, std::int32_t cost) {
            if (!rules.empty())
                cost -= context_rules::bonus(rules, before, rest.substr(0, l), rest.substr(l), entry.surface);
            if (shi_input && entry.surface == "死") cost += 4000;
            if (repeated_vowel && l == cl) {
                bool all_kana = true;
                std::size_t i = 0;
                while (i < entry.surface.size())
                    if (!is_kana(utf8::next(entry.surface, i))) all_kana = false;
                if (!all_kana) cost += 1200;
            }
            if (ka_suffix_penalty && l == cl && entry.surface == "化" && t.has(entry.lid, Converter::Tables::kNounSuffix))
                cost += ka_suffix_penalty;
            if (pos == 0) {
                // A one-kana particle opening the sentence (は|以下 for 配下).
                static const char* const kParticles[] = {"は", "が", "を", "に", "の", "へ", "で", "も", "て", "と", "や"};
                if (l == 3 && l < len && dict.pos_class(entry.lid) == PosClass::Functional &&
                    entry.surface == rest.substr(0, 3))
                    for (const char* p : kParticles)
                        if (entry.surface == p) cost += 2000;
                // Auxiliary verbs connect to the sentence start more cheaply
                // than the main verb (くるじゃん for 来るじゃん).
                if (t.has(entry.lid, Converter::Tables::kBosAux)) cost += 2000;
            }
            return cost;
        };
        std::size_t longest_non_noun = 0;
        for (std::size_t cj = ci + 1; cj < cb.size(); ++cj) {
            const std::size_t e = cb[cj];
            if (e - pos > max_bytes) break;
            if (crosses(boundaries, pos, e)) break;
            const std::size_t l = e - pos;
            dict.lookup(text.substr(pos, l), [&](const Entry& entry) {
                if (starts_with_nimodo && l >= 9 && starts_with(entry.surface, "に戻")) return;
                if (dict.meta(entry.lid) & PosMeta::kNonNoun) longest_non_noun = std::max(longest_non_noun, l);
                emit(pos, e, entry.lid, entry.rid, adjust(l, entry, entry.cost), entry.surface, false, false);
                // 一人 -> 1人 and the like.
                std::string arabic = number::counter_variant(entry.surface);
                if (!arabic.empty())
                    emit(pos, e, entry.lid, entry.rid, entry.cost + kNumberArabicExtra, arabic, false, false);
            });
        }
        if (hist) {
            hist->common_prefix(text.substr(pos), [&](std::size_t l, const Learned& learned) {
                const std::size_t e = pos + l;
                if (crosses(boundaries, pos, e)) return;
                // A learned word does not split a longer non-noun dictionary
                // word typed at the same place (たま -> 多摩 in たまにする).
                double bonus = l < longest_non_noun ? 0.0 : 1500.0 + 300.0 * std::log(1.0 + learned.count);
                auto learned_cost = [&](std::int32_t dict_cost) {
                    std::int32_t base = dict_cost <= 4000 ? dict_cost : 4000 + (dict_cost - 4000) / 8;
                    return static_cast<std::int32_t>(std::max(0.0, base - bonus));
                };
                struct PosCost {
                    std::uint16_t lid, rid;
                    std::int32_t cost;
                };
                std::vector<PosCost> pos_costs;
                dict.lookup(text.substr(pos, l), [&](const Entry& d) {
                    if (d.surface != learned.surface) return;
                    for (auto& pc : pos_costs) {
                        if (pc.lid == d.lid && pc.rid == d.rid) {
                            pc.cost = std::min<std::int32_t>(pc.cost, d.cost);
                            return;
                        }
                    }
                    pos_costs.push_back({d.lid, d.rid, d.cost});
                });
                const std::uint16_t slid = learned.lid < dict.pos_count() ? learned.lid : unk;
                const std::uint16_t srid = learned.rid < dict.pos_count() ? learned.rid : unk;
                if (pos_costs.empty()) {
                    emit(pos, e, slid, srid, adjust(l, Entry{slid, srid, 4000, learned.surface}, learned_cost(4000)), learned.surface, true, false);
                    return;
                }
                std::int32_t min_cost = 4000;
                bool has_stored = false;
                for (auto& pc : pos_costs) {
                    min_cost = std::min(min_cost, pc.cost);
                    if (pc.lid == slid && pc.rid == srid) has_stored = true;
                }
                if (!has_stored) pos_costs.push_back({slid, srid, min_cost});
                for (auto& pc : pos_costs)
                    emit(pos, e, pc.lid, pc.rid, adjust(l, Entry{pc.lid, pc.rid, 0, learned.surface}, learned_cost(pc.cost)), learned.surface, true, false);
            });
        }
        // Always allow a single-character fallback to keep the lattice connected.
        const std::size_t e = cb[ci + 1];
        emit(pos, e, unk, unk, Converter::kUnknownCharCost, text.substr(pos, e - pos), false, true);
        ++ci;
    }
    emit_extras_until(len);
}

void Converter::build(Lattice& lat, std::string_view text, const std::vector<std::size_t>& boundaries) const {
    lat.text.assign(text);
    const std::size_t len = text.size();
    lat.nodes.clear();
    lat.begins.assign(len + 1, {});
    lat.ends.assign(len + 1, {});
    lat.nodes.reserve(len * 8 + 2);
    // BOS ends at 0, EOS starts at len.
    lat.nodes.push_back(Node{0, 0, 0, 0, 0, "", false, false, 0, kNone});
    lat.ends[0].push_back(kBos);
    lat.nodes.push_back(Node{len, len, 0, 0, 0, "", false, false, kInf, kNone});
    lat.begins[len].push_back(kEos);
    enumerate_nodes(dict_, *tables_, learning() ? history_ : nullptr, text, boundaries,
                    [&](std::size_t s, std::size_t e, std::uint16_t lid, std::uint16_t rid, std::int32_t cost,
                        std::string_view surface, bool learned, bool unknown) {
                        lat.push(Node{s, e, lid, rid, cost, std::string(surface), learned, unknown, kInf, kNone});
                    });
}

void Converter::viterbi(Lattice& lat) const {
    const std::size_t len = lat.text.size();
    thread_local LidMemo memo;
    for (std::size_t pos = 0; pos <= len; ++pos) {
        if (lat.begins[pos].empty() || lat.ends[pos].empty()) continue;
        memo.reset(dict_.pos_count());
        for (std::uint32_t id : lat.begins[pos]) {
            Node& node = lat.nodes[id];
            std::int32_t best = kInf;
            std::uint32_t best_prev = kNone;
            if (memo.get(node.lid, &best, &best_prev)) {
                node.best = best == kInf ? kInf : sat_add(best, node.wcost);
                node.prev = best_prev;
                continue;
            }
            for (std::uint32_t pid : lat.ends[pos]) {
                const Node& prev = lat.nodes[pid];
                if (prev.best == kInf) continue;
                std::int32_t c = sat_add(prev.best, dict_.connection(prev.rid, node.lid));
                if (c < best) {
                    best = c;
                    best_prev = pid;
                }
            }
            memo.put(node.lid, best, best_prev);
            node.best = best == kInf ? kInf : sat_add(best, node.wcost);
            node.prev = best_prev;
        }
    }
}

std::vector<std::uint32_t> Converter::best_path(const Lattice& lat) const {
    std::vector<std::uint32_t> path;
    if (lat.nodes[kEos].best == kInf) return path;
    std::uint32_t id = lat.nodes[kEos].prev;
    while (id != kNone && id != kBos) {
        path.push_back(id);
        id = lat.nodes[id].prev;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

// Calls f(cost, path) for paths in order of increasing cost (A* from EOS
// with the forward Viterbi costs as an exact heuristic). Stops when f
// returns false or after `max_paths` paths.
template <typename F>
void Converter::for_each_nbest(const Lattice& lat, std::size_t max_paths, F&& f) const {
    if (lat.nodes[kEos].best == kInf) return;
    struct State {
        std::uint32_t node;
        std::uint32_t parent;  // index into states (toward EOS)
        std::int32_t g;        // cost to the right of node
    };
    std::vector<State> states;
    using Item = std::pair<std::int64_t, std::uint32_t>;  // (f, state index)
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    states.push_back({kEos, kNone, 0});
    open.push({lat.nodes[kEos].best, 0});
    std::size_t emitted = 0, pops = 0;
    const std::size_t max_pops = 20000 + max_paths * 200;
    std::vector<std::uint32_t> path;
    while (!open.empty() && emitted < max_paths && pops < max_pops) {
        auto [fcost, si] = open.top();
        open.pop();
        ++pops;
        const State st = states[si];
        if (st.node == kBos) {
            path.clear();
            for (std::uint32_t k = st.parent; k != kNone && states[k].node != kEos; k = states[k].parent)
                path.push_back(states[k].node);
            ++emitted;
            if (!f(static_cast<std::int32_t>(fcost), path)) return;
            continue;
        }
        const Node& v = lat.nodes[st.node];
        for (std::uint32_t uid : lat.ends[v.start]) {
            const Node& u = lat.nodes[uid];
            if (u.best == kInf) continue;
            std::int32_t g = sat_add(sat_add(st.g, v.wcost), dict_.connection(u.rid, v.lid));
            auto idx = static_cast<std::uint32_t>(states.size());
            states.push_back({uid, si, g});
            open.push({static_cast<std::int64_t>(u.best) + g, idx});
        }
    }
}

std::vector<Word> Converter::to_words(const Lattice& lat, const std::vector<std::uint32_t>& path) const {
    std::vector<Word> words;
    words.reserve(path.size());
    for (std::uint32_t id : path) {
        const Node& n = lat.nodes[id];
        Word w;
        w.reading = lat.text.substr(n.start, n.end - n.start);
        w.surface = n.surface;
        w.lid = n.lid;
        w.rid = n.rid;
        w.learned = n.learned;
        words.push_back(std::move(w));
    }
    return words;
}

std::vector<Segment> Converter::segment(std::vector<Word> words, const std::vector<std::size_t>& boundaries) const {
    std::vector<Segment> segs;
    if (words.size() == 1) {
        Segment s{words[0].reading, words[0].surface, {}};
        s.words = std::move(words);
        segs.push_back(std::move(s));
        return segs;
    }
    PosClass prev_class = PosClass::Boundary;
    std::size_t pos = 0;
    std::size_t fixed_until = 0;
    for (std::size_t b : boundaries) fixed_until = std::max(fixed_until, b);
    bool prev_ends_katakana = false;
    bool prev_is_sahen = false;
    for (auto& w : words) {
        const std::uint16_t meta = dict_.meta(w.lid);
        PosClass cls = static_cast<PosClass>(meta & PosMeta::kClassMask);
        // の and ん before です (申し訳ないのですが) attach like particles.
        if ((meta & PosMeta::kNounHijiritsu) && (w.surface == "の" || w.surface == "ん")) cls = PosClass::Functional;
        // Kana-only na-adjective stems (あと, だめ) do not join a following noun.
        if (cls == PosClass::Noun && (meta & PosMeta::kKeiyodoshiGokan) && !kanji_or_katakana(w.surface))
            cls = PosClass::Content;
        // Compound-noun tails tagged as adverbial nouns (開館時間, 提出期限).
        static const char* const kAdvNounTails[] = {"時間", "期間", "時期", "日時", "時刻", "日程", "期限", "当日",
                                                    "翌日", "前日", "以前", "以降", "以内", "以上", "以下", "全体",
                                                    "一部", "前後", "左右", "上下", "程度", "次第"};
        if (prev_class == PosClass::Noun && (meta & PosMeta::kFukushiKanou)) {
            for (const char* t : kAdvNounTails)
                if (w.surface == t) cls = PosClass::Noun;
        }
        // A katakana word read as one-character pieces stays one word.
        std::u32string sc = utf8::decode(w.surface);
        bool continues_katakana =
            sc.size() == 1 && is_katakana_char(sc[0]) && !w.learned && prev_ends_katakana;
        bool start_new;
        if (!boundaries.empty() && std::find(boundaries.begin(), boundaries.end(), pos) != boundaries.end()) {
            start_new = true;
        } else if (pos < fixed_until || continues_katakana) {
            start_new = false;
        } else {
            switch (cls) {
            case PosClass::Functional: start_new = segs.empty(); break;
            case PosClass::Noun: start_new = !(prev_class == PosClass::Noun || prev_class == PosClass::Prefix); break;
            case PosClass::Content: {
                static const char* const kSuru[] = {"し", "す", "する", "すれ", "しろ", "せよ", "さ", "せ"};
                static const char* const kDekiru[] = {"でき", "できる", "できれ", "できろ", "できよ",
                                                      "出来", "出来る", "出来れ", "出来ろ", "出来よ"};
                bool is_suru = false, is_dekiru = false;
                for (const char* s : kSuru)
                    if (w.surface == s) is_suru = true;
                if (prev_is_sahen && (meta & PosMeta::kDoushiJiritsu))
                    for (const char* s : kDekiru)
                        if (w.surface == s) is_dekiru = true;
                start_new = prev_class != PosClass::Prefix && !(is_suru && prev_class == PosClass::Noun) && !is_dekiru;
                break;
            }
            default: start_new = true; break;
            }
        }
        pos += w.reading.size();
        prev_class = cls;
        prev_is_sahen = (meta & PosMeta::kSahenSetsuzoku) != 0;
        prev_ends_katakana = !sc.empty() && is_katakana_char(sc.back());
        if (start_new || segs.empty()) segs.push_back(Segment{});
        Segment& s = segs.back();
        s.reading += w.reading;
        s.surface += w.surface;
        s.words.push_back(std::move(w));
    }
    return segs;
}

std::vector<Conversion> Converter::convert(std::string_view reading, std::size_t n,
                                           const std::vector<std::size_t>& boundaries) const {
    std::vector<Conversion> out;
    if (reading.empty() || n == 0) return out;
    Lattice lat;
    build(lat, reading, boundaries);
    viterbi(lat);
    if (n == 1) {
        auto path = best_path(lat);
        if (path.empty()) return out;
        out.push_back(Conversion{segment(to_words(lat, path), boundaries), lat.nodes[kEos].best});
        return out;
    }
    std::unordered_set<std::string> seen;
    std::string surface;
    for_each_nbest(lat, n * 4 + 8, [&](std::int32_t cost, const std::vector<std::uint32_t>& path) {
        surface.clear();
        for (std::uint32_t id : path) surface += lat.nodes[id].surface;
        if (!seen.insert(surface).second) return true;
        out.push_back(Conversion{segment(to_words(lat, path), boundaries), cost});
        return out.size() < n;
    });
    return out;
}

Conversion Converter::convert_best(std::string_view reading, const std::vector<std::size_t>& boundaries) const {
    auto res = convert(reading, 1, boundaries);
    if (res.empty()) return Conversion{};
    return std::move(res[0]);
}

std::vector<std::string> Converter::segment_candidates(std::string_view reading, std::size_t n) const {
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    auto add = [&](std::string s) {
        if (!s.empty() && seen.insert(s).second) out.push_back(std::move(s));
    };
    if (reading.empty()) return out;
    // Learned surfaces for this exact reading come first (most recent first).
    if (learning())
        for (const auto& e : history_->lookup(reading)) add(e.surface);
    Lattice lat;
    build(lat, reading, {});
    viterbi(lat);
    for_each_nbest(lat, n * 2 + 4, [&](std::int32_t, const std::vector<std::uint32_t>& path) {
        // Paths through single unknown characters (き者) are covered by the
        // plain hiragana candidate.
        std::string s;
        for (std::uint32_t id : path) {
            const Node& node = lat.nodes[id];
            if (node.unknown && node.wcost == kUnknownCharCost) return true;
            s += node.surface;
        }
        add(std::move(s));
        return out.size() < n;
    });
    add(hiragana_to_katakana(reading));
    // Keep the plain reading near the top.
    std::string plain(reading);
    auto it = std::find(out.begin(), out.end(), plain);
    const std::size_t target = std::min<std::size_t>(6, out.size());
    if (it == out.end()) {
        out.insert(out.begin() + static_cast<std::ptrdiff_t>(target), plain);
        seen.insert(plain);
    } else if (static_cast<std::size_t>(it - out.begin()) >= 9) {
        out.erase(it);
        out.insert(out.begin() + static_cast<std::ptrdiff_t>(target), plain);
    }
    // Exact dictionary words that did not make the ranked list.
    dict_.lookup(reading, [&](const Entry& e) { add(std::string(e.surface)); });
    return out;
}

std::int32_t Converter::path_cost(std::string_view reading) const {
    if (reading.empty()) return kInf;
    // Forward Viterbi without building nodes: for each byte position, the
    // best cost of a path ending there for each right POS id.
    struct Pred {
        std::uint16_t rid;
        std::int32_t best;
    };
    const std::size_t len = reading.size();
    std::vector<std::vector<Pred>> ends(len + 1);
    ends[0].push_back({0, 0});
    thread_local LidMemo memo;
    std::size_t memo_at = SIZE_MAX;
    // Nodes are emitted in order of their start, so every predecessor of a
    // node is final when the node is scored.
    enumerate_nodes(dict_, *tables_, learning() ? history_ : nullptr, reading, {},
                    [&](std::size_t s, std::size_t e, std::uint16_t lid, std::uint16_t rid, std::int32_t cost,
                        std::string_view, bool, bool) {
                        const auto& preds = ends[s];
                        if (preds.empty()) return;
                        if (s != memo_at) {
                            memo.reset(dict_.pos_count());
                            memo_at = s;
                        }
                        std::int32_t best = kInf;
                        std::uint32_t unused;
                        if (!memo.get(lid, &best, &unused)) {
                            for (const auto& p : preds) best = std::min(best, sat_add(p.best, dict_.connection(p.rid, lid)));
                            memo.put(lid, best, 0);
                        }
                        if (best == kInf) return;
                        best = sat_add(best, cost);
                        auto& list = ends[e];
                        for (auto& p : list) {
                            if (p.rid == rid) {
                                p.best = std::min(p.best, best);
                                return;
                            }
                        }
                        list.push_back({rid, best});
                    });
    std::int32_t best = kInf;
    for (const auto& p : ends[len]) best = std::min(best, sat_add(p.best, dict_.connection(p.rid, 0)));
    return best;
}

std::vector<std::pair<std::size_t, std::size_t>> Converter::suspicious_spans(std::string_view reading,
                                                                            std::int32_t min_step_cost) const {
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    if (reading.empty()) return spans;
    Lattice lat;
    build(lat, reading, {});
    viterbi(lat);
    auto path = best_path(lat);
    std::uint16_t prev_rid = lat.nodes[kBos].rid;
    std::size_t prev_start = 0;
    for (std::uint32_t id : path) {
        const Node& node = lat.nodes[id];
        std::int32_t step = dict_.connection(prev_rid, node.lid) + node.wcost;
        if (step >= min_step_cost) spans.emplace_back(prev_start, node.end);
        prev_rid = node.rid;
        prev_start = node.start;
    }
    if (dict_.connection(prev_rid, lat.nodes[kEos].lid) >= min_step_cost)
        spans.emplace_back(prev_start, reading.size());
    return spans;
}

void Converter::learn(std::string_view reading, std::string_view surface) {
    if (!learning() || reading.empty() || reading == surface) return;
    std::uint16_t lid = dict_.unknown_id(), rid = dict_.unknown_id();
    bool found = false;
    {
        // Left/right POS: from a path producing exactly this surface, else a
        // dictionary entry, else the unknown-word id.
        UserHistory* saved = history_;
        // Score without the learned words so that the POS comes from the dictionary.
        history_ = nullptr;
        Lattice lat;
        build(lat, reading, {});
        viterbi(lat);
        for_each_nbest(lat, 30, [&](std::int32_t, const std::vector<std::uint32_t>& path) {
            std::string s;
            for (std::uint32_t id : path) s += lat.nodes[id].surface;
            if (!path.empty() && s == surface) {
                lid = lat.nodes[path.front()].lid;
                rid = lat.nodes[path.back()].rid;
                found = true;
                return false;
            }
            return true;
        });
        history_ = saved;
    }
    if (!found)
        dict_.lookup(reading, [&](const Entry& e) {
            if (!found && e.surface == surface) {
                lid = e.lid;
                rid = e.rid;
                found = true;
            }
        });
    history_->learn(reading, surface, lid, rid);
}

}  // namespace lightim
