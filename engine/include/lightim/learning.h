// User learning: remembers the candidates the user picked and prefers them
// in later conversions. Stored as TSV, the same format as sweet-ime:
//   reading \t surface \t lid \t rid \t count \t last_used_ms
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lightim {

struct Learned {
    std::string surface;
    std::uint16_t lid = 0;
    std::uint16_t rid = 0;
    std::uint32_t count = 0;
    std::uint64_t last = 0;
};

class UserHistory {
public:
    static constexpr std::size_t kMaxEntries = 20000;
    static constexpr std::size_t kMaxPerReading = 64;

    UserHistory() = default;

    // Loads `path` if it exists; later save() calls write it. Returns false
    // if the file exists but cannot be read (then save() does nothing, so
    // the file is not overwritten).
    bool load(const std::string& path);
    bool save();
    void set_path(std::string path) { path_ = std::move(path); }

    void learn(std::string_view reading, std::string_view surface, std::uint16_t lid, std::uint16_t rid);
    // Forgets one learned surface.
    void forget(std::string_view reading, std::string_view surface);
    void clear();

    // Learned surfaces for exactly `reading`, most recently used first.
    std::vector<Learned> lookup(std::string_view reading) const;
    // Calls f(byte_length, const Learned&) for every learned reading that is
    // a prefix of `text`.
    template <typename F>
    void common_prefix(std::string_view text, F&& f) const {
        std::size_t limit = std::min(text.size(), max_reading_bytes_);
        for (std::size_t len = 1; len <= limit; ++len) {
            auto it = entries_.find(std::string(text.substr(0, len)));
            if (it == entries_.end()) continue;
            for (const auto& e : it->second) f(len, e);
        }
    }

    std::size_t size() const { return total_; }
    bool empty() const { return total_ == 0; }
    bool dirty() const { return dirty_; }

private:
    void trim();

    std::unordered_map<std::string, std::vector<Learned>> entries_;
    std::size_t total_ = 0;
    std::size_t max_reading_bytes_ = 0;
    std::string path_;
    bool unreadable_ = false;
    bool dirty_ = false;
};

}  // namespace lightim
