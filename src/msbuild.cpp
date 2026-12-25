// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>

#include "command.hpp"
#include "text.hpp"
#include "xml.hpp"

namespace {
bool anyOf(const XmlNode& n, std::initializer_list<const char*> names) {
    for (auto* x : names)
        if (n.is(x)) return true;
    return false;
}

// The program of each line: the first word, or what is in the first quotes
std::string programs(const std::string& cmd) {
    std::string out;
    size_t from = 0;
    while (from < cmd.size()) {
        const size_t end = std::min(cmd.find('\n', from), cmd.size());
        std::string l = cmd.substr(from, end - from);
        from = end + 1;
        while (!l.empty() && l[0] == '@') l.erase(0, 1);
        if (l.empty()) continue;
        out += l[0] == '"' ? l.substr(0, l.find('"', 1)) : l.substr(0, l.find(' '));
        out += '\n';
    }
    return out;
}

class Project {
public:
    explicit Project(Extracted& o) : out(o) {}

    void read(const XmlNode& root) {
        properties(root);
        walk(root, nullptr, false, "");
        // Visual Studio can switch an event off and keep its text
        for (auto& c : out.commands)
            if (auto* use = out.vars.find(c.kind + "UseInBuild"))
                for (auto& v : *use) c.condition += (c.condition.empty() ? "" : " and ") + v.name + " " + lower(v.text);
    }

private:
    void properties(const XmlNode& n) {
        if (n.is("PropertyGroup"))
            for (auto& k : n.kids)
                if (k.kids.empty()) out.vars.add(k.name, k.text, k.textLine ? k.textLine : k.line);
        for (auto& k : n.kids) properties(k);
    }

    Command* add(const std::string& kind, const std::string& raw, int line, Command::Class cls = Command::Class::run) {
        Command c;
        c.text = tidy(raw);
        if (c.text.empty()) return nullptr;
        c.kind = kind;
        c.line = line;
        c.cls = cls;
        c.condition = condition;
        if (const size_t pad = longestPadding(raw); pad >= 40)
            c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    }
    void addShell(const std::string& kind, const std::string& raw, int line) {
        Command* c = add(kind, raw, line);
        if (!c) return;
        const std::string p = programs(c->text);
        c->need = Command::Need::program;
        c->decides = p;
        if (p.find("@(") != std::string::npos || p.find("%(") != std::string::npos) {
            c->unknown = true;
            c->notes.push_back("the program comes from an item list");
        }
    }
    void tool(const std::string& kind, const std::string& raw, int line) {
        if (Command* c = add(kind, raw, line)) c->decides = c->text;
    }
    static int lineOf(const XmlNode& n) { return n.textLine ? n.textLine : n.line; }

    void package(const XmlNode& n) {
        const bool old = n.is("package");  // packages.config
        auto* name = n.attr(old ? "id" : "Include");
        if (!name) return;
        std::string version;
        if (auto* v = n.attr("Version")) version = tidy(v->value);
        else for (auto& k : n.kids) if (k.is("Version")) version = tidy(k.text);
        const std::string list = name->value;
        for (size_t from = 0; from <= list.size();) {
            const size_t e = std::min(list.find(';', from), list.size());
            const std::string one = tidy(list.substr(from, e - from));
            if (!one.empty()) out.packages.push_back({one, version, name->line});
            from = e + 1;
        }
    }

    void item(const XmlNode& n) {
        if (n.is("Analyzer")) { if (auto* a = n.attr("Include")) if (Command* c = add("Analyzer", a->value, a->line)) c->notes.push_back("loaded into the compiler"); }
        if (anyOf(n, {"PackageReference", "GlobalPackageReference"})) package(n);
        if (auto* a = n.attr("Command")) addShell(n.name, a->value, a->line);
        const std::string mine = condition;
        for (auto& k : n.kids) {
            if (!k.is("Command")) continue;
            if (auto* c = k.attr("Condition"); c && !tidy(c->value).empty()) condition = mine + (mine.empty() ? "" : " and ") + tidy(c->value);
            addShell(n.name, k.text, lineOf(k));
            condition = mine;
        }
    }

    void property(const XmlNode& n) {
        const std::string l = lower(n.name);
        if (l == "prebuildevent" || l == "prelinkevent" || l == "postbuildevent" || (startsWith(l, "nmake") && endsWith(l, "commandline")))
            addShell(n.name, n.text, lineOf(n));
        else if (l == "restoresources" || l == "restoreadditionalprojectsources") add("package source", n.text, lineOf(n), Command::Class::download);
        else if (endsWith(l, "toolexe") || endsWith(l, "toolpath") || l == "executablepath" || startsWith(l, "custombefore") || startsWith(l, "customafter") || startsWith(l, "forceimport") || startsWith(l, "directorybuild"))
            tool("tool setting " + n.name, n.text, lineOf(n));
    }

    const XmlNode* code(const XmlNode& n) {
        if (n.is("Code")) return &n;
        for (auto& k : n.kids)
            if (auto* c = code(k)) return c;
        return nullptr;
    }
    void usingTask(const XmlNode& n) {
        auto* name = n.attr("TaskName");
        const std::string task = name ? name->value : "?";
        if (auto* c = code(n)) {
            if (auto* s = c->attr("Source")) {
                if (Command* r = add("inline task " + task, "code from " + s->value, s->line)) r->notes.push_back("that file is compiled and run, and was not read");
            } else add("inline task " + task, c->text, lineOf(*c));
        } else if (auto* a = n.attr("AssemblyFile")) add("UsingTask", task + " from " + a->value, n.line);
        else if (auto* b = n.attr("AssemblyName")) {
            if (!startsWith(lower(b->value), "microsoft.build.")) add("UsingTask", task + " from " + b->value, n.line);
        }
    }

