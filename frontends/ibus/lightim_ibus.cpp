// light-im for IBus.
//
// ibus-daemon starts this process (with --ibus) when the light-im engine is
// chosen. Each input context gets its own LightImEngine object with its own
// lightim::Session; they share one dictionary and learning file. Only APIs
// present in IBus 1.5.19 are used, so it builds and runs on RHEL 8.
#include "lightim/session.h"
#include "lightim/utf8.h"

#include <ibus.h>
#include <glib-unix.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace {

constexpr const char* kBusName = "org.freedesktop.IBus.LightIm";
constexpr const char* kEngineName = "lightim";

lightim::Engine* g_engine = nullptr;
std::chrono::steady_clock::time_point g_last_save = std::chrono::steady_clock::now();

void save_learning(bool now) {
    if (!g_engine) return;
    const auto t = std::chrono::steady_clock::now();
    if (!now && t - g_last_save < std::chrono::minutes(1)) return;
    g_last_save = t;
    g_engine->save();
}

guint char_offset(const std::string& s, std::size_t bytes) {
    return static_cast<guint>(lightim::utf8::count(std::string_view(s).substr(0, bytes)));
}

}  // namespace

extern "C" {

struct LightImEngine {
    IBusEngine parent;
    lightim::Session* session;
};

struct LightImEngineClass {
    IBusEngineClass parent;
};

}

G_DEFINE_TYPE(LightImEngine, lightim_engine, IBUS_TYPE_ENGINE)

