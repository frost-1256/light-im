#include "lightim/converter.h"

#include "lightim/kana.h"
#include "lightim/utf8.h"

#include <algorithm>
#include <climits>
#include <cmath>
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

Converter::Converter(const Dictionary& dict, UserHistory* history) : dict_(dict), history_(history) {}

// Calls emit(start, end, lid, rid, wcost, surface, learned, unknown) for
// every word of the lattice over `text`.
template <typename Emit>
void enumerate_nodes(const Dictionary& dict, const UserHistory* hist, std::string_view text,
                     const std::vector<std::size_t>& boundaries, Emit&& emit) {
    const std::uint16_t unk = dict.unknown_id();
    const std::vector<std::size_t> cb = utf8::boundaries(text);
    const std::size_t max_bytes = dict.max_reading_bytes();
    std::size_t ci = 0;  // index into cb
    while (ci + 1 < cb.size()) {
        const std::size_t pos = cb[ci];
        std::size_t tmp = pos;
        const char32_t c = utf8::next(text, tmp);
        if (!is_kana(c)) {
            // A run of non-kana characters becomes one node, kept as typed,
            // unless the dictionary knows it (punctuation).
            std::size_t cj = ci + 1;
            while (cj + 1 < cb.size()) {
                std::size_t t = cb[cj];
                if (is_kana(utf8::next(text, t))) break;
                ++cj;
            }
            std::size_t e = cb[cj];
            for (std::size_t b : boundaries)
                if (pos < b && b < e) e = std::min(e, b);
            std::string_view run = text.substr(pos, e - pos);
            std::uint16_t lid = unk, rid = unk;
            std::int32_t cost = Converter::kUnknownRunCost;
            bool unknown = true;
            dict.lookup(run, [&](const Entry& entry) {
                if (entry.surface == run && entry.cost < cost) {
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
        std::size_t longest_non_noun = 0;
        for (std::size_t cj = ci + 1; cj < cb.size(); ++cj) {
            const std::size_t e = cb[cj];
            if (e - pos > max_bytes) break;
            if (crosses(boundaries, pos, e)) break;
            dict.lookup(text.substr(pos, e - pos), [&](const Entry& entry) {
                if (dict.meta(entry.lid) & PosMeta::kNonNoun) longest_non_noun = std::max(longest_non_noun, e - pos);
                emit(pos, e, entry.lid, entry.rid, entry.cost, entry.surface, false, false);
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
                    emit(pos, e, slid, srid, learned_cost(4000), learned.surface, true, false);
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
                    emit(pos, e, pc.lid, pc.rid, learned_cost(pc.cost), learned.surface, true, false);
            });
        }
        // Always allow a single-character fallback to keep the lattice connected.
        const std::size_t e = cb[ci + 1];
        emit(pos, e, unk, unk, Converter::kUnknownCharCost, text.substr(pos, e - pos), false, true);
        ++ci;
    }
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
    enumerate_nodes(dict_, learning() ? history_ : nullptr, text, boundaries,
                    [&](std::size_t s, std::size_t e, std::uint16_t lid, std::uint16_t rid, std::int32_t cost,
                        std::string_view surface, bool learned, bool unknown) {
                        lat.push(Node{s, e, lid, rid, cost, std::string(surface), learned, unknown, kInf, kNone});
                    });
}

void Converter::viterbi(Lattice& lat) const {
    const std::size_t len = lat.text.size();
    for (std::size_t pos = 0; pos <= len; ++pos) {
        if (lat.begins[pos].empty() || lat.ends[pos].empty()) continue;
        for (std::uint32_t id : lat.begins[pos]) {
            Node& node = lat.nodes[id];
            std::int32_t best = kInf;
            std::uint32_t best_prev = kNone;
            for (std::uint32_t pid : lat.ends[pos]) {
                const Node& prev = lat.nodes[pid];
                if (prev.best == kInf) continue;
                std::int32_t c = sat_add(prev.best, dict_.connection(prev.rid, node.lid));
                if (c < best) {
                    best = c;
                    best_prev = pid;
                }
            }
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
    // Nodes are emitted in order of their start, so every predecessor of a
    // node is final when the node is scored.
    enumerate_nodes(dict_, learning() ? history_ : nullptr, reading, {},
                    [&](std::size_t s, std::size_t e, std::uint16_t lid, std::uint16_t rid, std::int32_t cost,
                        std::string_view, bool, bool) {
                        const auto& preds = ends[s];
                        if (preds.empty()) return;
                        std::int32_t best = kInf;
                        for (const auto& p : preds) best = std::min(best, sat_add(p.best, dict_.connection(p.rid, lid)));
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