    void sdk(const std::string& list, int line) {
        size_t from = 0;
        while (from <= list.size()) {
            const size_t e = std::min(list.find(';', from), list.size());
            const std::string one = tidy(list.substr(from, e - from));
            if (!one.empty() && !startsWith(lower(one), "microsoft.")) add("SDK package", one, line, Command::Class::download);
            from = e + 1;
        }
    }

    // A name we would not have read when it changed
    static bool hidden(const std::string& file) {
        const std::string l = lower(tidy(file));
        if (fileType(l) == FileType::msbuild) return false;
        const size_t slash = l.find_last_of("/\\"), dot = l.rfind('.');
        return dot != std::string::npos && (slash == std::string::npos || dot > slash) && !endsWith(l, ")") && !endsWith(l, ".user") && !endsWith(l, ".sln") && !endsWith(l, ".slnx");
    }
    void import(const XmlNode& n) {
        if (auto* s = n.attr("Sdk")) { sdk(s->value, s->line); return; }
        auto* p = n.attr("Project");
        if (!p) return;
        out.links.push_back({p->value});
        if (const std::string where = tidy(p->value); startsWith(where, "\\\\") || where.find("://") != std::string::npos) {
            add("Import", p->value, p->line, Command::Class::download);
            return;
        }
        if (!hidden(p->value)) return;
        if (Command* c = add("Import", p->value, p->line)) c->notes.push_back("imported as build code, but its name is not one rsBuildRuns reads");
    }

    void inTarget(const XmlNode& n) {
        if (n.is("Exec")) {
            const size_t first = out.commands.size();
            if (auto* a = n.attr("Command")) addShell("Exec", a->value, a->line);
            if (auto* d = n.attr("WorkingDirectory"); d && out.commands.size() > first) {
                out.commands.back().folder = tidy(d->value);
                out.commands.back().folderLine = d->line;
            }
        } else if (n.is("DownloadFile")) {
            if (auto* a = n.attr("SourceUrl")) {
                Command* c = add("DownloadFile", a->value, a->line, Command::Class::download);
                if (c) {
                    c->need = Command::Need::address;
                    c->decides = c->text;
                }
            }
        }
        if (auto* a = n.attr("EnvironmentVariables")) {
            std::string all = a->value;
            std::replace(all.begin(), all.end(), ';', '\n');
            for (auto& w : words(all)) if (environmentSetting(w.substr(0, w.find('=')))) { tool(n.name + " environment", a->value, a->line); break; }
        }
        // build code from a file that would not be noticed when it changes, or that is only written now
        if (n.is("MSBuild")) if (auto* a = n.attr("Projects"); a && hidden(a->value)) add("MSBuild", a->value, a->line);
        if (n.is("WriteLinesToFile")) if (auto* a = n.attr("File"); a && fileType(tidy(a->value)) == FileType::msbuild) {
            auto* l = n.attr("Lines");
            add("WriteLinesToFile", a->value + (l ? "\n" + l->value : ""), a->line);
        }
        for (auto* name : {"ToolExe", "ToolPath"})
            if (auto* a = n.attr(name)) tool(n.name + " " + name, a->value, a->line);
    }

    void walk(const XmlNode& n, const XmlNode* parent, bool target, const std::string& around) {
        condition = around;
        if (auto* c = n.attr("Condition"); c && !tidy(c->value).empty()) condition += (around.empty() ? "" : " and ") + tidy(c->value);
        if (n.is("Target")) for (auto* when : {"BeforeTargets", "AfterTargets"})
            if (auto* a = n.attr(when); a && !tidy(a->value).empty()) condition += (condition.empty() ? "" : " and ") + std::string(when) + " " + tidy(a->value);
        if (n.is("AdditionalOptions")) for (auto& o : loadingOptions(n.text)) tool("compiler option", o, lineOf(n));
        const std::string mine = condition;
        if (parent && parent->is("packageSources") && n.is("add")) { if (auto* a = n.attr("value"); a && lower(a->value).find("://api.nuget.org/v3/") == std::string::npos) add("package source", a->value, a->line, Command::Class::download); }
        else if (parent && parent->is("PropertyGroup")) property(n);
        else if (parent && anyOf(*parent, {"ItemGroup", "ItemDefinitionGroup"})) item(n);
        else if (n.is("UsingTask")) usingTask(n);
        else if (parent && parent->is("packages") && n.is("package")) package(n);
        else if (n.is("Import")) import(n);
        else if (n.is("Sdk")) { if (auto* s = n.attr("Name")) sdk(s->value, s->line); }
        else if (n.is("Project")) { if (auto* s = n.attr("Sdk")) sdk(s->value, s->line); }
        else if (target) inTarget(n);
        for (auto& k : n.kids) walk(k, &n, target || n.is("Target"), mine);
    }

    Extracted& out;
    std::string condition;
};
}  // namespace

Extracted extractMsbuild(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    XmlResult x = parseXml(text);
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    Project(out).read(x.root);
    return out;
}
