// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <functional>
#include <map>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

bool nativeSetting(const std::string& option) {
    const std::string l = lower(option);
    // $(shell x) runs wherever make reads it
    if (l == "-f" || l.find("$(") != std::string::npos || logsThere(option)) return true;
    for (auto* n : {"--eval", "--file=", "--makefile=", "--directory=", "--include-dir=", "cc=", "cxx=", "shell=", "make=", "cmake_command=", "makefiles=", "ld=", "ar=", "cpp=", "qmake_cc=", "qmake_cxx=", "qmake_link=", "qmakespec=", "-logger:", "/logger:", "-l:", "/l:", "-dl:", "/dl:", "-distributedlogger:", "/distributedlogger:", "@"}) if (startsWith(l, n)) return true;
    // -Cfolder, but not a -C that waits for the next one
    if (option.size() > 2 && (startsWith(option, "-C") || startsWith(option, "-I"))) return true;
    // CXX_FLAGS=-fplugin=x wins over what CMake wrote into the makefile
    if (const size_t eq = option.find('='); eq != std::string::npos && option[0] != '-' && option[0] != '/' && (!loadingOptions(option.substr(eq + 1), true).empty() || xcodeTool(option.substr(0, eq)))) return true;
    for (auto* n : {"-p:", "/p:", "-property:", "/property:", "-rp:", "/rp:", "-restoreproperty:", "/restoreproperty:"}) if (startsWith(l, n)) {
        const std::string name = l.substr(l.find(':') + 1, l.find('=') == std::string::npos ? std::string::npos : l.find('=') - l.find(':') - 1);
        if (startingProperty(name)) return true;
    }
    return l.find("toolexe=") != std::string::npos || l.find("toolpath=") != std::string::npos;
}

namespace {
// Does this word of rsync name the shell or the program on the other side? The shell can be the next word.
bool rsyncProgram(const std::string& w) {
    if (startsWith(w, "--rsh") || startsWith(w, "--rsync-path")) return true;
    return w.size() > 1 && w[0] == '-' && w[1] != '-' && w.substr(0, w.find(' ')).find('e') != std::string::npos;
}

// Options that vcpkg gets for all packages
bool handsOn(const std::string& variable, const std::string& value) {
    if (variable == "VCPKG_INSTALL_OPTIONS") return vcpkgOptions(value);
    if (!startsWith(variable, "VCPKG_CMAKE_CONFIGURE_OPTIONS")) return false;
    std::string list = value;
    std::replace(list.begin(), list.end(), ';', ' ');
    for (auto& w : words(list)) if (startsWith(w, "-D") && buildSetting(w.substr(2, w.find_first_of(":=") == std::string::npos ? std::string::npos : w.find_first_of(":=") - 2))) return true;
    return false;
}

// CMakeSettings.json, which Visual Studio reads when a folder has no presets
void settings(const std::vector<std::string>& at, const std::string& v, int line, std::string& name, const std::string& path, Extracted& out, const std::function<Command*(const std::string&, const std::string&, int)>& add, const std::function<void(const std::string&, const std::string&, const std::string&, int)>& variable) {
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
            variable("setting ", name, v, line);
        }
        return;
    }
    if (field == "rsyncCommandArgs" || at.back() == "rsyncSingleDirectoryCommandArgs") {
        for (auto& w : words(v)) if (rsyncProgram(w)) { add("setting " + at.back(), v, line); break; }
        return;
    }
    if (at.size() != deep) return;
    if (field == "cmakeToolchain" || field == "cmakeExecutable" || field == "remoteCMakeListsRoot" || field == "cacheGenerationCommand" || field == "wslPath" || (startsWith(field, "remotePre") && endsWith(field, "Command")) || field == "remotePostbuildCommand")
        add("setting " + field, v, line);
    else if (field == "cmakeCommandArgs" || field == "buildCommandArgs") {
        const auto all = words(v);
        for (size_t i = 0; i < all.size(); ++i) {
            const std::string& w = all[i];
            // -DX=y and -D X=y
            const std::string d = startsWith(w, "-D") ? w == "-D" ? i + 1 < all.size() ? all[i + 1] : "" : w.substr(2) : "", n = d.substr(0, d.find_first_of(":="));
            const std::string to = d.find('=') == std::string::npos ? "" : d.substr(d.find('=') + 1);
            if (searchFolder(n) || !packageOf(n).empty()) { variable("setting " + field + " ", n, to, line); continue; }
            if (buildSetting(n) || uncheckedSetting(n, to) || nativeSetting(w) || w == "-C" || w == "--toolchain" || startsWith(w, "--toolchain=")) { add("setting " + field, v, line); break; }
        }
    }
}

