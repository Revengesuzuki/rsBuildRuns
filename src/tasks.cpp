// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string_view>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

namespace {
// What a task says for one system, or for all of them
struct Way {
    std::string command, args, shell, folder;
    int line = 0, folderLine = 0;
};
struct Task {
    std::string label, type, what;  // what: the script of npm, the target of make, and what else a kind of task from an extension is told
    std::string opens;  // what starts it without being asked
    std::string more;  // the fields that are not known here
    int line = 0, first = 0, opensLine = 0;
    std::map<std::string, Way> ways;  // by the name of the system
    std::vector<std::pair<std::string, std::pair<std::string, int>>> environment;
};
// Something to ask for when a task starts: a text, one of a list, or what a command of the editor gives back
struct Input {
    std::string id, type, values, command;
    int line = 0;
};
// The kinds whose command is a program. For all others it is a word that an extension understands.
bool startsProgram(const std::string& type) { return type.empty() || type == "shell" || type == "process" || type == "cppbuild" || type == "launch" || type == "default" || type == "remote"; }
// What a task says about itself, and changes nothing in what it does
bool onlyShown(const std::string& field) {
    static const std::set<std::string> ok{"presentation", "problemMatcher", "detail", "icon", "group", "isBackground", "hide", "promptOnClose", "runOptions", "appliesTo", "output", "inheritEnvironments", "version", "$schema"};
    return ok.count(field) > 0;
}
}  // namespace

bool ownProgram(const std::string& path) {
    const std::string l = lower(path);
    if (l.find("..") != std::string::npos || l.find("${") != std::string::npos || startsWith(l, "~")) return true;
    if (l.find_first_of("/\\") == std::string::npos) return false;
    for (auto* usual : {"/usr/", "/bin/", "/opt/", "/applications/", "/library/developer/", "c:/program files", "c:\\program files", "c:/windows/", "c:\\windows\\", "c:/msys", "c:\\msys", "c:/mingw", "c:\\mingw"}) if (startsWith(l, usual)) return false;
    return true;
}

