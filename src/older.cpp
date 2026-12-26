// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>

#include "command.hpp"
#include "text.hpp"
#include "xml.hpp"

// Project files that Visual Studio no longer writes, and those of other environments that keep build steps in XML.
// .vcproj and .vsprops of Visual Studio 2002 to 2008. A newer one still opens them and turns them into its own.
static void tools(const XmlNode& n, Extracted& out) {
    auto add = [&](const std::string& kind, const XmlNode::Attr& a) -> Command* {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(a.value);
        c.line = a.line;
        if (const size_t pad = longestPadding(a.value); pad >= 40) c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
        if (c.text.empty()) return nullptr;
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    };
    if (n.is("Tool")) if (auto* name = n.attr("Name")) {
        const std::string l = lower(name->value);
        auto* off = n.attr("ExcludedFromBuild");
        const std::string when = off && lower(off->value) == "true" ? "switched off" : "";
        if (l.find("event") != std::string::npos || l == "vccustombuildtool") { if (auto* a = n.attr("CommandLine")) if (Command* c = add(name->value, *a)) c->condition = when; }
        else if (l == "vcnmaketool") for (auto* which : {"BuildCommandLine", "ReBuildCommandLine", "CleanCommandLine"}) if (auto* a = n.attr(which)) add(name->value + std::string(" ") + which, *a);
        if (auto* a = n.attr("AdditionalOptions")) for (auto& o : loadingOptions(a->value, true)) if (Command* c = add("compiler option", *a)) c->text = c->decides = o;
    }
    // a file with build steps for a kind of source, which is not read
    if (n.is("ToolFile")) if (auto* a = n.attr("RelativePath")) add("file with custom build rules", *a);
    if (auto* a = n.attr("OutputDirectory"); a && (runsThere(a->value) || gitFolder(a->value))) add("folder for the product OutputDirectory", *a);
    if (n.is("UserMacro")) if (auto *name = n.attr("Name"), *v = n.attr("Value"); name && v) out.vars.add(name->value, v->value, v->line);
    if (auto* a = n.attr("InheritedPropertySheets")) {
        std::string list = a->value;
        for (size_t from = 0; from < list.size();) {
            const size_t e = std::min(list.find(';', from), list.size());
            std::string one = tidy(list.substr(from, e - from));
            from = e + 1;
            std::replace(one.begin(), one.end(), '\\', '/');
            // those that come with Visual Studio
            if (one.empty() || startsWith(lower(one), "$(vcinstalldir)")) continue;
            out.links.push_back({one, a->line});
            if (Command* c = add("property sheet", {"", one, a->line})) c->need = Command::Need::outside;
        }
    }
    for (auto& k : n.kids) tools(k, out);
}

// The project files of three environments for small devices: Eclipse with CDT, Keil and IAR
static void embedded(const XmlNode& n, Extracted& out) {
    auto add = [&](const std::string& kind, const std::string& what, int line) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        if (const size_t pad = longestPadding(what); pad >= 40) c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    };
    auto lineOf = [](const XmlNode& k) { return k.textLine ? k.textLine : k.line; };
    // Eclipse
    for (auto* step : {"prebuildStep", "postbuildStep"}) if (auto* a = n.attr(step)) add(step, a->value, a->line);
    if (n.is("tool") || n.is("builder")) if (auto* a = n.attr("command"); a && !tidy(a->value).empty()) {
        auto* with = n.attr(n.is("builder") ? "arguments" : "commandLinePattern");
        add("command of a " + n.name, a->value + (with && n.is("builder") ? " " + with->value : ""), a->line);
    }
    if (n.is("target")) {
        std::string all;
        int line = 0;
        for (auto* part : {"buildCommand", "buildArguments", "buildTarget"}) for (auto& k : n.kids) if (k.is(part) && !tidy(k.text).empty()) { all += (all.empty() ? "" : " ") + tidy(k.text); if (!line) line = lineOf(k); }
        add("buildCommand", all, line);
    }
    // Keil: <BeforeMake><RunUserProg1>1</RunUserProg1><UserProg1Name>x</UserProg1Name>
    if (n.is("BeforeCompile") || n.is("BeforeMake") || n.is("AfterMake")) for (auto* which : {"1", "2"}) {
        bool on = true;
        for (auto& k : n.kids) if (k.is(std::string("RunUserProg") + which)) on = tidy(k.text) != "0";
        for (auto& k : n.kids) if (k.is(std::string("UserProg") + which + "Name")) {
            const size_t before = out.commands.size();
            add(n.name, k.text, lineOf(k));
            if (!on && out.commands.size() > before) out.commands.back().condition = "switched off";
        }
    }
    // IAR
    for (auto* step : {"prebuild", "postbuild", "cmdline"}) if (n.is(step) && n.kids.empty()) add(n.name, n.text, lineOf(n));
    for (auto& k : n.kids) embedded(k, out);
}

Extracted extractOlder(const std::string& path, const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    if (endsWith(lower(path), ".vdproj")) {
        // "PreBuildEvent" = "8:command", where 8 is the kind of the value
        int line = 0;
        for (size_t from = 0; from < text.size();) {
            const size_t end = std::min(text.find('\n', from), text.size());
            const std::string l = tidy(text.substr(from, end - from));
            from = end + 1;
            ++line;
            for (auto* kind : {"PreBuildEvent", "PostBuildEvent"}) {
                const std::string head = std::string("\"") + kind + "\" = \"8:";
                if (!startsWith(l, head)) continue;
                std::string v;
                for (size_t i = head.size(); i < l.size() && l[i] != '"'; ++i) v += l[i] == '\\' && i + 1 < l.size() ? l[++i] : l[i];
                Command c;
                c.kind = kind;
                c.text = c.decides = tidy(v);
                c.line = line;
                if (!c.text.empty()) out.commands.push_back(std::move(c));
            }
        }
        return out;
    }
    const XmlResult x = parseXml(text);
    if (!endsWith(lower(path), ".vcproj") && !endsWith(lower(path), ".vsprops")) {
        out.vars = Vars();
        out.error = x.error;
        out.errorLine = x.errorLine;
        if (x.error.empty()) embedded(x.root, out);
        return out;
    }
    bool own = false;
    for (auto& k : x.root.kids) own = own || startsWith(lower(k.name), "visualstudio");
    if (!own && x.error.empty()) { out.other = true; return out; }
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    tools(x.root, out);
    return out;
}
