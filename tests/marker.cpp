// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Stands in for a git that must not be started. All it does is leave the file named in MARKER.
#include <cstdlib>
#include <fstream>

int main() {
    if (const char* f = std::getenv("MARKER")) std::ofstream(f) << "started\n";
    return 1;
}
