// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <map>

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

// BuildConfiguration.xml, and the *_UPL.xml files that put code into the Gradle project for Android
Extracted extractUnrealXml(const std::string& path, const std::string& text) {
    Extracted out;
    const bool settings = endsWith(lower(path), "buildconfiguration.xml");
    const XmlResult x = parseXml(text);
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    const XmlNode* root = nullptr;
    for (auto& k : x.root.kids) if (k.is(settings ? "Configuration" : "root")) root = &k;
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
    auto walk = [&](auto&& self, const XmlNode& n) -> void {
        const std::string l = lower(n.name);
        if (endsWith(l, "gradleadditions") || l == "gradleproperties" || l == "gradleparameters") { add("Gradle code in " + n.name, all(all, n), n.line, "Gradle runs it while the package for Android is made"); return; }
        if (l == "copyfile" || l == "copydir") if (auto *from = n.attr("src"), *to = n.attr("dst"); from && to) {
            const std::string t = lower(to->value), f = lower(from->value);
            if (t.find("gradlew") != std::string::npos || t.find("gradle-wrapper") != std::string::npos || endsWith(t, ".gradle") || endsWith(f, ".gradle") || endsWith(t, ".gradle.kts") ||
                endsWith(t, "gradle.properties") || endsWith(t, "local.properties") || t.find("/buildsrc") != std::string::npos || t.find("/init.d/") != std::string::npos || t.find(".git/hooks") != std::string::npos) add(n.name, from->value + " " + to->value, to->line, "Gradle runs it while the package for Android is made");
        }
        for (auto& k : n.kids) self(self, k);
    };
    walk(walk, *root);
    return out;
}