// tasks.json of VS Code, those in a .code-workspace, and tasks.vs.json of Visual Studio
Extracted extractTasks(const std::string& text) {
    Extracted out;
    std::map<int, Task> tasks;  // -1: what stands outside of the list and counts for each of them
    const std::vector<int>* nth = nullptr;
    size_t offered = 0;  // by the inputs, wherever they are asked for
    std::vector<std::pair<int, std::pair<std::string, int>>> waits;
    std::map<int, int> usual;
    out.vars = Vars(Vars::Style::editor);
    std::map<int, Input> inputs;
    std::map<std::pair<int, int>, std::pair<std::map<std::string, std::string>, int>> kinds;  // {"type": "npm", "script": "x"} in dependsOn
    auto add = [&](const std::string& kind, const std::string& what, int line) -> Command* {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        if (const size_t pad = longestPadding(what); pad >= 40) c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
        if (c.text.empty()) return nullptr;
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    };
    Json j{text, [&](const std::vector<std::string>& whole, const std::string& v, int line) {
        // {"tasks": {"tasks": [...]}} in a workspace
        const size_t skip = whole.size() > 1 && whole[0] == "tasks" && !whole[1].empty() ? 1 : 0;
        std::vector<std::string> at(whole.begin() + static_cast<long>(skip), whole.end());
        int which = -1;
        if (at.size() > 2 && at[0] == "inputs") {
            Input& in = inputs[(*nth)[skip + 1]];
            if (at[2] == "id") in.id = v;
            else if (at[2] == "type") in.type = v;
            else if (at[2] == "default" || (at[2] == "options" && at.back() != "label")) in.values += (in.values.empty() ? "" : " | ") + v;
            else if (at[2] == "command" || at[2] == "args") { in.command += (in.command.empty() ? "" : " ") + v; if (!in.line) in.line = line; }
            return;
        }
        if (at.size() > 2 && at[0] == "tasks") { which = (*nth)[skip + 1]; at.erase(at.begin(), at.begin() + 2); }
        else if (at.size() > 1 && at[0] == "tasks") return;
        if (at.empty()) return;
        // ${env.X} in tasks.vs.json
        if (at[0] == "environments" && at.size() == 3) {
            out.vars.add("env." + at[2], v, line);
            if (environmentSetting(at[2], v)) add("environment of every task, " + at[2], v, line);
            return;
        }
        Task& t = tasks[which];
        if (!t.first) t.first = line;
        std::string system;
        if (at.size() > 1 && (at[0] == "windows" || at[0] == "osx" || at[0] == "linux")) { system = at[0]; at.erase(at.begin()); }
        const std::string& f = at[0];
        auto more = [&](std::string& to) { to += (to.empty() ? "" : " ") + (v.find(' ') != std::string::npos && &to != &t.ways[system].command ? "\"" + v + "\"" : v); };
        // "x" or {"value": "x", "quoting": "strong"}
        const bool plain = at.back() != "quoting";
        Way& w = t.ways[system];
        // Visual Studio has a list of them for another computer
        if ((f == "command" || f == "commands") && plain) { more(w.command); if (!w.line) w.line = line; }
        else if (f == "args" && plain) { more(w.args); if (!w.line) w.line = line; }
        else if (f == "options" && at.size() == 2 && at[1] == "cwd") { w.folder = tidy(v); w.folderLine = line; }
        else if (f == "options" && at.size() > 2 && at[1] == "shell") more(w.shell);
        else if ((f == "options" && at.size() == 3 && at[1] == "env") || ((f == "env" || f == "envVars") && at.size() == 2)) t.environment.push_back({at.back(), {v, line}});
        else if (f == "label" || f == "taskName" || f == "taskLabel") { t.label = v; t.line = line; }
        else if (f == "type" || f == "contextType") { if (f == "type") t.type = v; }
        else if (f == "script" || f == "task" || f == "target" || f == "targets" || f == "file") more(t.what);
        else if (f == "workingDirectory") { w.folder = tidy(v); w.folderLine = line; }
        // what starts another task, or the one that Ctrl+Shift+B starts
        else if (f == "dependsOn" && at.size() > 1 && !at.back().empty()) {
            const size_t last = (*nth).size() - 2;
            auto& kind = kinds[{which, (*nth)[last] < 0 ? 0 : (*nth)[last]}];
            kind.first[at.back()] = v;
            kind.second = line;
        }
        else if (f == "dependsOn") waits.emplace_back(which, std::pair{v, line});
        else if (f == "runOptions" && at.back() == "runOn" && v != "default") { t.opens = v; t.opensLine = line; }
        // npm runs where the package.json lies
        else if (f == "path" && t.type != "shell" && t.type != "process") { w.folder = tidy(v); w.folderLine = line; }
        else if (which >= 0 && !onlyShown(f) && f != "command" && f != "args" && f != "options") {
            std::string name = at.back().empty() && at.size() > 1 ? at[at.size() - 2] : at.back();
            t.more += (t.more.empty() ? "" : " ") + (name.empty() ? "" : name + "=") + v;
        }
    }};
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() > 3 && at[at.size() - 2] == "group" && at.back() == "isDefault" && v == "true") usual[(*nth)[at.size() - 3]] = line;
        const size_t skip = at.size() > 1 && at[0] == "tasks" && !at[1].empty() ? 1 : 0;
        if (at.size() > skip + 2 && at[skip] == "tasks" && !onlyShown(at[skip + 2]) && at[skip + 2] != "options") {
            std::string& more = tasks[(*nth)[skip + 1]].more;
            more += (more.empty() ? "" : " ") + (at.back().empty() ? at[at.size() - 2] : at.back()) + "=" + v;
        }
    };
    nth = &j.nth;
    j.comments = true;
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    const Task all = tasks.count(-1) ? tasks[-1] : Task{};
    if (tasks.size() > 1) tasks.erase(-1);
    for (auto& [n, on] : waits) out.vars.add("target " + on.first, "a part of " + (tasks.count(n) ? tasks[n].label : "a task"), on.second);
    for (auto& [from, kind] : kinds) for (auto& [n, t] : tasks) if (n >= 0 && kind.first.count("type") && t.type == kind.first.at("type"))
        if (kind.first.size() < 2 || std::any_of(kind.first.begin(), kind.first.end(), [&, &task = t](auto& k) { return k.first != "type" && k.second == task.what; }))
            out.vars.add("target " + (t.label.empty() ? t.type + ": " + t.what : t.label), "a part of " + (tasks.count(from.first) ? tasks[from.first].label : "a task"), kind.second);
    // the answer comes from a command of the editor or of an extension, which can do anything
    for (auto& [n, in] : inputs) if (in.type == "command" || (in.type.empty() && !in.command.empty())) add("input of a task", in.command, in.line);
    for (auto& [n, line] : usual) if (tasks.count(n)) out.vars.add("target " + tasks[n].label, "the usual one to build", line);
    for (auto& [n, t] : tasks) {
        auto way = [&](const std::string& system) {
            Way w;
            for (auto* from : {&all, static_cast<const Task*>(&t)}) for (auto* s : {"", system.c_str()}) if (const auto it = from->ways.find(s); it != from->ways.end() && (*s || s == std::string())) {
                const Way& x = it->second;
                if (!x.command.empty()) w.command = x.command;
                if (!x.args.empty()) w.args = x.args;
                if (!x.shell.empty()) w.shell = x.shell;
                if (!x.folder.empty()) { w.folder = x.folder; w.folderLine = x.folderLine; }
                if (x.line) w.line = x.line;
            }
            return w;
        };
        // one text for all systems, with a line for each that does it another way
        std::string line, usual;
        int where = 0;
        const Way first = way("");
        for (auto* system : {"", "windows", "osx", "linux"}) {
            const Way w = way(system);
            std::string one = w.command;
            const std::string told = t.what + (t.what.empty() || t.more.empty() ? "" : " ") + t.more;
            if (!startsProgram(t.type)) one = t.type + (one.empty() ? "" : " ") + one + (told.empty() ? "" : " ") + told;
            else if (one.empty() && !t.what.empty()) one = t.type + " " + t.what;
            const size_t program = one.size();
            if (one.empty()) continue;
            if (!w.args.empty()) one += " " + w.args;
            // as the program it matters what is offered, and behind it when a shell would make more of it than a word
            for (auto& [k, in] : inputs) if (const size_t p = in.id.empty() || in.values.empty() ? std::string::npos : one.find("${input:" + in.id + "}"); p != std::string::npos)
                if (p < program || in.values.find_first_of(" ;&|`$<>\n") != std::string::npos) {
                    if ((offered += in.values.size()) > (16u << 20)) { out.cut = "what its inputs offer is too long to put into every task"; continue; }
                    one += " (" + in.values + ")";
                }
            if (!w.shell.empty()) one = w.shell + " " + one;
            if (w.folder != first.folder) one += " in " + w.folder;
            if (one == usual) continue;
            if (!*system) usual = one;
            line += (line.empty() ? "" : "\n") + std::string(!*system ? "" : system == std::string("osx") ? "macOS: " : system == std::string("linux") ? "Linux: " : "Windows: ") + one;
            if (!where) where = w.line;
        }
        if (!where) where = t.line ? t.line : t.first;
        if (Command* c = add("task", line, where)) {
            c->folder = first.folder;
            c->folderLine = first.folderLine;
            c->target = t.label;
            if (!t.label.empty()) c->notes.push_back("\"" + t.label + "\"");
        }
        const Task& by = t.opens.empty() ? all : t;
        if (!by.opens.empty()) if (Command* c = add(by.opens == "folderOpen" ? "task that starts when the folder is opened" : "task that starts by itself, " + by.opens, line, by.opensLine)) c->folder = first.folder;
        auto environment = t.environment;
        environment.insert(environment.end(), all.environment.begin(), all.environment.end());
        for (auto& [variable, v] : environment) if (environmentSetting(variable, v.first)) add("environment of a task, " + variable, v.first, v.second);
    }
    return out;
}

