// Incremental romaji -> hiragana composer.
//
// The built-in table follows the common Japanese IME conventions (Hepburn
// and Kunrei spellings, x/l for small kana, nn and n' for ん, a doubled
// consonant for っ). It is ported from sweet-ime's romaji.rs.
#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace lightim {

class RomajiTable {
public:
    struct Row {
        std::string output;
        std::string next;  // pushed back as the start of the next input
    };

    // The built-in table.
    static const RomajiTable& builtin();

    void add(std::string input, std::string output, std::string next = "");

    const Row* exact(std::string_view input) const;
    // Whether `input` is a proper prefix of some row's input.
    bool is_prefix(std::string_view input) const;

private:
    std::unordered_map<std::string, Row> exact_;
    std::unordered_set<std::string> prefixes_;
};

class Composer {
public:
    explicit Composer(const RomajiTable& table = RomajiTable::builtin()) : table_(&table) {}

    // Types one key (an ASCII character, or any other character, which is
    // passed through).
    void push(char32_t key);
    void push(std::string_view keys);
    // Resolves trailing input (a lone n becomes ん).
    void flush();
    // Deletes the last pending key, or else the last kana. Returns false
    // when there was nothing to delete.
    bool backspace();
    void clear();

    const std::string& kana() const { return kana_; }
    const std::string& pending() const { return pending_; }
    std::string preedit() const { return kana_ + pending_; }
    bool empty() const { return kana_.empty() && pending_.empty(); }

private:
    void resolve(bool flush);
    void number_separator();

    const RomajiTable* table_;
    std::string kana_;
    std::string pending_;
};

// Converts a whole romaji string to hiragana (with the final flush).
std::string romaji_to_hiragana(std::string_view romaji,
                               const RomajiTable& table = RomajiTable::builtin());

}  // namespace lightim