namespace {

LightImEngine* self(IBusEngine* e) { return reinterpret_cast<LightImEngine*>(e); }

void update(IBusEngine* engine) {
    lightim::Session* s = self(engine)->session;
    if (!s) return;

    const std::string commit = s->take_commit();
    if (!commit.empty()) {
        ibus_engine_commit_text(engine, ibus_text_new_from_string(commit.c_str()));
        save_learning(false);
    }

    const lightim::Preedit p = s->preedit();
    if (p.text.empty()) {
        ibus_engine_hide_preedit_text(engine);
    } else {
        IBusText* text = ibus_text_new_from_string(p.text.c_str());
        for (const auto& span : p.spans) {
            const guint start = char_offset(p.text, span.start), end = char_offset(p.text, span.end);
            if (span.focused && p.spans.size() > 1) {
                // The bunsetsu being converted: reversed colours, as other
                // IBus engines draw it.
                ibus_text_append_attribute(text, IBUS_ATTR_TYPE_FOREGROUND, 0xffffff, start, end);
                ibus_text_append_attribute(text, IBUS_ATTR_TYPE_BACKGROUND, 0x4a6ea9, start, end);
            } else {
                ibus_text_append_attribute(text, IBUS_ATTR_TYPE_UNDERLINE, IBUS_ATTR_UNDERLINE_SINGLE, start, end);
            }
        }
        // COMMIT: when focus moves away or the client resets, IBus commits
        // the shown text itself (see finish_composition).
        ibus_engine_update_preedit_text_with_mode(engine, text, char_offset(p.text, p.cursor), TRUE,
                                                  IBUS_ENGINE_PREEDIT_COMMIT);
    }

    const lightim::CandidateList cl = s->candidates();
    if (cl.visible && !cl.items.empty()) {
        IBusLookupTable* table = ibus_lookup_table_new(static_cast<guint>(cl.items.size()), 0, TRUE, FALSE);
        ibus_lookup_table_set_orientation(table, IBUS_ORIENTATION_VERTICAL);
        for (std::size_t k = 0; k < cl.items.size(); ++k) {
            ibus_lookup_table_append_candidate(table, ibus_text_new_from_string(cl.items[k].c_str()));
            const std::string label = std::to_string(k + 1);
            ibus_lookup_table_set_label(table, static_cast<guint>(k), ibus_text_new_from_string(label.c_str()));
        }
        ibus_lookup_table_set_cursor_pos(table, static_cast<guint>(cl.selected));
        ibus_engine_update_lookup_table(engine, table, TRUE);
        if (cl.pages > 1) {
            const std::string aux = std::to_string(cl.page + 1) + "/" + std::to_string(cl.pages);
            ibus_engine_update_auxiliary_text(engine, ibus_text_new_from_string(aux.c_str()), TRUE);
        } else {
            ibus_engine_hide_auxiliary_text(engine);
        }
    } else {
        ibus_engine_hide_lookup_table(engine);
        ibus_engine_hide_auxiliary_text(engine);
    }
}

bool translate(guint keyval, guint modifiers, lightim::Key* out) {
    using lightim::KeyCode;
    out->shift = (modifiers & IBUS_SHIFT_MASK) != 0;
    out->ctrl = (modifiers & IBUS_CONTROL_MASK) != 0;
    out->ch = 0;
    switch (keyval) {
    case IBUS_KEY_space: out->code = KeyCode::Space; return true;
    case IBUS_KEY_Return:
    case IBUS_KEY_KP_Enter: out->code = KeyCode::Enter; return true;
    case IBUS_KEY_BackSpace: out->code = KeyCode::Backspace; return true;
    case IBUS_KEY_Delete: out->code = KeyCode::Delete; return true;
    case IBUS_KEY_Escape: out->code = KeyCode::Escape; return true;
    case IBUS_KEY_Left: out->code = KeyCode::Left; return true;
    case IBUS_KEY_Right: out->code = KeyCode::Right; return true;
    case IBUS_KEY_Up: out->code = KeyCode::Up; return true;
    case IBUS_KEY_Down: out->code = KeyCode::Down; return true;
    case IBUS_KEY_Home: out->code = KeyCode::Home; return true;
    case IBUS_KEY_End: out->code = KeyCode::End; return true;
    case IBUS_KEY_Page_Up: out->code = KeyCode::PageUp; return true;
    case IBUS_KEY_Page_Down: out->code = KeyCode::PageDown; return true;
    case IBUS_KEY_Tab:
    case IBUS_KEY_ISO_Left_Tab: out->code = KeyCode::Tab; return true;
    case IBUS_KEY_F6: out->code = KeyCode::F6; return true;
    case IBUS_KEY_F7: out->code = KeyCode::F7; return true;
    case IBUS_KEY_F8: out->code = KeyCode::F8; return true;
    case IBUS_KEY_F9: out->code = KeyCode::F9; return true;
    case IBUS_KEY_F10: out->code = KeyCode::F10; return true;
    default: break;
    }
    const gunichar uc = ibus_keyval_to_unicode(keyval);
    if (uc < 0x20 || uc == 0x7f) return false;
    out->code = KeyCode::Char;
    out->ch = static_cast<char32_t>(uc);
    out->shift = false;
    return true;
}

gboolean process_key_event(IBusEngine* engine, guint keyval, guint /*keycode*/, guint modifiers) {
    lightim::Session* s = self(engine)->session;
    if (!s || (modifiers & IBUS_RELEASE_MASK)) return FALSE;
    if (modifiers & (IBUS_MOD1_MASK | IBUS_SUPER_MASK | IBUS_MOD4_MASK)) {
        // Shortcuts belong to the application; finish the composition.
        if (!s->empty()) {
            s->commit_all();
            update(engine);
        }
        return FALSE;
    }
    lightim::Key k;
    if (!translate(keyval, modifiers, &k)) return s->empty() ? FALSE : TRUE;
    if (!s->process(k)) return FALSE;
    update(engine);
    return TRUE;
}

// Focus moved away, the client reset, or the engine was switched: IBus has
// committed the shown text (IBUS_ENGINE_PREEDIT_COMMIT). Finish the
// composition so a chosen candidate is learned, without sending the text
// again.
void finish_composition(IBusEngine* engine) {
    lightim::Session* s = self(engine)->session;
    if (!s || s->empty()) return;
    s->commit_all();
    s->take_commit();
    ibus_engine_hide_preedit_text(engine);
    ibus_engine_hide_lookup_table(engine);
    ibus_engine_hide_auxiliary_text(engine);
}

void focus_out(IBusEngine* engine) {
    finish_composition(engine);
    save_learning(false);
    IBUS_ENGINE_CLASS(lightim_engine_parent_class)->focus_out(engine);
}

void disable(IBusEngine* engine) {
    finish_composition(engine);
    save_learning(true);
    IBUS_ENGINE_CLASS(lightim_engine_parent_class)->disable(engine);
}

void reset(IBusEngine* engine) {
    finish_composition(engine);
    IBUS_ENGINE_CLASS(lightim_engine_parent_class)->reset(engine);
}

void candidate_clicked(IBusEngine* engine, guint index, guint /*button*/, guint /*state*/) {
    if (lightim::Session* s = self(engine)->session) {
        if (s->select_on_page(index)) update(engine);
    }
}

void destroy(IBusObject* object) {
    LightImEngine* e = reinterpret_cast<LightImEngine*>(object);
    delete e->session;
    e->session = nullptr;
    IBUS_OBJECT_CLASS(lightim_engine_parent_class)->destroy(object);
}

gboolean quit_on_signal(gpointer) {
    ibus_quit();
    return G_SOURCE_REMOVE;
}

void quit_on_disconnect(IBusBus*, gpointer) { ibus_quit(); }

}  // namespace