namespace {
// Does this option of gdb or of a server for it name a command, a script or a folder with scripts?
bool startsScript(const std::string& w) {
    if (w.size() < 2 || w[0] != '-') return false;
    // gdb takes one dash for two, and the beginning of a name for the whole
    const std::string n = w.substr(w[1] == '-' ? 2 : 1, w.find('=') == std::string::npos ? std::string::npos : w.find('=') - (w[1] == '-' ? 2 : 1));
    if (n.empty()) return false;
    for (auto* o : {"x", "ex", "ix", "iex", "eix", "eiex", "c", "D"}) if (startsWith(n, o)) return true;
    for (auto* o : {"command", "eval-command", "init-command", "init-eval-command", "early-init-command", "early-init-eval-command", "data-directory"}) if (n.size() > 1 && startsWith(o, n)) return true;
    return false;
}
}  // namespace

bool goStarts(const std::string& options) {
    std::string last;
    // "-ldflags=-s -extld=x" is one word, with more of them inside
    for (auto& all : words(options)) for (auto& w : words(all)) {
        for (auto* o : {"-toolexec", "-overlay", "-modfile", "-extld", "-extar", "-exec", "-vettool", "-pkgdir", "-compiler", "-C"}) if (startsWith(w, o) || startsWith(w, std::string("-") + o) || w.find(std::string("=") + o) != std::string::npos) return true;
        const std::string to = startsWith(w, "-o=") ? w.substr(3) : startsWith(w, "--o=") ? w.substr(4) : last == "-o" || last == "--o" ? w : "";
        if (!to.empty() && (runsThere(to) || gitFolder(to))) return true;
        last = w;
    }
    return false;
}

