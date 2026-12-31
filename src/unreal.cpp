// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <map>
#include <set>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"
#include "xml.hpp"

Extracted extractUnreal(const std::string& text) {
    Extracted out;
    // the plugins it names, and whether it is one that has to be named
    struct Plugin {
        std::string name;
        int line = 0;
        bool on = true;
    };
    std::map<int, Plugin> plugins;
    bool waits = false;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() == 2 && (lower(at[0]) == "additionalplugindirectories" || lower(at[0]) == "additionalrootdirectories")) {
            // plugins bring build steps of their own, those in the repository are read
            Command c;
            c.kind = at[0];
            c.text = c.decides = tidy(v);
            c.line = line;
            c.need = Command::Need::outside;
            out.links.push_back({c.text, line, "", true});
            if (!c.text.empty()) out.commands.push_back(std::move(c));
            return;
        }
        // a version, an id, or the folder of an engine
        if (at.size() == 1 && lower(at[0]) == "engineassociation" && v.find_first_of("/\\") != std::string::npos) {
            Command c;
            c.kind = at[0];
            c.text = c.decides = tidy(v);
            c.line = line;
            c.notes.push_back("the engine and its build tool are taken from this folder");
            out.commands.push_back(std::move(c));
            return;
        }
        if (at.size() == 3 && lower(at[0]) == "plugins" && lower(at[2]) == "name") {
            plugins[j.nth[1]].name = v;
            plugins[j.nth[1]].line = line;
            return;
        }
        for (size_t k = 0; k < at.size(); ++k) {
            const std::string n = lower(at[k]);
            // PreBuildSteps, PostBuildSteps and what an engine may call its others
            if (n != "prebuildsteps" && n != "postbuildsteps" && (k || !endsWith(n, "steps"))) continue;
            Command c;
            c.kind = at[k] + (k + 1 < at.size() && !at[k + 1].empty() ? " " + at[k + 1] : "");
            c.text = tidy(v);
            c.line = line;
            if (const size_t pad = longestPadding(v); pad >= 40)
                c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
            if (!c.text.empty()) out.commands.push_back(std::move(c));
            return;
        }
    }};
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int) {
        if (at.size() == 3 && lower(at[0]) == "plugins" && lower(at[2]) == "enabled") plugins[j.nth[1]].on = v == "true";
        else if (at.size() == 1 && lower(at[0]) == "enabledbydefault") waits = v == "false";
    };
    if (!j.file()) {
        out.commands.clear();
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, p] : plugins) if (!p.name.empty()) out.links.push_back({p.name + ".uplugin", p.line, p.on ? "" : "switched off"});
    if (waits) for (auto& c : out.commands) c.condition = "only when something switches the plugin on";
    return out;
}

