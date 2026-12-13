// Input session: key presses -> preedit, candidates and committed text.
// Front ends (fcitx5, IBus) only translate their key events into Key and
// draw what the session reports, so the behaviour lives here and is tested
// without a display.
#pragma once

#include "lightim/converter.h"
#include "lightim/romaji.h"
#include "lightim/typo.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lightim {

enum class KeyCode {
    Char,  // a printable character in Key::ch
    Space,
    Enter,
    Backspace,
    Delete,
    Escape,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
    PageUp,
    PageDown,
    Tab,
    F6,   // hiragana
    F7,   // katakana
    F8,   // half-width katakana
    F9,   // full-width alphabet
    F10,  // half-width alphabet
};

struct Key {
    KeyCode code = KeyCode::Char;
    char32_t ch = 0;
    bool shift = false;
    bool ctrl = false;

    static Key character(char32_t c) { return Key{KeyCode::Char, c, false, false}; }
    static Key of(KeyCode code, bool shift = false) { return Key{code, 0, shift, false}; }
};

struct Preedit {
    struct Span {
        std::size_t start;  // bytes
        std::size_t end;
        bool focused;  // the bunsetsu being converted
    };
    std::string text;
    std::vector<Span> spans;  // one per bunsetsu when converting, else one
    std::size_t cursor = 0;   // bytes
};

struct CandidateList {
    std::vector<std::string> items;  // the current page
    std::size_t selected = 0;        // index in items
    std::size_t page = 0;
    std::size_t pages = 0;
    bool visible = false;
};

struct SessionOptions {
    std::size_t page_size = 9;
    bool typo_correction = true;
    std::chrono::milliseconds typo_budget{40};
};

class Session {
public:
    explicit Session(Converter& conv, SessionOptions options = {});

    // Handles a key. Returns false when the key is not for the IME (it
    // should reach the application), true when it was consumed.
    bool process(const Key& key);
    // Text to commit to the application since the last call.
    std::string take_commit();

    Preedit preedit() const;
    CandidateList candidates() const;
    bool empty() const { return state_ == State::Empty; }
    bool converting() const { return state_ == State::Converting; }

    // Commits whatever is shown (when the input field loses focus).
    void commit_all();
    // Drops the composition.
    void reset();

    // Selects candidate `index` of the current page (mouse click).
    bool select_on_page(std::size_t index);

private:
    enum class State { Empty, Composing, Converting };
    struct Seg {
        std::string reading;
        std::vector<std::string> cands;
        std::size_t selected = 0;
        bool expanded = false;
        bool chosen = false;  // the user picked a candidate
    };

    bool process_composing(const Key& key);
    bool process_converting(const Key& key);
    void insert_char(char32_t c);
    std::string composing_kana() const;  // flushed
    void settle();
    void start_conversion();
    void set_segments(const Conversion& conv, std::size_t from);
    void expand(Seg& s);
    void move_candidate(int delta);
    void move_page(int delta);
    void resize(int delta);
    void transliterate(KeyCode code);
    void commit_conversion();
    void cancel_conversion();
    void commit_composing();
    bool raw_matches(const std::string& kana) const;

    Converter& conv_;
    SessionOptions options_;
    State state_ = State::Empty;

    // Composing: before + composer (at the caret) + after.
    std::string before_;
    Composer composer_;
    std::string after_;
    std::string raw_;  // keys typed for this composition, for typo correction
    bool edited_ = false;
    bool typo_off_ = false;

    // Converting.
    std::vector<Seg> segs_;
    std::size_t focus_ = 0;
    bool window_ = false;
    std::string original_kana_;
    std::optional<Correction> correction_;

    std::string commit_;
};

// Dictionary, learning and converter together, as a front end needs them.
class Engine {
public:
    // Opens the dictionary (and learning file, if `history_path` is not
    // empty). Returns null and sets `error` on failure.
    static std::unique_ptr<Engine> open(const std::string& dict_path, const std::string& history_path,
                                        std::string* error);
    // The first readable system.dict of $LIGHTIM_DICT, the build's data
    // directory and the XDG data directories.
    static std::string find_dictionary();
    // $XDG_DATA_HOME/light-im/history.tsv (or ~/.local/share/...).
    static std::string default_history_path();

    Converter& converter() { return *converter_; }
    UserHistory& history() { return history_; }
    // Saves learning if it changed.
    void save();

private:
    std::unique_ptr<Dictionary> dict_;
    UserHistory history_;
    std::unique_ptr<Converter> converter_;
};

}  // namespace lightim