bool ownScript(const std::string& name) {
    if (name.empty() || name[0] == '-') return false;
    for (auto* usual : {"interface/", "target/", "board/", "cpld/", "chip/"}) if (startsWith(name, usual) && name.find("..") == std::string::npos) return false;
    return !startsWith(name, "/usr/share/openocd/");
}

void Debugger::read(const std::vector<std::string>& at, const std::string& v, int line) {
    if (at.empty()) return;
    // {"linux": {"miDebuggerPath": "x"}}
    const bool own = at.size() > 1 && (at[0] == "linux" || at[0] == "osx" || at[0] == "windows");
    const std::string system = own ? at[0] : "";
    const std::string& first = at[own ? 1 : 0];
    std::string f;
    for (auto& p : at) if (!p.empty()) f = p;
    const char* const note = "it runs when somebody starts the debugger";
    auto take = [&](const std::string& what) {
        Part& p = parts[{system, what}];
        p.text += (p.text.empty() ? "" : " ") + (at.back().empty() && v.find_first_of(" \"") != std::string::npos ? "\"" + v + "\"" : v);
        p.words.push_back(v);
        if (!p.line) p.line = line;
    };
    if (first == "type") type = v;
    // gdb hands it to "target remote", and there "| x" is a program to talk to
    else if (first == "miDebuggerServerAddress" || first == "gdbTarget" || (first == "target" && at.size() == (own ? 2u : 1u))) { if (v.find('|') != std::string::npos) add("connection of the debugger", v, line, note); }
    else if (first == "pipeTransport" && at.size() > 2 && at[at.size() - 2] == "pipeEnv") { if (environmentSetting(at.back(), v)) add("environment of the connection, " + at.back(), v, line, note); }
    else if ((first == "debugAdapterEnv" || first == "environment") && type != "cppdbg" && type != "cppvsdbg" && at.size() > 1 && !at.back().empty()) { if (environmentSetting(at.back(), v)) add("environment of the debugger, " + at.back(), v, line, note); }
    // {"target": {"server": "x", "serverParameters": []}} of the debugger for Eclipse
    else if (first == "target" && f == "serverParameters") take(f);
    else if (first == "target" && at.size() > 2 && at[at.size() - 2] == "environment") { if (environmentSetting(at.back(), v)) add("environment of the debugger, " + at.back(), v, line, note); }
    else if (first == "debugAdapterArgs" || first == "cmakeArgs") take(first);
    // code for JavaScript that the extension itself loads
    else if (f == "decoder" && at.size() > 2 && at[at.size() - 3] == "decoders") add("code that the debugger loads", v, line, note);
    // the build gets what stands in there as well
    else if (first == "envFile") files.push_back({v, line});
    else if (first == "launchBrowser" && f == "command") { if (v != "open" && v != "xdg-open" && v != "cmd.exe") add("program for the browser", v, line, note); }
    else if (first == "ssh" && f == "bootstrap") add("commands on another computer in front of the debugger", v, line, note);
    else if (first == "command" && at.size() == (own ? 2u : 1u)) take("command");
    else if (first == "pipeTransport" && (f == "pipeProgram" || f == "pipeArgs")) take(f);
    else if (first == "cargo" && at.size() > (own ? 2u : 1u) && at[own ? 2 : 1] != "filter") {
        if (at[own ? 2 : 1] == "args") take("cargo");
        else if (at[own ? 2 : 1] == "env") { if (environmentSetting(at.back(), v)) add("environment of cargo in front of the debugger, " + at.back(), v, line, note); }
    }
    else if (first == "buildFlags" || first == "dlvFlags" || first == "debugServerArgs" || first == "miDebuggerArgs" || first == "debugger_args" || first == "serverArgs" || first == "debuggerArgs") take(first);
    else if (first == "configFiles" || first == "autorun") take(first);
    else if (first == "preDebugCommand") add("command in front of the debugger", v, line, note);
    else if (f == "miDebuggerPath" || f == "debugServerPath" || f == "debuggerPath" || f == "gdbPath" || f == "gdbpath" || f == "serverpath" || f == "gdbserverPath" || f == "lldbmipath" || f == "dlvToolPath" || f == "openOCDPath" || f == "debugAdapterPython" || f == "debugLauncherPython"
        || f == "debugAdapterExecutable" || f == "debugAdapterPath" || f == "armToolchainPath" || f == "toolchainPrefix" || f == "toolchainBinDir" || f == "objdumpPath" || f == "nmPath" || f == "stlinkPath" || f == "stm32cubeprogrammer" || f == "magomipath" || f == "bazelExecutablePath"
        || f == "firefoxExecutable" || f == "runtimeExecutable" || f == "editor_path" || f == "pathBash" || f == "pathBashdb" || f == "pathBashdbLib" || f == "pathCat" || f == "pathMkfifo" || f == "pathPkill"
        || first == "gdb" || first == "python" || first == "pythonPath" || (first == "target" && f == "server")) {
        if (ownProgram(v)) add("program of the debugger, " + f, v, line, note);
    }
    else if (first == "env" && at.size() == (own ? 3u : 2u)) environment.push_back({at.back(), {v, line}});
    else if ((endsWith(f, "Commands") || endsWith(first, "Commands")) && debuggerStarts(v)) add("command for the debugger in " + first, v, line, note);
}