// A script for BuildGraph, which AutomationTool runs
static Extracted graph(const std::string& path, const XmlNode& root) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    std::string macro;  // the one that is being read
    auto walk = [&](auto&& self, const XmlNode& n, const std::string& when) -> void {
        const std::string l = lower(n.name);
        if (l == "macro") macro = n.attr("Name") ? tidy(n.attr("Name")->value) : "";
        std::string now = when;
        if (auto* a = n.attr("If"); a && !tidy(a->value).empty()) now += (now.empty() ? "" : " and ") + tidy(a->value);
        if (auto* name = n.attr("Name")) for (auto* from : {"Value", "DefaultValue"}) if (auto* v = l == "property" || l == "option" || l == "envvar" ? n.attr(from) : nullptr) out.vars.add(name->value, v->value, v->line);
        // <Property Name="x">several lines</Property>
        if (auto* name = n.attr("Name"); name && l == "property" && !n.attr("Value") && !tidy(n.text).empty()) out.vars.add(name->value, n.text, n.textLine ? n.textLine : n.line);
        // what an expression finds and what a function makes of a text. Nothing is worked out, a change in either is enough.
        if (l == "regex" || l == "stringop") if (auto *in = n.attr("Input"), *to = n.attr(l == "regex" ? "Capture" : "Output"); in && to) {
            std::string how = in->value;
            for (auto* part : {"Pattern", "Method", "Arguments"}) if (auto* a = n.attr(part)) how += (how.find(" with ") == std::string::npos ? " with " : " ") + a->value;
            for (size_t from = 0; from <= to->value.size();) {
                const size_t e = std::min(to->value.find(';', from), to->value.size());
                if (const std::string one = tidy(to->value.substr(from, e - from)); !one.empty()) out.vars.add(one, how, in->line);
                from = e + 1;
            }
        }
        // what a macro or a loop gets is one more value of that name
        if (auto* name = l == "expand" ? n.attr("Name") : nullptr) out.vars.add("target " + tidy(name->value), "Expand", name->line);
        if (l == "expand") for (auto& a : n.attrs) if (!a.value.empty() && lower(a.name) != "name" && lower(a.name) != "if") out.vars.add(a.name, a.value, a.line);
        if (l == "foreach") if (auto *name = n.attr("Name"), *all = n.attr("Values"); name && all) out.vars.add(name->value, all->value, all->line);
        static const std::set<std::string> runs{"spawn", "command", "commandlet", "msbuild", "cscompile", "python", "wget", "helm", "kubectl", "deploy"};
        Command c;
        c.kind = "BuildGraph " + n.name;
        c.line = n.line;
        c.condition = now;
        if (l == "include") {
            if (auto* a = n.attr("Script")) {
                c.text = c.decides = tidy(a->value);
                c.need = Command::Need::outside;
                out.links.push_back({c.text, a->line, now});
                std::string to = straight(c.text);
                std::string dir = path.substr(0, path.find_last_of('/') + 1);
                while (startsWith(to, "../") && !dir.empty()) { to = to.substr(3); dir.resize(dir.find_last_of('/', dir.size() - 2) == std::string::npos || dir.size() < 2 ? 0 : dir.find_last_of('/', dir.size() - 2) + 1); }
                if (to.find('$') == std::string::npos && fileType(to) != FileType::unreal && fileType(dir + to) != FileType::unreal) {
                    c.need = Command::Need::nothing;
                    c.notes.push_back("run as a script for BuildGraph, but its name is not one rsBuildRuns reads");
                }
            }
        } else if (runs.count(l) || startsWith(l, "docker") || startsWith(l, "git-") || (l != "macro" && l != "expand" && l != "stringop" && (n.attr("Exe") || n.attr("Arguments") || n.attr("Command")))) {
            for (auto& a : n.attrs) {
                const std::string k = lower(a.name);
                if (k == "if" || k == "logoutput" || k == "errorlevel" || k == "tag" || k == "workingdir") continue;
                // the program and its arguments speak for themselves
                const bool plain = k == "exe" || k == "arguments" || (l != "spawn" && k == "name");
                c.text += (c.text.empty() ? "" : " ") + (plain ? "" : a.name + "=") + tidy(a.value);
            }
            c.decides = c.text;
            if (auto* a = n.attr("WorkingDir")) { c.folder = tidy(a->value); c.folderLine = a->line; }
        } else if (auto* to = n.attr(l == "writetextfile" || l == "log" ? "File" : l == "copy" || l == "move" || l == "rename" ? "To" : l == "unzip" ? "ToDir" : "-"); to && (runsThere(to->value) || gitFolder(to->value) || to->value.find("$(") != std::string::npos)) {
            c.text = c.decides = tidy(to->value);
            if (!runsThere(to->value) && !gitFolder(to->value)) c.need = Command::Need::place;
            c.notes.push_back("not part of the build, but something else can run it from there");
        }
        c.target = macro;
        if (!c.text.empty()) out.commands.push_back(std::move(c));
        for (auto& k : n.kids) self(self, k, now);
        if (l == "macro") macro.clear();
    };
    walk(walk, root, "");
    return out;
}

