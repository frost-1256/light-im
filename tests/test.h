// A very small test framework, so the engine has no test dependency.
#pragma once

#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace lightim_test {

struct Case {
    const char* name;
    std::function<void()> fn;
    bool needs_dict;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn, bool needs_dict) {
        registry().push_back({name, std::move(fn), needs_dict});
    }
};

inline int& failures() {
    static int n = 0;
    return n;
}

// Path of the real system.dict (from --dict), empty when not given.
inline std::string& dict_path() {
    static std::string path;
    return path;
}

template <typename T>
std::string show(const T& v) {
    std::ostringstream s;
    s << v;
    return s.str();
}
inline std::string show(const std::string& v) { return "\"" + v + "\""; }
inline std::string show(const char* v) { return "\"" + std::string(v) + "\""; }
inline std::string show(bool v) { return v ? "true" : "false"; }

}  // namespace lightim_test

#define LT_CAT2(a, b) a##b
#define LT_CAT(a, b) LT_CAT2(a, b)
#define LT_TEST(name, needs)                                                                  \
    static void LT_CAT(test_, name)();                                                        \
    static lightim_test::Registrar LT_CAT(reg_, name)(#name, LT_CAT(test_, name), needs);     \
    static void LT_CAT(test_, name)()
#define TEST(name) LT_TEST(name, false)
// Runs only when the real dictionary is given with --dict.
#define DICT_TEST(name) LT_TEST(name, true)

#define CHECK(cond)                                                                           \
    do {                                                                                      \
        if (!(cond)) {                                                                        \
            std::printf("  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);            \
            ++lightim_test::failures();                                                       \
        }                                                                                     \
    } while (0)

#define CHECK_EQ(a, b)                                                                        \
    do {                                                                                      \
        const auto& lt_a = (a);                                                               \
        const auto& lt_b = (b);                                                               \
        if (!(lt_a == lt_b)) {                                                                \
            std::printf("  %s:%d: %s == %s failed: %s vs %s\n", __FILE__, __LINE__, #a, #b,   \
                        lightim_test::show(lt_a).c_str(), lightim_test::show(lt_b).c_str());  \
            ++lightim_test::failures();                                                       \
        }                                                                                     \
    } while (0)