void Debugger::done() {
    const char* const note = "it runs when somebody starts the debugger";
    for (auto& [key, p] : parts) {
        const std::string& f = key.second;
        const std::string on = key.first.empty() ? "" : key.first == "osx" ? "macOS: " : key.first == "linux" ? "Linux: " : "Windows: ";
        if (f == "command") { if (type == "node-terminal") add("command in the terminal of the debugger", on + p.text, p.line, note); }
        else if (f == "pipeProgram" || f == "pipeArgs") {
            // one of them can be said for all systems
            const auto more = [&](const char* what) { const auto it = parts.find({key.first, what}), all = parts.find({"", what}); return it != parts.end() ? it->second.text : all != parts.end() ? all->second.text : std::string(); };
            if (f == "pipeProgram" || !parts.count({key.first, "pipeProgram"})) add("connection of the debugger", on + more("pipeProgram") + " " + more("pipeArgs"), p.line, note);
        }
        else if (f == "cargo") add("cargo in front of the debugger", on + "cargo " + p.text, p.line, note);
        else if (f == "buildFlags") { if (goStarts(p.text)) add("options for the build in front of the debugger", on + p.text, p.line, note); }
        else if (f == "configFiles") {
            // those that come with OpenOCD
            for (auto& w : p.words) if (ownScript(w)) { add("script for the server of the debugger", on + p.text, p.line, note); break; }
        }
        else if (f == "debugAdapterArgs") {
            // lldb-dap --pre-init-command "platform shell x"
            for (size_t i = 0; i < p.words.size(); ++i) if (const std::string& w = p.words[i]; startsWith(w, "--pre-init-command") && debuggerStarts(w.find('=') != std::string::npos ? w.substr(w.find('=') + 1) : i + 1 < p.words.size() ? p.words[i + 1] : "")) { add("arguments of the debugger", on + p.text, p.line, note); break; }
        }
        else if (f == "cmakeArgs") {
            for (auto& w : p.words) if (w == "-C" || startsWith(w, "--toolchain") || (startsWith(w, "-D") && buildSetting(w.substr(2, std::min(w.find_first_of(":="), w.size()) - 2)))) { add("options for CMake in the debugger", on + p.text, p.line, note); break; }
        }
        else if (f == "autorun") { for (auto& w : p.words) if (debuggerStarts(w)) { add("command for the debugger in autorun", on + p.text, p.line, note); break; } }
        else for (size_t k = 0; k < p.words.size(); ++k) {
            const std::string& all = p.words[k];
            bool script = false;
            // {"-ex", "shell x"} or "-ex 'shell x'"
            const auto each = words(all);
            for (size_t i = 0; i < each.size(); ++i) {
                const std::string& next = i + 1 < each.size() ? each[i + 1] : k + 1 < p.words.size() ? p.words[k + 1] : "";
                // a script for OpenOCD
                script = script || ((each[i] == "-f" || each[i] == "--file") && ownScript(next)) || (startsWith(each[i], "--file=") && ownScript(each[i].substr(7)));
            }
            if (script || startsScript(all) || std::any_of(each.begin(), each.end(), startsScript)) { add("arguments of the debugger", on + p.text, p.line, note); break; }
        }
    }
    // the program that is debugged gets it, and for Go the build as well
    if (type != "go") return;
    for (auto& [n, v] : environment) if (environmentSetting(n, v.first)) add("environment of the build in front of the debugger, " + n, v.first, v.second, note);
    for (auto& [name, line] : files) add("file with the environment of the build in front of the debugger", name, line, note);
}

