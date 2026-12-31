// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <utility>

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

// The project files of other environments: Eclipse with CDT, Keil, IAR, Embedded Studio, MPLAB X, NetBeans, Code::Blocks and CodeLite
struct Embedded {
    Extracted& out;
    size_t given = 0;
    std::string top = {};  // the outermost element, since two of them share the ending .project

    Command* add(const std::string& kind, const std::string& what, int line) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        if (const size_t pad = longestPadding(what); pad >= 40) c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
        if (c.text.empty()) return nullptr;
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    }
    static int lineOf(const XmlNode& k) { return k.textLine ? k.textLine : k.line; }
    void options(const std::string& text, int line) { for (auto& o : loadingOptions(text, true)) add("compiler option", o, line); }
    // the same for options that end up in a makefile or go through a shell
    void shellOptions(const std::string& text, int line) {
        options(text, line);
        // STM32CubeIDE keeps a whole list in one of them, "10 || Debug || true"
        const std::string t = tidy(text);
        const bool plain = !t.empty() && std::string("-;&|").find(t[0]) != std::string::npos;
        if (text.find('`') != std::string::npos || text.find("$(shell") != std::string::npos || (plain && shellInFlags(text))) add("command in an option", text, line);
    }
    // a project that a workspace names
    void project(std::string path, int line) {
        path = tidy(path);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (startsWith(path, "$WS_DIR$/")) path = path.substr(9);
        if (Command* c = add("project in a workspace", path, line)) c->need = Command::Need::outside;
        out.links.push_back({path, line, "", false, false, "", true});
    }
    static bool shellIn(const std::string& t) { return t.find_first_of(";&|`<>\n") != std::string::npos || t.find("$(") != std::string::npos; }

    void eclipse(const XmlNode& n) {
        for (auto* step : {"prebuildStep", "postbuildStep"}) if (auto* a = n.attr(step)) add(step, a->value, a->line);
        // make prints these with echo '...'
        for (auto* step : {"preannouncebuildStep", "postannouncebuildStep"}) if (auto* a = n.attr(step); a && (shellIn(a->value) || a->value.find('\'') != std::string::npos)) add(step, a->value, a->line);
        if (n.is("tool") || n.is("builder")) if (auto* a = n.attr("command"); a && !tidy(a->value).empty()) {
            auto* with = n.is("builder") ? n.attr("arguments") : nullptr;
            add("command of a " + n.name, a->value + (with ? " " + with->value : ""), a->line);
        }
        // ${COMMAND} ${FLAGS} ${OUTPUT_FLAG} ${OUTPUT_PREFIX}${OUTPUT} ${INPUTS}, with options in between
        if (auto* a = n.is("tool") ? n.attr("commandLinePattern") : nullptr) {
            bool more = shellIn(a->value);
            const auto all = words(a->value);
            for (auto& w : all) more = more || std::isalnum(static_cast<unsigned char>(w[0])) || w[0] == '/' || w[0] == '.';
            // a variable of the project in front of the compiler
            more = more || (!all.empty() && startsWith(all[0], "${") && !startsWith(lower(all[0]), "${command}"));
            if (more) add("command line of a tool", a->value, a->line);
            else options(a->value, a->line);
        }
        if (n.is("option") || n.is("listOptionValue")) if (auto* a = n.attr("value")) shellOptions(a->value, a->line);
        // it asks the compiler for its folders, mostly gcc -E -P -v -dD
        if (n.is("runAction")) if (auto* a = n.attr("command"); a && !tidy(a->value).empty()) {
            auto* with = n.attr("arguments");
            const std::string arguments = with ? with->value : "", program = lower(a->value);
            bool usual = false;
            for (auto* e : {"gcc", "g++", "cc", "c++", "clang", "clang++", "cpp", "}"}) usual = usual || endsWith(program, e) || endsWith(program, std::string(e) + ".exe");
            const bool shell = program == "sh" && startsWith(arguments, "-c '") && arguments.find(" -E -P -v ") < arguments.size() && arguments.find('/') > arguments.find(' ', 4);
            std::string rest = arguments;
            for (char& c : rest) if (c == '\'' && shell) c = ' ';
            if ((!usual && !shell) || (ownProgram(a->value) && a->value.find_first_of("/\\") != std::string::npos) || shellIn(rest)) add("program that asks for the folders of the compiler", a->value + " " + arguments, a->line);
        }
        if (n.is("stringMacro")) if (auto *name = n.attr("name"), *v = n.attr("value"); name && v) out.vars.add(name->value, v->value, v->line);
        for (auto* folder : {"artifactName", "buildPath"}) if (auto* a = n.attr(folder)) {
            std::string to = a->value;
            if (startsWith(to, "${HOME}") || startsWith(to, "${env_var:HOME}")) to = "~" + to.substr(to.find('}') + 1);
            if (runsThere(to) || gitFolder(to)) add(std::string("name of the product ") + folder, a->value, a->line);
        }
        if (n.is("target")) {
            std::string all;
            int line = 0;
            for (auto* part : {"buildCommand", "buildArguments", "buildTarget"}) for (auto& k : n.kids) if (k.is(part) && !tidy(k.text).empty()) { all += (all.empty() ? "" : " ") + tidy(k.text); if (!line) line = lineOf(k); }
            add("buildCommand", all, line);
        }
    }
    // <buildCommand><name/><arguments><dictionary><key/><value/></dictionary></arguments></buildCommand> in .project
    void builder(const XmlNode& n) {
        std::string name, command, arguments, launch;
        int line = n.line;
        auto walk = [&](auto&& self, const XmlNode& at) -> void {
            for (size_t i = 0; i < at.kids.size(); ++i) {
                const XmlNode& k = at.kids[i];
                if (k.is("name")) name = tidy(k.text);
                if (k.is("key") && i + 1 < at.kids.size()) {
                    const std::string key = tidy(k.text), v = tidy(at.kids[i + 1].text);
                    if (key == "LaunchConfigHandle") { launch = v; line = lineOf(at.kids[i + 1]); }
                    if (endsWith(key, ".buildCommand")) { command = v; line = lineOf(at.kids[i + 1]); }
                    if (endsWith(key, ".buildArguments")) arguments = v;
                }
                self(self, k);
            }
        };
        walk(walk, n);
        if (!launch.empty()) add("builder that starts a program", launch, line);
        if (!command.empty() && (command != "make" || !arguments.empty())) add("command of a builder", command + " " + arguments, line);
    }
    // .externalToolBuilders/x.launch
    void launch(const XmlNode& root) {
        std::string program, arguments, folder;
        int line = 0, folderLine = 0;
        bool on = true;
        auto walk = [&](auto&& self, const XmlNode& n) -> void {
            if (auto *key = n.attr("key"), *v = n.attr("value"); key && v) {
                if (endsWith(key->value, ".ATTR_LOCATION")) { program = v->value; line = v->line; }
                else if (endsWith(key->value, ".ATTR_TOOL_ARGUMENTS")) arguments = v->value;
                else if (endsWith(key->value, ".ATTR_WORKING_DIRECTORY")) { folder = tidy(v->value); folderLine = v->line; }
                else if (endsWith(key->value, ".ATTR_BUILDER_ENABLED")) on = lower(v->value) != "false";
            }
            for (auto& k : n.kids) self(self, k);
        };
        walk(walk, root);
        if (Command* c = program.empty() ? nullptr : add("program of a builder", program + " " + arguments, line)) {
            c->folder = folder;
            c->folderLine = folderLine;
            if (!on) c->condition = "switched off";
        }
    }
    // <BeforeMake><RunUserProg1>1</RunUserProg1><UserProg1Name>x</UserProg1Name>
    void keil(const XmlNode& n) {
        if (n.is("BeforeCompile") || n.is("BeforeMake") || n.is("AfterMake")) for (auto* which : {"1", "2"}) {
            bool on = true;
            for (auto& k : n.kids) if (k.is(std::string("RunUserProg") + which)) on = tidy(k.text) != "0";
            for (auto& k : n.kids) if (k.is(std::string("UserProg") + which + "Name"))
                if (Command* c = add(n.name, k.text, lineOf(k)); c && !on) c->condition = "switched off";
        }
        if (n.is("MiscControls") || n.is("Misc")) options(n.text, lineOf(n));
        if (n.is("PathAndName")) project(n.text, lineOf(n));
        // a library in the folder of Keil talks to the board, unless the project names another one
        for (auto* dll : {"SimDllName", "SimDlgDll", "TargetDllName", "TargetDlgDll", "Driver", "Flash2", "pMon", "sDll", "sDlgDll", "tDll", "tDlgDll"}) if (n.is(dll) && n.kids.empty())
            if (const std::string t = tidy(n.text); t.find("..") != std::string::npos || (!t.empty() && (t[0] == '\\' || t[0] == '/' || t[0] == '$' || t[0] == '.')) || t.find(':') == 1) add("library that Keil loads, " + n.name, t, lineOf(n));
        // <Flash3>"program" ("arguments")</Flash3>, which starts when UseExternalTool is on
        if (n.is("Utilities")) {
            bool on = true;
            for (auto& k : n.kids) if (k.is("Flash1")) for (auto& u : k.kids) if (u.is("UseExternalTool")) on = tidy(u.text) != "0";
            for (auto& k : n.kids) if (k.is("Flash3")) if (std::string t = tidy(k.text); t.find_first_not_of("\"() ") != std::string::npos)
                if (Command* c = add("program that writes to the board", t, lineOf(k)); c && !on) c->condition = "switched off";
        }
    }
    void iar(const XmlNode& n) {
        for (auto* step : {"prebuild", "postbuild", "cmdline"}) if (n.is(step) && n.kids.empty()) add(n.name, n.text, lineOf(n));
        if (n.is("project")) for (auto& k : n.kids) if (k.is("path")) project(k.text, lineOf(k));
        // a library for the debugger. Those of IAR lie in its own folder.
        if (n.is("plugin")) for (auto& k : n.kids) if (const std::string t = tidy(k.text); k.is("file") && !t.empty() && ((!startsWith(t, "$TOOLKIT_DIR$") && !startsWith(t, "$EW_DIR$")) || t.find("..") != std::string::npos)) add("library that the debugger of IAR loads", t, lineOf(k));
        if (n.is("variable")) for (auto& name : n.kids) if (name.is("name")) for (auto& v : n.kids) if (v.is("value")) {
            if (++given > 100000) { out.cut = "it has more than 100,000 values for its variables"; return; }
            out.vars.add(tidy(name.text), v.text, lineOf(v));
        }
    }
    // <configuration Name="Common" pre_build_command="x" macros="A=b;C=d"/>
    void studio(const XmlNode& n) {
        for (auto& a : n.attrs) {
            const std::string l = lower(a.name);
            if (endsWith(l, "_command") && !startsWith(l, "debug") && !startsWith(l, "target")) add(a.name, a.value, a.line);
            else if (endsWith(l, "_options")) options(a.value, a.line);
            else if (l == "macros") for (size_t from = 0; from < a.value.size();) {
                const size_t e = std::min(a.value.find(';', from), a.value.size()), eq = a.value.find('=', from);
                if (eq < e) out.vars.add(tidy(a.value.substr(from, eq - from)), a.value.substr(eq + 1, e - eq - 1), a.line);
                from = e + 1;
            }
        }
    }
    // Whatever stands in the project ends up in a makefile, the names of its folders and files as well
    void inMakefile(const XmlNode& n) {
        auto look = [&](const std::string& t, int line) {
            if (t.find("$(shell") == std::string::npos) return;
            const std::string text = tidy(t);
            if (std::none_of(out.commands.begin(), out.commands.end(), [&](const Command& c) { return c.line == line && c.text.find(text) != std::string::npos; })) add("command in a name", t, line);
        };
        for (auto& a : n.attrs) look(a.value, a.line);
        look(n.text, lineOf(n));
    }
    void netbeans(const XmlNode& n) {
        if (n.is("commandLine") || n.is("linkerOptionItem")) shellOptions(n.text, lineOf(n));
        // <property key="appendMe" value="-x"/>
        if (n.is("property")) if (auto* a = n.attr("value"); a) shellOptions(a->value, a->line);
        for (auto& k : n.kids) for (auto* step : {"makeCustomizationPreStep", "makeCustomizationPostStep", "buildCommand", "cleanCommand", "preBuildCommand", "customToolCommandline"}) if (k.is(step)) {
            Command* c = add(step, k.text, lineOf(k));
            for (auto& on : n.kids) if (c && on.is(std::string(step) + "Enabled") && lower(tidy(on.text)) == "false") c->condition = "switched off";
        }
    }
    static bool usualMake(const std::string& command) {
        std::string t = tidy(command);
        for (auto* nothing : {"> $(CMD_NULL)", ">$(CMD_NULL)"}) if (endsWith(t, nothing)) t.resize(t.size() - std::string(nothing).size());
        const auto all = words(t);
        if (all.empty()) return true;
        for (size_t i = 0; i < all.size(); ++i) {
            const std::string& w = all[i];
            if (i ? w != "-f" && w != "-q" && w != "-s" && w != "-k" && w != "$makefile" && !startsWith(w, "-j") && w != "$file" && !endsWith(w, "$target") && w != "clean" && w != "all" : w != "$make") return false;
        }
        return !shellIn(t);
    }
    std::string makefile = {};
    void codeblocks(const XmlNode& n) {
        if (n.is("Project")) for (auto& k : n.kids) if (auto* a = k.is("Option") ? k.attr("makefile") : nullptr) makefile = a->value;
        if (n.is("Project")) if (auto* a = n.attr("filename")) project(a->value, a->line);
        if (n.is("Add")) for (auto* a : {n.attr("before"), n.attr("after")}) if (a) add("ExtraCommands " + a->name, a->value, a->line);
        // $make -f $makefile $target is what everybody has
        if (n.is("Option")) if (auto* a = n.attr("makefile_is_custom"); a && tidy(a->value) != "0") add("makefile of the project", makefile.empty() ? "Makefile" : makefile, a->line);
        // what gdb gets before and after it has a connection, and what a shell gets
        for (auto& a : n.attrs) if (startsWith(a.name, "additional_shell_cmds")) add("command around the debugger, " + a.name, a.value, a.line);
            else if (startsWith(a.name, "additional_cmds")) for (size_t from = 0; from < a.value.size();) {
                const size_t e = std::min(a.value.find('\n', from), a.value.size());
                if (debuggerStarts(a.value.substr(from, e - from))) add("command for the debugger, " + a.name, a.value.substr(from, e - from), a.line);
                from = e + 1;
            }
        if (n.is("Add")) if (auto* a = n.attr("option")) {
            options(a->value, a->line);
            // it runs what stands there to get more options, `wx-config --cflags`
            if (a->value.find('`') != std::string::npos || a->value.find("$(shell") != std::string::npos) add("command in an option", a->value, a->line);
        }
        if (n.is("Add")) for (auto* a : {n.attr("directory"), n.attr("library")}) if (a && (a->value.find('`') != std::string::npos || a->value.find("$(shell") != std::string::npos)) add("command in the " + lower(a->name) + " of an option", a->value, a->line);
        if (n.is("Variable")) if (auto *name = n.attr("name"), *v = n.attr("value"); name && v) out.vars.add(name->value, v->value, v->line);
        if (n.is("MakeCommands")) for (auto& k : n.kids) if (auto* a = k.attr("command"); a && !usualMake(a->value)) add("MakeCommands " + k.name, a->value, a->line);
        if (n.is("Option")) if (auto* a = n.attr("buildCommand")) add("buildCommand", a->value, a->line);
        if (n.is("Option")) if (auto* a = n.attr("output"); a && (runsThere(a->value) || gitFolder(a->value))) add("name of the product output", a->value, a->line);
        if (n.is("Script")) if (auto* a = n.attr("file")) add("script of the project", a->value, a->line);
    }
    // name and value of each line
    static std::vector<std::pair<std::string, std::string>> lines(const std::string& text) {
        std::vector<std::pair<std::string, std::string>> out;
        for (size_t from = 0; from < text.size();) {
            const size_t e = std::min(text.find_first_of("\r\n", from), text.size()), eq = std::min(text.find('=', from), e);
            if (const std::string name = tidy(text.substr(from, eq - from)); !name.empty()) out.emplace_back(name, eq < e ? tidy(text.substr(eq + 1, e - eq - 1)) : "");
            from = e + 1;
        }
        return out;
    }
    void codelite(const XmlNode& n, bool on) {
        auto step = [&](const std::string& kind, const XmlNode& k) { if (Command* c = add(kind, k.text, lineOf(k)); c && !on) c->condition = "switched off"; };
        if (auto* a = n.attr("Enabled")) on = on && lower(a->value) != "no";
        if (n.is("Command")) step("Command", n);
        // commands under a name of their own
        else if (n.is("CustomBuild")) { for (auto& k : n.kids) if (k.is("Target")) { if (Command* c = add("Target of a build of its own", k.text, lineOf(k)); c && !on) c->condition = "switched off"; } }
        // PATH=x, one in a line
        else if (n.is("Environment")) { for (auto& [name, v] : lines(n.text)) if (environmentSetting(name, v)) add("environment of the build, " + name, v, lineOf(n)); }
        else if (n.is("PostConnectCommands") || n.is("StartupCommands")) { for (auto& [name, v] : lines(n.text)) if (const std::string whole = v.empty() ? name : name + "=" + v; debuggerStarts(whole)) add("command for the debugger in " + n.name, whole, lineOf(n)); }
        else if (n.is("CustomPreBuild") || n.is("CustomPostBuild") || (endsWith(n.name, "Command") && n.kids.empty())) step(n.name, n);
        if (auto* a = n.attr("Options")) { std::string all = a->value; std::replace(all.begin(), all.end(), ';', ' '); shellOptions(all, a->line); }
        // <IncludePath Value="x"/>, <Library Value="x"/> and the like
        if (auto* a = n.attr("Value"); a && a->value.find('`') != std::string::npos) add("command in an option", a->value, a->line);
        inMakefile(n);
        if (auto* a = n.attr("DebuggerPath"); a && ownProgram(a->value)) add("program of the debugger", a->value, a->line);
        for (auto& k : n.kids) codelite(k, on);
    }
    void walk(const XmlNode& n) {
        eclipse(n);
        keil(n);
        iar(n);
        if (top == "solution") studio(n);
        else if (top == "configurationDescriptor") netbeans(n);
        else if (startsWith(top, "CodeBlocks")) codeblocks(n);
        if (top == "configurationDescriptor" || top == "cproject") inMakefile(n);
        for (auto& k : n.kids) walk(k);
    }
    void read(const XmlNode& root) {
        for (auto& k : root.kids) if (!k.name.empty()) top = k.name;
        if (top == "projectDescription") {
            auto find = [&](auto&& self, const XmlNode& n) -> void { if (n.is("buildCommand")) builder(n); else for (auto& k : n.kids) self(self, k); };
            find(find, root);
        } else if (top == "launchConfiguration") launch(root);
        else if (top == "CodeLite_Project" || top == "CodeLite_Workspace") {
            for (auto& k : root.kids) for (auto& p : k.kids) if (auto* a = p.is("Project") ? p.attr("Path") : nullptr) project(a->value, a->line);
            codelite(root, true);
        }
        else walk(root);
    }
};

