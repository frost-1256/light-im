// Measures an fcitx5 input method addon the way a user runs it: fcitx5 runs
// in this process with its test front end, the addon is switched on, and a
// corpus of romaji sentences is typed (keys, Space to convert, Enter to
// commit). Prints memory (RSS/PSS of this process and of any helper
// processes it started), start-up time and time per key.
//
//   bench_fcitx5 --addon-dir DIR --data-dir DIR --im NAME --corpus FILE
//                [--repeat N]
//
// DIR/addon/NAME.conf and DIR/inputmethod/NAME.conf must exist in the data
// dir, and the addon library in the addon dir. Works for any input method
// addon, so light-im and Sweet IME are measured the same way.
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/testing.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>

#include "testfrontend_public.h"

#include <dirent.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

using namespace fcitx;

namespace {

struct Mem {
    long rss = 0, pss = 0, pss_anon = 0, pss_file = 0, priv = 0;  // KiB
};

Mem read_mem(pid_t pid) {
    Mem m;
    std::ifstream in("/proc/" + std::to_string(pid) + "/smaps_rollup");
    std::string key;
    long v;
    std::string unit;
    while (in >> key) {
        if (key.back() != ':') {
            std::getline(in, unit);
            continue;
        }
        if (!(in >> v)) break;
        std::getline(in, unit);
        if (key == "Rss:") m.rss = v;
        else if (key == "Pss:") m.pss = v;
        else if (key == "Pss_Anon:") m.pss_anon = v;
        else if (key == "Pss_File:") m.pss_file = v;
        else if (key == "Private_Clean:" || key == "Private_Dirty:") m.priv += v;
    }
    return m;
}

// Every process descended from this one (helper servers an addon starts).
std::vector<pid_t> descendants(pid_t root) {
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
    std::vector<pid_t> out;
    for (auto& [pid, pp] : parent) {
        for (pid_t p = pp; p > 1; p = parent.count(p) ? parent[p] : 0)
            if (p == root) {
                out.push_back(pid);
                break;
            }
    }
    return out;
}

double cpu_seconds() {
    rusage self{}, kids{};
    getrusage(RUSAGE_SELF, &self);
    getrusage(RUSAGE_CHILDREN, &kids);
    auto s = [](const timeval& t) { return t.tv_sec + t.tv_usec / 1e6; };
    return s(self.ru_utime) + s(self.ru_stime) + s(kids.ru_utime) + s(kids.ru_stime);
}

// CPU time of the helper processes still running (RUSAGE_CHILDREN only
// counts children that have exited).
double helper_cpu_seconds() {
    double total = 0;
    long tick = sysconf(_SC_CLK_TCK);
    for (pid_t pid : descendants(getpid())) {
        std::ifstream st("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        std::getline(st, line);
        auto rp = line.rfind(')');
        if (rp == std::string::npos) continue;
        std::vector<std::string> f;
        std::string tok;
        for (char c : line.substr(rp + 2)) {
            if (c == ' ') {
                f.push_back(tok);
                tok.clear();
            } else {
                tok += c;
            }
        }
        if (f.size() > 13) total += (std::atol(f[11].c_str()) + std::atol(f[12].c_str())) / double(tick);
    }
    return total;
}

void report(const char* stage) {
    Mem self = read_mem(getpid());
    Mem helpers;
    int n = 0;
    for (pid_t pid : descendants(getpid())) {
        Mem m = read_mem(pid);
        helpers.rss += m.rss;
        helpers.pss += m.pss;
        helpers.pss_anon += m.pss_anon;
        helpers.pss_file += m.pss_file;
        helpers.priv += m.priv;
        ++n;
    }
    std::printf("mem %-14s self rss=%ld pss=%ld anon=%ld file=%ld private=%ld KiB", stage, self.rss, self.pss,
                self.pss_anon, self.pss_file, self.priv);
    if (n)
        std::printf(" | %d helper(s) rss=%ld pss=%ld anon=%ld file=%ld private=%ld KiB", n, helpers.rss,
                    helpers.pss, helpers.pss_anon, helpers.pss_file, helpers.priv);
    rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    std::printf(" | total pss=%ld KiB | faults minor=%ld major=%ld\n", self.pss + helpers.pss, ru.ru_minflt,
                ru.ru_majflt);
    std::fflush(stdout);
}

// With BENCH_PAGEMAP=<part of a file name> set, prints how many pages of
// that mapped file are present, per 256 KiB of the file, to see which parts
// of a dictionary a session touches.
void report_pages() {
    const char* want = std::getenv("BENCH_PAGEMAP");
    if (!want) return;
    std::ifstream maps("/proc/self/maps");
    std::string line;
    std::FILE* pm = std::fopen("/proc/self/pagemap", "rb");
    if (!pm) return;
    const long page = sysconf(_SC_PAGESIZE);
    while (std::getline(maps, line)) {
        if (line.find(want) == std::string::npos) continue;
        unsigned long lo, hi, off;
        if (std::sscanf(line.c_str(), "%lx-%lx %*s %lx", &lo, &hi, &off) != 3) continue;
        std::printf("pages %s (offset %lu)\n", line.substr(line.rfind(' ') + 1).c_str(), off);
        const unsigned long chunk = 256 * 1024;
        long total = 0;
        for (unsigned long a = lo; a < hi; a += chunk) {
            int present = 0;
            for (unsigned long b = a; b < std::min(hi, a + chunk); b += page) {
                std::uint64_t e = 0;
                if (std::fseek(pm, static_cast<long>(b / page * 8), SEEK_SET) == 0 && std::fread(&e, 8, 1, pm) == 1 &&
                    (e >> 63))
                    ++present;
            }
            total += present;
            std::printf("%lu:%d ", (a - lo + off) / 1024, present);
        }
        std::printf("\npages present %ld (%ld KiB)\n", total, total * page / 1024);
    }
    std::fclose(pm);
}

using Clock = std::chrono::steady_clock;

struct Opts {
    std::string addon_dir, data_dir, im, corpus;
    int repeat = 1;
};

std::vector<double> romaji_us, convert_us, commit_us;

double key(AddonInstance* fe, ICUUID uuid, const char* name, std::vector<double>* bucket) {
    auto t0 = Clock::now();
    fe->call<ITestFrontend::keyEvent>(uuid, Key(name), false);
    auto t1 = Clock::now();
    fe->call<ITestFrontend::keyEvent>(uuid, Key(name), true);
    double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    if (bucket) bucket->push_back(us);
    return us;
}

void type(AddonInstance* fe, ICUUID uuid, const std::string& s) {
    for (char c : s) {
        std::string name(1, c);
        if (c == '-') name = "minus";
        else if (c == ',') name = "comma";
        else if (c == '.') name = "period";
        key(fe, uuid, name.c_str(), &romaji_us);
    }
}

void stats(const char* what, std::vector<double> v) {
    if (v.empty()) return;
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (double x : v) sum += x;
    auto pct = [&](double p) { return v[std::min(v.size() - 1, static_cast<std::size_t>(p * v.size()))]; };
    std::printf("time %-8s n=%zu mean=%.1fus median=%.1fus p95=%.1fus max=%.1fus\n", what, v.size(), sum / v.size(),
                pct(0.5), pct(0.95), v.back());
}

void run(EventDispatcher* dispatcher, Instance* instance, const Opts& o) {
    dispatcher->schedule([instance, o]() {
        auto* fe = instance->addonManager().addon("testfrontend");
        auto group = instance->inputMethodManager().currentGroup();
        group.inputMethodList().clear();
        group.inputMethodList().push_back(InputMethodGroupItem("keyboard-us"));
        group.inputMethodList().push_back(InputMethodGroupItem(o.im));
        group.setDefaultInputMethod("");
        instance->inputMethodManager().setGroup(group);
        auto uuid = fe->call<ITestFrontend::createInputContext>("bench");
        auto* ic = instance->inputContextManager().findByUUID(uuid);
        report("fcitx5-only");

        // Start-up: switch on the input method and convert one word.
        auto t0 = Clock::now();
        key(fe, uuid, "Control+space", nullptr);
        if (instance->inputMethod(ic) != o.im) {
            std::fprintf(stderr, "could not switch to %s\n", o.im.c_str());
            std::exit(1);
        }
        auto t1 = Clock::now();
        type(fe, uuid, "kyou");
        key(fe, uuid, "space", nullptr);
        auto t2 = Clock::now();
        key(fe, uuid, "Escape", nullptr);
        key(fe, uuid, "Escape", nullptr);
        key(fe, uuid, "Escape", nullptr);
        std::printf("startup switch=%.1fms first-conversion=%.1fms\n",
                    std::chrono::duration<double, std::milli>(t1 - t0).count(),
                    std::chrono::duration<double, std::milli>(t2 - t1).count());
        romaji_us.clear();
        report("after-load");

        std::ifstream in(o.corpus);
        std::vector<std::string> lines;
        for (std::string l; std::getline(in, l);)
            if (!l.empty()) lines.push_back(l);
        double cpu0 = cpu_seconds() + helper_cpu_seconds();
        auto w0 = Clock::now();
        std::size_t keys = 0;
        for (int r = 0; r < o.repeat; ++r) {
            for (const auto& l : lines) {
                type(fe, uuid, l);
                key(fe, uuid, "space", &convert_us);
                key(fe, uuid, "Return", &commit_us);
                keys += l.size() + 2;
            }
        }
        double wall = std::chrono::duration<double>(Clock::now() - w0).count();
        double cpu = cpu_seconds() + helper_cpu_seconds() - cpu0;
        report("after-typing");
        report_pages();
        std::printf("typed %zu sentences, %zu keys: wall=%.2fs cpu=%.2fs cpu/key=%.1fus\n", lines.size() * o.repeat,
                    keys, wall, cpu, cpu * 1e6 / keys);
        stats("romaji", romaji_us);
        stats("convert", convert_us);
        stats("commit", commit_us);
        instance->exit();
    });
}

}  // namespace

int main(int argc, char** argv) {
    Opts o;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string a = argv[i];
        if (a == "--addon-dir") o.addon_dir = argv[i + 1];
        else if (a == "--data-dir") o.data_dir = argv[i + 1];
        else if (a == "--im") o.im = argv[i + 1];
        else if (a == "--corpus") o.corpus = argv[i + 1];
        else if (a == "--repeat") o.repeat = std::atoi(argv[i + 1]);
    }
    if (o.addon_dir.empty() || o.data_dir.empty() || o.im.empty() || o.corpus.empty()) {
        std::fprintf(stderr, "usage: bench_fcitx5 --addon-dir DIR --data-dir DIR --im NAME --corpus FILE\n");
        return 2;
    }
    char tmpl[] = "/tmp/bench-fcitx5-XXXXXX";
    const char* home = mkdtemp(tmpl);
    setenv("XDG_DATA_HOME", home, 1);
    setenv("XDG_CONFIG_HOME", home, 1);
    setenv("XDG_CACHE_HOME", home, 1);
    setenv("HOME", home, 1);
    setupTestingEnvironment(o.data_dir, {o.addon_dir}, {o.data_dir});
    std::string enable = "--enable=testim,testfrontend,testui," + o.im;
    char arg0[] = "bench_fcitx5";
    char arg1[] = "--disable=all";
    char* args[] = {arg0, arg1, enable.data()};
    fcitx::Log::setLogRule("default=2");
    {
        Instance instance(3, args);
        instance.addonManager().registerDefaultLoader(nullptr);
        EventDispatcher dispatcher;
        dispatcher.attach(&instance.eventLoop());
        run(&dispatcher, &instance, o);
        instance.exec();
    }
    return 0;
}