// launch.json, and launch.vs.json of Visual Studio. The program that is debugged is left out, but not what starts beside it.
Extracted extractLaunch(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::editor);
    std::map<int, Debugger> all;
    std::map<int, Input> inputs;
    std::map<std::pair<int, int>, std::pair<std::string, std::vector<std::pair<std::string, std::pair<std::string, int>>>>> spaces;  // of variables, "env" when they do not say
    auto add = [&](const std::string& kind, const std::string& what, int line, const char* note) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        c.notes.push_back(note);
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    };
    const std::vector<int>* nth = nullptr;
    Json j{text, [&](const std::vector<std::string>& whole, const std::string& v, int line) {
        // {"launch": {"configurations": [...]}} in a workspace
        const size_t skip = !whole.empty() && whole[0] == "launch" ? 1 : 0;
        // ${env.X} in launch.vs.json
        for (size_t at : {size_t{0}, skip + 2}) if (whole.size() == at + 3 && whole[at] == "environments") {
            auto& [space, all] = spaces[{at ? (*nth)[skip + 1] : -1, (*nth)[at + 1]}];
            if (whole[at + 2] == "namespace") space = v;
            else all.push_back({whole[at + 2], {v, line}});
        }
        if (whole.size() < skip + 3) return;
        const int which = (*nth)[skip + 1];
        if (whole[skip] == "inputs") {
            Input& in = inputs[which];
            if (whole[skip + 2] == "type") in.type = v;
            else if (whole[skip + 2] == "id") in.id = v;
            else if (whole[skip + 2] == "default" || (whole[skip + 2] == "options" && whole.back() != "label")) { in.values += (in.values.empty() ? "" : " | ") + v; if (!in.line) in.line = line; }
            else if (whole[skip + 2] == "command" || whole[skip + 2] == "args") { in.command += (in.command.empty() ? "" : " ") + v; if (!in.line) in.line = line; }
            return;
        }
        if (whole[skip] != "configurations" && whole[skip] != "compounds") return;
        const bool system = whole.size() > skip + 3 && (whole[skip + 2] == "linux" || whole[skip + 2] == "osx" || whole[skip + 2] == "windows");
        const std::string& first = whole[skip + (system ? 3 : 2)];
        if (first == "preLaunchTask" || first == "postDebugTask") { out.vars.add("target " + v, first == "preLaunchTask" ? "in front of the debugger" : "behind the debugger", line); return; }
        if (whole[skip] == "compounds") return;
        Debugger& d = all[which];
        if (!d.add) d.add = add;
        d.read({whole.begin() + static_cast<long>(skip) + 2, whole.end()}, v, line);
    }};
    nth = &j.nth;
    j.comments = true;
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, d] : all) d.done();
    for (auto& [n, one] : spaces) for (auto& [name, v] : one.second) out.vars.add((one.first.empty() ? "env" : one.first) + "." + name, v.first, v.second);
    for (auto& [n, in] : inputs) if (!in.id.empty() && !in.values.empty()) out.vars.add("input:" + in.id, in.values, in.line);
    // the answer comes from a command of the editor or of an extension, which can do anything
    for (auto& [n, in] : inputs) if (in.type == "command") add("input of the debugger", in.command, in.line, "it runs when somebody starts the debugger");
    return out;
}