// What the CMake extension of VS Code reads from .vscode/settings.json and .vscode/cmake-kits.json
void code(const std::vector<std::string>& at, const std::string& v, int line, bool kits, const std::string& path, Extracted& out, const std::function<Command*(const std::string&, const std::string&, int)>& add, const std::function<void(const std::string&, const std::string&, const std::string&, int)>& variable) {
    if (at.size() < (kits ? 2u : 1u)) return;
    const std::string& field = at[kits ? 1 : 0];
    const std::string& last = at.back().empty() && at.size() > 1 ? at[at.size() - 2] : at.back();
    // {"X": "y"}, {"X": {"type": "PATH", "value": "y"}} and {"X": ["y", "z"]}
    const size_t under = kits ? 2 : 1;
    if (field == "cmake.configureSettings" || field == "cmakeSettings") {
        if (at.size() <= under || at.back() == "type") return;
        out.cache.push_back({tidy(v), line, at[under], path, Value::Scope::cache});
        variable("setting ", at[under], v, line);
    } else if (field == "environmentVariables" || field == "cmake.environment" || field == "cmake.configureEnvironment" || field == "cmake.buildEnvironment") {
        if (environmentSetting(last, v)) add("setting environment " + last, v, line);
    } else if (field == "cmake.configureArgs" || field == "cmake.buildArgs" || field == "cmake.buildToolArgs") {
        const std::string d = startsWith(v, "-D") ? v.substr(2) : "", n = d.substr(0, d.find_first_of(":=")), to = d.find('=') == std::string::npos ? "" : d.substr(d.find('=') + 1);
        if (!n.empty()) variable("setting " + field + " ", n, to, line);
        else if (nativeSetting(v) || startsWith(v, "-C") || startsWith(v, "--toolchain")) add("setting " + field, v, line);
    } else if (field == "compilers" || field == "toolchainFile" || field == "environmentSetupScript" || field == "cmake.cmakePath" || field == "cmake.ctestPath" || field == "cmake.additionalKits") {
        if (v != "cmake" && v != "ctest" && v != "${workspaceFolder}/.vscode/cmake-kits.json") add("setting " + (last == field ? field : field + " " + last), v, line);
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
    auto search = [&](const std::string& kind, const std::string& variable, const std::string& value, int line, const std::string& package = "") {
        std::string rest = value;
        for (auto& own : {"$env{" + variable + "}", "$penv{" + variable + "}"}) for (size_t p; (p = rest.find(own)) != std::string::npos;) rest.erase(p, own.size());
        if (tidy(rest).empty()) return;
        if (Command* c = add(kind, value, line)) {
            c->need = Command::Need::outside;
            c->decides = c->matters = tidy(rest);
            c->package = lower(package);
        }
    };
    // something is put into this folder or file, which counts when something else runs what lies there
    auto lands = [&](const std::string& kind, const std::string& v, int line, bool isFolder) {
        const bool there = runsThere(v) || (isFolder && gitFolder(v));
        if (!there && v.find("$env{") == std::string::npos) return;
        if (Command* c = add(kind, v, line); c && !there) { c->need = Command::Need::place; c->decides = v + (isFolder ? "/" : ""); }
    };
    auto cacheVariable = [&](const std::string& kind, const std::string& n, const std::string& v, int line) {
        if (buildSetting(n) || moduleProgram(n) || endsWith(n, "_EXECUTABLE") || handsOn(n, v) || uncheckedSetting(n, v)) add(kind + n, v, line);
        else if (n.find("_OUTPUT_DIRECTORY") != std::string::npos) lands("folder for the product " + n, v, line, true);
        else if (n == "CMAKE_INSTALL_PREFIX" || n == "CMAKE_STAGING_PREFIX" || (startsWith(n, "CMAKE_INSTALL_") && endsWith(n, "DIR"))) lands("folder for the installation " + n, v, line, true);
        else if (packageCommand(n, v) || (n == "PKG_CONFIG_ARGN" && pkgConfigOptions(v)) || (n == "CMAKE_DOTNET_SDK" && ownSdk(v)) || (n == "CMAKE_GENERATOR_TOOLSET" && ownToolset(v))) add(kind + n, v, line);
        else if (n == "CMAKE_VS_GLOBALS" && !handedProperties(v).empty()) add(kind + n, v, line);
        else if (searchFolder(n)) search(kind + n, n, v, line);
        else if (sourceFolder(n)) { if (Command* c = add("folder of fetched projects", v, line)) { c->need = Command::Need::outside; c->built = false; } }
        else if (const std::string package = packageOf(n); !package.empty()) search(kind + n, n, v, line, package);
        else if (rawFlags(n) && shellInFlags(v)) add("shell command in " + n, v, line);
        else if (const auto all = loadingOptions(v, rawFlags(n)); !all.empty()) for (auto& o : all) add("compiler option", o, line);
        // -f$env{F}, known once all values are
        else if (rawFlags(n) && v.find("$env{") != std::string::npos) { if (Command* c = add("compiler option", v, line)) c->need = Command::Need::options; }
    };
    const std::string name = lower(path.substr(path.find_last_of('/') + 1));
    std::string variable, last;
    std::vector<std::string> list;  // where last was read
    // what each preset waits for, by the kind of preset and its place in the list
    using Place = std::pair<std::string, int>;
    std::map<Place, std::string> waits;
    std::vector<Place> of;
    auto condition = [&](const std::vector<std::string>& at, const std::string& v, const Place& place) {
        std::string& all = waits[place];
        all += (all.empty() ? "" : " ") + (at.size() > 3 && !at.back().empty() ? at.back() + " " : "") + v;
    };
    const bool kits = name == "cmake-kits.json", workspace = endsWith(name, ".code-workspace"), editor = kits || workspace || endsWith(lower(path), ".vscode/settings.json");
    auto read = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (workspace) { if (at.size() > 1 && at[0] == "settings") code({at.begin() + 1, at.end()}, v, line, false, path, out, add, cacheVariable); return; }
        if (editor) { code(at, v, line, kits, path, out, add, cacheVariable); return; }
        if (name == "cmakesettings.json") { settings(at, v, line, variable, path, out, add, cacheVariable); return; }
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
        // the words of one preset have nothing to do with those of the next
        if (at != list) { last.clear(); list = at; }
        const std::string& field = at[2];
        if (field == "name" && at.size() == 3) out.vars.add("presetName", v, line);
        else if (field == "vendor" && at.size() > 4) {
            // what Visual Studio reads
            const std::string& f = at.back().empty() ? at[at.size() - 2] : at.back();
            if (f == "cmakeGenerateCommand" || (startsWith(lower(f), "remotep") && (endsWith(f, "Event") || endsWith(f, "Command")))) add("preset " + f, v, line);
            else if (f == "rsyncCommandArgs" || f == "rsyncSingleDirectoryCommandArgs") {
                if (rsyncProgram(last) && last[1] != '-' && last.back() == 'e') add("preset " + f, last + " " + v, line);
                else if (rsyncProgram(v) && (v[1] == '-' || v.back() != 'e')) add("preset " + f, v, line);
                last = v;
            }
        }
        else if (field == "targets" && (at.size() == 3 || at.size() == 4)) out.cache.push_back({"a build preset", line, "target " + v, path, Value::Scope::cache});
        else if (field == "variables" && at.size() == 4) {
            if (buildSetting(at[3]) || packageCommand(at[3], v)) add("preset setting " + at[3], v, line);
            else if (startsWith(at[3], "CPACK_") && v.find("$env{") != std::string::npos) if (Command* c = add("preset setting " + at[3], v, line)) c->need = Command::Need::place;
        }
        else if (at.size() == 3 && (field == "toolchainFile" || field == "cmakeExecutable" || field == "configFile")) add("preset " + field, v, line);
        else if (at.size() == 3 && field == "installDir") lands("folder for the installation in a preset", v, line, true);
        else if (field == "binaryDir" || field == "packageDirectory" || field == "graphviz" || (field == "trace" && at.size() == 4 && at[3] == "redirect")) lands("preset " + field, v, line, endsWith(field, "ir") || endsWith(field, "Directory"));
        else if (field == "toolset" && (at.size() == 3 || (at.size() == 4 && at[3] == "value"))) { if (ownToolset(v)) add("preset toolset", v, line); }
        else if (field == "cacheVariables" && (at.size() == 4 || (at.size() == 5 && at[4] == "value"))) {
            out.cache.push_back({tidy(v), line, at[3], path, Value::Scope::cache});
            cacheVariable("preset setting ", at[3], v, line);
        } else if (field == "environment" && at.size() == 4) {
            out.vars.add(at[3], v, line);
            // $ENV{X} in the CMake files
            if (at[0] == "configurePresets") out.cache.push_back({tidy(v), line, "ENV{" + at[3] + "}", path, Value::Scope::cache});
            if (environmentSetting(at[3], v)) add("preset environment " + at[3], v, line);
            else if (at[3] == "CMAKE_INSTALL_PREFIX") lands("folder for the installation " + at[3], v, line, true);
            else if (searchFolder(at[3])) search("preset environment " + at[3], at[3], v, line);
            else if (const std::string package = packageOf(at[3]); !package.empty()) search("preset environment " + at[3], at[3], v, line, package);
            else if (endsWith(at[3], "FLAGS") && shellInFlags(v)) add("shell command in " + at[3], v, line);
            else for (auto& o : loadingOptions(v, endsWith(at[3], "FLAGS"))) add("compiler option", o, line);
        } else if (field == "nativeToolOptions" && at.size() == 4) {
            // MSBuild builds another target
            for (auto* t : {"/t:", "-t:", "/target:", "-target:"}) if (startsWith(lower(v), t)) out.cache.push_back({"a build preset", line, "target " + v.substr(std::string(t).size()), path, Value::Scope::cache});
            // the file of make -f is the next one
            if (last == "-f" || last == "-C" || last == "-I" || last == "-E" || last == "--directory" || last == "--file" || last == "-xcconfig" || last == "-toolchain") add("preset nativeToolOptions", last + " " + v, line);
            else if (v != "-f" && nativeSetting(v)) add("preset nativeToolOptions", v, line);
            else if (v.find("$env{") != std::string::npos) { if (Command* c = add("preset nativeToolOptions", v, line)) c->need = Command::Need::options; }
            last = v;
        }
    };
    const std::vector<int>* nth = nullptr;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        const Place place{at.empty() ? "" : at[0], at.size() > 1 ? (*nth)[1] : 0};
        if (at.size() > 2 && at[2] == "condition" && endsWith(at[0], "Presets")) condition(at, v, place);
        else read(at, v, line);
        of.resize(out.commands.size(), place);
    }};
    nth = &j.nth;
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int) {
        if (at.size() > 2 && at[2] == "condition" && endsWith(at[0], "Presets")) condition(at, v, {at[0], (*nth)[1]});
    };
    j.comments = editor;
    const bool ok = j.file();
    for (size_t i = 0; i < out.commands.size(); ++i) if (const auto w = waits.find(of[i]); w != waits.end() && w->second != "true") out.commands[i].condition = w->second == "false" ? "switched off" : "with the condition " + w->second;
    // only these names are fixed, any other .json file has to look like one
    bool presets = kits || (editor && text.find("\"cmake.") != std::string::npos) || name == "cmakesettings.json" || name == "cmakepresets.json" || name == "cmakeuserpresets.json";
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
