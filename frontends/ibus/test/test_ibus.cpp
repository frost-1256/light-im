// Client side of the IBus end-to-end test: creates an input context on a
// private ibus-daemon, switches it to light-im and types.
#include <ibus.h>

#include <cstdio>
#include <functional>
#include <string>

namespace {

std::string g_commit;
std::string g_preedit;
std::string g_first_candidate;
guint g_candidates = 0;
int g_failures = 0;

void on_commit(IBusInputContext*, IBusText* text, gpointer) { g_commit += ibus_text_get_text(text); }
void on_preedit(IBusInputContext*, IBusText* text, guint, gboolean visible, gpointer) {
    g_preedit = visible ? ibus_text_get_text(text) : "";
}
void on_hide_preedit(IBusInputContext*, gpointer) { g_preedit.clear(); }
void on_table(IBusInputContext*, IBusLookupTable* table, gboolean visible, gpointer) {
    g_candidates = visible ? ibus_lookup_table_get_number_of_candidates(table) : 0;
    if (g_candidates > 0) g_first_candidate = ibus_text_get_text(ibus_lookup_table_get_candidate(table, 0));
}
void on_hide_table(IBusInputContext*, gpointer) { g_candidates = 0; }

// Runs the main loop until `done` holds or two seconds pass.
bool wait_for(const std::function<bool()>& done) {
    const gint64 end = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    while (!done()) {
        if (g_get_monotonic_time() > end) return false;
        g_main_context_iteration(nullptr, FALSE);
        g_usleep(1000);
    }
    return true;
}

void settle() {
    const gint64 end = g_get_monotonic_time() + 100 * 1000;
    while (g_get_monotonic_time() < end) {
        while (g_main_context_iteration(nullptr, FALSE)) {
        }
        g_usleep(1000);
    }
}

bool key(IBusInputContext* ic, guint keyval) {
    const gboolean handled = ibus_input_context_process_key_event(ic, keyval, 0, 0);
    ibus_input_context_process_key_event(ic, keyval, 0, IBUS_RELEASE_MASK);
    settle();
    return handled;
}

void type(IBusInputContext* ic, const char* text) {
    for (const char* p = text; *p; ++p) key(ic, static_cast<guint>(*p));
}

void expect(bool ok, const char* what, const std::string& got) {
    if (!ok) {
        std::printf("FAIL %s (got \"%s\")\n", what, got.c_str());
        ++g_failures;
    } else {
        std::printf("ok   %s\n", what);
    }
}

}  // namespace

int main() {
    ibus_init();
    IBusBus* bus = nullptr;
    for (int i = 0; i < 50; ++i) {
        bus = ibus_bus_new();
        if (ibus_bus_is_connected(bus)) break;
        g_object_unref(bus);
        bus = nullptr;
        g_usleep(100 * 1000);
    }
    if (!bus) {
        std::printf("cannot connect to ibus-daemon\n");
        return 1;
    }
    // Wait for the engine process to register itself.
    const gchar* names[] = {"lightim", nullptr};
    bool registered = false;
    for (int i = 0; i < 100 && !registered; ++i) {
        IBusEngineDesc** descs = ibus_bus_get_engines_by_names(bus, names);
        registered = descs && descs[0];
        for (IBusEngineDesc** d = descs; d && *d; ++d) g_object_unref(*d);
        g_free(descs);
        if (!registered) g_usleep(100 * 1000);
    }
    if (!registered) {
        std::printf("light-im engine did not register\n");
        return 1;
    }

    IBusInputContext* ic = ibus_bus_create_input_context(bus, "test");
    ibus_input_context_set_capabilities(ic, IBUS_CAP_PREEDIT_TEXT | IBUS_CAP_LOOKUP_TABLE | IBUS_CAP_FOCUS);
    g_signal_connect(ic, "commit-text", G_CALLBACK(on_commit), nullptr);
    g_signal_connect(ic, "update-preedit-text", G_CALLBACK(on_preedit), nullptr);
    g_signal_connect(ic, "hide-preedit-text", G_CALLBACK(on_hide_preedit), nullptr);
    g_signal_connect(ic, "update-lookup-table", G_CALLBACK(on_table), nullptr);
    g_signal_connect(ic, "hide-lookup-table", G_CALLBACK(on_hide_table), nullptr);
    ibus_input_context_focus_in(ic);
    ibus_input_context_set_engine(ic, "lightim");
    settle();

    // Convert a sentence and commit it.
    type(ic, "kyouhaiitenkidesune");
    expect(wait_for([] { return g_preedit == "きょうはいいてんきですね"; }), "preedit shows kana", g_preedit);
    key(ic, IBUS_KEY_space);
    expect(wait_for([] { return g_preedit == "今日はいい天気ですね"; }), "Space converts", g_preedit);
    key(ic, IBUS_KEY_Return);
    expect(wait_for([] { return g_commit == "今日はいい天気ですね"; }), "Enter commits", g_commit);
    expect(wait_for([] { return g_preedit.empty(); }), "preedit cleared", g_preedit);

    // The second Space opens the candidate list; a digit picks.
    g_commit.clear();
    type(ic, "kisha");
    key(ic, IBUS_KEY_space);
    key(ic, IBUS_KEY_space);
    expect(wait_for([] { return g_candidates > 2; }), "candidate list shown", std::to_string(g_candidates));
    const std::string first = g_first_candidate;
    key(ic, '1');
    expect(wait_for([&] { return !g_commit.empty(); }) && g_commit == first, "digit picks a candidate", g_commit);

    // A typo is corrected at conversion time, and the choice is learned.
    g_commit.clear();
    type(ic, "kakuynin");
    key(ic, IBUS_KEY_space);
    key(ic, IBUS_KEY_Return);
    expect(wait_for([] { return g_commit == "確認"; }), "typo corrected", g_commit);

    // Enter on an empty composition reaches the application.
    g_commit.clear();
    expect(!key(ic, IBUS_KEY_Return), "empty Enter passes through", "");

    // Losing focus keeps what was typed: IBus commits the shown text once,
    // and the chosen candidate is learned.
    g_commit.clear();
    type(ic, "kisha");
    key(ic, IBUS_KEY_space);
    key(ic, IBUS_KEY_space);
    key(ic, IBUS_KEY_space);
    settle();
    const std::string shown = g_preedit;
    ibus_input_context_focus_out(ic);
    expect(wait_for([&] { return g_commit == shown; }), "focus out commits the shown text", g_commit);
    settle();
    expect(g_commit == shown, "and only once", g_commit);

    std::printf("%d failed\n", g_failures);
    g_object_unref(ic);
    g_object_unref(bus);
    return g_failures == 0 ? 0 : 1;
}
