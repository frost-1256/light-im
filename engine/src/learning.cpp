#include "lightim/learning.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace lightim {
namespace {

std::uint64_t now_ms() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

bool parse_u64(std::string_view s, std::uint64_t* out) {
    if (s.empty() || s.size() > 20) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<std::uint64_t>(c - '0');
    }
    *out = v;
    return true;
}

bool valid_field(std::string_view s) {
    return !s.empty() && s.find_first_of("\t\r\n") == std::string_view::npos;
}

}  // namespace

bool UserHistory::load(const std::string& path) {
    path_ = path;
    // stdio rather than iostreams keeps the engine free of the C++ locale
    // machinery, which matters when libstdc++ is linked in statically.
    std::FILE* in = std::fopen(path.c_str(), "rb");
    if (!in) return true;  // a missing file is an empty history
    std::string data;
    char buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, in)) > 0;) data.append(buf, n);
    const bool failed = std::ferror(in) != 0;
    std::fclose(in);
    if (failed) {
        // Anything that cannot be read must not be overwritten.
        unreadable_ = true;
        return false;
    }
    std::string_view all(data);
    while (!all.empty()) {
        std::size_t nl = all.find('\n');
        std::string_view line = all.substr(0, nl);
        all = nl == std::string_view::npos ? std::string_view() : all.substr(nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        std::string_view rest(line);
        std::string_view f[6];
        int n = 0;
        while (n < 6) {
            std::size_t tab = rest.find('\t');
            if (n == 5 || tab == std::string_view::npos) {
                f[n++] = rest;
                break;
            }
            f[n++] = rest.substr(0, tab);
            rest = rest.substr(tab + 1);
        }
        std::uint64_t lid, rid, count, last;
        if (n != 6 || !valid_field(f[0]) || !valid_field(f[1]) || !parse_u64(f[2], &lid) ||
            !parse_u64(f[3], &rid) || !parse_u64(f[4], &count) || !parse_u64(f[5], &last) || lid > 65535 ||
            rid > 65535)
            continue;
        auto& list = entries_[std::string(f[0])];
        if (list.size() >= kMaxPerReading) continue;
        list.push_back(Learned{std::string(f[1]), static_cast<std::uint16_t>(lid),
                               static_cast<std::uint16_t>(rid),
                               static_cast<std::uint32_t>(std::min<std::uint64_t>(count, 1u << 30)), last});
        ++total_;
        max_reading_bytes_ = std::max(max_reading_bytes_, f[0].size());
    }
    trim();
    dirty_ = false;
    return true;
}

bool UserHistory::save() {
    if (path_.empty() || unreadable_) return false;
    std::string data;
    for (const auto& kv : entries_)
        for (const auto& e : kv.second) {
            data += kv.first;
            data += '\t';
            data += e.surface;
            for (std::uint64_t v : {std::uint64_t{e.lid}, std::uint64_t{e.rid}, std::uint64_t{e.count}, e.last}) {
                data += '\t';
                data += std::to_string(v);
            }
            data += '\n';
        }
    std::string tmp = path_ + ".tmp";
    std::FILE* out = std::fopen(tmp.c_str(), "wb");
    if (!out) return false;
    const bool written = std::fwrite(data.data(), 1, data.size(), out) == data.size();
    if (std::fclose(out) != 0 || !written) {
        std::remove(tmp.c_str());
        return false;
    }
    if (std::rename(tmp.c_str(), path_.c_str()) != 0) return false;
    dirty_ = false;
    return true;
}

void UserHistory::learn(std::string_view reading, std::string_view surface, std::uint16_t lid,
                        std::uint16_t rid) {
    if (!valid_field(reading) || !valid_field(surface) || reading == surface) return;
    auto& list = entries_[std::string(reading)];
    std::uint64_t t = now_ms();
    for (auto& e : list) {
        if (e.surface == surface) {
            e.count = std::min<std::uint32_t>(e.count + 1, 1u << 30);
            // Keep the timestamps strictly increasing so the order is stable.
            e.last = std::max(t, e.last + 1);
            e.lid = lid;
            e.rid = rid;
            dirty_ = true;
            return;
        }
    }
    if (list.size() >= kMaxPerReading) {
        auto oldest = std::min_element(list.begin(), list.end(),
                                       [](const Learned& a, const Learned& b) { return a.last < b.last; });
        list.erase(oldest);
        --total_;
    }
    list.push_back(Learned{std::string(surface), lid, rid, 1, t});
    ++total_;
    max_reading_bytes_ = std::max(max_reading_bytes_, reading.size());
    dirty_ = true;
    trim();
}

void UserHistory::forget(std::string_view reading, std::string_view surface) {
    auto it = entries_.find(std::string(reading));
    if (it == entries_.end()) return;
    auto& list = it->second;
    auto before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Learned& e) { return e.surface == surface; }),
               list.end());
    std::size_t removed = before - list.size();
    total_ -= removed;
    if (list.empty()) entries_.erase(it);
    if (removed) dirty_ = true;
}

void UserHistory::clear() {
    entries_.clear();
    total_ = 0;
    max_reading_bytes_ = 0;
    dirty_ = true;
}

std::vector<Learned> UserHistory::lookup(std::string_view reading) const {
    auto it = entries_.find(std::string(reading));
    if (it == entries_.end()) return {};
    std::vector<Learned> out = it->second;
    std::sort(out.begin(), out.end(), [](const Learned& a, const Learned& b) { return a.last > b.last; });
    return out;
}

// Drops the least recently used entries above kMaxEntries.
void UserHistory::trim() {
    if (total_ <= kMaxEntries) return;
    std::vector<std::uint64_t> stamps;
    stamps.reserve(total_);
    for (const auto& kv : entries_)
        for (const auto& e : kv.second) stamps.push_back(e.last);
    std::size_t drop = total_ - kMaxEntries;
    std::nth_element(stamps.begin(), stamps.begin() + static_cast<std::ptrdiff_t>(drop - 1), stamps.end());
    std::uint64_t cutoff = stamps[drop - 1];
    for (auto it = entries_.begin(); it != entries_.end() && drop > 0;) {
        auto& list = it->second;
        for (auto e = list.begin(); e != list.end() && drop > 0;) {
            if (e->last <= cutoff) {
                e = list.erase(e);
                --total_;
                --drop;
            } else {
                ++e;
            }
        }
        if (list.empty()) it = entries_.erase(it);
        else ++it;
    }
    dirty_ = true;
}

}  // namespace lightim
