#include "lightim/session.h"

#include "lightim/kana.h"
#include "lightim/utf8.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#include <sys/types.h>
#endif

namespace lightim {
namespace {

std::size_t char_count(const std::string& s) { return utf8::count(s); }

// Byte offset of the `n`th character boundary of `s`.
std::size_t byte_at(const std::string& s, std::size_t n) {
    std::size_t i = 0;
    while (n > 0 && i < s.size()) {
        utf8::next(s, i);
        --n;
    }
    return i;
}

bool is_printable(char32_t c) { return c >= 0x20 && c != 0x7f; }

}  // namespace

Session::Session(Converter& conv, SessionOptions options) : conv_(conv), options_(options) {
    if (options_.page_size == 0) options_.page_size = 9;
}

std::string Session::take_commit() {
    std::string out;
    out.swap(commit_);
    return out;
}

// ---- composing --------------------------------------------------------------

std::string Session::composing_kana() const {
    Composer c = composer_;
    c.flush();
    return before_ + c.kana() + after_;
}

void Session::settle() {
    composer_.flush();
    before_ += composer_.kana();
    composer_.clear();
}

bool Session::raw_matches(const std::string& kana) const {
    return !edited_ && !raw_.empty() && romaji_to_hiragana(raw_) == kana;
}

void Session::insert_char(char32_t c) {
    if (state_ == State::Empty) {
        before_.clear();
        after_.clear();
        composer_.clear();
        raw_.clear();
        edited_ = false;
        typo_off_ = false;
        state_ = State::Composing;
    }
    if (!after_.empty() || c >= 0x80) edited_ = true;
    composer_.push(c);
    if (c < 0x80) raw_.push_back(static_cast<char>(c));
}

void Session::commit_composing() {
    commit_ += composing_kana();
    reset();
}

void Session::reset() {
    state_ = State::Empty;
    before_.clear();
    after_.clear();
    composer_.clear();
    raw_.clear();
    edited_ = false;
    typo_off_ = false;
    segs_.clear();
    focus_ = 0;
    window_ = false;
    original_kana_.clear();
    correction_.reset();
}

bool Session::process(const Key& key) {
    switch (state_) {
    case State::Empty:
        if (key.ctrl) return false;
        if (key.code == KeyCode::Char && is_printable(key.ch) && key.ch != U' ') {
            insert_char(key.ch);
            return true;
        }
        return false;
    case State::Composing: return process_composing(key);
    case State::Converting: return process_converting(key);
    }
    return false;
}

bool Session::process_composing(const Key& key) {
    if (key.ctrl) {
        // Keep shortcuts from acting on the application mid-composition.
        return true;
    }
    switch (key.code) {
    case KeyCode::Char:
        if (key.ch == U' ') {
            start_conversion();
            return true;
        }
        if (is_printable(key.ch)) insert_char(key.ch);
        return true;
    case KeyCode::Space:
    case KeyCode::Down:
        start_conversion();
        return true;
    case KeyCode::Enter:
        commit_composing();
        return true;
    case KeyCode::Escape:
        reset();
        return true;
    case KeyCode::Backspace: {
        if (!composer_.empty()) {
            composer_.backspace();
        } else if (!utf8::pop_back(before_)) {
            return true;  // caret at the start
        }
        if (!after_.empty()) edited_ = true;
        // Drop the keys that made the deleted kana.
        if (!edited_) {
            const std::string shown = before_ + composer_.preedit();
            while (!raw_.empty()) {
                Composer c;
                c.push(raw_);
                if (c.preedit() == shown) break;
                raw_.pop_back();
            }
            if (raw_.empty() && !shown.empty()) edited_ = true;
        }
        if (before_.empty() && composer_.empty() && after_.empty()) reset();
        return true;
    }
    case KeyCode::Delete:
        settle();
        if (!after_.empty()) {
            std::size_t n = utf8::seq_len(static_cast<unsigned char>(after_[0]));
            after_.erase(0, n);
            edited_ = true;
        }
        if (before_.empty() && after_.empty()) reset();
        return true;
    case KeyCode::Left:
        settle();
        if (!before_.empty()) {
            std::string tail = before_;
            utf8::pop_back(before_);
            after_ = tail.substr(before_.size()) + after_;
            edited_ = true;
        }
        return true;
    case KeyCode::Right:
        settle();
        if (!after_.empty()) {
            std::size_t n = utf8::seq_len(static_cast<unsigned char>(after_[0]));
            before_ += after_.substr(0, n);
            after_.erase(0, n);
        }
        return true;
    case KeyCode::Home:
        settle();
        after_ = before_ + after_;
        before_.clear();
        edited_ = true;
        return true;
    case KeyCode::End:
        settle();
        before_ += after_;
        after_.clear();
        return true;
    case KeyCode::F6:
    case KeyCode::F7:
    case KeyCode::F8:
    case KeyCode::F9:
    case KeyCode::F10:
        transliterate(key.code);
        return true;
    case KeyCode::Up:
    case KeyCode::PageUp:
    case KeyCode::PageDown:
    case KeyCode::Tab:
        return true;
    }
    return true;
}

// ---- converting -------------------------------------------------------------

void Session::set_segments(const Conversion& conv, std::size_t from) {
    segs_.resize(std::min(from, segs_.size()));
    for (std::size_t k = from; k < conv.segments.size(); ++k) {
        Seg s;
        s.reading = conv.segments[k].reading;
        s.cands.push_back(conv.segments[k].surface);
        segs_.push_back(std::move(s));
    }
}

void Session::start_conversion() {
    settle();
    const std::string kana = before_ + after_;
    if (kana.empty()) {
        reset();
        return;
    }
    original_kana_ = kana;
    correction_.reset();
    if (options_.typo_correction && !typo_off_ && raw_matches(kana)) {
        const bool unresolved = typo::has_unresolved_romaji(kana);
        if (unresolved || raw_.size() >= typo::kMinKanaKeys)
            correction_ = typo::correct(conv_, raw_, unresolved ? 0 : typo::kKanaMargin, options_.typo_budget);
    }
    const std::string reading = correction_ ? correction_->reading : kana;
    Conversion c = conv_.convert_best(reading);
    segs_.clear();
    if (c.segments.empty()) {
        Seg s;
        s.reading = reading;
        s.cands.push_back(reading);
        segs_.push_back(std::move(s));
    } else {
        set_segments(c, 0);
    }
    focus_ = 0;
    window_ = false;
    state_ = State::Converting;
}

void Session::expand(Seg& s) {
    if (s.expanded) return;
    s.expanded = true;
    for (auto& c : conv_.segment_candidates(s.reading, 40))
        if (std::find(s.cands.begin(), s.cands.end(), c) == s.cands.end()) s.cands.push_back(std::move(c));
    std::string half = to_halfwidth_katakana(s.reading);
    if (std::find(s.cands.begin(), s.cands.end(), half) == s.cands.end()) s.cands.push_back(half);
}

void Session::move_candidate(int delta) {
    Seg& s = segs_[focus_];
    if (!window_) {
        window_ = true;
        expand(s);
    }
    const auto n = static_cast<long>(s.cands.size());
    long next = (static_cast<long>(s.selected) + delta) % n;
    if (next < 0) next += n;
    s.selected = static_cast<std::size_t>(next);
    s.chosen = true;
}

void Session::move_page(int delta) {
    if (!window_) return;
    Seg& s = segs_[focus_];
    const std::size_t ps = options_.page_size;
    const std::size_t pages = (s.cands.size() + ps - 1) / ps;
    long page = static_cast<long>(s.selected / ps) + delta;
    page = std::clamp(page, 0L, static_cast<long>(pages) - 1);
    s.selected = std::min(static_cast<std::size_t>(page) * ps, s.cands.size() - 1);
    s.chosen = true;
}

void Session::resize(int delta) {
    std::string reading;
    std::vector<std::size_t> starts;
    for (const auto& s : segs_) {
        starts.push_back(reading.size());
        reading += s.reading;
    }
    const std::size_t start = starts[focus_];
    const std::size_t n = char_count(segs_[focus_].reading);
    const std::size_t total = char_count(reading.substr(start));
    long next = static_cast<long>(n) + delta;
    if (next < 1 || static_cast<std::size_t>(next) > total) return;
    const std::size_t end = start + byte_at(reading.substr(start), static_cast<std::size_t>(next));
    std::vector<std::size_t> boundaries;
    for (std::size_t k = 1; k <= focus_; ++k) boundaries.push_back(starts[k]);
    if (end < reading.size()) boundaries.push_back(end);
    Conversion c = conv_.convert_best(reading, boundaries);
    // The bunsetsu before the focus keep their state when the conversion
    // split them the same way.
    bool same = c.segments.size() > focus_;
    for (std::size_t k = 0; same && k < focus_; ++k) same = c.segments[k].reading == segs_[k].reading;
    if (!same) return;
    set_segments(c, focus_);
    if (c.segments[focus_].reading != reading.substr(start, end - start)) {
        // Forced span did not form one bunsetsu (should not happen); merge.
        Seg s;
        s.reading = reading.substr(start, end - start);
        s.cands.push_back(s.reading);
        segs_.resize(focus_);
        segs_.push_back(std::move(s));
        Conversion rest = conv_.convert_best(reading.substr(end));
        for (const auto& seg : rest.segments) {
            Seg r;
            r.reading = seg.reading;
            r.cands.push_back(seg.surface);
            segs_.push_back(std::move(r));
        }
    }
    window_ = false;
}

void Session::transliterate(KeyCode code) {
    if (state_ == State::Composing) {
        settle();
        const std::string kana = before_ + after_;
        if (kana.empty()) return;
        original_kana_ = kana;
        correction_.reset();
        segs_.clear();
        Seg s;
        s.reading = kana;
        segs_.push_back(std::move(s));
        focus_ = 0;
        state_ = State::Converting;
    } else if (code == KeyCode::F9 || code == KeyCode::F10) {
        // Letters stand for the whole input; collapse to one bunsetsu.
        segs_.clear();
        Seg s;
        s.reading = original_kana_;
        segs_.push_back(std::move(s));
        focus_ = 0;
    }
    window_ = false;
    Seg& s = segs_[focus_];
    const std::string letters = raw_matches(original_kana_) && segs_.size() == 1 ? raw_ : s.reading;
    std::string form;
    switch (code) {
    case KeyCode::F6: form = katakana_to_hiragana(s.reading); break;
    case KeyCode::F7: form = hiragana_to_katakana(s.reading); break;
    case KeyCode::F8: form = to_halfwidth_katakana(s.reading); break;
    case KeyCode::F9: form = to_fullwidth_ascii(letters); break;
    default: form = to_halfwidth_ascii(letters); break;
    }
    auto it = std::find(s.cands.begin(), s.cands.end(), form);
    if (it == s.cands.end()) {
        s.cands.push_back(form);
        it = s.cands.end() - 1;
    }
    s.selected = static_cast<std::size_t>(it - s.cands.begin());
    s.chosen = false;  // transliterations are not learned
}

void Session::commit_conversion() {
    std::string text;
    for (const auto& s : segs_) text += s.cands[s.selected];
    for (const auto& s : segs_) {
        const std::string& chosen = s.cands[s.selected];
        if (s.chosen && chosen != s.reading) conv_.learn(s.reading, chosen);
    }
    if (correction_ && text == correction_->surface) conv_.learn(correction_->reading, text);
    commit_ += text;
    reset();
}

void Session::cancel_conversion() {
    const bool corrected = correction_.has_value();
    const std::string kana = original_kana_;
    const std::string raw = raw_;
    const bool edited = edited_;
    reset();
    before_ = kana;
    raw_ = raw;
    edited_ = edited;
    // After Escape, convert the reading as typed.
    typo_off_ = corrected;
    state_ = kana.empty() ? State::Empty : State::Composing;
}

bool Session::select_on_page(std::size_t index) {
    if (state_ != State::Converting || !window_) return false;
    Seg& s = segs_[focus_];
    const std::size_t at = (s.selected / options_.page_size) * options_.page_size + index;
    if (at >= s.cands.size()) return false;
    s.selected = at;
    s.chosen = true;
    window_ = false;
    if (focus_ + 1 < segs_.size()) ++focus_;
    else commit_conversion();
    return true;
}

bool Session::process_converting(const Key& key) {
    if (key.ctrl) return true;
    switch (key.code) {
    case KeyCode::Char:
        if (key.ch == U' ') {
            move_candidate(key.shift ? -1 : 1);
            return true;
        }
        if (window_ && key.ch >= U'1' && key.ch <= U'9') {
            if (select_on_page(static_cast<std::size_t>(key.ch - U'1'))) return true;
        }
        // Typing goes on: commit what is shown and start a new composition.
        commit_conversion();
        if (is_printable(key.ch)) insert_char(key.ch);
        return true;
    case KeyCode::Space:
        move_candidate(key.shift ? -1 : 1);
        return true;
    case KeyCode::Down:
        move_candidate(1);
        return true;
    case KeyCode::Up:
        move_candidate(-1);
        return true;
    case KeyCode::Tab:
        move_candidate(key.shift ? -1 : 1);
        return true;
    case KeyCode::PageDown:
        move_page(1);
        return true;
    case KeyCode::PageUp:
        move_page(-1);
        return true;
    case KeyCode::Enter:
        commit_conversion();
        return true;
    case KeyCode::Escape:
    case KeyCode::Backspace:
        if (window_) {
            window_ = false;
            return true;
        }
        cancel_conversion();
        return true;
    case KeyCode::Delete:
        cancel_conversion();
        return true;
    case KeyCode::Left:
        if (key.shift) resize(-1);
        else if (focus_ > 0) {
            --focus_;
            window_ = false;
        }
        return true;
    case KeyCode::Right:
        if (key.shift) resize(1);
        else if (focus_ + 1 < segs_.size()) {
            ++focus_;
            window_ = false;
        }
        return true;
    case KeyCode::Home:
        focus_ = 0;
        window_ = false;
        return true;
    case KeyCode::End:
        focus_ = segs_.size() - 1;
        window_ = false;
        return true;
    case KeyCode::F6:
    case KeyCode::F7:
    case KeyCode::F8:
    case KeyCode::F9:
    case KeyCode::F10:
        transliterate(key.code);
        return true;
    }
    return true;
}

// ---- output -----------------------------------------------------------------

Preedit Session::preedit() const {
    Preedit p;
    if (state_ == State::Composing) {
        p.text = before_ + composer_.preedit() + after_;
        p.cursor = before_.size() + composer_.preedit().size();
        if (!p.text.empty()) p.spans.push_back({0, p.text.size(), false});
    } else if (state_ == State::Converting) {
        for (std::size_t k = 0; k < segs_.size(); ++k) {
            const std::size_t start = p.text.size();
            p.text += segs_[k].cands[segs_[k].selected];
            p.spans.push_back({start, p.text.size(), k == focus_});
            if (k == focus_) p.cursor = start;
        }
    }
    return p;
}

CandidateList Session::candidates() const {
    CandidateList list;
    if (state_ != State::Converting || !window_) return list;
    const Seg& s = segs_[focus_];
    const std::size_t ps = options_.page_size;
    list.page = s.selected / ps;
    list.pages = (s.cands.size() + ps - 1) / ps;
    const std::size_t start = list.page * ps;
    for (std::size_t k = start; k < std::min(start + ps, s.cands.size()); ++k) list.items.push_back(s.cands[k]);
    list.selected = s.selected - start;
    list.visible = true;
    return list;
}

void Session::commit_all() {
    if (state_ == State::Composing) commit_composing();
    else if (state_ == State::Converting) commit_conversion();
}

// ---- engine -----------------------------------------------------------------

namespace {

bool readable(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f) std::fclose(f);
    return f != nullptr;
}

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string data_home() {
    std::string d = env("XDG_DATA_HOME");
    if (!d.empty()) return d;
    std::string home = env("HOME");
    return home.empty() ? std::string() : home + "/.local/share";
}

void make_dirs(const std::string& path) {
#if defined(__unix__) || defined(__APPLE__)
    for (std::size_t p = 1; p <= path.size(); ++p) {
        if (p == path.size() || path[p] == '/') mkdir(path.substr(0, p).c_str(), 0700);
    }
#else
    (void)path;
#endif
}

}  // namespace