static void lightim_engine_class_init(LightImEngineClass* klass) {
    IBusEngineClass* engine = IBUS_ENGINE_CLASS(klass);
    engine->process_key_event = process_key_event;
    engine->focus_out = focus_out;
    engine->disable = disable;
    engine->reset = reset;
    engine->candidate_clicked = candidate_clicked;
    IBUS_OBJECT_CLASS(klass)->destroy = destroy;
}

static void lightim_engine_init(LightImEngine* e) {
    e->session = g_engine ? new lightim::Session(g_engine->converter()) : nullptr;
}

int main(int argc, char** argv) {
    gboolean ibus = FALSE;
    const GOptionEntry entries[] = {
        {"ibus", 'i', 0, G_OPTION_ARG_NONE, &ibus, "Started by ibus-daemon", nullptr},
        {nullptr, 0, 0, G_OPTION_ARG_NONE, nullptr, nullptr, nullptr},
    };
    GOptionContext* options = g_option_context_new("- light-im engine for IBus");
    g_option_context_add_main_entries(options, entries, nullptr);
    GError* error = nullptr;
    if (!g_option_context_parse(options, &argc, &argv, &error)) {
        std::fprintf(stderr, "%s\n", error->message);
        g_error_free(error);
        return 2;
    }
    g_option_context_free(options);

    std::unique_ptr<lightim::Engine> engine;
    const std::string dict = lightim::Engine::find_dictionary();
    if (dict.empty()) {
        g_warning("light-im: system.dict not found; keys pass through");
    } else {
        std::string open_error;
        engine = lightim::Engine::open(dict, lightim::Engine::default_history_path(), &open_error);
        if (!engine) g_warning("light-im: cannot open %s: %s", dict.c_str(), open_error.c_str());
    }
    g_engine = engine.get();

    ibus_init();
    IBusBus* bus = ibus_bus_new();
    if (!ibus_bus_is_connected(bus)) {
        std::fprintf(stderr, "light-im: cannot connect to ibus-daemon\n");
        return 1;
    }
    g_signal_connect(bus, "disconnected", G_CALLBACK(quit_on_disconnect), nullptr);
    g_unix_signal_add(SIGTERM, quit_on_signal, nullptr);
    g_unix_signal_add(SIGINT, quit_on_signal, nullptr);

    IBusFactory* factory = ibus_factory_new(ibus_bus_get_connection(bus));
    ibus_factory_add_engine(factory, kEngineName, lightim_engine_get_type());
    if (ibus) {
        ibus_bus_request_name(bus, kBusName, 0);
    } else {
        // Run by hand (or by the tests): register the component ourselves.
        IBusComponent* component =
            ibus_component_new(kBusName, "light-im", "0.1.0", "MIT", "light-im contributors",
                               "https://github.com/frost-1256/light-im", "", "light-im");
        ibus_component_add_engine(component, ibus_engine_desc_new(kEngineName, "light-im", "Japanese input method",
                                                                  "ja", "MIT", "light-im contributors", "",
                                                                  "default"));
        if (!ibus_bus_register_component(bus, component))
            std::fprintf(stderr, "light-im: cannot register the IBus component\n");
    }
    ibus_main();

    save_learning(true);
    g_object_unref(factory);
    g_object_unref(bus);
    return 0;
}
