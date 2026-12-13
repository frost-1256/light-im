// light-dictc: compiles the Mozc OSS dictionary sources into a light-im
// dictionary.
//
// Usage: light-dictc <dictionary_oss dir> <output.dict> [<data dir>]
//
// <data dir> holds compounds.tsv, cost_adjustments.tsv and the word lists
// tech_terms.tsv, net_slang.tsv and vrchat.tsv (light-im's data/).

#include "lightim/dictionary.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using lightim::Dictionary;
using lightim::SourceEntry;

namespace {

std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (;;) {
        std::size_t p = line.find(sep, start);
        if (p == std::string::npos) {
            out.push_back(line.substr(start));
            return out;
        }
        out.push_back(line.substr(start, p - start));
        start = p + 1;
    }
}

[[noreturn]] void fail(const std::string& msg) { throw std::runtime_error(msg); }

long parse_int(const std::string& s, const std::string& where) {
    try {
        std::size_t used = 0;
        long v = std::stol(s, &used);
        if (used != s.size()) fail(where + ": not a number: " + s);
        return v;
    } catch (const std::logic_error&) {
        fail(where + ": not a number: " + s);
    }
}

std::int16_t clamp_cost(long v) { return static_cast<std::int16_t>(std::clamp<long>(v, 0, INT16_MAX)); }

bool read_lines(const std::string& path, std::vector<std::string>* lines) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines->push_back(std::move(line));
    }
    return true;
}

// Builds compounds using the outer POS ids of the cheapest component path
// (ported from sweet-ime's dictc).
void add_compounds(std::vector<SourceEntry>& entries, const std::vector<std::int16_t>& matrix, std::size_t dim,
                   const std::vector<std::string>& rules, const std::string& file) {
    std::stable_sort(entries.begin(), entries.end(),
                     [](const SourceEntry& a, const SourceEntry& b) { return a.reading < b.reading; });
    std::vector<SourceEntry> compounds;
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const std::string& line = rules[i];
        if (line.empty() || line[0] == '#') continue;
        const std::string where = file + ":" + std::to_string(i + 1);
        auto f = split(line, '\t');
        if (f.size() < 5 || (f.size() - 1) % 2 != 0) fail(where + ": expected reading/surface pairs and a cost");
        struct Path {
            const SourceEntry* entry;
            std::uint16_t lid;
            long cost;
        };
        std::vector<Path> paths;
        std::string reading_all, surface_all;
        for (std::size_t k = 0; k + 1 < f.size(); k += 2) {
            const std::string& reading = f[k];
            const std::string& surface = f[k + 1];
            reading_all += reading;
            surface_all += surface;
            std::vector<const SourceEntry*> matches;
            auto lo = std::lower_bound(entries.begin(), entries.end(), reading,
                                       [](const SourceEntry& e, const std::string& r) { return e.reading < r; });
            for (auto it = lo; it != entries.end() && it->reading == reading; ++it)
                if (it->surface == surface) matches.push_back(&*it);
            for (const auto& c : compounds)
                if (c.reading == reading && c.surface == surface) matches.push_back(&c);
            if (matches.empty()) fail(where + ": missing component " + reading + " " + surface);
            std::vector<Path> next;
            for (const SourceEntry* e : matches) {
                std::uint16_t lid = e->lid;
                long cost = 0;
                bool first = true;
                for (const auto& p : paths) {
                    long c = p.cost + matrix[static_cast<std::size_t>(p.entry->rid) * dim + e->lid];
                    if (first || c < cost) {
                        cost = c;
                        lid = p.lid;
                        first = false;
                    }
                }
                next.push_back({e, lid, cost + e->cost});
            }
            paths.swap(next);
        }
        const Path* best = &paths[0];
        for (const auto& p : paths)
            if (p.cost < best->cost) best = &p;
        SourceEntry c;
        c.reading = reading_all;
        c.surface = surface_all;
        c.lid = best->lid;
        c.rid = best->entry->rid;
        c.cost = clamp_cost(parse_int(f.back(), where));
        compounds.push_back(std::move(c));
    }
    for (auto& c : compounds) entries.push_back(std::move(c));
}

void adjust_costs(std::vector<SourceEntry>& entries, const std::vector<std::string>& rules, const std::string& file) {
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const std::string& line = rules[i];
        if (line.empty() || line[0] == '#') continue;
        const std::string where = file + ":" + std::to_string(i + 1);
        auto f = split(line, '\t');
        if (f.size() != 3) fail(where + ": expected reading, surface and offset");
        long offset = parse_int(f[2], where);
        bool found = false;
        for (auto& e : entries) {
            if (e.reading == f[0] && e.surface == f[1]) {
                e.cost = clamp_cost(e.cost + offset);
                found = true;
            }
        }
        if (!found) fail(where + ": no entry for " + f[0] + " " + f[1]);
    }
}

// Word lists (reading, surface, cost, optional kana form) added as common
// nouns. The optional fourth column is used by sweet-ime for typing the word
// in ASCII; light-im reads kana only, so it is ignored.
void add_word_list(std::vector<SourceEntry>& entries, std::uint16_t noun, const std::vector<std::string>& lines,
                   const std::string& file) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty() || line[0] == '#') continue;
        const std::string where = file + ":" + std::to_string(i + 1);
        auto f = split(line, '\t');
        if (f.size() < 3 || f.size() > 4) fail(where + ": expected reading, surface, cost and an optional kana form");
        SourceEntry e;
        e.reading = f[0];
        e.surface = f[1];
        e.lid = e.rid = noun;
        e.cost = clamp_cost(parse_int(f[2], where));
        entries.push_back(std::move(e));
    }
}