// The names and values of a .properties file, the way Java reads it: "a=b", "a:b", "a b", \ at the end of a line and \u0041
static void preferences(const std::string& text, Extracted& out) {
    int line = 1;
    size_t i = 0;
    auto blank = [&](char c) { return c == ' ' || c == '\t' || c == '\f'; };
    auto end = [&](char c) { return c == '\n' || c == '\r'; };
    auto skip = [&] {
        // the end of a line, which can have two letters
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
        ++i;
        ++line;
    };
    while (i < text.size()) {
        while (i < text.size() && (blank(text[i]) || end(text[i]))) { if (end(text[i])) skip(); else ++i; }
        if (i >= text.size()) break;
        if (text[i] == '#' || text[i] == '!') { while (i < text.size() && !end(text[i])) ++i; continue; }
        const int first = line;
        std::string part[2];
        int which = 0;
        while (i < text.size() && !end(text[i])) {
            char c = text[i];
            if (c == '\\') {
                if (++i >= text.size()) break;
                if (end(text[i])) { skip(); while (i < text.size() && blank(text[i])) ++i; continue; }
                c = text[i++];
                if (c == 'u') {
                    unsigned long u = 0;
                    size_t k = 0;
                    for (; k < 4 && i < text.size() && std::isxdigit(static_cast<unsigned char>(text[i])); ++k, ++i) u = u * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(text[i])) ? text[i] - '0' : std::tolower(static_cast<unsigned char>(text[i])) - 'a' + 10);
                    appendUtf8(part[which], u);
                } else part[which] += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
                continue;
            }
            if (!which && (c == '=' || c == ':' || blank(c))) {
                which = 1;
                while (i < text.size() && blank(text[i])) ++i;
                if (i < text.size() && (text[i] == '=' || text[i] == ':')) ++i;
                while (i < text.size() && blank(text[i])) ++i;
                continue;
            }
            part[which] += c;
            ++i;
        }
        // environment/project/<configuration>/PATH/value=x
        if (!startsWith(part[0], "environment/") || !endsWith(part[0], "/value")) continue;
        const std::string way = part[0].substr(0, part[0].size() - 6), name = way.substr(way.rfind('/') + 1);
        if (!environmentSetting(name, part[1])) continue;
        Command c;
        c.kind = "environment of the build, " + name;
        c.text = c.decides = tidy(part[1]);
        c.line = first;
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    }
}

