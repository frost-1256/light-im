// light-im for fcitx5.
//
// A thin front end: fcitx5 key events become lightim::Key, the per input
// context Session decides what happens, and its preedit and candidate page
// are shown with fcitx5's standard input panel. Only APIs present in fcitx5
// 5.0 are used, so it builds on the oldest supported distributions.
#include "lightim/session.h"

#include <fcitx-utils/key.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/textformatflags.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>

#include <chrono>
#include <memory>
#include <string>

namespace {

FCITX_DEFINE_LOG_CATEGORY(lightim_log, "lightim");
#define LIGHTIM_WARN() FCITX_LOGC(lightim_log, Warn)

class LightImEngine;

class LightImState : public fcitx::InputContextProperty {
public:
    explicit LightImState(lightim::Converter* conv) {
        if (conv) session.reset(new lightim::Session(*conv));
    }
    std::unique_ptr<lightim::Session> session;
};

// One candidate of the current page; a click picks it.
class LightImCandidate : public fcitx::CandidateWord {
public:
    LightImCandidate(LightImEngine* engine, std::size_t index, const std::string& text)
        : fcitx::CandidateWord(fcitx::Text(text)), engine_(engine), index_(index) {}
    void select(fcitx::InputContext* ic) const override;

private:
    LightImEngine* engine_;
    std::size_t index_;
};

class LightImEngine : public fcitx::InputMethodEngine {
public:
    explicit LightImEngine(fcitx::Instance* instance)
        : instance_(instance),
          factory_([this](fcitx::InputContext&) {
              return new LightImState(engine_ ? &engine_->converter() : nullptr);
          }) {
        const std::string dict = lightim::Engine::find_dictionary();
        std::string error;
        if (dict.empty()) {
            LIGHTIM_WARN() << "system.dict not found; light-im passes keys through";
        } else {
            engine_ = lightim::Engine::open(dict, lightim::Engine::default_history_path(), &error);
            if (!engine_) LIGHTIM_WARN() << "cannot open " << dict << ": " << error;
        }
        instance_->inputContextManager().registerProperty("lightimState", &factory_);
    }

    ~LightImEngine() override {
        if (engine_) engine_->save();
    }

    void keyEvent(const fcitx::InputMethodEntry&, fcitx::KeyEvent& event) override {
        if (event.isRelease()) return;
        auto* ic = event.inputContext();
        auto* s = session(ic);
        if (!s) return;
        const fcitx::Key& key = event.key();
        const auto states = key.states();
        if (states.test(fcitx::KeyState::Alt) || states.test(fcitx::KeyState::Super)) {
            // Shortcuts belong to the application; finish the composition.
            if (!s->empty()) {
                s->commit_all();
                update(ic);
            }
            return;
        }
        lightim::Key k;
        if (!translate(key, &k)) {
            if (!s->empty()) event.filterAndAccept();
            return;
        }
        if (s->process(k)) {
            event.filterAndAccept();
            update(ic);
        }
    }

    void reset(const fcitx::InputMethodEntry&, fcitx::InputContextEvent& event) override {
        auto* ic = event.inputContext();
        if (auto* s = session(ic)) {
            // Focus moved or the application reset: keep what was typed.
            if (event.type() == fcitx::EventType::InputContextFocusOut ||
                event.type() == fcitx::EventType::InputContextSwitchInputMethod)
                s->commit_all();
            else
                s->reset();
            update(ic);
        }
    }

    void deactivate(const fcitx::InputMethodEntry&, fcitx::InputContextEvent& event) override {
        if (auto* s = session(event.inputContext())) {
            s->commit_all();
            update(event.inputContext());
        }
        if (engine_) engine_->save();
    }

    void select(fcitx::InputContext* ic, std::size_t index) {
        if (auto* s = session(ic)) {
            s->select_on_page(index);
            update(ic);
        }
    }

private:
    lightim::Session* session(fcitx::InputContext* ic) {
        if (!engine_) return nullptr;
        return ic->propertyFor(&factory_)->session.get();
    }

