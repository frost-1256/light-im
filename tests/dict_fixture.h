#pragma once

#include "lightim/converter.h"
#include "lightim/dictionary.h"
#include "test.h"

#include <memory>

// The real dictionary, opened once.
inline const lightim::Dictionary* real_dict() {
    static std::unique_ptr<lightim::Dictionary> d;
    static bool tried = false;
    if (!tried) {
        tried = true;
        std::string error;
        d = lightim::Dictionary::open(lightim_test::dict_path(), &error);
        if (!d) std::printf("  cannot open %s: %s\n", lightim_test::dict_path().c_str(), error.c_str());
    }
    return d.get();
}

// A dictionary with a handful of words, for tests that need no real data.
inline const lightim::Dictionary& tiny_dict() {
    static std::unique_ptr<lightim::Dictionary> d = [] {
        std::vector<std::string> features = {"BOS/EOS,*,*,*,*,*,*", "名詞,一般,*,*,*,*,*",
                                             "助詞,係助詞,*,*,*,*,は"};
        std::vector<std::int16_t> matrix(9, 0);
        std::vector<lightim::SourceEntry> entries = {
            {"きょう", "今日", 1, 1, 3000}, {"きょう", "京", 1, 1, 5000}, {"は", "は", 2, 2, 100},
            {"かな", "仮名", 1, 1, 3000},   {"かな", "金", 1, 1, 6000},
        };
        std::string error;
        return lightim::Dictionary::from_bytes(lightim::Dictionary::build_bytes(entries, features, matrix), &error);
    }();
    return *d;
}
