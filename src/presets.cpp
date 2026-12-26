// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <functional>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

namespace {
// Options for make, Ninja or MSBuild that name another compiler
bool nativeSetting(const std::string& option) {
    const std::string l = lower(option);
    if (l == "-f" || startsWith(l, "--eval") || startsWith(l, "--file=") || startsWith(l, "--makefile=")) return true;
    for (auto* n : {"cc=", "cxx=", "shell=", "cmake_command=", "makefiles=", "-logger:", "/logger:"}) if (startsWith(l, n)) return true;
    return l.find("toolexe=") != std::string::npos || l.find("toolpath=") != std::string::npos;
}

// CMakeSettings.json, which Visual Studio reads when a folder has no presets
void settings(const std::vector<std::string>& at, const std::string& v, int line, std::string& name, const std::string& path, Extracted& out, const std::function<Command*(const std::string&, const std::string&, int)>& add) {
    if (at.empty()) return;
    const std::string field = at.size() > 2 && at[0] == "configurations" ? at[2] : at[0];
    const size_t deep = at[0] == "configurations" ? 3 : 1;
    if (field == "environments") {
        // [{"environment": "x", "PATH": "..."}]
        if (at.size() == deep + 2 && environmentSetting(at.back(), v)) add("setting environment " + at.back(), v, line);
        return;
    }
    if (field == "variables" && at.size() == deep + 2) {
        if (at.back() == "name") name = v;
        else if (at.back() == "value") {
            out.cache.push_back({tidy(v), line, name, path, Value::Scope::cache});
            if (buildSetting(name) || endsWith(name, "_EXECUTABLE")) add("setting " + name, v, line);
            else for (auto& o : loadingOptions(v, rawFlags(name))) add("compiler option", o, line);
        }
        return;
    }
    if (at.size() != deep) return;
    if (field == "cmakeToolchain" || field == "cmakeExecutable" || field == "remoteCMakeListsRoot" || (startsWith(field, "remotePre") && endsWith(field, "Command")) || field == "remotePostbuildCommand")
        add("setting " + field, v, line);
    else if (field == "cmakeCommandArgs" || field == "buildCommandArgs") {
        for (auto& w : words(v)) {
            const std::string n = startsWith(w, "-D") ? w.substr(2, w.find_first_of(":=") == std::string::npos ? std::string::npos : w.find_first_of(":=") - 2) : "";
            if (buildSetting(n) || nativeSetting(w) || w == "-C" || w == "--toolchain" || startsWith(w, "--toolchain=")) { add("setting " + field, v, line); break; }
        }
    }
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
    // folders where packages are looked up count when they are outside
    auto search = [&](const std::string& kind, const std::string& variable, const std::string& value, int line) {
        std::string rest = value;
        for (auto& own : {"$env{" + variable + "}", "$penv{" + variable + "}"}) for (size_t p; (p = rest.find(own)) != std::string::npos;) rest.erase(p, own.size());
        if (tidy(rest).empty()) return;
        if (Command* c = add(kind, value, line)) {
            c->need = Command::Need::outside;
            c->decides = c->matters = tidy(rest);
        }
    };
    const std::string name = lower(path.substr(path.find_last_of('/') + 1));
    std::string variable, last;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (name == "cmakesettings.json") { settings(at, v, line, variable, path, out, add); return; }
        if (at.size() == 2 && at[0] == "include") {
            out.links.push_back({v});
            if (Command* c = add("include", v, line)) {
                if (fileType(v) != FileType::presets) c->notes.push_back("included as CMake presets, but its name is not one rsBuildRuns reads");
                else c->need = Command::Need::outside;
            }
            return;
        }
        // tests are left out here as well
        if (at.size() < 3 || !endsWith(at[0], "Presets") || at[0] == "testPresets") return;
        const std::string& field = at[2];
        if (field == "targets" && (at.size() == 3 || at.size() == 4)) out.cache.push_back({"a build preset", line, "target " + v, path, Value::Scope::cache});
        else if (field == "variables" && at.size() == 4) { if (buildSetting(at[3])) add("preset setting " + at[3], v, line); }
        else if (at.size() == 3 && (field == "toolchainFile" || field == "cmakeExecutable" || field == "configFile")) add("preset " + field, v, line);
        else if (field == "toolset" && (at.size() == 3 || (at.size() == 4 && at[3] == "value"))) { if (ownToolset(v)) add("preset toolset", v, line); }
        else if (field == "cacheVariables" && (at.size() == 4 || (at.size() == 5 && at[4] == "value"))) {
            out.cache.push_back({tidy(v), line, at[3], path, Value::Scope::cache});
            if (buildSetting(at[3]) || endsWith(at[3], "_EXECUTABLE")) add("preset setting " + at[3], v, line);
            else if (searchFolder(at[3])) search("preset setting " + at[3], at[3], v, line);
            else if (rawFlags(at[3]) && shellInFlags(v)) add("shell command in " + at[3], v, line);
            else for (auto& o : loadingOptions(v, rawFlags(at[3]))) add("compiler option", o, line);
        } else if (field == "environment" && at.size() == 4) {
            out.vars.add(at[3], v, line);
            if (environmentSetting(at[3], v)) add("preset environment " + at[3], v, line);
            else if (searchFolder(at[3])) search("preset environment " + at[3], at[3], v, line);
            else if (endsWith(at[3], "FLAGS") && shellInFlags(v)) add("shell command in " + at[3], v, line);
            else for (auto& o : loadingOptions(v, endsWith(at[3], "FLAGS"))) add("compiler option", o, line);
        } else if (field == "nativeToolOptions" && at.size() == 4) {
            // the file of make -f is the next one
            if (last == "-f") add("preset nativeToolOptions", "-f " + v, line);
            else if (v != "-f" && nativeSetting(v)) add("preset nativeToolOptions", v, line);
            last = v;
        }
    }};
    const bool ok = j.file();
    // only these names are fixed, any other .json file has to look like one
    bool presets = name == "cmakesettings.json" || name == "cmakepresets.json" || name == "cmakeuserpresets.json";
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
