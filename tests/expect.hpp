// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <iostream>
#include <string>

inline int failed = 0, passed = 0;

inline void check(bool ok, const std::string& what) {
    ok ? ++passed : ++failed;
    if (!ok) std::cout << "FAILED: " << what << "\n";
}
template <class A, class B>
void same(const A& got, const B& want, const std::string& what) {
    check(got == want, what);
    if (!(got == want)) std::cout << "  got:  " << got << "\n  want: " << want << "\n";
}
inline int done() {
    std::cout << passed << " checks passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
