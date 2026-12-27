// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <map>
#include <set>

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
        Task& t = tasks[which];
        if (at.empty()) return;
        if (!t.first) t.first = line;
        std::string system;
        if (at.size() > 1 && (at[0] == "windows" || at[0] == "osx" || at[0] == "linux")) { system = at[0]; at.erase(at.begin()); }
        const std::string& f = at[0];
        auto more = [&](std::string& to) { to += (to.empty() ? "" : " ") + (v.find(' ') != std::string::npos && &to != &t.ways[system].command ? "\"" + v + "\"" : v); };
        // "x" or {"value": "x", "quoting": "strong"}
        const bool plain = at.back() != "quoting";
        Way& w = t.ways[system];
        if (f == "command" && plain) { more(w.command); if (!w.line) w.line = line; }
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
                if (p < program || in.values.find_first_of(" ;&|`$<>\n") != std::string::npos) one += " (" + in.values + ")";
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
// Does an option of "go build" start something else, or take other files?
bool goStarts(const std::string& options) {
    for (auto* o : {"-toolexec", "-overlay", "-modfile", "-extld", "-exec", "-pkgdir", "-compiler", "-C"}) for (auto& w : words(options)) if (startsWith(w, o) || startsWith(w, std::string("-") + o) || w.find(std::string("=") + o) != std::string::npos) return true;
    return false;
}
}  // namespace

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
    else if (first == "command" && at.size() == (own ? 2u : 1u)) take("command");
    else if (first == "pipeTransport" && (f == "pipeProgram" || f == "pipeArgs")) take(f);
    else if (first == "cargo" && at.size() > (own ? 2u : 1u) && at[own ? 2 : 1] != "filter") {
        if (at[own ? 2 : 1] == "args") take("cargo");
        else if (at[own ? 2 : 1] == "env") { if (environmentSetting(at.back(), v)) add("environment of cargo in front of the debugger, " + at.back(), v, line, note); }
    }
    else if (first == "buildFlags" || first == "dlvFlags" || first == "debugServerArgs" || first == "miDebuggerArgs" || first == "debugger_args" || first == "serverArgs" || first == "debuggerArgs") take(first);
    else if (first == "configFiles" || first == "autorun") take(first);
    else if (first == "preDebugCommand") add("command in front of the debugger", v, line, note);
    else if (f == "miDebuggerPath" || f == "debugServerPath" || f == "debuggerPath" || f == "gdbPath" || f == "gdbpath" || f == "serverpath" || f == "gdbserverPath" || f == "lldbmipath" || f == "dlvToolPath" || f == "openOCDPath" || f == "debugAdapterPython" || f == "debugLauncherPython") {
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
            for (auto& w : p.words) if (!startsWith(w, "interface/") && !startsWith(w, "target/") && !startsWith(w, "board/") && !startsWith(w, "cpld/")) { add("script for the server of the debugger", on + p.text, p.line, note); break; }
        }
        else if (f == "autorun") { for (auto& w : p.words) if (debuggerStarts(w)) { add("command for the debugger in autorun", on + p.text, p.line, note); break; } }
        else for (auto& all : p.words) {
            // {"-ex", "shell x"} or "-ex 'shell x'"
            const auto each = words(all);
            if (startsScript(all) || std::any_of(each.begin(), each.end(), startsScript)) { add("arguments of the debugger", on + p.text, p.line, note); break; }
        }
    }
    // the program that is debugged gets it, and for Go the build as well
    if (type == "go") for (auto& [n, v] : environment) if (environmentSetting(n, v.first)) add("environment of the build in front of the debugger, " + n, v.first, v.second, note);
}

// launch.json, and launch.vs.json of Visual Studio. The program that is debugged is left out, but not what starts beside it.
Extracted extractLaunch(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::editor);
    std::map<int, Debugger> all;
    std::map<int, Input> inputs;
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
        if (whole.size() < skip + 3) return;
        const int which = (*nth)[skip + 1];
        if (whole[skip] == "inputs") {
            Input& in = inputs[which];
            if (whole[skip + 2] == "type") in.type = v;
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
    // the answer comes from a command of the editor or of an extension, which can do anything
    for (auto& [n, in] : inputs) if (in.type == "command") add("input of the debugger", in.command, in.line, "it runs when somebody starts the debugger");
    return out;
}
