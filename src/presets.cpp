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
struct NameAndValue {
    std::string name = {}, value = {};
    int line = 0;
};
void settings(const std::vector<std::string>& at, const std::string& v, int line, NameAndValue& entry, const std::string& path, Extracted& out, const std::function<Command*(const std::string&, const std::string&, int)>& add, const std::function<void(const std::string&, const std::string&, const std::string&, int)>& variable) {
    if (at.empty()) return;
    const std::string field = at.size() > 2 && at[0] == "configurations" ? at[2] : at[0];
    const size_t deep = at[0] == "configurations" ? 3 : 1;
    if (field == "environments") {
        // [{"environment": "x", "PATH": "..."}]
        if (at.size() == deep + 2) {
            // ${env.X} in launch.vs.json
            out.cache.push_back({tidy(v), line, "env." + at.back(), path, Value::Scope::cache});
            if (environmentSetting(at.back(), v)) add("setting environment " + at.back(), v, line);
        }
        return;
    }
    if (field == "variables" && at.size() == deep + 2) {
        // either of them can come first
        if (at.back() == "name") entry.name = v;
        else if (at.back() == "value") { entry.value = v; entry.line = line; }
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
    // what a list of words says, in one piece
    struct Line {
        std::string text = {};
        std::vector<std::string> words = {};
        int line = 0;
        void more(const std::string& v, int at) {
            text += (text.empty() ? "" : " ") + (v.find(' ') != std::string::npos ? "\"" + v + "\"" : v);
            words.push_back(v);
            if (!line) line = at;
        }
    };
    std::map<std::string, Line> tools = {};  // commands of other extensions
    std::map<std::string, Line> handed = {};  // options that they give to their programs

    // the words of one list are one command
    void word(const std::string& kind, const std::string& v, int line) {
        if (!out.commands.empty() && out.commands.back().kind == kind && at.back().empty() && at == list) {
            Command& c = out.commands.back();
            c.text = c.decides = c.text + " " + tidy(v);
        } else add(kind, v, line);
    }
    // ${command:cmake.buildKit} in a task or for the debugger. A plain word leads to nothing but another file of the project.
    void answers(const std::string& command, const std::string& v, int line) {
        if (v.find_first_of("/\\;&|$`<>()\"'\n") != std::string::npos) out.cache.push_back({v, line, "command:cmake." + command, path, Value::Scope::cache});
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
        if (way.size() == 4 && way[1] == "choices" && way[3] == "buildType") answers("buildType", v, line);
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
        for (auto& [name, p] : tools) add("setting " + name, p.text, p.line);
        for (auto& [name, p] : handed) if (optionStarts(lower(name), p)) add("setting " + name, p.text, p.line);
        for (auto& c : out.commands) for (auto& [n, v] : names) if (replaceIn(c.text, "${" + n + "}", v, 5000)) c.decides = c.text;
        for (auto& c : out.commands) for (int deep = 0; deep < 5; ++deep) {
            const size_t p = c.text.find("${config:"), e = p == std::string::npos ? p : c.text.find('}', p);
            if (e == std::string::npos) break;
            std::string by;
            for (auto& v : out.cache) if (v.name == c.text.substr(p + 2, e - p - 2)) by = v.text;
            c.text = c.decides = c.text.substr(0, p) + by + c.text.substr(e + 1);
        }
    }

    std::map<std::string, std::string> names = {};  // "env" of c_cpp_properties.json, for ${x} in the same file
    std::vector<std::string> at = {};
    void read(const std::vector<std::string>& way, const std::string& v, int line, const std::string& file) {
        at = way;
        if (at != list) last.clear();
        if (file == "cmake-kits.json") kit(v, line);
        else if (startsWith(file, "cmake-variants.")) variant(at, v, line);
        else if (file == "c_cpp_properties.json") { if (at.size() == 3 && at[0] == "configurations" && at[2] == "compilerPath") asked(v, line);
            else if (at.size() == 4 && at[0] == "configurations" && at[2] == "compilerArgs") { if (!loadingOptions(v, true).empty()) add("option for the compiler that the C++ extension starts", v, line); }
            else if (at.size() > 1 && at[0] == "env") { std::string& all = names[at[1]]; all += (all.empty() ? "" : " ") + v; } }
        else settings(v, line);
        list = at;
    }
    void kit(const std::string& v, int line) {
        if (at.size() < 2) return;
        const std::string& f = at[1];
        const std::string& name = at.back().empty() ? at[at.size() - 2] : at.back();
        if (f == "name" && at.size() == 2) answers("buildKit", v, line);
        else if (f == "cmakeSettings" && at.size() > 2) { if (at.back() != "type") setting(at[2], v, line); }
        else if (f == "environmentVariables") environment("setting environment", name, v, line);
        else if (f == "compilers" || f == "toolchainFile" || f == "environmentSetupScript") add("setting " + (name == f ? f : f + " " + name), v, line);
        else if (f == "preferredGenerator" && name == "toolset" && ownToolset(v)) add("setting toolset", v, line);
    }
    static bool hasAny(const std::string& t, std::initializer_list<const char*> words) {
        return std::any_of(words.begin(), words.end(), [&](const char* w) { return t.find(w) != std::string::npos; });
    }
    static bool endsAny(const std::string& t, std::initializer_list<const char*> tails) {
        return std::any_of(tails.begin(), tails.end(), [&](const char* w) { return endsWith(t, w); });
    }
    // Does this setting of an extension name a program, or a folder with programs? Most of them say so.
    static bool programSetting(const std::string& name) {
        std::string l = name.substr(name.rfind('.') + 1);
        l.erase(std::remove_if(l.begin(), l.end(), [](char c) { return c == '-' || c == '_'; }), l.end());
        if (endsAny(l, {"executable", "binary", "interpreter", "runtime", "goroot", "home", "sdk", "sysroot", "programmer", "toolchain", "toolchainprefix", "compiler", "debugger", "linker", "server", "shell", "launcher", "script", "rterm", "debugadapter", "gemfile"}) || endsWith(name, "toolsmanagement.go") || name == "lldb.library" || name == "julia.editor") return true;
        if ((endsWith(l, "executables") && !hasAny(name, {"test"})) || name == "ansible.config.path" || startsWith(name, "godottools.editorpath.") || (startsWith(name, "haskell.plugin.") && endsWith(name, ".path"))) return true;
        // a settings.xml says where Maven gets its plug-ins from
        if (hasAny(name, {"maven."}) && endsAny(l, {"usersettings", "globalsettings"})) return true;
        if (!endsWith(l, "path") || hasAny(name, {"dictionar", "runtime.path", "snippet", "schema", "theme"})) return false;
        const size_t cut = name.rfind('.'), before = cut == std::string::npos || !cut ? cut : name.rfind('.', cut - 1);
        // "ruff.path", but not "python.analysis.stubPath"
        std::string both = name.substr(before == std::string::npos ? 0 : before + 1);
        for (auto* program : {"docker.", "texdoc."}) if (startsWith(both, program)) both = both.substr(both.find('.') + 1);
        return !hasAny(both, {"include", "config", "output", "log", "cache", "buildpath", "sourcepath", "srcpath", "project", "workspace", "commandspath", "svd", "framework", "search", "json", "confpath", "attachment", "crash", "database", "ignore", "extra", "exclude", "stub", "typing", "setting", "template", "image",
            "style", "doc", "report", "coverage", "result", "data", "filepath", "browse", "icon", "font", "asset", "model", "keypath", "cert", "locale", "swo", "remote", "import", "root", "storage", "base", "history"});
    }
    // Options that make the program of an extension start something else
    static bool optionStarts(const std::string& name, const Line& p) {
        const bool go = startsWith(name, "go.") || startsWith(name, "gopls.");
        if (go) return goStarts(p.text);
        if (startsWith(name, "swift.") || startsWith(name, "sourcekit-lsp.")) if (!swiftOptions(p.text).empty()) return true;
        for (size_t i = 0; i < p.words.size(); ++i) {
            const std::string& w = p.words[i];
            const std::string next = i + 1 < p.words.size() ? p.words[i + 1] : "", value = w.find('=') == std::string::npos ? next : w.substr(w.find('=') + 1);
            auto is = [&](std::initializer_list<const char*> all) { return std::any_of(all.begin(), all.end(), [&](const char* o) { return startsWith(w, o); }); };
            // the whole line can be one text
            if (hasAny(name, {"vmarg", "jvm", "java.opts", "metals.serverproperties"})) for (auto& one : words(w)) for (auto* o : {"-javaagent:", "-agentpath:", "-agentlib:", "-Xbootclasspath", "-XX:OnOutOfMemoryError", "-XX:OnError", "-XX:Flags=", "@"}) if (startsWith(one, o)) return true;
            if (startsWith(name, "rust-analyzer.") && is({"--config", "--manifest-path", "-C"})) return true;
            if (startsWith(name, "bazel.") && is({"--bazelrc", "--server_javabase", "--host_jvm_args", "--run_under", "--workspace_status_command", "--override_", "--registry", "--shell_executable", "--extra_toolchains", "--repo_env", "--action_env"})) return true;
            if (startsWith(name, "swift.") && is({"--toolset", "--disable-sandbox", "--sdk", "--toolchain"})) return true;
            if (startsWith(name, "xmake.") && startsWith(w, "--") && w.find('=') != std::string::npos && ownProgram(value) && is({"--cc=", "--cxx=", "--cpp=", "--ld=", "--sh=", "--ar=", "--as=", "--mm=", "--mxx=", "--sdk=", "--bin=", "--toolchain", "--cu=", "--rc="})) return true;
            if (startsWith(name, "mesonbuild.") && mesonFile(w)) return true;
            if (startsWith(name, "lldb") && startsWith(w, "--pre-init-command") && debuggerStarts(value)) return true;
            if (hasAny(name, {"openocd"}) && (startsWith(w, "-c") || ((w == "-f" || w == "--file") && ownScript(next)))) return true;
        }
        return !loadingOptions(p.text, hasAny(name, {"compiler", "linter", "fallbackflags", "cflags", "linkerflags"})).empty();
    }
    // Extensions that nothing here knows by name. What a setting is called says enough in most cases.
    void anyExtension(const std::string& whole, const std::string& v, int line) {
        std::string name = lower(whole);
        for (auto* known : {"cmake.", "makefile.", "c_cpp.", "terminal.", "files.", "search.", "editor.", "workbench.", "window."}) if (startsWith(name, known)) return;
        // {"x.env": {"PATH": "y"}}, but not for a program that is debugged or tested
        for (size_t from = 0, dot; (dot = name.find('.', from)) != std::string::npos; from = dot + 1)
            if (name.find("env", from) < dot && !hasAny(name.substr(0, dot), {"test", "lldb.launch.env", "runnables"})) { environment("setting " + whole.substr(0, dot), whole.substr(dot + 1), v, line); return; }
        for (auto* system : {".linux", ".osx", ".windows", ".mac", ".win", ".win32", ".darwin"}) if (endsWith(name, system)) name.resize(name.size() - std::string(system).size());
        const std::string l = name.substr(name.rfind('.') + 1);
        const bool installed = hasAny(v, {"node_modules/", "node_modules\\"}) || v.find("://") != std::string::npos || v.find('\n') != std::string::npos;
        if (hasAny(name, {"allowed", "denied", "safecommand", "ignore", "exclude", "autoapprove", "blocked", "trusted"})) return;
        if (startsWith(name, "dotnet.server.") ? ownProgram(v) && hasAny(name, {"componentpaths", "extensionpaths"}) : programSetting(name) && ownProgram(v) && !installed) add("setting " + whole, v, line);
        else if (startsWith(name, "code-runner.") && (hasAny(name, {"executormap", "customcommand"}))) add("setting " + whole, v, line);
        else if (endsWith(l, "commands") && hasAny(name, {"lldb", "debug", "gdb"})) { if (debuggerStarts(v)) add("setting " + whole, v, line); }
        else if (endsWith(l, "overridecommand")) tools[whole].more(v, line);
        // {"command": "x"} can also be one of the editor, "workbench.action.reload", or one of cargo
        else if (endsWith(l, "command") || endsWith(l, "commands") || endsWith(l, "cmd")) {
            static const std::set<std::string> cargo{"clippy", "check", "build", "test", "run", "bench"};
            if (!v.empty() && !cargo.count(v) && (v.find(' ') != std::string::npos || v.find('.') == std::string::npos || ownProgram(v) || endsWith(l, "cmd"))) add("setting " + whole, v, line);
        }
        // a file with settings that is a program itself, such as eslint.config.js
        else if (hasAny(l, {"config", "script", "plugin", "module", "transformer", "hook"}) && !installed && scriptName(lower(v)) && v.find_first_of("*{") != 0) add("setting " + whole, v, line);
        // those in .env are read there
        else if (endsWith(l, "envfile") && !endsWith(v, "/.env") && v != ".env" && !v.empty()) add("file with environment variables in " + whole, v, line);
        else if (endsAny(l, {"args", "arguments", "flags", "options", "parameters", "opts", "properties"})) handed[whole].more(v, line);
        else if (hasAny(name, {"prebuildtask", "postbuildtask", "preflashtask", "postflashtask"})) out.cache.push_back({"the setting " + whole, line, "target " + v, path, Value::Scope::cache});
    }
    void settings(const std::string& v, int line) {
        const size_t had = out.commands.size();
        std::string whole;
        for (auto& p : at) whole += (whole.empty() || p.empty() ? "" : ".") + p;
        known(v, line);
        if (out.commands.size() == had) anyExtension(whole, v, line);
    }
    void known(const std::string& v, int line) {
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
        else if (is("makefile.dryrunSwitches")) option("makefile.dryrunSwitches", v, line);
        else if (is("makefile.launchConfigurations") || is("makefile.defaultLaunchConfiguration")) { if (at.back() == "miDebuggerPath" && ownProgram(v)) add("program of the debugger, miDebuggerPath", v, line); }
        else if (is("cmake.cpackArgs")) {
            const std::string d = last == "-D" ? v : startsWith(v, "-D") ? v.substr(2) : "", n = d.substr(0, d.find('='));
            if ((!n.empty() && (buildSetting(n) || packageCommand(n, d.substr(std::min(d.find('=') + 1, d.size()))))) || last == "--config" || startsWith(v, "--config=")) add("setting cmake.cpackArgs", v, line);
            last = v;
        }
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
        else if (is("makefile.makefilePath")) { if (outside(v)) add("setting makefile.makefilePath", v, line); }
        else if (is("C_Cpp.default.compilerArgs")) { if (!loadingOptions(v, true).empty()) add("setting C_Cpp.default.compilerArgs", v, line); }
        // tasks that run whenever CMake configures
        for (auto* name : {"cmake.preConfigureTask", "cmake.postConfigureTask"}) if (is(name)) out.cache.push_back({"the CMake extension, " + std::string(name), line, "target " + v, path, Value::Scope::cache});
        for (auto* name : {"cmake.installPrefix", "cmake.buildDirectory"}) if (is(name) && (runsThere(v) || gitFolder(v))) add("folder for the product " + std::string(name), v, line);
        if (is("cmake.debugConfig")) {
            if (!debug.add) debug.add = [this](const std::string& kind, const std::string& what, int at, const char*) { add(kind, what, at); };
            debug.read({at.begin() + static_cast<long>(k), at.end()}, v, line);
        }
        // Extensions for other languages: a command of the project in place of cargo, a server or a tool from the project
        for (auto* name : {"rust-analyzer.check.overrideCommand", "rust-analyzer.checkOnSave.overrideCommand", "rust-analyzer.cargo.buildScripts.overrideCommand", "rust-analyzer.rustfmt.overrideCommand", "rust-analyzer.runnables.command"}) if (is(name)) {
            tools[name].more(v, line);
            return;
        }
        for (auto* name : {"C_Cpp.codeAnalysis.clangTidy.path", "C_Cpp.clang_format_path", "dotnet.server.path", "go.alternateTools"}) if (is(name) && ownProgram(v)) add("setting " + std::string(name), v, line);
        // the settings of cargo can name a wrapper for the compiler
        if (is("rust-analyzer.cargo.configPath")) add("setting rust-analyzer.cargo.configPath", v, line);
        if (is("C_Cpp.codeAnalysis.clangTidy.args") && v.find("-load") != std::string::npos) add("setting C_Cpp.codeAnalysis.clangTidy.args", v, line);
        // which compilers clangd may start. The names come from compile_commands.json.
        if (is("clangd.arguments") && startsWith(v, "--query-driver")) if (const std::string d = v.substr(std::min(v.find('=') + 1, v.size())); ownProgram(d) || startsWith(d, "*")) add("setting clangd.arguments", v, line);
        for (auto* name : {"cmake.cmakePath", "cmake.ctestPath", "cmake.cpackPath", "cmake.cacheInit", "cmake.shell", "cmake.additionalCompilerSearchDirs", "cmake.mingwSearchDirs", "cmake.emscriptenSearchDirs", "makefile.preConfigureArgs", "makefile.postConfigureArgs", "makefile.preConfigureScript", "makefile.postConfigureScript"})
            if (is(name) && v != "cmake" && v != "ctest" && v != "cpack" && v != "default") add("setting " + std::string(name), v, line);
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

static Extracted readPresets(const std::string& path, const std::string& text, KnownValues* known) {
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
    std::string last;
    std::map<std::vector<int>, NameAndValue> named;  // the variables of CMakeSettings.json, by their place in its lists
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
    const std::vector<int>* nth = nullptr;
    auto read = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (workspace) { if (at.size() > 1 && at[0] == "settings") code.read({at.begin() + 1, at.end()}, v, line, name); return; }
        if (editor) { if (!at.empty()) code.read(at, v, line, name); return; }
        if (name == "cmakesettings.json") { settings(at, v, line, named[{nth->begin(), nth->end() - 1}], path, out, add, cacheVariable); return; }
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
        if (field == "name" && at.size() == 3) {
            out.vars.add("presetName", v, line);
            names[now] = v;
            static const std::map<std::string, std::string> asked{{"configurePresets", "activeConfigurePresetName"}, {"buildPresets", "activeBuildPresetName"}, {"packagePresets", "activePackagePresetName"}, {"workflowPresets", "activeWorkflowPresetName"}};
            // tools/${command:cmake.activeConfigurePresetName}/gdb in a task of VS Code. A plain name leads to nothing but another file of the project.
            for (auto& [of, command] : asked)
                if (at[0] == of && v.find_first_of("/\\;&|$`<>()\"'\n") != std::string::npos) out.cache.push_back({v, line, "command:cmake." + command, path, Value::Scope::cache});
        }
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
        else if (at.size() == 3 && (field == "toolchainFile" || field == "cmakeExecutable" || field == "configFile")) {
            add("preset " + field, v, line);
            if (field == "toolchainFile") out.cache.push_back({tidy(v), line, "CMAKE_TOOLCHAIN_FILE", path, Value::Scope::cache});
        }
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
    auto entry = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        const Place place{at.empty() ? "" : at[0], at.size() > 1 ? (*nth)[1] : 0};
        if (at.size() > 2 && at[2] == "condition" && endsWith(at[0], "Presets")) condition(at, v, place);
        else {
            now = place;
            std::string t;
            if (known && v.find("$env{") != std::string::npos && !known->fill(t = v)) t.clear();
            read(at, t.empty() ? v : t, line);
        }
        of.resize(out.commands.size(), place);
    };
    Json j{text, entry};
    nth = &j.nth;
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        // {"CMAKE_TLS_VERIFY": false} is as good as "OFF"
        if (v == "false" || v.find_first_not_of("0123456789") == std::string::npos) {
            const size_t name = at.size() > 1 && at.back() == "value" ? at.size() - 2 : at.size() - 1;
            if (const std::string off = v == "false" ? "OFF" : v; !at.empty() && uncheckedSetting(at[name].substr(at[name].rfind('.') + 1), off)) entry(at, off, line);
        }
        if (at.size() == 3 && at[2] == "hidden" && v == "true" && endsWith(at[0], "Presets")) hidden.insert({at[0], (*nth)[1]});
        if (at.size() > 2 && at[2] == "condition" && endsWith(at[0], "Presets")) condition(at, v, {at[0], (*nth)[1]});
    };
    j.comments = editor;
    Yaml y{text, [&](const std::vector<std::string>& at, const std::string& v, int line) { if (!at.empty()) code.read(at, v, line, name); }};
    const bool ok = yaml ? y.file() : j.file();
    if (editor && ok) code.settle();
    for (auto& [place, v] : named) if (v.line && !v.name.empty()) {
        out.cache.push_back({tidy(v.value), v.line, v.name, path, Value::Scope::cache});
        cacheVariable("setting ", v.name, v.value, v.line);
    }
    for (size_t i = 0; i < std::min(of.size(), out.commands.size()); ++i) if (const auto w = waits.find(of[i]); w != waits.end() && w->second != "true") out.commands[i].condition = w->second == "false" ? "switched off" : "with the condition " + w->second;
    for (size_t i = 0; i < std::min(of.size(), out.commands.size()); ++i) if (hidden.count(of[i])) out.commands[i].target = "preset " + names[of[i]];
    for (auto& [name, by] : uses) out.vars.add("target preset " + name, hidden.count(by.first) ? "the hidden preset " + names[by.first] : "the preset " + names[by.first], by.second);
    // only these names are fixed, any other .json file has to look like one
    // the editor reads what it can of broken settings, so those count as well
    bool presets = own || (editor && (!ok || !out.commands.empty() || text.find("cmake") != std::string::npos || text.find("terminal.integrated.") != std::string::npos || text.find("makefile.") != std::string::npos)) || name == "cmakesettings.json" || name == "cmakepresets.json" || name == "cmakeuserpresets.json";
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

Extracted extractPresets(const std::string& path, const std::string& text) {
    Extracted out = readPresets(path, text, nullptr);
    // "CMAKE_VS_GLOBALS": "$env{X}", with X in the environment of the preset
    if (text.find("$env{") != std::string::npos) readAgain(out, "$env{", "}", [&](KnownValues& known, Extracted& more) {
        more = readPresets(path, text, &known);
        return more.error.empty() && !more.other;
    });
    return out;
}
