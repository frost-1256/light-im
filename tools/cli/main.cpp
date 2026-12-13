// light-cli: try the engine from a terminal.
//
//   light-cli romaji <romaji>             romaji -> hiragana
//   light-cli convert [-n N] <input>      conversion candidates (romaji or kana)
//   light-cli typo <romaji>               typo correction for a key sequence
//   light-cli keys <keys>                 run a session; {space} {enter} {esc}
//                                         {bs} {left} {right} {s-left}
//                                         {s-right} {down} {up} {f6}..{f10}
//   light-cli                             interactive: one romaji line at a time
//
// Options: --dict <system.dict>  --history <history.tsv>  --no-history
#include "lightim/romaji.h"
#include "lightim/session.h"
#include "lightim/typo.h"
#include "lightim/utf8.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace lightim;

namespace {

int usage() {
    std::fprintf(stderr,
                 "usage: light-cli [--dict PATH] [--history PATH | --no-history] "
                 "[romaji TEXT | convert [-n N] TEXT | typo TEXT | keys KEYS]\n");
    return 2;
}

bool is_ascii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return false;
    return true;
}

std::string reading_of(const std::string& input) { return is_ascii(input) ? romaji_to_hiragana(input) : input; }

std::string show_preedit(const Preedit& p) {
    std::string out;
    if (p.spans.size() <= 1) return p.text;
    for (const auto& s : p.spans) {
        std::string part = p.text.substr(s.start, s.end - s.start);
        out += s.focused ? "[" + part + "]" : part;
        out += "|";
    }
    if (!out.empty()) out.pop_back();
    return out;
}

bool parse_keys(const std::string& text, std::vector<Key>* keys) {
    static const std::map<std::string, Key> named = {
        {"space", Key::of(KeyCode::Space)},       {"s-space", Key::of(KeyCode::Space, true)},
        {"enter", Key::of(KeyCode::Enter)},       {"esc", Key::of(KeyCode::Escape)},
        {"bs", Key::of(KeyCode::Backspace)},      {"del", Key::of(KeyCode::Delete)},
        {"left", Key::of(KeyCode::Left)},         {"right", Key::of(KeyCode::Right)},
        {"s-left", Key::of(KeyCode::Left, true)}, {"s-right", Key::of(KeyCode::Right, true)},
        {"up", Key::of(KeyCode::Up)},             {"down", Key::of(KeyCode::Down)},
        {"home", Key::of(KeyCode::Home)},         {"end", Key::of(KeyCode::End)},
        {"pgup", Key::of(KeyCode::PageUp)},       {"pgdn", Key::of(KeyCode::PageDown)},
        {"tab", Key::of(KeyCode::Tab)},           {"f6", Key::of(KeyCode::F6)},
        {"f7", Key::of(KeyCode::F7)},             {"f8", Key::of(KeyCode::F8)},
        {"f9", Key::of(KeyCode::F9)},             {"f10", Key::of(KeyCode::F10)},
    };
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '{') {
            std::size_t close = text.find('}', i);
            if (close == std::string::npos) return false;
            auto it = named.find(text.substr(i + 1, close - i - 1));
            if (it == named.end()) {
                std::fprintf(stderr, "unknown key {%s}\n", text.substr(i + 1, close - i - 1).c_str());
                return false;
            }
            keys->push_back(it->second);
            i = close + 1;
        } else {
            keys->push_back(Key::character(utf8::next(text, i)));
        }
    }
    return true;
}

void print_conversions(Converter& conv, const std::string& input, std::size_t n) {
    const std::string reading = reading_of(input);
    auto t0 = std::chrono::steady_clock::now();
    auto results = conv.convert(reading, n);
    auto t1 = std::chrono::steady_clock::now();
    std::printf("%s  (%.2f ms)\n", reading.c_str(),
                std::chrono::duration<double, std::milli>(t1 - t0).count());
    for (std::size_t k = 0; k < results.size(); ++k) {
        std::string segs;
        for (const auto& s : results[k].segments) segs += (segs.empty() ? "" : "|") + s.surface;
        std::printf("%2zu. %s  [%s]  cost %d\n", k + 1, results[k].surface().c_str(), segs.c_str(),
                    results[k].cost);
    }
}