    static bool translate(const fcitx::Key& key, lightim::Key* out) {
        using lightim::KeyCode;
        const auto states = key.states();
        out->shift = states.test(fcitx::KeyState::Shift);
        out->ctrl = states.test(fcitx::KeyState::Ctrl);
        out->ch = 0;
        switch (key.sym()) {
        case FcitxKey_space: out->code = KeyCode::Space; return true;
        case FcitxKey_Return:
        case FcitxKey_KP_Enter: out->code = KeyCode::Enter; return true;
        case FcitxKey_BackSpace: out->code = KeyCode::Backspace; return true;
        case FcitxKey_Delete: out->code = KeyCode::Delete; return true;
        case FcitxKey_Escape: out->code = KeyCode::Escape; return true;
        case FcitxKey_Left: out->code = KeyCode::Left; return true;
        case FcitxKey_Right: out->code = KeyCode::Right; return true;
        case FcitxKey_Up: out->code = KeyCode::Up; return true;
        case FcitxKey_Down: out->code = KeyCode::Down; return true;
        case FcitxKey_Home: out->code = KeyCode::Home; return true;
        case FcitxKey_End: out->code = KeyCode::End; return true;
        case FcitxKey_Page_Up: out->code = KeyCode::PageUp; return true;
        case FcitxKey_Page_Down: out->code = KeyCode::PageDown; return true;
        case FcitxKey_Tab:
        case FcitxKey_ISO_Left_Tab: out->code = KeyCode::Tab; return true;
        case FcitxKey_F6: out->code = KeyCode::F6; return true;
        case FcitxKey_F7: out->code = KeyCode::F7; return true;
        case FcitxKey_F8: out->code = KeyCode::F8; return true;
        case FcitxKey_F9: out->code = KeyCode::F9; return true;
        case FcitxKey_F10: out->code = KeyCode::F10; return true;
        default: break;
        }
        const std::uint32_t uc = fcitx::Key::keySymToUnicode(key.sym());
        if (uc < 0x20 || uc == 0x7f) return false;
        out->code = KeyCode::Char;
        out->ch = static_cast<char32_t>(uc);
        // Shift only matters for the letter itself here.
        out->shift = false;
        return true;
    }

    void update(fcitx::InputContext* ic) {
        auto* s = session(ic);
        if (!s) return;
        const std::string commit = s->take_commit();
        if (!commit.empty()) {
            ic->commitString(commit);
            maybe_save();
        }

        auto& panel = ic->inputPanel();
        panel.reset();
        const lightim::Preedit p = s->preedit();
        if (!p.text.empty()) {
            fcitx::Text text;
            for (const auto& span : p.spans) {
                fcitx::TextFormatFlags flags = fcitx::TextFormatFlag::Underline;
                if (span.focused) flags |= fcitx::TextFormatFlag::HighLight;
                text.append(p.text.substr(span.start, span.end - span.start), flags);
            }
            text.setCursor(static_cast<int>(p.cursor));
            if (ic->capabilityFlags().test(fcitx::CapabilityFlag::Preedit))
                panel.setClientPreedit(text);
            else
                panel.setPreedit(text);
        }

        const lightim::CandidateList cl = s->candidates();
        if (cl.visible && !cl.items.empty()) {
            auto list = std::make_unique<fcitx::CommonCandidateList>();
            list->setPageSize(static_cast<int>(cl.items.size()));
            list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
            list->setCursorPositionAfterPaging(fcitx::CursorPositionAfterPaging::ResetToFirst);
            for (std::size_t k = 0; k < cl.items.size(); ++k)
                list->append<LightImCandidate>(this, k, cl.items[k]);
            list->setGlobalCursorIndex(static_cast<int>(cl.selected));
            panel.setCandidateList(std::move(list));
            if (cl.pages > 1)
                panel.setAuxDown(fcitx::Text(std::to_string(cl.page + 1) + "/" + std::to_string(cl.pages)));
        }
        ic->updatePreedit();
        ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    }

    // Learning is saved on deactivation and exit, and at most every
    // minute while typing, so a crash loses little.
    void maybe_save() {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_save_ < std::chrono::minutes(1)) return;
        last_save_ = now;
        engine_->save();
    }

    fcitx::Instance* instance_;
    std::unique_ptr<lightim::Engine> engine_;
    fcitx::FactoryFor<LightImState> factory_;
    std::chrono::steady_clock::time_point last_save_ = std::chrono::steady_clock::now();
};

void LightImCandidate::select(fcitx::InputContext* ic) const { engine_->select(ic, index_); }

class LightImFactory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance* create(fcitx::AddonManager* manager) override {
        return new LightImEngine(manager->instance());
    }
};

}  // namespace

FCITX_ADDON_FACTORY(LightImFactory);
