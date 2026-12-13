#include "lightim/typo.h"

#include "lightim/romaji.h"
#include "lightim/utf8.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace lightim::typo {
namespace {

// QWERTY neighbours (same row and the rows above and below).
const char* neighbours(char c) {
    switch (c) {
    case 'q': return "wa";
    case 'w': return "qeas";
    case 'e': return "wrsd";
    case 'r': return "etdf";
    case 't': return "ryfg";
    case 'y': return "tugh";
    case 'u': return "yihj";
    case 'i': return "uojk";
    case 'o': return "ipkl";
    case 'p': return "ol";
    case 'a': return "qwsz";
    case 's': return "awedxz";
    case 'd': return "serfcx";
    case 'f': return "drtgvc";
    case 'g': return "ftyhbv";
    case 'h': return "gyujnb";
    case 'j': return "huikmn";
    case 'k': return "jiolm";
    case 'l': return "kop";
    case 'z': return "asx";
    case 'x': return "zsdc";
    case 'c': return "xdfv";
    case 'v': return "cfgb";
    case 'b': return "vghn";
    case 'n': return "bhjm";
    case 'm': return "njk";
    default: return "";
    }
}

// The kind of slip a variant undoes.
enum class Slip { Missing, MissingConsonant, Extra, Repeated, Swapped, Neighbour };

// Tuned in sweet-ime with its typo_eval example: dropping a key is the
// riskiest fix (it often leaves another valid word), swapping two the safest.
std::int32_t penalty(Slip s) {
    switch (s) {
    case Slip::Extra: return kEditPenalty + 1150;
    case Slip::Repeated: return kEditPenalty;
    case Slip::Swapped: return kEditPenalty - 500;
    case Slip::Missing:
    case Slip::Neighbour: return kEditPenalty;
    case Slip::MissingConsonant: return kEditPenalty + 800;
    }
    return kEditPenalty;
}

bool is_alpha(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

std::size_t letters(const Composer& c) {
    std::size_t n = 0;
    for (char ch : c.kana())
        if (is_alpha(ch)) ++n;
    return n;
}

// Keys around those that are left as letters (the y of kakuynin): a fix has
// to change one of them.
std::vector<bool> near_stray_letters(std::string_view b) {
    std::vector<bool> at(b.size() + 1, false);
    Composer composer;
    auto mark = [&](std::size_t i) {
        std::size_t lo = i >= 4 ? i - 4 : 0;
        std::size_t hi = std::min(i + 1, b.size());
        for (std::size_t k = lo; k <= hi; ++k) at[k] = true;
    };
    for (std::size_t i = 0; i < b.size(); ++i) {
        std::size_t before = letters(composer);
        composer.push(static_cast<char32_t>(static_cast<unsigned char>(b[i])));
        if (letters(composer) > before) mark(i);
    }
    std::size_t before = letters(composer);
    composer.flush();
    if (letters(composer) > before && !b.empty()) {
        mark(b.size() - 1);
        at[b.size()] = true;
    }
    return at;
}

// Keys around suspicious kana byte spans of the best path.
std::vector<bool> near_kana_spans(std::string_view b, const std::vector<std::pair<std::size_t, std::size_t>>& spans) {
    std::vector<bool> at(b.size() + 1, false);
    if (spans.empty()) return at;
    Composer composer;
    std::vector<std::size_t> key_pos{0};
    for (char ch : b) {
        composer.push(static_cast<char32_t>(static_cast<unsigned char>(ch)));
        key_pos.push_back(composer.kana().size());
    }
    composer.flush();
    const std::size_t total = composer.kana().size();
    for (const auto& span : spans) {
        std::size_t first = b.size(), last = 0;
        for (std::size_t i = 0; i < b.size(); ++i) {
            std::size_t ks = key_pos[i];
            std::size_t ke = i + 1 == b.size() ? total : key_pos[i + 1];
            if (ke >= span.first && ks <= span.second) {
                first = std::min(first, i);
                last = std::max(last, i);
            }
        }
        if (first <= last) {
            std::size_t lo = first >= 4 ? first - 4 : 0;
            std::size_t hi = std::min(last + 4, b.size());
            for (std::size_t k = lo; k <= hi; ++k) at[k] = true;
        }
    }
    return at;
}

struct Variant {
    std::string raw;
    std::string kana;
    Slip slip;
};

std::vector<Variant> edits_at(std::string_view b, const std::vector<bool>& at) {
    std::vector<Variant> out;
    std::size_t from = 0;
    while (from < at.size() && !at[from]) ++from;
    if (from > b.size()) return out;
    // Keep the composer state before each key, so a variant only reprocesses
    // the part of the input that can change.
    Composer composer;
    for (std::size_t k = 0; k < from; ++k) composer.push(static_cast<char32_t>(static_cast<unsigned char>(b[k])));
    std::vector<Composer> prefixes;
    for (std::size_t k = from; k < b.size(); ++k) {
        prefixes.push_back(composer);
        composer.push(static_cast<char32_t>(static_cast<unsigned char>(b[k])));
    }
    prefixes.push_back(composer);
    composer.flush();
    const std::string orig = composer.kana();
    std::unordered_map<std::string, std::size_t> seen;

    auto add = [&](std::size_t i, std::string_view edit, std::size_t tail_start, Slip slip) {
        if (!at[i]) return;
        Composer v = prefixes[i - from];
        for (char ch : edit) v.push(static_cast<char32_t>(static_cast<unsigned char>(ch)));
        for (std::size_t k = tail_start; k < b.size(); ++k) v.push(static_cast<char32_t>(static_cast<unsigned char>(b[k])));
        v.flush();
        const std::string& kana = v.kana();
        if (kana.empty() || kana == orig || has_unresolved_romaji(kana)) return;
        auto it = seen.find(kana);
        if (it != seen.end()) {
            Variant& prev = out[it->second];
            if (penalty(slip) < penalty(prev.slip)) {
                prev.slip = slip;
                prev.raw = std::string(b.substr(0, i)) + std::string(edit) + std::string(b.substr(tail_start));
            }
            return;
        }
        seen.emplace(kana, out.size());
        out.push_back({std::string(b.substr(0, i)) + std::string(edit) + std::string(b.substr(tail_start)), kana, slip});
    };

    // Give a missing n (ん) a chance before the broader search.
    for (std::size_t i = from; i <= b.size(); ++i) add(i, "n", i, Slip::Missing);
    for (std::size_t i = from; i < b.size(); ++i) {
        if (!is_alpha(b[i])) continue;
        bool repeated = i + 1 < b.size() && b[i + 1] == b[i];
        add(i, "", i + 1, repeated ? Slip::Repeated : Slip::Extra);
        if (i + 1 < b.size() && b[i] != b[i + 1]) {
            char sw[2] = {b[i + 1], b[i]};
            add(i, std::string_view(sw, 2), i + 2, Slip::Swapped);
        }
        for (const char* n = neighbours(b[i]); *n; ++n) add(i, std::string_view(n, 1), i + 1, Slip::Neighbour);
    }
    for (std::size_t i = from; i < b.size(); ++i) {
        char ch = b[i];
        char prev = i > 0 ? b[i - 1] : '\0';
        if (std::string_view("aiueoy").find(ch) != std::string_view::npos) {
            for (const char* o = "kstmgzdbprfwcjv"; *o; ++o) add(i, std::string_view(o, 1), i, Slip::MissingConsonant);
        } else if (ch == 'h') {
            add(i, "s", i, Slip::MissingConsonant);
            add(i, "c", i, Slip::MissingConsonant);
        } else if (ch == 's') {
            add(i, "t", i, Slip::MissingConsonant);
            if (ch != prev) add(i, "s", i, Slip::MissingConsonant);
        } else if (ch >= 'a' && ch <= 'z' && ch != 'n' && ch != prev) {
            add(i, std::string_view(&b[i], 1), i, Slip::MissingConsonant);
        }
    }
    // Other missing keys: vowels, y (yoon) and h (sh/ch).
    for (std::size_t i = from; i <= b.size(); ++i)
        for (const char* k = "aiueoyh"; *k; ++k) add(i, std::string_view(k, 1), i, Slip::Missing);
    return out;
}

std::vector<Variant> edits_for(std::string_view b, std::size_t window) {
    std::vector<bool> at = near_stray_letters(b);
    if (std::find(at.begin(), at.end(), true) == at.end()) {
        std::size_t from = b.size() > window ? b.size() - window : 0;
        for (std::size_t k = from; k < at.size(); ++k) at[k] = true;
    }
    return edits_at(b, at);
}

}  // namespace

bool has_unresolved_romaji(std::string_view reading) {
    for (char c : reading)
        if (is_alpha(c)) return true;
    return false;
}

bool has_unnatural_kana(std::string_view kana) {
    if (kana.find("んお") != std::string_view::npos) return true;
    static const std::u32string kVoiced =
        U"がぎぐげござじずぜぞだぢづでどばびぶべぼなにぬねのまみむめもらりるれろわをん";
    const std::u32string k = utf8::decode(kana);
    for (std::size_t i = 0; i + 1 < k.size(); ++i)
        if (k[i] == U'っ' && kVoiced.find(k[i + 1]) != std::u32string::npos) return true;
    return false;
}

std::vector<std::pair<std::string, std::string>> variants(std::string_view raw, std::size_t window) {
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& v : edits_for(raw, window)) out.emplace_back(std::move(v.raw), std::move(v.kana));
    return out;
}

