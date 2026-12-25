// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <set>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

namespace {
// Cache variables that decide which program builds, or bring in more CMake code
bool cacheSetting(const std::string& n) {
    static const std::set<std::string> ok{"CMAKE_TOOLCHAIN_FILE", "VCPKG_CHAINLOAD_TOOLCHAIN_FILE", "CMAKE_MAKE_PROGRAM", "CMAKE_LINKER", "CMAKE_AR",
        "CMAKE_RANLIB", "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE"};
    return ok.count(n) || endsWith(n, "_EXECUTABLE") ||
        (startsWith(n, "CMAKE_") && toolName(n)) || (startsWith(n, "CMAKE_PROJECT_") && (endsWith(n, "_INCLUDE") || endsWith(n, "_INCLUDE_BEFORE")));
}
bool environmentSetting(const std::string& n) {
    static const std::set<std::string> ok{"CC", "CXX", "OBJC", "OBJCXX", "FC", "RC", "ASM", "ASM_NASM", "CUDACXX", "HIPCXX", "ISPC", "CSC", "SWIFTC",
        "PATH", "LD_PRELOAD", "DYLD_INSERT_LIBRARIES"};
    return ok.count(n) || cacheSetting(n);
}
// Options for make, Ninja or MSBuild that name another compiler
bool nativeSetting(const std::string& option) {
    const std::string l = lower(option);
    return l.find("toolexe=") != std::string::npos || l.find("toolpath=") != std::string::npos || startsWith(l, "cc=") || startsWith(l, "cxx=");
}
}  // namespace

Extracted extractPresets(const std::string& path, const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::presets);
    auto add = [&](const std::string& kind, const std::string& value, int line) -> Command* {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(value);
        c.line = line;
        if (c.text.empty()) return nullptr;
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    };
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() == 2 && at[0] == "include") {
            out.links.push_back({v});
            if (fileType(v) != FileType::presets)
                if (Command* c = add("include", v, line)) c->notes.push_back("included as CMake presets, but its name is not one rsBuildRuns reads");
            return;
        }
        // tests are left out here as well
        if (at.size() < 3 || !endsWith(at[0], "Presets") || at[0] == "testPresets") return;
        const std::string& field = at[2];
        if (at.size() == 3 && (field == "toolchainFile" || field == "cmakeExecutable")) add("preset " + field, v, line);
        else if (field == "cacheVariables" && (at.size() == 4 || (at.size() == 5 && at[4] == "value"))) {
            if (cacheSetting(at[3])) add("preset setting " + at[3], v, line);
        } else if (field == "environment" && at.size() == 4) {
            out.vars.add(at[3], v, line);
            if (environmentSetting(at[3])) add("preset environment " + at[3], v, line);
        } else if (field == "nativeToolOptions" && at.size() == 4 && nativeSetting(v)) add("preset nativeToolOptions", v, line);
    }};
    const bool ok = j.file();
    // only these two names are fixed, any other .json file has to look like one
    const std::string name = lower(path.substr(path.find_last_of('/') + 1));
    bool presets = name == "cmakepresets.json" || name == "cmakeuserpresets.json";
    for (auto* word : {"\"configurePresets\"", "\"buildPresets\"", "\"packagePresets\"", "\"workflowPresets\"", "\"cmakeMinimumRequired\""})
        presets = presets || text.find(word) != std::string::npos;
    if (!presets) {
        out = {};
        out.other = true;
    } else if (!ok) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
    }
    return out;
}
