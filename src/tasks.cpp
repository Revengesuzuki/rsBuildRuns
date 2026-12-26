// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <map>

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
    std::string label, type, what;  // what: the script of npm or the target of make, when there is no command
    int line = 0, opens = 0;
    std::map<std::string, Way> ways;  // by the name of the system
    std::vector<std::pair<std::string, std::pair<std::string, int>>> environment;
};
}  // namespace

// tasks.json of VS Code, those in a .code-workspace, and tasks.vs.json of Visual Studio
Extracted extractTasks(const std::string& text) {
    Extracted out;
    std::map<int, Task> tasks;  // -1: what stands outside of the list and counts for each of them
    const std::vector<int>* nth = nullptr;
    std::vector<std::pair<int, std::pair<std::string, int>>> waits;
    std::map<int, int> usual;
    std::map<int, std::pair<std::string, std::string>> inputs;  // what is asked for, and what is offered then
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
        // a command that VS Code runs to ask for a value
        if (at.size() > 2 && at[0] == "inputs") {
            auto& [id, values] = inputs[(*nth)[skip + 1]];
            if (at[2] == "id") id = v;
            else if (at[2] == "default" || (at[2] == "options" && at.back() != "label")) values += (values.empty() ? "" : " | ") + v;
            if (at.back() == "command" && (at[2] == "args" || v.find("shell") != std::string::npos)) add("input of a task", v, line);
            return;
        }
        if (at.size() > 2 && at[0] == "tasks") { which = (*nth)[skip + 1]; at.erase(at.begin(), at.begin() + 2); }
        else if (at.size() > 1 && at[0] == "tasks") return;
        Task& t = tasks[which];
        if (at.empty()) return;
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
        else if (f == "dependsOn") waits.emplace_back(which, std::pair{v, line});
        else if (f == "runOptions" && at.back() == "runOn" && v == "folderOpen") t.opens = line;
    }};
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() > 3 && at[at.size() - 2] == "group" && at.back() == "isDefault" && v == "true") usual[(*nth)[at.size() - 3]] = line;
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
            std::string one = w.command.empty() ? t.what.empty() ? "" : t.type + " " + t.what : w.command;
            // as the program it matters what is offered
            for (auto& [k, in] : inputs) if (const std::string name = "${input:" + in.first + "}"; !in.second.empty() && !in.first.empty() && one.find(name) != std::string::npos) one += " (" + in.second + ")";
            if (one.empty()) continue;
            if (!w.args.empty()) one += " " + w.args;
            if (!w.shell.empty()) one = w.shell + " " + one;
            if (w.folder != first.folder) one += " in " + w.folder;
            if (one == usual) continue;
            if (!*system) usual = one;
            line += (line.empty() ? "" : "\n") + std::string(!*system ? "" : system == std::string("osx") ? "macOS: " : system == std::string("linux") ? "Linux: " : "Windows: ") + one;
            if (!where) where = w.line;
        }
        if (!where) where = t.line;
        if (Command* c = add("task", line, where)) {
            c->folder = first.folder;
            c->folderLine = first.folderLine;
            c->target = t.label;
            if (!t.label.empty()) c->notes.push_back("\"" + t.label + "\"");
        }
        if (t.opens) if (Command* c = add("task that starts when the folder is opened", line, t.opens)) c->folder = first.folder;
        auto environment = t.environment;
        environment.insert(environment.end(), all.environment.begin(), all.environment.end());
        for (auto& [variable, v] : environment) if (environmentSetting(variable, v.first)) add("environment of a task, " + variable, v.first, v.second);
    }
    return out;
}
