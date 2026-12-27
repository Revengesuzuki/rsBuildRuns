// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <functional>
#include <map>
#include <set>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"
#include "yaml.hpp"

bool nativeSetting(const std::string& option) {
    const std::string l = lower(option);
    // $(shell x) runs wherever make reads it
    if (l == "-f" || l.find("$(") != std::string::npos || logsThere(option)) return true;
    for (auto* n : {"--eval", "--file=", "--makefile=", "--directory=", "--include-dir=", "cc=", "cxx=", "shell=", "make=", "cmake_command=", "makefiles=", "ld=", "ar=", "cpp=", "qmake_cc=", "qmake_cxx=", "qmake_link=", "qmakespec=", "-logger:", "/logger:", "-l:", "/l:", "-dl:", "/dl:", "-distributedlogger:", "/distributedlogger:", "@"}) if (startsWith(l, n)) return true;
    // -Cfolder, but not a -C that waits for the next one
    if (option.size() > 2 && (startsWith(option, "-C") || startsWith(option, "-I"))) return true;
    // -ffile, which is no option of MSBuild for a log
    if (option.size() > 2 && startsWith(option, "-f") && option.find_first_of("./") != std::string::npos && option.find_first_of(":=;") == std::string::npos) return true;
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

// Where the way to a value goes on behind this name, {"cmake.x": 1} or {"cmake": {"x": 1}}, or 0
size_t behind(const std::vector<std::string>& at, const std::string& name, size_t from = 0) {
    std::string all;
    for (size_t k = from; k < at.size(); ++k) {
        all += (k == from ? "" : ".") + at[k];
        if (all == name) return k + 1;
        if (all.size() >= name.size()) return 0;
    }
    return 0;
}

// What VS Code and its extensions for CMake, make and C++ read from the folder .vscode
struct Editor {
    const std::string& path;
    Extracted& out;
    std::function<Command*(const std::string&, const std::string&, int)> add;
    std::function<void(const std::string&, const std::string&, const std::string&, int)> variable;
    std::string last = {};  // the word in front, in the same list
    std::vector<std::string> list = {};
    Debugger debug = {};  // cmake.debugConfig
    std::map<std::string, std::pair<std::string, int>> tools = {};  // commands of other extensions, in one piece

    // the words of one list are one command
    void word(const std::string& kind, const std::string& v, int line) {
        if (!out.commands.empty() && out.commands.back().kind == kind && at.back().empty() && at == list) {
            Command& c = out.commands.back();
            c.text = c.decides = c.text + " " + tidy(v);
        } else add(kind, v, line);
    }
    void setting(const std::string& name, const std::string& v, int line) {
        out.cache.push_back({tidy(v), line, name, path, Value::Scope::cache});
        variable("setting ", name, v, line);
    }
    // {"PATH": "x"}, and in VS Code {"PATH": null} to leave one out
    void environment(const std::string& kind, const std::string& name, const std::string& v, int line) {
        if (environmentSetting(name, v)) add(kind + " " + name, v, line);
    }
    // {"buildType": {"choices": {"debug": {"settings": {"X": "y"}, "env": {"X": "y"}}}}}
    void variant(const std::vector<std::string>& way, const std::string& v, int line) {
        if (way.size() < 5 || way[1] != "choices") return;
        if (way[3] == "settings") { if (way.back() != "type") setting(way[4], v, line); }
        else if (way[3] == "env") environment("environment of a variant,", way[4], v, line);
    }
    void option(const std::string& field, const std::string& v, int line) {
        const std::string whole = last == "-D" ? "-D" + v : v;
        const std::string d = startsWith(whole, "-D") ? whole.substr(2) : "", n = d.substr(0, d.find_first_of(":=")), to = d.find('=') == std::string::npos ? "" : d.substr(d.find('=') + 1);
        if (!n.empty()) variable("setting " + field + " ", n, to, line);
        else if (last == "-C" || last == "-f" || last == "--toolchain" || last == "-I") add("setting " + field, last + " " + v, line);
        else if (v != "-C" && v != "-f" && v != "-D" && v != "-I" && v != "--toolchain" && (nativeSetting(v) || startsWith(v, "-C") || startsWith(v, "--toolchain"))) add("setting " + field, v, line);
        last = v;
    }
    // a compiler that the C++ extension starts to ask for its folders, as soon as the folder is open and trusted
    void asked(const std::string& v, int line) {
        if (ownProgram(v) || !loadingOptions(v, true).empty()) add("compiler that the C++ extension starts", v, line);
    }
    bool outside(const std::string& v) const {
        std::string t = v;
        for (auto* here : {"${workspaceFolder}", "${workspaceRoot}"}) if (startsWith(t, here)) t = "." + t.substr(std::string(here).size());
        int depth = 0;
        for (size_t from = 0; from <= t.size();) {
            const size_t e = std::min(t.find_first_of("/\\", from), t.size());
            const std::string one = t.substr(from, e - from);
            from = e + 1;
            depth += one == ".." ? -1 : one == "." || one.empty() ? 0 : 1;
            if (depth < 0) return true;
        }
        return startsWith(t, "/") || startsWith(t, "~") || startsWith(t, "\\") || startsWith(t, "${env") || startsWith(t, "${userHome}") || (t.size() > 2 && t[1] == ':');
    }

    // it only picks how the shell starts
    static bool usualArgument(const std::string& v) {
        static const std::set<std::string> ok{"-l", "--login", "-i", "-il", "-li", "-nologo", "-noprofile", "-noexit", "-executionpolicy", "-ep", "bypass", "remotesigned", "/d"};
        return ok.count(lower(v)) > 0;
    }
    // ${config:x} in one of them is what x says in the same file
    void settle() {
        debug.done();
        for (auto& [name, p] : tools) add("setting " + name, p.first, p.second);
        for (auto& c : out.commands) for (int deep = 0; deep < 5; ++deep) {
            const size_t p = c.text.find("${config:"), e = p == std::string::npos ? p : c.text.find('}', p);
            if (e == std::string::npos) break;
            std::string by;
            for (auto& v : out.cache) if (v.name == c.text.substr(p + 2, e - p - 2)) by = v.text;
            c.text = c.decides = c.text.substr(0, p) + by + c.text.substr(e + 1);
        }
    }

    std::vector<std::string> at = {};
    void read(const std::vector<std::string>& way, const std::string& v, int line, const std::string& file) {
        at = way;
        if (at != list) last.clear();
        if (file == "cmake-kits.json") kit(v, line);
        else if (startsWith(file, "cmake-variants.")) variant(at, v, line);
        else if (file == "c_cpp_properties.json") { if (at.size() == 3 && at[0] == "configurations" && at[2] == "compilerPath") asked(v, line); }
        else settings(v, line);
        list = at;
    }
    void kit(const std::string& v, int line) {
        if (at.size() < 2) return;
        const std::string& f = at[1];
        const std::string& name = at.back().empty() ? at[at.size() - 2] : at.back();
        if (f == "cmakeSettings" && at.size() > 2) { if (at.back() != "type") setting(at[2], v, line); }
        else if (f == "environmentVariables") environment("setting environment", name, v, line);
        else if (f == "compilers" || f == "toolchainFile" || f == "environmentSetupScript") add("setting " + (name == f ? f : f + " " + name), v, line);
        else if (f == "preferredGenerator" && name == "toolset" && ownToolset(v)) add("setting toolset", v, line);
    }
    void settings(const std::string& v, int line) {
        // a task can ask for any of them, ${config:my.tool}
        std::string whole;
        for (auto& p : at) whole += (whole.empty() || p.empty() ? "" : ".") + p;
        out.cache.push_back({tidy(v), line, "config:" + whole, path, Value::Scope::cache});
        size_t k = 0;
        auto is = [&](const char* name) { return (k = behind(at, name)) > 0; };
        if (is("cmake.configureSettings")) { if (k < at.size() && at.back() != "type") setting(at[k], v, line); }
        else if (is("cmake.environment") || is("cmake.configureEnvironment") || is("cmake.cpackEnvironment") || is("cmake.buildEnvironment")) { if (k < at.size()) environment("setting environment", at[k], v, line); }
        else if (is("cmake.configureArgs")) option("cmake.configureArgs", v, line);
        else if (is("cmake.buildArgs")) option("cmake.buildArgs", v, line);
        else if (is("cmake.buildToolArgs")) option("cmake.buildToolArgs", v, line);
        else if (is("cmake.defaultVariants")) variant({at.begin() + static_cast<long>(k), at.end()}, v, line);
        else if (is("cmake.toolset")) { if (ownToolset(v)) add("setting cmake.toolset", v, line); }
        else if (is("cmake.sourceDirectory")) { if (outside(v)) add("setting cmake.sourceDirectory", v, line); }
        else if (is("cmake.additionalKits")) { if (v != "${workspaceFolder}/.vscode/cmake-kits.json") add("setting cmake.additionalKits", v, line); }
        else if (is("C_Cpp.default.compilerPath")) asked(v, line);
        else if (is("makefile.makePath")) { if (v != "make") add("setting makefile.makePath", v, line); }
        else if (is("makefile.configurations")) {
            if (at.size() > k + 1 && at[k + 1] == "makeArgs") option("makefile.configurations", v, line);
            else if (at.size() > k + 1 && at[k + 1] == "makePath" && v != "make") add("setting makefile.configurations makePath", v, line);
        }
        // tasks that run whenever CMake configures
        for (auto* name : {"cmake.preConfigureTask", "cmake.postConfigureTask"}) if (is(name)) out.cache.push_back({"the CMake extension, " + std::string(name), line, "target " + v, path, Value::Scope::cache});
        for (auto* name : {"cmake.installPrefix", "cmake.buildDirectory"}) if (is(name) && (runsThere(v) || gitFolder(v))) add("folder for the product " + std::string(name), v, line);
        if (is("cmake.debugConfig")) {
            if (!debug.add) debug.add = [this](const std::string& kind, const std::string& what, int at, const char*) { add(kind, what, at); };
            debug.read({at.begin() + static_cast<long>(k), at.end()}, v, line);
        }
        // Extensions for other languages: a command of the project in place of cargo, a server or a tool from the project
        for (auto* name : {"rust-analyzer.check.overrideCommand", "rust-analyzer.checkOnSave.overrideCommand", "rust-analyzer.cargo.buildScripts.overrideCommand", "rust-analyzer.rustfmt.overrideCommand", "rust-analyzer.runnables.command"}) if (is(name)) {
            auto& [all, first] = tools[name];
            all += (all.empty() ? "" : " ") + v;
            if (!first) first = line;
        }
        for (auto* name : {"rust-analyzer.server.path", "rust-analyzer.procMacro.server", "mesonbuild.mesonPath", "mesonbuild.muonPath", "mesonbuild.languageServerPath", "clangd.path", "C_Cpp.codeAnalysis.clangTidy.path", "C_Cpp.clang_format_path",
                "dotnet.server.path", "omnisharp.path", "omnisharp.monoPath", "python.defaultInterpreterPath", "python.pythonPath", "go.alternateTools"}) if (is(name) && ownProgram(v)) add("setting " + std::string(name), v, line);
        for (auto* name : {"rust-analyzer.cargo.extraEnv", "rust-analyzer.check.extraEnv", "rust-analyzer.server.extraEnv", "go.toolsEnvVars", "go.buildEnvVars"}) if (is(name) && k < at.size()) environment("setting " + std::string(name), at[k], v, line);
        if (is("mesonbuild.configureOptions") && (startsWith(v, "--native-file") || startsWith(v, "--cross-file"))) add("setting mesonbuild.configureOptions", v, line);
        if (is("C_Cpp.codeAnalysis.clangTidy.args") && v.find("-load") != std::string::npos) add("setting C_Cpp.codeAnalysis.clangTidy.args", v, line);
        // which compilers clangd may start. The names come from compile_commands.json.
        if (is("clangd.arguments") && startsWith(v, "--query-driver")) if (const std::string d = v.substr(std::min(v.find('=') + 1, v.size())); ownProgram(d) || startsWith(d, "*")) add("setting clangd.arguments", v, line);
        for (auto* name : {"cmake.cmakePath", "cmake.ctestPath", "cmake.cpackPath", "cmake.cacheInit", "cmake.additionalCompilerSearchDirs", "cmake.mingwSearchDirs", "cmake.emscriptenSearchDirs", "makefile.preConfigureArgs", "makefile.postConfigureArgs", "makefile.preConfigureScript", "makefile.postConfigureScript"})
            if (is(name) && v != "cmake" && v != "ctest" && v != "cpack") add("setting " + std::string(name), v, line);
        // the shell that every task runs in, and its environment
        for (std::string system : {"linux", "osx", "windows"}) {
            const std::string by = "terminal.integrated.";
            if (is((by + "env." + system).c_str())) { if (k < at.size()) environment("environment of every task,", at[k], v, line); }
            else if (is((by + "automationProfile." + system).c_str()) || is((by + "profiles." + system).c_str())) {
                const bool one = at.size() > k && at[k] != "path" && at[k] != "args" && at[k] != "env";
                const size_t field = k + (one ? 1 : 0);
                if (field >= at.size()) continue;
                if (at[field] == "env" && field + 1 < at.size()) environment("environment of every task,", at[field + 1], v, line);
                else if ((at[field] == "path" && ownProgram(v)) || (at[field] == "args" && !usualArgument(v))) add("shell for every task, " + at[field], v, line);
            }
            else if (is((by + "automationShell." + system).c_str()) || is((by + "shell." + system).c_str())) add("shell for every task", v, line);
            else if (is((by + "shellArgs." + system).c_str()) && !usualArgument(v)) word("arguments of the shell for every task", v, line);
        }
    }
};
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
    // the presets that only others take up, with their names
    std::map<Place, std::string> names;
    std::set<Place> hidden;
    std::vector<std::pair<std::string, std::pair<Place, int>>> uses;
    Place now;
    auto condition = [&](const std::vector<std::string>& at, const std::string& v, const Place& place) {
        std::string& all = waits[place];
        all += (all.empty() ? "" : " ") + (at.size() > 3 && !at.back().empty() ? at.back() + " " : "") + v;
    };
    const bool workspace = endsWith(name, ".code-workspace"), yaml = endsWith(name, ".yaml") || endsWith(name, ".yml"), own = name == "cmake-kits.json" || startsWith(name, "cmake-variants.") || name == "c_cpp_properties.json", editor = own || workspace || endsWith(lower(path), ".vscode/settings.json");
    Editor code{path, out, add, cacheVariable};
    auto read = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (workspace) { if (at.size() > 1 && at[0] == "settings") code.read({at.begin() + 1, at.end()}, v, line, name); return; }
        if (editor) { if (!at.empty()) code.read(at, v, line, name); return; }
        if (name == "cmakesettings.json") { settings(at, v, line, variable, path, out, add, cacheVariable); return; }
        if (at.size() == 2 && at[0] == "include") {
            out.links.push_back({v});
            if (Command* c = add("include", v, line)) {
                if (fileType(v) != FileType::presets) c->notes.push_back("included as CMake presets, but its name is not one rsBuildRuns reads");
                else c->need = Command::Need::outside;
            }
            return;
        }
        // what the tests print, when it goes where something else runs it
        if (at.size() == 4 && at[0] == "testPresets" && at[2] == "output" && startsWith(at[3], "output")) lands("preset " + at[3], v, line, false);
        // tests are left out here as well
        if (at.size() < 3 || !endsWith(at[0], "Presets") || at[0] == "testPresets") return;
        // the words of one preset have nothing to do with those of the next
        if (at != list) { last.clear(); list = at; }
        const std::string& field = at[2];
        if (field == "name" && at.size() == 3) { out.vars.add("presetName", v, line); names[now] = v; }
        else if (field == "inherits") uses.push_back({v, {now, line}});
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
        else { now = place; read(at, v, line); }
        of.resize(out.commands.size(), place);
    }};
    nth = &j.nth;
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int) {
        if (at.size() == 3 && at[2] == "hidden" && v == "true" && endsWith(at[0], "Presets")) hidden.insert({at[0], (*nth)[1]});
        if (at.size() > 2 && at[2] == "condition" && endsWith(at[0], "Presets")) condition(at, v, {at[0], (*nth)[1]});
    };
    j.comments = editor;
    Yaml y{text, [&](const std::vector<std::string>& at, const std::string& v, int line) { if (!at.empty()) code.read(at, v, line, name); }};
    const bool ok = yaml ? y.file() : j.file();
    if (editor && ok) code.settle();
    for (size_t i = 0; i < std::min(of.size(), out.commands.size()); ++i) if (const auto w = waits.find(of[i]); w != waits.end() && w->second != "true") out.commands[i].condition = w->second == "false" ? "switched off" : "with the condition " + w->second;
    for (size_t i = 0; i < std::min(of.size(), out.commands.size()); ++i) if (hidden.count(of[i])) out.commands[i].target = "preset " + names[of[i]];
    for (auto& [name, by] : uses) out.vars.add("target preset " + name, hidden.count(by.first) ? "the hidden preset " + names[by.first] : "the preset " + names[by.first], by.second);
    // only these names are fixed, any other .json file has to look like one
    // the settings of the editor are left alone when they are broken and hold nothing for a build
    bool presets = own || (editor && ((ok && !out.commands.empty()) || text.find("cmake") != std::string::npos || text.find("terminal.integrated.") != std::string::npos || text.find("makefile.") != std::string::npos)) || name == "cmakesettings.json" || name == "cmakepresets.json" || name == "cmakeuserpresets.json";
    for (auto* word : {"\"configurePresets\"", "\"buildPresets\"", "\"packagePresets\"", "\"workflowPresets\"", "\"cmakeMinimumRequired\""})
        presets = presets || text.find(word) != std::string::npos;
    if (!presets) {
        // a task can still ask for one of them
        auto asked = std::move(out.cache);
        out = {};
        if (editor && ok) out.cache = std::move(asked);
        out.other = true;
    } else if (!ok) {
        out = {};
        out.error = yaml ? y.error : j.error;
        out.errorLine = yaml ? y.line : j.line;
    }
    return out;
}