void print_typo(Converter& conv, const std::string& raw) {
    const std::string kana = romaji_to_hiragana(raw);
    const bool unresolved = typo::has_unresolved_romaji(kana);
    auto t0 = std::chrono::steady_clock::now();
    auto c = typo::correct(conv, raw, unresolved ? 0 : typo::kKanaMargin, std::chrono::milliseconds(1000));
    auto t1 = std::chrono::steady_clock::now();
    std::printf("%s -> %s  (%.2f ms)\n", raw.c_str(), kana.c_str(),
                std::chrono::duration<double, std::milli>(t1 - t0).count());
    if (c) std::printf("corrected: %s -> %s -> %s (gain %lld)\n", c->raw.c_str(), c->reading.c_str(),
                       c->surface.c_str(), static_cast<long long>(c->gain));
    else std::printf("no correction\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    std::string dict_path, history_path = Engine::default_history_path();
    std::vector<std::string> rest;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--dict" && i + 1 < args.size()) dict_path = args[++i];
        else if (args[i] == "--history" && i + 1 < args.size()) history_path = args[++i];
        else if (args[i] == "--no-history") history_path.clear();
        else if (args[i] == "-h" || args[i] == "--help") return usage();
        else rest.push_back(args[i]);
    }

    if (!rest.empty() && rest[0] == "romaji") {
        if (rest.size() != 2) return usage();
        std::printf("%s\n", romaji_to_hiragana(rest[1]).c_str());
        return 0;
    }

    if (dict_path.empty()) dict_path = Engine::find_dictionary();
    if (dict_path.empty()) {
        std::fprintf(stderr, "light-cli: no system.dict found; pass --dict or set LIGHTIM_DICT\n");
        return 1;
    }
    std::string error;
    auto engine = Engine::open(dict_path, history_path, &error);
    if (!engine) {
        std::fprintf(stderr, "light-cli: %s\n", error.c_str());
        return 1;
    }
    Converter& conv = engine->converter();

    if (rest.empty()) {
        std::string line;
        while (std::printf("> "), std::fflush(stdout), std::getline(std::cin, line)) {
            if (line.empty()) continue;
            print_conversions(conv, line, 5);
            if (is_ascii(line)) {
                auto c = typo::correct(conv, line, typo::has_unresolved_romaji(romaji_to_hiragana(line)) ? 0
                                                                                                        : typo::kKanaMargin);
                if (c) std::printf("typo?  %s -> %s\n", c->raw.c_str(), c->surface.c_str());
            }
        }
        return 0;
    }
    if (rest[0] == "convert") {
        std::size_t n = 5;
        std::size_t at = 1;
        if (rest.size() >= 3 && rest[1] == "-n") {
            n = static_cast<std::size_t>(std::atoi(rest[2].c_str()));
            at = 3;
        }
        if (at + 1 != rest.size()) return usage();
        print_conversions(conv, rest[at], n);
        return 0;
    }
    if (rest[0] == "typo") {
        if (rest.size() != 2) return usage();
        print_typo(conv, rest[1]);
        return 0;
    }
    if (rest[0] == "keys") {
        if (rest.size() != 2) return usage();
        std::vector<Key> keys;
        if (!parse_keys(rest[1], &keys)) return usage();
        Session session(conv);
        std::string committed;
        for (const Key& k : keys) {
            session.process(k);
            committed += session.take_commit();
        }
        Preedit p = session.preedit();
        std::printf("commit:  %s\n", committed.c_str());
        std::printf("preedit: %s\n", show_preedit(p).c_str());
        CandidateList cl = session.candidates();
        if (cl.visible) {
            for (std::size_t k = 0; k < cl.items.size(); ++k)
                std::printf("%s%zu. %s\n", k == cl.selected ? "*" : " ", k + 1, cl.items[k].c_str());
            std::printf("  page %zu/%zu\n", cl.page + 1, cl.pages);
        }
        engine->save();
        return 0;
    }
    return usage();
}
