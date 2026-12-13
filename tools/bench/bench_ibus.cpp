// Measures an IBus engine the way a user runs it: a client input context on
// an ibus-daemon (run by bench_ibus.sh on a private bus) switches to the
// engine and types a corpus of romaji sentences (keys, Space to convert,
// Enter to commit). Prints the memory (RSS/PSS) and CPU time of the engine
// process and of any helper processes it started, and time per key.
//
//   bench_ibus ENGINE_NAME EXEC_SUBSTRING CORPUS
//
// EXEC_SUBSTRING picks the engine process out of /proc by its command line.
// Works for any IBus engine, so light-im and Sweet IME are measured the same
// way.
#include <ibus.h>

#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace {

std::string g_commit;

void on_commit(IBusInputContext*, IBusText* text, gpointer) { g_commit += ibus_text_get_text(text); }

struct Mem {
    long rss = 0, pss = 0, pss_anon = 0, pss_file = 0, pss_shmem = 0;  // KiB
};

Mem read_mem(pid_t pid) {
    Mem m;
    std::ifstream in("/proc/" + std::to_string(pid) + "/smaps_rollup");
    std::string key, rest;
    long v;
    while (in >> key) {
        if (key.back() != ':') {
            std::getline(in, rest);
            continue;
        }
        if (!(in >> v)) break;
        std::getline(in, rest);
        if (key == "Rss:") m.rss = v;
        else if (key == "Pss:") m.pss = v;
        else if (key == "Pss_Anon:") m.pss_anon = v;
        else if (key == "Pss_File:") m.pss_file = v;
        else if (key == "Pss_Shmem:") m.pss_shmem = v;
    }
    return m;
}

std::map<pid_t, pid_t> parents() {
    std::map<pid_t, pid_t> parent;
    if (DIR* d = opendir("/proc")) {
        while (dirent* e = readdir(d)) {
            pid_t pid = std::atoi(e->d_name);
            if (pid <= 0) continue;
            std::ifstream st("/proc/" + std::to_string(pid) + "/stat");
            std::string line;
            if (!std::getline(st, line)) continue;
            auto rp = line.rfind(')');
            if (rp == std::string::npos) continue;
            char state;
            pid_t ppid = 0;
            if (std::sscanf(line.c_str() + rp + 1, " %c %d", &state, &ppid) == 2) parent[pid] = ppid;
        }
        closedir(d);
    }
    return parent;
}

std::string cmdline(pid_t pid) {
    std::ifstream in("/proc/" + std::to_string(pid) + "/cmdline");
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::replace(s.begin(), s.end(), '\0', ' ');
    return s;
}

// The engine process and everything it started.
std::vector<pid_t> engine_pids(const std::string& exec) {
    auto parent = parents();
    pid_t root = 0;
    for (auto& [pid, pp] : parent)
        if (pid != getpid() && cmdline(pid).find(exec) != std::string::npos) root = pid;
    std::vector<pid_t> out;
    if (!root) return out;
    out.push_back(root);
    for (auto& [pid, pp] : parent)
        for (pid_t p = pp; p > 1; p = parent.count(p) ? parent[p] : 0)
            if (p == root) {
                out.push_back(pid);
                break;
            }
    return out;
}