// Macros for the debugger of IAR. __system1("x") and its relatives start a program, and another file can have more of them.
static void macros(const std::string& text, Extracted& out) {
    int line = 1;
    auto comment = [&](size_t& i) {
        if (i + 1 >= text.size() || text[i] != '/' || (text[i + 1] != '/' && text[i + 1] != '*')) return false;
        const bool block = text[i + 1] == '*';
        const size_t e = block ? text.find("*/", i + 2) : text.find('\n', i);
        for (const size_t to = e == std::string::npos ? text.size() : block ? e + 2 : e; i < to; ++i) line += text[i] == '\n';
        return true;
    };
    auto quoted = [&](size_t& i, std::string* to) {
        const size_t from = i;
        for (++i; i < text.size() && text[i] != '"' && text[i] != '\n'; ++i) if (text[i] == '\\' && i + 1 < text.size()) ++i;
        i = std::min(i + 1, text.size());
        if (to) *to += text.substr(from, i - from);
    };
    for (size_t i = 0; i < text.size();) {
        if (comment(i)) continue;
        if (text[i] == '"') { quoted(i, nullptr); continue; }
        if (!std::isalpha(static_cast<unsigned char>(text[i])) && text[i] != '_') { line += text[i++] == '\n'; continue; }
        const size_t from = i;
        while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_')) ++i;
        const std::string name = text.substr(from, i - from);
        if (name != "__system1" && name != "__system2" && name != "__system3" && name != "__registerMacroFile" && name != "__openFile") continue;
        Command c;
        c.line = line;
        std::string all;
        int depth = 0;
        while (i < text.size()) {
            if (comment(i)) continue;
            if (text[i] == '"') { quoted(i, &all); continue; }
            if (!depth && text[i] != '(' && !std::isspace(static_cast<unsigned char>(text[i]))) break;
            depth += text[i] == '(' ? 1 : text[i] == ')' ? -1 : 0;
            line += text[i] == '\n';
            all += text[i] == '\n' ? ' ' : text[i];
            ++i;
            if (!depth && all.back() == ')') break;
        }
        // a file only counts where something else runs it
        if (const auto file = words(all.substr(std::min(all.find('"'), all.size()))); name == "__openFile" && (file.empty() || !runsThere(file[0]))) continue;
        c.kind = "macro for the debugger of IAR";
        c.text = c.decides = name + tidy(all);
        c.notes.push_back("it runs when somebody starts the debugger");
        if (!tidy(all).empty()) out.commands.push_back(std::move(c));
    }
}

