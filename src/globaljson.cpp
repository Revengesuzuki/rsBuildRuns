// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

// global.json gives versions to SDK packages that a project names without one
Extracted extractGlobalJson(const std::string& text) {
    Extracted out;
    // web projects like to call their translations global.json
    if (text.find("\"msbuild-sdks\"") == std::string::npos && text.find("\"sdk\"") == std::string::npos && text.find("\\u") == std::string::npos) {
        out.other = true;
        return out;
    }
    auto add = [&](const char* kind, const std::string& value, int line) -> Command& {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(value);
        c.line = line;
        out.commands.push_back(std::move(c));
        return out.commands.back();
    };
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() == 2 && at[0] == "msbuild-sdks" && !startsWith(lower(at[1]), "microsoft."))
            add("SDK package", at[1] + "/" + v, line).cls = Command::Class::download;
        // $host$ is the installed one
        else if (at.size() == 3 && at[0] == "sdk" && at[1] == "paths" && v != "$host$")
            add("sdk.paths", v, line).notes.push_back("the .NET SDK itself is taken from this folder when it has one");
    }};
    j.comments = true;
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
    }
    return out;
}
