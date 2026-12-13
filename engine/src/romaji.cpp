#include "lightim/romaji.h"

#include "lightim/utf8.h"

#include <cctype>

namespace lightim {
namespace {

struct BaseRow {
    const char* input;
    const char* output;
};

// (input, output) rows of the built-in table, from sweet-ime's romaji.rs.
const BaseRow kBase[] = {
    {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
    {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
    {"sa", "さ"}, {"si", "し"}, {"shi", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
    {"ta", "た"}, {"ti", "ち"}, {"chi", "ち"}, {"tu", "つ"}, {"tsu", "つ"}, {"te", "て"}, {"to", "と"},
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"ya", "や"}, {"yu", "ゆ"}, {"yo", "よ"}, {"ye", "いぇ"}, {"yi", "い"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"wa", "わ"}, {"wi", "うぃ"}, {"wu", "う"}, {"we", "うぇ"}, {"wo", "を"},
    {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
    {"za", "ざ"}, {"zi", "じ"}, {"ji", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
    {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
    {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
    {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
    {"va", "ゔぁ"}, {"vi", "ゔぃ"}, {"vu", "ゔ"}, {"ve", "ゔぇ"}, {"vo", "ゔぉ"},
    // Yoon
    {"kya", "きゃ"}, {"kyi", "きぃ"}, {"kyu", "きゅ"}, {"kye", "きぇ"}, {"kyo", "きょ"},
    {"gya", "ぎゃ"}, {"gyi", "ぎぃ"}, {"gyu", "ぎゅ"}, {"gye", "ぎぇ"}, {"gyo", "ぎょ"},
    {"sya", "しゃ"}, {"syi", "しぃ"}, {"syu", "しゅ"}, {"sye", "しぇ"}, {"syo", "しょ"},
    {"sha", "しゃ"}, {"shu", "しゅ"}, {"she", "しぇ"}, {"sho", "しょ"},
    {"zya", "じゃ"}, {"zyi", "じぃ"}, {"zyu", "じゅ"}, {"zye", "じぇ"}, {"zyo", "じょ"},
    {"ja", "じゃ"}, {"ju", "じゅ"}, {"je", "じぇ"}, {"jo", "じょ"},
    {"jya", "じゃ"}, {"jyi", "じぃ"}, {"jyu", "じゅ"}, {"jye", "じぇ"}, {"jyo", "じょ"},
    {"tya", "ちゃ"}, {"tyi", "ちぃ"}, {"tyu", "ちゅ"}, {"tye", "ちぇ"}, {"tyo", "ちょ"},
    {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"che", "ちぇ"}, {"cho", "ちょ"},
    {"cya", "ちゃ"}, {"cyi", "ちぃ"}, {"cyu", "ちゅ"}, {"cye", "ちぇ"}, {"cyo", "ちょ"},
    {"dya", "ぢゃ"}, {"dyi", "ぢぃ"}, {"dyu", "ぢゅ"}, {"dye", "ぢぇ"}, {"dyo", "ぢょ"},
    {"nya", "にゃ"}, {"nyi", "にぃ"}, {"nyu", "にゅ"}, {"nye", "にぇ"}, {"nyo", "にょ"},
    {"hya", "ひゃ"}, {"hyi", "ひぃ"}, {"hyu", "ひゅ"}, {"hye", "ひぇ"}, {"hyo", "ひょ"},
    {"bya", "びゃ"}, {"byi", "びぃ"}, {"byu", "びゅ"}, {"bye", "びぇ"}, {"byo", "びょ"},
    {"pya", "ぴゃ"}, {"pyi", "ぴぃ"}, {"pyu", "ぴゅ"}, {"pye", "ぴぇ"}, {"pyo", "ぴょ"},
    {"mya", "みゃ"}, {"myi", "みぃ"}, {"myu", "みゅ"}, {"mye", "みぇ"}, {"myo", "みょ"},
    {"rya", "りゃ"}, {"ryi", "りぃ"}, {"ryu", "りゅ"}, {"rye", "りぇ"}, {"ryo", "りょ"},
    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
    {"fya", "ふゃ"}, {"fyu", "ふゅ"}, {"fyo", "ふょ"},
    {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"},
    {"thi", "てぃ"}, {"thu", "てゅ"}, {"dhi", "でぃ"}, {"dhu", "でゅ"},
    {"twu", "とぅ"}, {"dwu", "どぅ"},
    {"whi", "うぃ"}, {"whe", "うぇ"}, {"who", "うぉ"}, {"wyi", "ゐ"}, {"wye", "ゑ"},
    {"qa", "くぁ"}, {"qi", "くぃ"}, {"qu", "くぅ"}, {"qe", "くぇ"}, {"qo", "くぉ"},
    {"kwa", "くぁ"}, {"gwa", "ぐぁ"},
    // Small kana
    {"xa", "ぁ"}, {"xi", "ぃ"}, {"xu", "ぅ"}, {"xe", "ぇ"}, {"xo", "ぉ"},
    {"la", "ぁ"}, {"li", "ぃ"}, {"lu", "ぅ"}, {"le", "ぇ"}, {"lo", "ぉ"},
    {"xya", "ゃ"}, {"xyu", "ゅ"}, {"xyo", "ょ"}, {"lya", "ゃ"}, {"lyu", "ゅ"}, {"lyo", "ょ"},
    {"xtu", "っ"}, {"xtsu", "っ"}, {"ltu", "っ"}, {"ltsu", "っ"},
    {"xwa", "ゎ"}, {"lwa", "ゎ"}, {"xka", "ゕ"}, {"xke", "ゖ"},
    // N
    {"nn", "ん"}, {"n'", "ん"}, {"xn", "ん"},
    // Symbols
    {"-", "ー"}, {",", "、"}, {".", "。"}, {"[", "「"}, {"]", "」"}, {"~", "〜"}, {"/", "・"},
    {"z/", "・"}, {"z.", "…"}, {"z,", "‥"}, {"zh", "←"}, {"zj", "↓"}, {"zk", "↑"}, {"zl", "→"},
    {"z-", "〜"}, {"z[", "『"}, {"z]", "』"},
    {"!", "！"}, {"?", "？"}, {"(", "（"}, {")", "）"}, {"@", "＠"}, {"#", "＃"}, {"$", "＄"},
    {"%", "％"}, {"^", "＾"}, {"&", "＆"}, {"*", "＊"}, {"_", "＿"}, {"+", "＋"}, {"=", "＝"},
    {"{", "｛"}, {"}", "｝"}, {"|", "｜"}, {"\\", "￥"}, {";", "；"}, {":", "："},
    {"'", "’"}, {"\"", "”"}, {"<", "＜"}, {">", "＞"}, {"`", "‘"},
};

RomajiTable make_builtin() {
    RomajiTable t;
    for (const auto& row : kBase) t.add(row.input, row.output);
    // A lone n is ん when nothing can follow it (end of input, digits).
    t.add("n", "ん");
    // Doubled consonants -> っ + consonant.
    for (char c : std::string("bcdfghjklmpqrstvxyz")) t.add(std::string(2, c), "っ", std::string(1, c));
    // Repeated w is laughter (wwww), not っ + わ, which no word starts with.
    t.add("ww", "w", "w");
    // n + consonant -> ん + consonant.
    for (char c : std::string("bcdfghjklmpqrstvwxz")) t.add(std::string("n") + c, "ん", std::string(1, c));
    return t;
}

bool is_digit(char32_t c) { return (c >= U'0' && c <= U'9') || (c >= U'０' && c <= U'９'); }

}  // namespace

const RomajiTable& RomajiTable::builtin() {
    static const RomajiTable table = make_builtin();
    return table;
}

void RomajiTable::add(std::string input, std::string output, std::string next) {
    for (std::size_t i = 1; i < input.size(); ++i) prefixes_.insert(input.substr(0, i));
    exact_[std::move(input)] = Row{std::move(output), std::move(next)};
}

const RomajiTable::Row* RomajiTable::exact(std::string_view input) const {
    auto it = exact_.find(std::string(input));
    return it == exact_.end() ? nullptr : &it->second;
}

bool RomajiTable::is_prefix(std::string_view input) const {
    return prefixes_.count(std::string(input)) != 0;
}

void Composer::push(char32_t key) {
    if (key < 0x80) key = static_cast<char32_t>(std::tolower(static_cast<int>(key)));
    utf8::append(pending_, key);
    resolve(false);
    if (is_digit(key)) number_separator();
}

void Composer::push(std::string_view keys) {
    std::size_t i = 0;
    while (i < keys.size()) push(utf8::next(keys, i));
}

void Composer::flush() { resolve(true); }

void Composer::resolve(bool flush) {
    // A table row can push back its own input forever; bound the work.
    std::size_t budget = 64 + 4 * pending_.size();
    while (!pending_.empty()) {
        if (budget == 0) {
            kana_ += pending_;
            pending_.clear();
            return;
        }
        --budget;
        if (!flush && table_->is_prefix(pending_)) return;  // wait for more input
        if (const auto* row = table_->exact(pending_)) {
            kana_ += row->output;
            pending_ = row->next;
            continue;
        }
        // No row matches the whole input: take the longest row that matches
        // its start ("n" in "n1"), or else emit one character as typed.
        bool matched = false;
        auto bounds = utf8::boundaries(pending_);
        for (std::size_t k = bounds.size() - 2; k >= 1; --k) {
            std::size_t len = bounds[k];
            if (const auto* row = table_->exact(std::string_view(pending_).substr(0, len))) {
                kana_ += row->output;
                pending_ = row->next + pending_.substr(len);
                matched = true;
                break;
            }
            if (k == 1) break;
        }
        if (!matched) {
            std::size_t n = utf8::seq_len(static_cast<unsigned char>(pending_[0]));
            kana_ += pending_.substr(0, n);
            pending_.erase(0, n);
        }
    }
}

// Between digits, 。 、 and ： become ASCII . , and : ("5.5", "1,000",
// "10:30"); elsewhere they stay Japanese.
void Composer::number_separator() {
    std::u32string k = utf8::decode(kana_);
    if (k.size() < 3) return;
    char32_t last = k[k.size() - 1], sep = k[k.size() - 2], before = k[k.size() - 3];
    if (!is_digit(last) || !is_digit(before)) return;
    char32_t ascii;
    switch (sep) {
    case U'。': case U'．': ascii = U'.'; break;
    case U'、': case U'，': ascii = U','; break;
    case U'：': ascii = U':'; break;
    default: return;
    }
    k[k.size() - 2] = ascii;
    kana_ = utf8::encode(k);
}

bool Composer::backspace() {
    if (utf8::pop_back(pending_)) return true;
    return utf8::pop_back(kana_);
}

void Composer::clear() {
    kana_.clear();
    pending_.clear();
}

std::string romaji_to_hiragana(std::string_view romaji, const RomajiTable& table) {
    Composer c(table);
    c.push(romaji);
    c.flush();
    return c.kana();
}

}  // namespace lightim
