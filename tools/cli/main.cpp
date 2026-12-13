// light-cli: try the engine from a terminal.
//
//   light-cli romaji <romaji>             romaji -> hiragana
//   light-cli convert [-n N] <input>      conversion candidates (romaji or kana)
//   light-cli typo <romaji>               typo correction for a key sequence
//   light-cli eval [-v] <evaluation.tsv>  accuracy and speed on a test set in
//                                         Mozc's evaluation.tsv format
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

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

using namespace lightim;

namespace {

int usage() {
    std::fprintf(stderr,
                 "usage: light-cli [--dict PATH] [--history PATH | --no-history] "
                 "[romaji TEXT | convert [-n N] TEXT | typo TEXT | eval [-v] TSV | keys KEYS]\n");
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

std::size_t edit_distance(const std::u32string& a, const std::u32string& b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t diag = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            std::size_t above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] != b[j - 1])});
            diag = above;
        }
    }
    return row[b.size()];
}

// Scores conversions against a test set in Mozc's evaluation.tsv format
// (status, input, Mozc output, command, argument). "Conversion Expected [N]"
// passes when the expected text is among the top N; "Conversion Match" and
// "Conversion Not Match" test the top result against a regex. Character
// accuracy is over the top-1 "Expected" cases.
int run_eval(Converter& conv, const std::string& path, bool verbose) {
    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "light-cli: cannot read %s\n", path.c_str());
        return 1;
    }
    int cases = 0, ok = 0, top1_cases = 0, top1_ok = 0;
    std::size_t chars = 0, char_errors = 0;
    double sum_ms = 0, max_ms = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string field;
        while (std::getline(ss, field, '\t')) f.push_back(field);
        if (f.size() < 5 || f[3].compare(0, 10, "Conversion") != 0) continue;
        const std::string &input = f[1], &command = f[3], &arg = f[4];
        std::size_t top_n = 1;
        const std::string expected_cmd = "Conversion Expected";
        const bool expected = command.compare(0, expected_cmd.size(), expected_cmd) == 0;
        if (expected && command.size() > expected_cmd.size())
            top_n = std::min<std::size_t>(50, std::max(1, std::atoi(command.c_str() + expected_cmd.size())));
        else if (!expected && command != "Conversion Match" && command != "Conversion Not Match")
            continue;
        auto t0 = std::chrono::steady_clock::now();
        auto results = conv.convert(input, top_n);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        sum_ms += ms;
        max_ms = std::max(max_ms, ms);
        const std::string top = results.empty() ? std::string() : results[0].surface();
        bool pass = false;
        if (expected) {
            for (const auto& r : results)
                if (r.surface() == arg) pass = true;
        } else {
            bool m = std::regex_match(top, std::regex("(?:" + arg + ")"));
            pass = command == "Conversion Match" ? m : !m;
        }
        ++cases;
        ok += pass;
        if (expected && top_n == 1) {
            ++top1_cases;
            top1_ok += pass;
            std::u32string want = utf8::decode(arg);
            chars += want.size();
            char_errors += edit_distance(utf8::decode(top), want);
        }
        if (!pass && verbose) std::printf("FAIL [%s] %s  %s -> %s\n", command.c_str(), arg.c_str(), input.c_str(), top.c_str());
    }
    if (cases == 0) {
        std::fprintf(stderr, "light-cli: no conversion cases in %s\n", path.c_str());
        return 1;
    }
    std::printf("pass: %d/%d (%.1f%%)  top-1 Expected: %d/%d (%.1f%%)  character accuracy: %.2f%%\n", ok, cases,
                100.0 * ok / cases, top1_ok, top1_cases, top1_cases ? 100.0 * top1_ok / top1_cases : 0.0,
                chars ? 100.0 * (1.0 - static_cast<double>(char_errors) / chars) : 0.0);
    std::printf("latency: mean %.3f ms, max %.3f ms\n", sum_ms / cases, max_ms);
    return 0;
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
    if (rest[0] == "eval") {
        bool verbose = rest.size() == 3 && rest[1] == "-v";
        if (rest.size() != (verbose ? 3u : 2u)) return usage();
        return run_eval(conv, rest.back(), verbose);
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