// BuildConfiguration.xml, and the *_UPL.xml files that put code into the Gradle project for Android
Extracted extractUnrealXml(const std::string& path, const std::string& text) {
    Extracted out;
    const bool settings = endsWith(lower(path), "buildconfiguration.xml");
    // most files in a folder build have nothing to do with Unreal, and need not be valid
    if (!settings && text.find("<BuildGraph") == std::string::npos && (text.find("<root") == std::string::npos || lower(path.substr(path.find_last_of('/') + 1)).find("pl") == std::string::npos)) { out.other = true; return out; }
    const XmlResult x = parseXml(text);
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    const XmlNode* root = nullptr;
    for (auto& k : x.root.kids) if (k.is(settings ? "Configuration" : "root")) root = &k;
    if (!root) for (auto& k : x.root.kids) if (!settings && k.is("BuildGraph")) return graph(path, k);
    if (!root) { out.other = true; return out; }
    auto add = [&](const std::string& kind, const std::string& what, int line, const char* note) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        c.notes.push_back(note);
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    };
    if (settings) {
        for (auto& section : root->kids) for (auto& k : section.kids) {
            const std::string n = lower(k.name), v = lower(tidy(k.text));
            bool counts = v.find_first_of("/\\") != std::string::npos;
            for (auto* e : {"path", "exe", "executable", "command", "dir", "directory", "servername", "serveraddress"}) counts = counts || endsWith(n, e);
            if (counts) add("setting of UnrealBuildTool " + section.name + "/" + k.name, k.text, k.textLine ? k.textLine : k.line, "it names a program, a folder or another computer for the build");
        }
        return out;
    }
    // everything below one of these ends up in a file of Gradle
    auto all = [](auto&& self, const XmlNode& n) -> std::string {
        std::string s = n.text;
        for (auto& a : n.attrs) s += " " + a.value;
        for (auto& k : n.kids) s += "\n" + self(self, k);
        return s;
    };
    // <setString result="x" value="build.gradle"/> gives $S(x) its value, and others of these make one out of two
    std::map<std::string, std::string> given;
    std::set<std::string> made;
    auto names = [&](auto&& self, const XmlNode& n) -> void {
        if (startsWith(lower(n.name), "setstring")) if (auto* to = n.attr("result")) {
            auto* v = n.is("setString") ? n.attr("value") : nullptr;
            // two values are more than can be followed
            if (!v || v->value.find("$S(") != std::string::npos || !given.emplace(to->value, v->value).second) made.insert(to->value);
        }
        for (auto& k : n.kids) self(self, k);
    };
    names(names, *root);
    // The path with these in their place. open: is one left in the name of the file?
    auto filled = [&](std::string t, bool& open) {
        for (size_t p = 0; (p = t.find("$S(", p)) != std::string::npos; ++p) {
            const size_t e = t.find(')', p);
            if (e == std::string::npos) break;
            const std::string name = t.substr(p + 3, e - p - 3);
            const auto v = given.find(name);
            if (made.count(name)) open = open || t.find_first_of("/\\", e) == std::string::npos;
            else if (v != given.end()) t.replace(p, e + 1 - p, v->second);
        }
        return t;
    };
    auto walk = [&](auto&& self, const XmlNode& n) -> void {
        const std::string l = lower(n.name);
        if (endsWith(l, "gradleadditions") || l == "aarimports" || l == "gradleproperties" || l == "gradleparameters") { add("Gradle code in " + n.name, all(all, n), n.line, "Gradle runs it while the package for Android is made"); return; }
        if (l == "copyfile" || l == "copydir") if (auto *from = n.attr("src"), *to = n.attr("dst"); from && to) {
            bool open = false, any = false;
            const std::string t = straight(lower(filled(to->value, open))), f = lower(filled(from->value, any));
            if (open || t.find("gradlew") != std::string::npos || t.find("gradle-wrapper") != std::string::npos || endsWith(t, ".gradle") || endsWith(f, ".gradle") || endsWith(t, ".gradle.kts") ||
                endsWith(t, "gradle.properties") || endsWith(t, "local.properties") || t.find("/buildsrc") != std::string::npos || t.find("/init.d/") != std::string::npos || t.find(".git/hooks") != std::string::npos) add(n.name, from->value + " " + to->value, to->line, "Gradle runs it while the package for Android is made");
        }
        for (auto& k : n.kids) self(self, k);
    };
    walk(walk, *root);
    return out;
}