// .settings/language.settings.xml: what Eclipse starts to ask a compiler for its folders, as soon as the project is open
static void detectors(const XmlNode& n, Extracted& out) {
    if (n.is("provider")) if (auto *a = n.attr("parameter"), *by = n.attr("class"); a && by && by->value.find("Detector") != std::string::npos) {
        std::string rest = a->value;
        for (auto* usual : {"${COMMAND}", "${FLAGS}", "\"${INPUTS}\"", "${INPUTS}"}) if (const size_t p = rest.find(usual); p != std::string::npos) rest.erase(p, std::string(usual).size());
        bool plain = startsWith(tidy(a->value), "${COMMAND}") && rest.find_first_of(";&|`<>$\n") == std::string::npos;
        for (auto& w : words(rest)) plain = plain && startsWith(w, "-");
        if (!plain || !loadingOptions(rest, true).empty()) {
            Command c;
            c.kind = "program that asks for the folders of the compiler";
            c.text = c.decides = tidy(a->value);
            c.line = a->line;
            if (!c.text.empty()) out.commands.push_back(std::move(c));
        }
    }
    for (auto& k : n.kids) detectors(k, out);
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
                const std::string name = std::string("\"") + kind + "\"";
                if (!startsWith(l, name)) continue;
                const size_t head = l.find_first_not_of(" =", name.size());
                if (head == std::string::npos || l.compare(head, 3, "\"8:") != 0) continue;
                std::string v;
                for (size_t i = head + 3; i < l.size() && l[i] != '"'; ++i) v += l[i] == '\\' && i + 1 < l.size() ? l[++i] : l[i];
                Command c;
                c.kind = kind;
                c.text = c.decides = tidy(v);
                c.line = line;
                if (!c.text.empty()) out.commands.push_back(std::move(c));
            }
        }
        return out;
    }
    if (endsWith(lower(path), ".prefs")) { preferences(text, out); return out; }
    if (endsWith(lower(path), ".mac")) {
        out.other = text.find("__system") == std::string::npos && text.find("__registerMacroFile") == std::string::npos && text.find("__openFile") == std::string::npos;
        if (!out.other) macros(text, out);
        return out;
    }
    const XmlResult x = parseXml(text);
    if (!endsWith(lower(path), ".vcproj") && !endsWith(lower(path), ".vsprops")) {
        const std::string l = lower(path);
        out.vars = endsWith(l, ".ewp") || endsWith(l, ".ewd") || endsWith(l, ".custom_argvars") ? Vars(Vars::Style::iar) : endsWith(l, ".emproject") || endsWith(l, ".hzp") ? Vars(Vars::Style::msbuild) : endsWith(l, ".cbp") ? Vars(Vars::Style::xcode) : Vars();
        out.error = x.error;
        out.errorLine = x.errorLine;
        // other programs have a .workspace as well, and most of them are no XML
        if (endsWith(l, ".workspace")) {
            bool own = false;
            for (auto& k : x.root.kids) own = own || startsWith(k.name, "CodeLite_Workspace") || startsWith(k.name, "CodeBlocks_workspace");
            if (!own && text.find("CodeLite_Workspace") == std::string::npos && text.find("CodeBlocks_workspace") == std::string::npos) { out = {}; out.other = true; return out; }
        }
        if (x.error.empty()) { if (endsWith(l, "language.settings.xml")) detectors(x.root, out); else Embedded{out}.read(x.root); }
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