int run(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "usage: light-dictc <dictionary_oss dir> <output.dict> [<data dir>]\n";
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::string src = argv[1];
    const std::string out = argv[2];

    std::vector<std::string> lines;
    if (!read_lines(src + "/id.def", &lines)) fail("cannot read " + src + "/id.def");
    std::vector<std::string> features;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        std::size_t sp = lines[i].find(' ');
        if (sp == std::string::npos) fail("id.def: bad line " + std::to_string(i + 1));
        if (parse_int(lines[i].substr(0, sp), "id.def") != static_cast<long>(features.size()))
            fail("id.def is not dense at line " + std::to_string(i + 1));
        features.push_back(lines[i].substr(sp + 1));
    }
    const std::size_t dim = features.size();
    if (dim == 0 || dim > 65535) fail("POS id count out of range");

    lines.clear();
    if (!read_lines(src + "/connection_single_column.txt", &lines) || lines.empty())
        fail("cannot read connection_single_column.txt");
    if (static_cast<std::size_t>(parse_int(lines[0], "connection")) != dim)
        fail("connection matrix size differs from id.def");
    std::vector<std::int16_t> matrix;
    matrix.reserve(dim * dim);
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        long v = parse_int(lines[i], "connection");
        matrix.push_back(static_cast<std::int16_t>(std::clamp<long>(v, INT16_MIN, INT16_MAX)));
    }
    if (matrix.size() != dim * dim) fail("connection matrix has the wrong number of values");

    std::vector<SourceEntry> entries;
    for (int d = 0; d < 10; ++d) {
        char name[32];
        std::snprintf(name, sizeof name, "/dictionary%02d.txt", d);
        const std::string path = src + name;
        lines.clear();
        if (!read_lines(path, &lines)) fail("cannot read " + path);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            auto f = split(lines[i], '\t');
            if (f.size() < 5) continue;
            const std::string where = path + ":" + std::to_string(i + 1);
            long lid = parse_int(f[1], where), rid = parse_int(f[2], where);
            if (lid < 0 || rid < 0 || static_cast<std::size_t>(lid) >= dim || static_cast<std::size_t>(rid) >= dim)
                fail(where + ": POS id out of range");
            SourceEntry e;
            e.reading = f[0];
            e.lid = static_cast<std::uint16_t>(lid);
            e.rid = static_cast<std::uint16_t>(rid);
            e.cost = clamp_cost(parse_int(f[3], where));
            e.surface = f[4];
            entries.push_back(std::move(e));
        }
    }

    // Mozc's aux dictionary: words that take the POS and cost of a base
    // entry plus an offset (身に覚え from 見に覚え, -1).
    lines.clear();
    if (read_lines(src + "/aux_dictionary.tsv", &lines)) {
        std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> index;
        for (std::size_t i = 0; i < entries.size(); ++i) index[{entries[i].reading, entries[i].surface}].push_back(i);
        std::vector<SourceEntry> added;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (lines[i].empty() || lines[i][0] == '#') continue;
            auto f = split(lines[i], '\t');
            const std::string where = "aux_dictionary.tsv:" + std::to_string(i + 1);
            if (f.size() != 5) fail(where + ": expected 5 fields");
            long offset = parse_int(f[4], where);
            auto it = index.find({f[2], f[3]});
            if (it == index.end()) continue;
            for (std::size_t k : it->second) {
                SourceEntry e = entries[k];
                e.reading = f[0];
                e.surface = f[1];
                e.cost = clamp_cost(e.cost + offset);
                added.push_back(std::move(e));
            }
        }
        for (auto& e : added) entries.push_back(std::move(e));
    }

    if (argc == 4) {
        const std::string data = argv[3];
        lines.clear();
        if (!read_lines(data + "/compounds.tsv", &lines)) fail("cannot read " + data + "/compounds.tsv");
        add_compounds(entries, matrix, dim, lines, "compounds.tsv");
        lines.clear();
        if (!read_lines(data + "/cost_adjustments.tsv", &lines)) fail("cannot read " + data + "/cost_adjustments.tsv");
        adjust_costs(entries, lines, "cost_adjustments.tsv");
        auto noun = std::find(features.begin(), features.end(), "名詞,一般,*,*,*,*,*");
        if (noun == features.end()) fail("id.def has no 名詞,一般");
        for (const char* name : {"tech_terms.tsv", "net_slang.tsv", "vrchat.tsv"}) {
            lines.clear();
            if (!read_lines(data + "/" + name, &lines)) fail("cannot read " + data + "/" + name);
            add_word_list(entries, static_cast<std::uint16_t>(noun - features.begin()), lines, name);
        }
    }

    const std::size_t count = entries.size();
    std::string error;
    if (!Dictionary::build(out, std::move(entries), features, matrix, &error)) fail(error);
    std::ifstream f(out, std::ios::binary | std::ios::ate);
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::fprintf(stderr, "%zu entries, %zu POS ids -> %s (%.1f MiB) in %.2fs\n", count, dim, out.c_str(),
                 static_cast<double>(f.tellg()) / 1048576.0, secs);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "light-dictc: " << e.what() << "\n";
        return 1;
    }
}