std::optional<Correction> correct(const Converter& conv, std::string_view raw, std::int32_t margin,
                                  std::chrono::milliseconds budget) {
    const std::string typed = romaji_to_hiragana(raw);
    if (typed.empty()) return std::nullopt;
    const auto deadline = std::chrono::steady_clock::now() + budget;
    constexpr std::size_t kRecentKeys = 16;
    const bool unresolved = has_unresolved_romaji(typed);
    const bool typed_unnatural = !unresolved && has_unnatural_kana(typed);
    std::vector<Variant> vars;
    if (unresolved) {
        vars = edits_for(raw, kRecentKeys);
    } else if (raw.size() <= kRecentKeys) {
        // Skip the search when every step of the best path is a common word
        // or transition and the kana has no slip pattern.
        if (!typed_unnatural && conv.suspicious_spans(typed, 3800).empty()) return std::nullopt;
        vars = edits_for(raw, kRecentKeys);
    } else {
        // Longer input: only look around high-cost parts of the best path.
        std::int32_t min_step = typed_unnatural ? 4800 : 4800 + std::clamp(margin - 1000, 0, 600);
        auto spans = conv.suspicious_spans(typed, min_step);
        if (spans.empty()) return std::nullopt;
        vars = edits_at(raw, near_kana_spans(raw, spans));
    }
    std::stable_sort(vars.begin(), vars.end(),
                     [](const Variant& a, const Variant& b) { return penalty(a.slip) < penalty(b.slip); });
    const std::int64_t base = conv.path_cost(typed);
    std::int64_t best_gain = INT64_MIN;
    const Variant* best = nullptr;
    for (const auto& v : vars) {
        if (std::chrono::steady_clock::now() >= deadline) break;
        const std::int64_t min_gain =
            typed_unnatural && !has_unnatural_kana(v.kana) ? std::min(margin, 1800) : margin;
        const std::int64_t gain = base - conv.path_cost(v.kana) - penalty(v.slip);
        if (gain > min_gain && gain > best_gain) {
            best_gain = gain;
            best = &v;
        }
    }
    if (!best) return std::nullopt;
    Correction c;
    c.raw = best->raw;
    c.reading = best->kana;
    c.surface = conv.convert_best(best->kana).surface();
    c.gain = best_gain;
    if (c.surface.empty()) return std::nullopt;
    return c;
}

}  // namespace lightim::typo