std::string Engine::find_dictionary() {
    std::vector<std::string> paths;
    std::string e = env("LIGHTIM_DICT");
    if (!e.empty()) paths.push_back(e);
    std::string dh = data_home();
    if (!dh.empty()) paths.push_back(dh + "/light-im/system.dict");
#ifdef LIGHTIM_DATADIR
    paths.push_back(std::string(LIGHTIM_DATADIR) + "/system.dict");
#endif
    std::string dirs = env("XDG_DATA_DIRS");
    if (dirs.empty()) dirs = "/usr/local/share:/usr/share";
    std::size_t start = 0;
    while (start <= dirs.size()) {
        std::size_t colon = dirs.find(':', start);
        if (colon == std::string::npos) colon = dirs.size();
        if (colon > start) paths.push_back(dirs.substr(start, colon - start) + "/light-im/system.dict");
        start = colon + 1;
    }
    for (const auto& p : paths)
        if (readable(p)) return p;
    return std::string();
}

std::string Engine::default_history_path() {
    std::string dh = data_home();
    return dh.empty() ? std::string() : dh + "/light-im/history.tsv";
}

std::unique_ptr<Engine> Engine::open(const std::string& dict_path, const std::string& history_path,
                                     std::string* error) {
    std::unique_ptr<Engine> e(new Engine());
    e->dict_ = Dictionary::open(dict_path, error);
    if (!e->dict_) return nullptr;
    if (!history_path.empty()) e->history_.load(history_path);
    e->converter_.reset(new Converter(*e->dict_, history_path.empty() ? nullptr : &e->history_));
    return e;
}

void Engine::save() {
    if (!history_.dirty()) return;
    // Create the directory on first save.
    std::string path = default_history_path();
    if (!path.empty()) make_dirs(path.substr(0, path.rfind('/')));
    history_.save();
}

}  // namespace lightim
