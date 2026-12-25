// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

// dotnet-tools.json says which package is behind "dotnet tool run x", and in which version
Extracted extractTools(const std::string& text) {
    Extracted out;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() < 3 || at[0] != "tools") return;
        if (out.tools.empty() || out.tools.back().name != at[1]) out.tools.push_back({at[1], "", line});
        Package& p = out.tools.back();
        if (at.size() == 3 && at[2] == "version") { p.version = tidy(v); p.line = line; }
        else if (at.size() == 4 && at[2] == "commands") p.commands.push_back(v);
    }};
    j.comments = true;
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
    }
    return out;
}
