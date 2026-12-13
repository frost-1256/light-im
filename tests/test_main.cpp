#include "test.h"

#include <cstring>

int main(int argc, char** argv) {
    const char* filter = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--dict") == 0 && i + 1 < argc) lightim_test::dict_path() = argv[++i];
        else filter = argv[i];
    }
    int run = 0, failed_cases = 0, skipped = 0;
    for (const auto& c : lightim_test::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        if (c.needs_dict && lightim_test::dict_path().empty()) {
            ++skipped;
            continue;
        }
        const int before = lightim_test::failures();
        c.fn();
        ++run;
        if (lightim_test::failures() != before) {
            ++failed_cases;
            std::printf("FAIL %s\n", c.name);
        }
    }
    std::printf("%d tests, %d failed, %d skipped (no --dict)\n", run, failed_cases, skipped);
    return failed_cases == 0 ? 0 : 1;
}
