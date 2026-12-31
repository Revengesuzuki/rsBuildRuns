// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Work that does not come to an end by itself.
//   limits time | memory | none
#include <atomic>
#include <cstring>
#include <iostream>
#include <vector>

#include "limits.hpp"

int main(int argc, char** argv) {
    const char* const what = argc > 1 ? argv[1] : "";
    limit(std::chrono::seconds(std::strcmp(what, "time") ? 60 : 1), 200);
    if (!std::strcmp(what, "none")) {
        unlimited();
        return 0;
    }
    std::vector<std::vector<char>> all;
    for (std::atomic<unsigned> n{0};; ++n) if (!std::strcmp(what, "memory") && n % 100000 == 0) all.emplace_back(1 << 20, 'x');
}