// .env, which extensions of VS Code, uv, docker compose and others give to what they start: NAME=value, one in a line.
// Each reader takes a little more than that, and here all of it counts: export in front, a name in quotes, a colon in place of
// the =, a value in quotes over several lines, and ${NAME} for one that stands further up.
Extracted extractEnvironment(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::editor);
    std::map<std::string, std::string> known;
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-'; };
    int line = 1;
    for (size_t i = 0; i < text.size();) {
        const size_t end = std::min(text.find_first_of("\r\n", i), text.size());
        const int at = line;
        auto next = [&](size_t from) {
            const size_t e = std::min(text.find_first_of("\r\n", from), text.size());
            i = e + (text.compare(e, 2, "\r\n") == 0 ? 2 : 1);
            ++line;
        };
        size_t p = text.find_first_not_of(" \t", i);
        if (p >= end || text[p] == '#') { next(i); continue; }
        if (text.compare(p, 6, "export") == 0 && p + 6 < end && (text[p + 6] == ' ' || text[p + 6] == '\t')) p = text.find_first_not_of(" \t", p + 6);
        const bool named = p < end && (text[p] == '\'' || text[p] == '"');
        if (named) ++p;
        const size_t from = p;
        while (p < end && letter(text[p])) ++p;
        const std::string name = text.substr(std::min(from, text.size()), p - from);
        if (named && p < end) ++p;
        while (p < end && (text[p] == ' ' || text[p] == '\t')) ++p;
        if (name.empty() || p >= end || (text[p] != '=' && text[p] != ':')) { next(i); continue; }
        do ++p; while (p < end && (text[p] == ' ' || text[p] == '\t'));
        std::string v;
        const char quote = p < end && std::string_view("\"'`").find(text[p]) != std::string_view::npos ? text[p] : '\0';
        size_t close = quote ? p + 1 : std::string::npos;
        while (quote && close < text.size() && text[close] != quote) close += text[close] == '\\' && quote == '"' ? 2 : 1;
        if (quote && close < text.size()) {
            v = text.substr(p + 1, close - p - 1);
            line += static_cast<int>(std::count(v.begin(), v.end(), '\n'));
            next(close);
        } else {
            v = text.substr(p, end - p);
            if (const size_t note = v.find(" #"); note != std::string::npos) v.resize(note);
            next(p);
        }
        if (quote != '\'') for (size_t d = 0, steps = 0; (d = v.find('$', d)) != std::string::npos && ++steps < 50; ++d) {
            const bool open = d + 1 < v.size() && v[d + 1] == '{';
            size_t e = d + 1 + open;
            while (e < v.size() && letter(v[e])) ++e;
            const auto it = known.find(v.substr(d + 1 + open, e - d - 1 - open));
            const size_t stop = open ? v.find('}', e) : e;
            if (stop == std::string::npos || e == d + 1 + open || (it == known.end() && v.compare(e, 2, ":-") != 0)) continue;
            v.replace(d, stop + open - d, it != known.end() ? it->second : v.substr(e + 2, stop - e - 2));
            if (v.size() > 4000) break;
        }
        v = tidy(v);
        known[name] = v;
        if (v.empty() || !environmentSetting(name, v)) continue;
        Command c;
        c.kind = "environment in .env, " + name;
        c.text = c.decides = v;
        c.line = at;
        c.notes.push_back("it counts for whatever is started with this file");
        out.commands.push_back(std::move(c));
    }
    return out;
}