double cpu_seconds(const std::vector<pid_t>& pids) {
    double total = 0;
    const long tick = sysconf(_SC_CLK_TCK);
    for (pid_t pid : pids) {
        std::ifstream st("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        std::getline(st, line);
        auto rp = line.rfind(')');
        if (rp == std::string::npos) continue;
        unsigned long utime = 0, stime = 0;
        // Fields after the command: state ppid pgrp session tty tpgid flags
        // minflt cminflt majflt cmajflt utime stime
        std::sscanf(line.c_str() + rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &utime, &stime);
        total += static_cast<double>(utime + stime) / tick;
    }
    return total;
}

void print_mem(const char* stage, const std::vector<pid_t>& pids) {
    long rss = 0, pss = 0, anon = 0, file = 0, shmem = 0;
    for (pid_t p : pids) {
        Mem m = read_mem(p);
        rss += m.rss;
        pss += m.pss;
        anon += m.pss_anon;
        file += m.pss_file;
        shmem += m.pss_shmem;
    }
    std::printf("mem %-13s processes=%zu rss=%ld pss=%ld pss_anon=%ld pss_file=%ld pss_shmem=%ld KiB\n", stage,
                pids.size(), rss, pss, anon, file, shmem);
}

void pump() {
    while (g_main_context_iteration(nullptr, FALSE)) {
    }
}

bool key(IBusInputContext* ic, guint keyval) {
    const gboolean handled = ibus_input_context_process_key_event(ic, keyval, 0, 0);
    ibus_input_context_process_key_event(ic, keyval, 0, IBUS_RELEASE_MASK);
    pump();
    return handled;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: bench_ibus ENGINE_NAME EXEC_SUBSTRING CORPUS\n");
        return 2;
    }
    const std::string engine = argv[1], exec = argv[2];
    std::vector<std::string> lines;
    {
        std::ifstream in(argv[3]);
        std::string l;
        while (std::getline(in, l))
            if (!l.empty()) lines.push_back(l);
    }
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
    IBusInputContext* ic = ibus_bus_create_input_context(bus, "bench");
    ibus_input_context_set_capabilities(ic, IBUS_CAP_PREEDIT_TEXT | IBUS_CAP_LOOKUP_TABLE | IBUS_CAP_FOCUS);
    g_signal_connect(ic, "commit-text", G_CALLBACK(on_commit), nullptr);
    ibus_input_context_focus_in(ic);
    const gint64 t0 = g_get_monotonic_time();
    ibus_input_context_set_engine(ic, engine.c_str());
    std::vector<pid_t> pids;
    for (int i = 0; i < 200 && pids.empty(); ++i) {
        pump();
        pids = engine_pids(exec);
        if (pids.empty()) g_usleep(50 * 1000);
    }
    if (pids.empty()) {
        std::printf("engine process not found\n");
        return 1;
    }
    // The first conversion includes loading the dictionary.
    key(ic, 'a');
    key(ic, IBUS_KEY_space);
    key(ic, IBUS_KEY_Escape);
    key(ic, IBUS_KEY_Escape);
    pump();
    const gint64 t1 = g_get_monotonic_time();
    g_usleep(500 * 1000);
    pids = engine_pids(exec);
    std::printf("startup switch+first conversion %.1f ms\n", (t1 - t0) / 1000.0);
    print_mem("after-load", pids);

    const double cpu0 = cpu_seconds(pids);
    const gint64 w0 = g_get_monotonic_time();
    std::size_t keys = 0, committed = 0;
    for (const std::string& line : lines) {
        for (char c : line) {
            key(ic, static_cast<guint>(static_cast<unsigned char>(c)));
            ++keys;
        }
        key(ic, IBUS_KEY_space);
        g_commit.clear();
        key(ic, IBUS_KEY_Return);
        keys += 2;
        const gint64 end = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
        while (g_commit.empty() && g_get_monotonic_time() < end) {
            pump();
            g_usleep(200);
        }
        if (!g_commit.empty()) ++committed;
    }
    const gint64 w1 = g_get_monotonic_time();
    pids = engine_pids(exec);
    const double cpu1 = cpu_seconds(pids);
    std::printf("typed %zu sentences (%zu committed), %zu keys: wall=%.2fs engine cpu=%.2fs cpu/key=%.1fus\n",
                lines.size(), committed, keys, (w1 - w0) / 1e6, cpu1 - cpu0, (cpu1 - cpu0) / keys * 1e6);
    print_mem("after-typing", pids);
    g_object_unref(ic);
    g_object_unref(bus);
    return 0;
}
