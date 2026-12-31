// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <string_view>
#include <map>
#include <set>

#include "command.hpp"
#include "json.hpp"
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
        while (l.size() > 1 && l[0] == '@' && l[1] != '(') l.erase(0, 1);
        if (l.empty()) continue;
        out += l[0] == '"' ? l.substr(0, l.find('"', 1)) : l.substr(0, l.find(' '));
        out += '\n';
    }
    return out;
}

// In lower case, like the names of properties below
bool event(const std::string& l) {
    return l == "prebuildevent" || l == "prelinkevent" || l == "postbuildevent" || ((startsWith(l, "nmake") || startsWith(l, "remote")) && endsWith(l, "commandline"));
}
// Does a path that starts in the folder of MSBuild or Visual Studio go up out of it?
bool leavesTools(const std::string& path) {
    const std::string l = lower(path);
    if (!startsWith(l, "$(vctargetspath") && !startsWith(l, "$(msbuildextensionspath") && !startsWith(l, "$(msbuildtoolspath") && !startsWith(l, "$(msbuildbinpath")) return false;
    int depth = 0;
    for (size_t from = std::min(l.find(')'), l.size() - 1) + 1; from < l.size();) {
        const size_t e = std::min(l.find_first_of("/\\", from), l.size());
        const std::string one = l.substr(from, e - from);
        from = e + 1;
        depth += one == ".." ? -1 : one.empty() || one == "." ? 0 : 1;
        if (depth < 0) return true;
    }
    return false;
}
// 'x.targets' in $([MSBuild]::GetPathOfFileAbove('x.targets', '..')), or the path as it is
std::string fileIn(const std::string& path) {
    if (path.find("$([") == std::string::npos) return path;
    std::string found;
    for (size_t i = 0; i < path.size();) {
        const size_t e = std::min(path.find_first_of("(),'\" `", i), path.size());
        const std::string w = path.substr(i, e - i);
        const size_t dot = w.rfind('.');
        if (dot != std::string::npos && dot + 1 < w.size() && std::isalpha(static_cast<unsigned char>(w[dot + 1])) && w.find("::") == std::string::npos && w[0] != '[' && w[0] != ']' && w[0] != '.' && !(e < path.size() && path[e] == '(')) found = w;
        i = e + 1;
    }
    return found.empty() ? path : found;
}
class Project {
public:
    explicit Project(Extracted& o) : out(o) {}

    void read(const XmlNode& root) {
        for (auto& k : root.kids) if (auto* s = k.attr("Sdk")) script = script || lower(s->value).find("javascript.sdk") != std::string::npos;
        properties(root, true);
        walk(root, nullptr, false, "");
        items(root);
        // <PackageReference Include="@(Mine)"/>
        for (size_t i = 0; i < out.packages.size(); ++i) if (const auto* of = itemName(out.packages[i].name).empty() ? nullptr : out.vars.find(itemName(out.packages[i].name)))
            for (auto& v : *of) for (size_t from = 0; from <= v.text.size();) {
                if (out.packages.size() > 100000) { out.cut = "its item lists stand for more than 100,000 packages"; break; }
                const size_t e = std::min(v.text.find(';', from), v.text.size());
                Package one = out.packages[i];
                one.adds = true;
                one.name = tidy(v.text.substr(from, e - from));
                one.line = v.line;
                if (!one.name.empty() && itemName(one.name).empty()) out.packages.push_back(std::move(one));
                from = e + 1;
                out.packages[i].adds = false;
            }
        out.packages.erase(std::remove_if(out.packages.begin(), out.packages.end(), [&](const Package& p) { const std::string l = itemName(p.name); return !p.adds && !l.empty() && out.vars.find(l); }), out.packages.end());
        sources(root);
        // Visual Studio can switch an event off and keep its text
        for (auto& c : out.commands)
            if (auto* use = out.vars.find(c.kind + "UseInBuild"))
                for (auto& v : *use) c.condition += (c.condition.empty() ? "" : " and ") + v.name + " " + lower(v.text);
    }

private:
    // Sources in a nuget.config, with the packages that have to come from each of them
    void sources(const XmlNode& root) {
        for (auto& k : root.kids) if (k.is("configuration")) sources(k);
        std::map<std::string, std::string> only;
        for (auto& map : root.kids) if (map.is("packageSourceMapping")) for (auto& s : map.kids) if (auto* key = s.attr("key"))
            for (auto& p : s.kids) if (auto* a = p.attr("pattern")) only[lower(key->value)] += " " + a->value;
        std::set<std::string> off;
        for (auto& list : root.kids) if (list.is("disabledPackageSources")) for (auto& s : list.kids) if (auto* key = s.attr("key")) off.insert(lower(key->value));
        for (auto& list : root.kids) if (list.is("packageSources")) for (auto& s : list.kids) {
            auto *key = s.attr("key"), *a = s.is("add") ? s.attr("value") : nullptr;
            if (!a) continue;
            const auto of = only.find(key ? lower(key->value) : "");
            std::string open;
            for (auto [name, text] : {std::pair{"disableTLSCertificateValidation", " without a check of its certificate"}, {"allowInsecureConnections", " without encryption"}})
                if (auto* v = s.attr(name); v && lower(tidy(v->value)) == "true" && (name[0] == 'd' || startsWith(lower(a->value), "http:"))) open += text;
            const std::string url = lower(tidy(a->value));
            if (open.empty() && startsWith(url, "https://api.nuget.org/v3/") && url.find("..") == std::string::npos && url.find_first_of("?#%\\") == std::string::npos) continue;
            Command* source = add("package source", a->value + open + (only.empty() ? "" : " for" + (of == only.end() ? " no package" : of->second)), a->line, Command::Class::download);
            if (source && key && off.count(lower(key->value))) source->condition = "only without its line in disabledPackageSources";
        }
    }
    // <author> and <repository> of trustedSigners
    void signers(const XmlNode& n) {
        for (auto& k : n.kids) {
            // without <owners> it is everybody who has a package there
            std::string owners;
            for (auto& c : k.kids) if (c.is("owners")) owners += ", for packages of " + tidy(c.text);
            for (auto& c : k.kids) if (auto* a = c.is("certificate") ? c.attr("fingerprint") : nullptr)
                if (Command* s = add("signature that is trusted", a->value + (k.attr("name") ? " of " + k.attr("name")->value : "") + owners, a->line)) s->notes.push_back("packages that are signed with it are taken");
        }
    }
    // sure: nothing around it is a condition
    // running: in a target, so it is set after all that stands outside of them
    void properties(const XmlNode& n, bool sure, bool running = false) {
        auto always = [](const XmlNode& k) { const auto* a = k.attr("Condition"); return !a || tidy(a->value).empty(); };
        sure = sure && always(n) && !n.is("Target") && !n.is("Choose");
        if (n.is("PropertyGroup"))
            for (auto& k : n.kids) {
                if (k.kids.empty() && !tidy(k.text).empty()) if (const auto list = itemName(tidy(k.text)); !list.empty()) lists.insert(lower(list));
                if (k.kids.empty()) {
                    out.vars.sure(sure && always(k));
                    out.vars.running(running);
                    out.vars.add(k.name, k.text, k.textLine ? k.textLine : k.line);
                    out.vars.sure(false);
                    out.vars.running(false);
                }
                // BeforeClCompileTargets and the like are such lists for a C++ project
                if (endsWith(lower(k.name), "dependson")) out.targets.push_back({"", k.name.substr(0, k.name.size() - 9), k.text, ""});
                if (endsWith(lower(k.name), "dependson") || (endsWith(lower(k.name), "targets") && k.text.find_first_of("/\\.") == std::string::npos)) use(k.text, k.name, k.textLine ? k.textLine : k.line);
            }
        running = running || n.is("Target");
        for (auto& k : n.kids) properties(k, sure, running);
    }
    // Item lists that a command can start with, here or in another file. The long lists of sources are only kept when this file starts with them.
    void items(const XmlNode& n) {
        static const std::set<std::string> usual{"compile", "content", "none", "embeddedresource", "packagereference", "packageversion", "projectreference", "reference", "using", "folder", "clcompile", "clinclude",
            "resourcecompile", "image", "text", "natvis", "filter", "page", "resource", "projectconfiguration", "midl", "masm", "globalpackagereference", "assemblyattribute", "internalsvisibleto", "additionalfiles", "applicationdefinition", "link", "lib"}, own{"include", "remove", "update", "exclude", "condition"};
        if (anyOf(n, {"ItemGroup", "ItemDefinitionGroup"}))
            for (auto& k : n.kids) if (const std::string list = "@(" + k.name + ")"; lists.count(lower(list)) || !usual.count(lower(k.name))) {
                if (!usual.count(lower(k.name))) {
                    for (auto& a : k.attrs) if (!own.count(lower(a.name))) out.vars.add("%(*." + a.name + ")", a.value, a.line);
                    for (auto& m : k.kids) out.vars.add("%(*." + m.name + ")", m.text, lineOf(m));
                }
                if (auto* a = k.attr("Include")) out.vars.add(list, a->value, a->line);
                // %(Name.Tool) reads what else is written there
                for (auto& a : k.attrs) out.vars.add("%(" + k.name + "." + a.name + ")", a.value, a.line);
                for (auto& m : k.kids) out.vars.add("%(" + k.name + "." + m.name + ")", m.text, lineOf(m));
            }
        for (auto& k : n.kids) items(k);
    }

    // What a target gives back is kept under a name that no property has
    static std::string returned(const std::string& target) {
        std::string t = "what-comes-out-of-" + target;
        for (char& c : t) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') c = '-';
        return t;
    }
    // Somebody names these targets. Kept as a variable, so that a change is found like any other.
    void use(const std::string& list, const std::string& by, int line) {
        std::string t = list;
        std::replace(t.begin(), t.end(), ';', ' ');
        for (auto& w : words(t)) if (w.find('$') == std::string::npos) out.vars.add("target " + w, by, line);
    }

    Command* add(const std::string& kind, const std::string& raw, int line, Command::Class cls = Command::Class::run) {
        Command c;
        c.text = tidy(raw);
        if (c.text.empty()) return nullptr;
        if (const std::string items = itemName(c.text); !items.empty() && items[0] == c.text[0]) lists.insert(lower(items));
        c.kind = kind;
        c.line = line;
        c.cls = cls;
        if (out.room(condition.size() + target.size())) {
            c.condition = condition;
            c.target = target;
            c.within = within;
        }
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
        for (auto& list : out.vars.names(c->text)) if (list[0] == '@') lists.insert(lower(list));
    }
    void tool(const std::string& kind, const std::string& raw, int line) {
        if (Command* c = add(kind, raw, line)) c->decides = c->text;
    }
    // A path that only counts when it leaves the repository
    void path(const std::string& kind, const std::string& raw, int line) {
        if (Command* c = add(kind, raw, line)) { c->need = Command::Need::outside; c->decides = c->text; }
    }
    // Targets that somebody asks for in another project
    void asked(const std::string& projects, const std::string& targets, int line) {
        for (size_t from = 0; from <= projects.size();) {
            const size_t e = std::min(projects.find(';', from), projects.size());
            if (const std::string one = tidy(projects.substr(from, e - from)); !one.empty()) out.links.push_back({one, line, condition, false, false, tidy(targets), true});
            from = e + 1;
        }
    }
    static int lineOf(const XmlNode& n) { return n.textLine ? n.textLine : n.line; }

    // Written as an attribute or as an element of its own
    static std::string more(const XmlNode& n, const char* name) {
        if (auto* a = n.attr(name)) return a->value;
        for (auto& k : n.kids) if (k.is(name)) return k.text;
        return "";
    }
    // KnownILCompilerPack and its relatives: packages with parts of the SDK, some of them programs the build starts
    void pack(const XmlNode& n) {
        std::string version;
        std::vector<std::pair<std::string, int>> names;
        auto one = [&](const std::string& name, const std::string& value, int line) {
            const std::string l = lower(name);
            if (endsWith(l, "packnamepattern") || endsWith(l, "packnamepatterns") || l == "targetingpackname") names.emplace_back(tidy(value), line);
            else if (endsWith(l, "packversion")) version = tidy(value);
        };
        for (auto& a : n.attrs) one(a.name, a.value, a.line);
        for (auto& k : n.kids) one(k.name, k.text, lineOf(k));
        for (auto& [name, line] : names) if (!name.empty() && !startsWith(lower(name), "microsoft.") && !startsWith(lower(name), "runtime."))
            if (Command* c = add("SDK package", name + (version.empty() ? "" : "/" + version), line, Command::Class::download)) c->notes.push_back("the .NET SDK takes parts of itself from this package");
    }

    void package(const XmlNode& n) {
        const bool old = n.is("package");  // packages.config
        auto* name = n.attr(old ? "id" : "Include");
        const bool adds = name && !n.is("PackageVersion");
        if (!name) name = n.attr("Update");
        if (!name) return;
        std::string version;
        int line = name->line;
        for (auto* which : {"Version", "VersionOverride"}) {
            if (auto* v = n.attr(which)) { version = tidy(v->value); line = v->line; }
            for (auto& k : n.kids) if (k.is(which)) { version = tidy(k.text); line = lineOf(k); }
        }
        // a PackageDownload has to say [1.0] for what the others call 1.0
        if (n.is("PackageDownload")) {
            std::string plain;
            for (size_t from = 0; from <= version.size();) {
                const size_t e = std::min(version.find(';', from), version.size());
                const std::string one = tidy(version.substr(from, e - from));
                plain += (plain.empty() || one.empty() ? "" : ";") + (one.size() > 2 && one[0] == '[' && one.back() == ']' && one.find(',') == std::string::npos ? one.substr(1, one.size() - 2) : one);
                from = e + 1;
            }
            version = plain;
        }
        // without its build files it brings no commands
        const std::string left = lower(more(n, "ExcludeAssets")), taken = lower(more(n, "IncludeAssets"));
        auto build = [](const std::string& assets) { return assets.find("build") != std::string::npos || assets.find("all") != std::string::npos || assets.find('$') != std::string::npos; };
        if (!version.empty() && ((!left.empty() && build(left)) || (!taken.empty() && !build(taken)))) version += withoutBuild;
        const std::string list = name->value;
        if (const std::string items = itemName(tidy(list)); !items.empty()) lists.insert(lower(items));
        for (size_t from = 0; from <= list.size();) {
            const size_t e = std::min(list.find(';', from), list.size());
            const std::string one = tidy(list.substr(from, e - from));
            if (!one.empty()) out.packages.push_back({one, version, line, adds});
            from = e + 1;
        }
    }

    // Is there a property or a list in this path?
    bool open(const std::string& to) {
        for (size_t p = 0; (p = to.find_first_of("@%", p)) != std::string::npos; ++p) if (const std::string list = itemName(to.substr(p)); !list.empty()) { lists.insert(lower(list)); return true; }
        return to.find("$(") != std::string::npos;
    }

    // The name of a product or its folder, when that leads to where something else runs it
    void lands(const std::string& kind, const std::string& to, int line, bool isFolder) {
        const bool there = runsThere(to) || (isFolder && gitFolder(to));
        if (!there && !open(to)) return;
        Command* c = add(kind, to, line);
        if (!c) return;
        if (there) c->notes.push_back("not part of the build, but something else can run it from there");
        if (!there) { c->need = Command::Need::place; c->decides = tidy(to) + (isFolder ? "/" : ""); }
    }

    // Properties that another project is built with, "a=b;c=d"
    void handed(const std::string& list, int line) {
        for (size_t from = 0; from <= list.size();) {
            const size_t e = std::min(list.find(';', from), list.size());
            const std::string one = tidy(unescaped(list.substr(from, e - from)));
            from = e + 1;
            const size_t eq = one.find('=');
            if (eq != std::string::npos) {
                const std::string name = tidy(one.substr(0, eq));
                given(name, one.substr(eq + 1), line, " for another project");
                // it wins over what that project says itself
                if (!name.empty()) out.vars.add("handed/" + name, one.substr(eq + 1), line);
            }
            // the whole list is in a property
            else if (one.find("$(") != std::string::npos || !itemName(one).empty()) if (Command* c = add("properties for another project", one, line)) {
                c->need = Command::Need::handed;
                c->decides = c->text;
                if (const std::string items = itemName(one); !items.empty()) lists.insert(lower(items));
            }
        }
    }
    // The projects that get such properties
    void hands(const XmlNode& n, const std::string& projects, int line) {
        bool any = false;
        for (auto* what : {"Properties", "AdditionalProperties", "SetConfiguration", "SetPlatform", "SetTargetFramework"}) any = any || !more(n, what).empty();
        for (size_t from = 0; any && from <= projects.size();) {
            const size_t e = std::min(projects.find(';', from), projects.size());
            if (const std::string one = tidy(projects.substr(from, e - from)); !one.empty()) { out.links.push_back({one, line}); out.links.back().hands = true; }
            from = e + 1;
        }
    }

    // A property that gets its value outside of a <PropertyGroup>
    void given(const std::string& name, const std::string& value, int line, const std::string& how) {
        const std::string l = lower(name);
        if (event(l)) addShell(name + how, value, line);
        else if (packageSource(l)) add("package source" + how, value, line, Command::Class::download);
        else if (toolProperty(l) || (l == "vcpkgadditionalinstalloptions" && vcpkgOptions(value))) tool("tool setting " + name + how, value, line);
        else if ((l == "_extratrimmerargs" && (value.find("custom-step") != std::string::npos || value.find('@') != std::string::npos)) || (l == "publishreadytoruncrossgen2extraargs" && (value.find("jitpath") != std::string::npos || value.find('@') != std::string::npos))) tool("tool setting " + name + how, value, line);
        else if (l == "msbuildprojectextensionspath" || l == "baseintermediateoutputpath") path("folder of generated targets" + how, value, line);
        else if (l == "vcpkgmanifestroot" || l == "vcpkginstalleddir") path("folder for vcpkg" + how, value, line);
        else if (l == "sysroot") path("folder with the parts of a system" + how, value, line);
        else if (l == "otherflags" && lower(value).find("--compilertool") != std::string::npos) tool("tool setting " + name + how, value, line);
        else if (l == "protobuf_additionalprotocarguments" || l == "additionalprotocarguments") plugins(name + how, value, line);
        for (auto* f : {"outdir", "outputpath", "baseoutputpath", "publishdir", "intermediateoutputpath", "artifactspath", "targetdir", "intdir", "publishurl", "compilergeneratedfilesoutputpath"}) if (l == f) lands("folder for the product " + name + how, value, line, true);
        for (auto* f : {"assemblyname", "targetname", "targetpath", "documentationfile", "generatedassemblyinfofile", "errorlog"}) if (l == f) lands("name of the product " + name + how, value, line, false);
    }

    // --plugin=protoc-gen-x=program
    void plugins(const std::string& name, const std::string& value, int line) {
        if (lower(value).find("--plugin") != std::string::npos) tool("tool setting " + name, value, line);
    }
    // Options for the linker and the compiler of native code, which end up in a command line
    void native(const std::string& name, const std::string& value, int line) {
        const std::string l = lower(name);
        if (l == "linkerarg" || l == "customlinkerarg" || l == "customlibarg") {
            if (value.find_first_of(";`|&") != std::string::npos || lower(value).find("%3b") != std::string::npos) { if (Command* c = add("shell command in " + name, value, line)) c->decides = c->text; }
            else if (const auto all = loadingOptions(value, true); !all.empty()) for (auto& o : all) tool("compiler option", o, line);
            else if (value.find("$(") != std::string::npos) if (Command* c = add("compiler option", value, line)) { c->need = Command::Need::options; c->decides = c->text; }
        }
        if (l != "ilcarg") return;
        if (compilerForNative(value)) tool("tool setting " + name, value, line);
        else if (value.find("$(") != std::string::npos) if (Command* c = add("tool setting IlcArg", value, line)) { c->need = Command::Need::options; c->decides = c->text; }
    }

    void item(const XmlNode& n) {
        // under which name a file is copied beside the product
        for (auto* name : {"Link", "TargetPath", "RelativePath"}) if (n.attr("Include") || n.attr("Update")) if (const std::string to = tidy(more(n, name)); !to.empty()) {
            std::string t = to;
            std::replace(t.begin(), t.end(), '\\', '/');
            const bool copied = name[0] == 'R' || !more(n, "CopyToOutputDirectory").empty() || !more(n, "CopyToPublishDirectory").empty();
            const bool leaves = runsThere(to) || (copied && (startsWith(t, "../") || t.find("/../") != std::string::npos));
            if (!leaves && !(copied && to.find("$(") != std::string::npos)) continue;
            if (Command* c = add("copy of a file", (n.attr("Include") ? n.attr("Include") : n.attr("Update"))->value + " " + to, n.line)) {
                c->notes.push_back("the copy leaves the folder of the product");
                if (!leaves) { c->need = Command::Need::place; c->decides = to; }
            }
        }
        for (auto* name : {"OutputFile", "ImportLibrary", "PreprocessOutputPath", "AssemblerListingLocation", "ObjectFileName", "ProgramDataBaseFileName", "ProgramDatabaseFile", "ResourceOutputFileName", "TypeLibraryName", "HeaderFileName"})
            for (auto& k : n.kids) if (k.is(name)) lands(std::string("name of the product ") + name, k.text, lineOf(k), false);
        // <CopyFileToFolders> of a C++ project, and what the SDK copies next to the program
        for (auto* name : {"DestinationFolders", "DestinationSubDirectory", "DestinationSubPath"}) if (const std::string to = more(n, name); !to.empty())
            for (size_t from = 0; from <= to.size();) {
                const size_t e = std::min(to.find(';', from), to.size());
                lands("folder for the product " + std::string(name), tidy(to.substr(from, e - from)), n.line, name[14] != 'P');
                from = e + 1;
            }
        // what the SDK loads for other steps
        if (auto* a = n.attr("Include") ? n.attr("Include") : n.attr("Update")) {
            const std::string l = lower(n.name), v = lower(a->value);
            native(n.name, a->value, a->line);
            if (l == "crossgen2tool" || l == "_trimmercustomsteps") tool("tool setting " + n.name, a->value, a->line);
            if (l == "runtimehostconfigurationoption" && v == "startup_hooks") if (Command* c = add("tool setting STARTUP_HOOKS", more(n, "Value"), a->line)) c->notes.push_back("the program loads it whenever it starts, in the build as well");
        }
        if (n.is("COMFileReference")) if (auto* a = n.attr("Include")) if (Command* c = add("COMFileReference", a->value, a->line)) c->notes.push_back("Windows loads this type library, and one can be made to run code");
        // regsvr32 starts the library that was just built
        for (auto& k : n.kids) if (k.is("RegisterOutput") && lower(tidy(k.text)) == "true") if (Command* c = add("RegisterOutput", "true", lineOf(k))) c->notes.push_back("the build starts the library it has made to register it");
        for (auto* name : {"AdditionalProtocArguments", "ProtocOptions"}) if (const std::string value = more(n, name); !value.empty()) plugins(name, value, n.line);
        if (n.is("GradlePackage") || n.is("AntPackage")) for (auto* name : {"ToolName", "AdditionalOptions", "GradleDirectory", "AntDirectory"}) if (const std::string value = more(n, name); !value.empty()) tool("tool setting " + n.name + "/" + name, value, n.line);
        // what NASM, ISPC and others that come as a build customization start for each of their files
        for (auto& k : n.kids) if (k.is("CommandLineTemplate")) addShell(n.name + " CommandLineTemplate", k.text, lineOf(k));
        if (n.is("BuildLog")) for (auto& k : n.kids) if (k.is("Path")) lands("log of the build", k.text, lineOf(k), false);
        for (auto& k : n.kids) if (k.is("PREfastAdditionalPlugins")) tool("plugin for the compiler", k.text, lineOf(k));
        if (n.is("WixExtension")) if (auto* a = n.attr("Include")) {
            const std::string from = more(n, "HintPath").empty() ? a->value : more(n, "HintPath");
            if (endsWith(lower(tidy(from)), ".dll") && !startsWith(lower(tidy(from)), "$(wix")) tool("extension of WiX", from, a->line);
        }
        // Update="b.csproj", and without either of them it is for all of them
        if (auto* a = n.attr("Include") ? n.attr("Include") : n.attr("Update")) hands(n, a->value, a->line);
        else if (n.is("ProjectReference") && !n.attr("Remove")) hands(n, "*", n.line);
        for (auto* more : {"Properties", "AdditionalProperties", "SetConfiguration", "SetPlatform", "SetTargetFramework"}) {
            if (auto* a = n.attr(more)) handed(a->value, a->line);
            for (auto& k : n.kids) if (k.is(more)) handed(k.text, lineOf(k));
        }
        if (n.is("Analyzer")) { if (auto* a = n.attr("Include")) if (Command* c = add("Analyzer", a->value, a->line)) c->notes.push_back("loaded into the compiler"); }
        if (n.is("ProjectReference")) if (auto* a = n.attr("Include")) {
            path("ProjectReference", a->value, a->line);
            if (const std::string targets = more(n, "Targets"); !targets.empty()) asked(a->value, targets, a->line);
            const XmlNode::Attr* type = n.attr("OutputItemType");
            bool analyzer = type && lower(tidy(type->value)) == "analyzer";
            for (auto& k : n.kids) analyzer = analyzer || (k.is("OutputItemType") && lower(tidy(k.text)) == "analyzer");
            if (analyzer) if (Command* c = add("Analyzer", a->value, a->line)) c->notes.push_back("built first and then loaded into the compiler");
        }
        if (anyOf(n, {"PackageReference", "GlobalPackageReference", "PackageVersion", "PackageDownload", "DotNetCliToolReference"})) package(n);
        if (startsWith(lower(n.name), "known")) pack(n);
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
        const std::string l = lower(n.text);
        if (l.find("::registerbuildcheck(") != std::string::npos) { if (Command* c = add("build check", n.text, lineOf(n))) c->notes.push_back("loaded into MSBuild when it is started with -check"); }
        else if (l.find("[system.diagnostics.process]::start(") != std::string::npos) { if (Command* c = add("property function", n.text, lineOf(n))) c->notes.push_back("MSBuild only does that when MSBUILDENABLEALLPROPERTYFUNCTIONS is set"); }
        given(n.name, n.text, lineOf(n), "");
        const std::string name = lower(n.name);
        // imported by the targets that come with MSBuild
        if (startsWith(name, "custombefore") || startsWith(name, "customafter") || endsWith(name, "propspath") || endsWith(name, "targetspath")) if (const std::string file = tidy(n.text); !file.empty()) { out.links.push_back({fileIn(file), lineOf(n)}); out.links.back().seen = true; }
        // $(VCTargetsPath)\Platforms\$(Platform)\PlatformToolsets\$(PlatformToolset)\Toolset.props is imported, wherever that leads
        if ((name == "platformtoolset" || name == "applicationtype" || name == "applicationtyperevision" || name == "configurationtype" || name == "_nonlegacyplatform") && (n.text.find("..") != std::string::npos || n.text.find("$(") != std::string::npos))
            if (Command* c = add("part of the path to the targets of Visual Studio, " + n.name, n.text, lineOf(n))) { c->decides = c->text; if (n.text.find("..") == std::string::npos) c->need = Command::Need::place; }
        // Qt adds this line to every project
        if (name == "qtmsbuild" && lower(tidy(n.text)) != "$(msbuildprojectdirectory)\\qtmsbuild") tool("tool setting " + n.name, n.text, lineOf(n));
        if (name == "registerforcominterop" && lower(tidy(n.text)) == "true") if (Command* c = add(n.name, "true", lineOf(n))) c->notes.push_back("the build starts code of the assembly it has made to register it");
        if (name == "transformonbuild" && lower(tidy(n.text)) == "true") if (Command* c = add(n.name, "true", lineOf(n))) c->notes.push_back("text templates are programs, and they run in every build now");
        // the SDK for JavaScript starts these
        if (script && endsWith(name, "command") && name != "startupcommand" && name != "testcommand") addShell(n.name, n.text, lineOf(n));
        if (script && name == "packagejsondirectory") tool("folder for npm", n.text, lineOf(n));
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
        for (auto& t : n.kids) if (t.is("Task")) for (auto& k : t.kids) if (auto* a = k.is("Reference") ? k.attr("Include") : nullptr; a && (a->value.find_first_of("/\\") != std::string::npos || endsWith(lower(a->value), ".dll")))
            add("inline task " + task, "assembly " + a->value, a->line);
        if (auto* c = code(n)) {
            // what compiles that code, which is mostly the one that comes with MSBuild
            if (auto* a = n.attr("AssemblyFile")) if (const std::string by = lower(tidy(a->value)); !startsWith(by, "$(msbuild") && !startsWith(by, "$(roslyncodetaskfactory)")) add("UsingTask", task + " from " + a->value, a->line);
            if (auto* s = c->attr("Source")) {
                if (Command* r = add("inline task " + task, "code from " + s->value, s->line)) r->notes.push_back("that file is compiled and run, and was not read");
            } else add("inline task " + task, c->text, lineOf(*c));
        } else if (auto* a = n.attr("AssemblyFile")) add("UsingTask", task + " from " + a->value, n.line);
        else if (auto* b = n.attr("AssemblyName")) {
            if (!startsWith(lower(b->value), "microsoft.build.")) add("UsingTask", task + " from " + b->value, n.line);
        }
    }

    // A name, a name/version, or several of them
    void sdk(const std::string& list, int line, const XmlNode::Attr* version = nullptr) {
        size_t from = 0;
        while (from <= list.size()) {
            const size_t e = std::min(list.find(';', from), list.size());
            const std::string one = tidy(list.substr(from, e - from));
            if (!one.empty() && (!startsWith(lower(one), "microsoft.") || one.find("..") != std::string::npos)) add("SDK package", version ? one + "/" + version->value : one, line, Command::Class::download);
            from = e + 1;
        }
    }

    // A name we would not have read when it changed
    static bool hidden(const std::string& file) {
        const std::string t = unescaped(tidy(file)), last = t.substr(t.find_last_of("/\\") + 1);
        if (rewrittenName(t)) return true;
        if (endsWith(t, ")") || endsWith(lower(t), ".user")) return false;
        // no ending at all, or everything in a folder. That is common in front of the files of Visual Studio, but not of the project.
        if (last.find('.') == std::string::npos && last.find_first_of("$%@") == std::string::npos) return !last.empty() && (t.find("$(") == std::string::npos || startsWith(lower(t), "$(msbuildthisfiledirectory)") || startsWith(lower(t), "$(msbuildprojectdirectory)"));
        return unreadName(t);
    }
    void import(const XmlNode& n) {
        if (auto* s = n.attr("Sdk")) { sdk(s->value, s->line, n.attr("Version")); return; }
        auto* p = n.attr("Project");
        if (!p) return;
        for (size_t from = 0; from <= p->value.size();) {
            const size_t e = std::min(p->value.find(';', from), p->value.size());
            const std::string where = tidy(p->value.substr(from, e - from)), name = fileIn(unescaped(where));
            from = e + 1;
            if (where.empty()) continue;
            const bool above = lower(where).find("::getpathoffileabove(") != std::string::npos;
            out.links.push_back({(above && where.find("..") != std::string::npos ? "../" : "") + name, p->line, condition, false, above});
            if (startsWith(where, "\\\\") || where.find("://") != std::string::npos) add("Import", where, p->line, Command::Class::download);
            else if (leavesTools(where)) { if (Command* c = add("Import", where, p->line)) { c->decides = c->text; c->notes.push_back("it leaves the folder that comes with MSBuild"); } }
            // whether the path leaves the repository is known once all files are read
            else if (!hidden(rewrittenName(where) ? where : name)) path("Import", where, p->line);
            else if (Command* c = add("Import", where, p->line)) c->notes.push_back("imported as build code, but its name is not one rsBuildRuns reads");
        }
    }

    // @(X->'%(To)/a') is %(X.To)/a
    static std::string transformed(const std::string& to) {
        const std::string t = tidy(to), list = itemName(t);
        const size_t from = t.find("->'"), end = t.rfind('\'');
        if (list.empty() || t[0] != '@' || from == std::string::npos || end <= from + 2 || t.find_first_not_of(" )", end + 1) != std::string::npos) return to;
        std::string out = t.substr(from + 3, end - from - 3);
        for (size_t p = 0; (p = out.find("%(", p)) != std::string::npos; ++p) if (const size_t e = out.find(')', p); e != std::string::npos && out.find('.', p) > e) out.insert(p + 2, list.substr(2, list.size() - 3) + ".");
        return out;
    }

    void inTarget(const XmlNode& n) {
        if (n.is("Exec")) {
            const size_t first = out.commands.size();
            if (auto* a = n.attr("Command")) addShell("Exec", a->value, a->line);
            if (auto* d = n.attr("WorkingDirectory"); d && out.commands.size() > first) {
                out.commands.back().folder = tidy(d->value);
                out.commands.back().folderLine = d->line;
            }
        } else if (n.is("SetEnv")) {
            auto *name = n.attr("Name"), *value = n.attr("Value");
            if (name && value && environmentSetting(name->value, value->value)) tool("SetEnv " + name->value, value->value, value->line);
        } else if (n.is("DownloadFile")) {
            if (auto *folder = n.attr("DestinationFolder"), *file = n.attr("DestinationFileName"); folder || file) {
                const std::string to = (folder ? folder->value : "") + (file ? "/" + file->value : "");
                if (!runsThere(to) && fileType(to) != FileType::msbuild && open(to)) if (Command* c = add(n.name, "a file for " + to, n.line)) { c->need = Command::Need::place; c->decides = tidy(to) + (file ? "" : "/"); }
            }
            if (auto* a = n.attr("SourceUrl")) {
                Command* c = add("DownloadFile", a->value, a->line, Command::Class::download);
                if (c) {
                    c->need = Command::Need::address;
                    c->decides = c->text;
                    auto *folder = n.attr("DestinationFolder"), *file = n.attr("DestinationFileName");
                    const std::string to = (folder ? folder->value : "") + "/" + (file ? file->value : "");
                    const bool code = fileType(to) == FileType::msbuild;
                    if (code || runsThere(to)) {
                        c->text += " to " + to;
                        c->decides = c->text;
                        c->notes.push_back(code ? "becomes build code" : "not part of the build, but something else can run it from there");
                    }
                }
            }
        }
        if (auto* a = n.attr("EnvironmentVariables")) {
            std::string all = a->value;
            std::replace(all.begin(), all.end(), ';', '\n');
            for (auto& w : words(all)) if (const size_t eq = w.find('='); eq != std::string::npos && environmentSetting(w.substr(0, eq), w.substr(eq + 1))) { tool(n.name + " environment", a->value, a->line); break; }
        }
        // build code from a file that would not be noticed when it changes, or that is only written now
        if (n.is("MSBuild")) if (auto* a = n.attr("Projects")) {
            for (size_t from = 0; from <= a->value.size();) {
                const size_t e = std::min(a->value.find(';', from), a->value.size());
                const std::string one = a->value.substr(from, e - from);
                from = e + 1;
                if (hidden(one)) add("MSBuild", one, a->line);
                else path("MSBuild", one, a->line);
            }
            if (auto* with = n.attr("Properties")) handed(with->value, with->line);
            hands(n, a->value, a->line);
            if (auto* t = n.attr("Targets")) asked(a->value, t->value, t->line);
            if (auto* t = n.attr("Targets"); t && startsWith(lower(a->value), "$(msbuildproject")) use(t->value, "an MSBuild task", t->line);
        }
        for (auto [task, what] : {std::pair{"RemoveDir", "Directories"}, {"Delete", "Files"}}) if (auto* a = n.is(task) ? n.attr(what) : nullptr; a && runsThere(a->value)) if (Command* c = add(task, a->value, a->line)) c->notes.push_back("deletes what lies outside of the build");
        if (n.is("OnError")) if (auto* a = n.attr("ExecuteTargets")) use(a->value, "OnError", a->line);
        // The name can be in a property, which is known once all files are read
        auto written = [&](const std::string& to, const std::string& text, int line) {
            const std::string where = plainPath(tidy(to)), name = lower(where);
            if (fileType(where) == FileType::msbuild || name == "$(msbuildprojectfullpath)" || name == "$(msbuildthisfilefullpath)" || endsWith(name, "$(msbuildprojectfile)") || endsWith(name, "$(msbuildthisfile)")) { add(n.name, text, line); return; }
            // @(X->'%(Filename).targets')
            const size_t quote = to.rfind('\'');
            if (startsWith(tidy(to), "@(") && quote != std::string::npos && to.find("->") < quote && fileType(to.substr(0, quote)) == FileType::msbuild) { add(n.name, text, line); return; }
            if (!open(to)) return;
            if (Command* c = add(n.name, text, line)) { c->need = Command::Need::place; c->decides = tidy(to); }
        };
        if (n.is("WriteLinesToFile")) if (auto* a = n.attr("File")) {
            auto* l = n.attr("Lines");
            written(a->value, a->value + (l ? "\n" + l->value : ""), a->line);
        }
        // the same file under a name that MSBuild picks up
        const bool copies = anyOf(n, {"Copy", "Move"});
        if (copies) if (auto *from = n.attr("SourceFiles"), *to = n.attr("DestinationFiles"); from && to && (hidden(from->value) || startsWith(tidy(from->value), "@(")))
            written(to->value, from->value + " " + to->value, to->line);
        // a project that is changed before it is built
        if (n.is("XmlPoke")) if (auto* a = n.attr("XmlInputPath")) {
            auto *query = n.attr("Query"), *value = n.attr("Value");
            written(a->value, a->value + (query ? " " + query->value : "") + (value ? " " + value->value : ""), (value ? value : a)->line);
        }
        if (n.is("XslTransformation")) {
            if (auto* a = n.attr("XslCompiledDllPath")) if (Command* c = add(n.name, a->value, a->line)) c->notes.push_back("a library with the compiled stylesheet, which is loaded and run");
            if (auto* a = n.attr("UseTrustedSettings"); a && lower(tidy(a->value)) != "false") if (Command* c = add(n.name, (n.attr("XslInputPath") ? n.attr("XslInputPath")->value + " " : "") + "UseTrustedSettings " + a->value, a->line)) c->notes.push_back("scripts in the stylesheet are run");
        }
        if (n.is("XslTransformation")) if (auto* to = n.attr("OutputPaths")) {
            std::string text;
            for (auto* name : {"XslInputPath", "XslContent", "XslCompiledDllPath", "XmlInputPaths", "XmlContent"}) if (auto* a = n.attr(name)) text += a->value + " ";
            written(to->value, text + to->value, to->line);
        }
        for (auto* where : {"DestinationFiles", "DestinationFolder", "File"})
            if (auto* a = n.attr(where); a && (copies || n.is("WriteLinesToFile") || n.is("Unzip"))) {
                const XmlNode::Attr* what = n.attr(copies || n.is("Unzip") ? "SourceFiles" : "Lines");
                const std::string to = transformed(a->value);
                const bool isFolder = std::string(where) == "DestinationFolder", there = runsThere(to) || (isFolder && gitFolder(to));
                if (there || open(to)) if (Command* c = add(n.name + (there ? "" : " into a folder"), (what ? what->value + " " : "") + a->value, a->line)) {
                    if (there) c->notes.push_back("not part of the build, but something else can run it from there");
                    if (!there) { c->need = Command::Need::place; c->decides = tidy(to) + (isFolder ? "/" : ""); }
                }
                // a command that names this script depends on what is in it
                const std::string name = lower(tidy(a->value.substr(a->value.find_last_of("/\\)") + 1)));
                if (what && scriptName(name) && std::string(where) != "DestinationFolder" && !n.is("Unzip")) out.vars.add("WRITTEN/" + name, what->value, what->line);
            }
        // what other tasks write, such as Csc or TransformXml
        if (!anyOf(n, {"Copy", "Move", "WriteLinesToFile", "Unzip", "DownloadFile", "XslTransformation", "Output"})) for (auto& a : n.attrs) {
            const std::string l = lower(a.name);
            const bool log = endsWith(l, "logfile") || l == "logfilename" || l == "depsfilepath" || l == "runtimeconfigpath" || l == "stronglytypedfilename";
            if ((!startsWith(l, "output") && !startsWith(l, "destination") && !log) || l == "outputs" || l == "outputitemtype") continue;
            const bool isFolder = l.find("folder") != std::string::npos || l.find("director") != std::string::npos, there = runsThere(a.value) || (isFolder && gitFolder(a.value));
            if (there) { if (Command* c = add(n.name + " " + a.name, a.value, a.line)) c->notes.push_back("not part of the build, but something else can run it from there"); }
            else written(a.value, a.name + " " + a.value, a.line);
        }
        if (anyOf(n, {"RegisterAssembly", "UnregisterAssembly"})) if (auto* a = n.attr("Assemblies")) if (Command* c = add(n.name, a->value, a->line)) c->notes.push_back("code of the assembly runs when it is registered");
        // a text that a task puts into a property
        for (auto [task, value] : {std::pair{"CreateProperty", "Value"}, {"CreateItem", "Include"}, {"ReadLinesFromFile", "File"}, {"XmlPeek", "XmlInputPath"}, {"RemoveDuplicates", "Inputs"}, {"ConvertToAbsolutePath", "Paths"}, {"CombinePath", "Paths"}, {"AssignTargetPath", "Files"}, {"AssignCulture", "Files"}, {"FindInList", "List"}})
            if (auto* a = n.is(task) ? n.attr(value) : nullptr)
                for (auto& k : n.kids) if (k.is("Output")) {
                    if (auto* name = k.attr("PropertyName")) { out.vars.running(true); out.vars.add(name->value, a->value, a->line); out.vars.running(false); }
                    if (auto* name = k.attr("ItemName")) out.vars.add("@(" + name->value + ")", a->value, a->line);
                }
        // and what a target of this project gives back
        if (auto* a = anyOf(n, {"CallTarget", "MSBuild"}) ? n.attr("Targets") : nullptr) for (auto& k : n.kids) if (auto* which = k.is("Output") ? k.attr("TaskParameter") : nullptr; which && lower(tidy(which->value)) == "targetoutputs") {
            std::string all, list = a->value;
            std::replace(list.begin(), list.end(), ';', ' ');
            for (auto& t : words(list)) if (t.find('$') == std::string::npos) all += (all.empty() ? "" : ";") + ("$(" + returned(t) + ")");
            if (all.empty()) continue;
            if (auto* name = k.attr("PropertyName")) { out.vars.running(true); out.vars.add(name->value, all, a->line); out.vars.running(false); }
            if (auto* name = k.attr("ItemName")) out.vars.add("@(" + name->value + ")", all, a->line);
        }
        // the same for what means something to the targets of the SDK
        for (auto& k : n.kids) if (k.is("Output")) {
            const XmlNode::Attr* from = nullptr;
            for (auto* value : {"Value", "Include", "File", "Command", "XmlInputPath", "Lines"}) if (!from) from = n.attr(value);
            const std::string value = from ? from->value : "what " + n.name + " gives back";
            const int line = from ? from->line : k.line;
            if (auto* name = k.attr("PropertyName")) given(name->value, value, line, " from a task");
            if (auto* name = k.attr("ItemName")) native(name->value, value, line);
            if (auto* name = k.attr("ItemName"); name && lower(name->value) == "analyzer") if (Command* c = add("Analyzer", value, line)) c->notes.push_back("loaded into the compiler");
        }
        if (anyOf(n, {"Csc", "Vbc", "Fsc"})) for (auto* name : {"Analyzers", "ResponseFiles"})
            if (auto* a = n.attr(name); a && !startsWith(tidy(a->value), "@(")) tool(n.name + " " + name, a->value, a->line);
        if (auto* a = n.is("Fsc") ? n.attr("OtherFlags") : nullptr; a && lower(a->value).find("--compilertool") != std::string::npos) tool("Fsc OtherFlags", a->value, a->line);
        for (auto* name : {"ToolExe", "ToolPath"})
            if (auto* a = n.attr(name)) tool(n.name + " " + name, a->value, a->line);
    }

    void walk(const XmlNode& n, const XmlNode* parent, bool inside, const std::string& around) {
        condition = around;
        if (auto* c = n.attr("Condition"); c && !tidy(c->value).empty()) condition += (around.empty() ? "" : " and ") + tidy(c->value);
        if (n.is("Target")) for (auto* when : {"BeforeTargets", "AfterTargets"})
            if (auto* a = n.attr(when); a && !tidy(a->value).empty()) condition += (condition.empty() ? "" : " and ") + std::string(when) + " " + tidy(a->value);
        if (n.is("AdditionalOptions") && lower(n.text).find("cpp_cmd") != std::string::npos) tool("compiler option", n.text, lineOf(n));
        if (n.is("AdditionalOptions")) for (auto& o : loadingOptions(n.text, true)) tool("compiler option", o, lineOf(n));
        const std::string mine = condition;
        if (n.is("Target")) {
            auto* name = n.attr("Name");
            target = name && !n.attr("BeforeTargets") && !n.attr("AfterTargets") ? tidy(name->value) : "";
            // MSBuild starts these itself
            if (name) for (auto* own : {"Build", "Rebuild", "Clean", "Restore", "Publish", "Pack", "BeforeBuild", "AfterBuild", "BeforeRebuild", "AfterRebuild", "BeforeClean", "AfterClean", "BeforeCompile", "AfterCompile", "CoreCompile", "BeforePublish", "AfterPublish", "BeforeResolveReferences", "AfterResolveReferences"})
                if (lower(tidy(name->value)) == lower(own)) use(tidy(name->value), "MSBuild itself", n.line);
            if (name) {
                auto text = [&](const char* which) { auto* a = n.attr(which); return a ? a->value : std::string(); };
                within = tidy(name->value);
                out.targets.push_back({within, text("BeforeTargets") + ";" + text("AfterTargets"), text("DependsOnTargets"), text("Condition")});
            }
            if (auto* a = n.attr("Returns") ? n.attr("Returns") : n.attr("Outputs"); a && name) { out.vars.running(true); out.vars.add(returned(tidy(name->value)), a->value, a->line); out.vars.running(false); }
            if (auto* a = n.attr("DependsOnTargets"); a && name) use(a->value, "DependsOnTargets of " + tidy(name->value), a->line);
        }
        if (n.is("CallTarget")) if (auto* a = n.attr("Targets")) use(a->value, "CallTarget", a->line);
        if (n.is("Project")) for (auto* first : {"DefaultTargets", "InitialTargets"}) if (auto* a = n.attr(first)) use(a->value, first, a->line);
        if (parent && n.is("add") && (parent->is("fallbackPackageFolders") || (parent->is("config") && n.attr("key") && (lower(n.attr("key")->value) == "globalpackagesfolder" || lower(n.attr("key")->value) == "repositorypath")))) {
            if (auto* a = n.attr("value")) if (Command* c = add("package folder", a->value, a->line, Command::Class::download)) c->notes.push_back("packages that lie there are used as they are");
        }
        else if (parent && n.is("add") && parent->is("config") && n.attr("key") && startsWith(lower(n.attr("key")->value), "http_proxy") && !endsWith(lower(n.attr("key")->value), ".user") && !endsWith(lower(n.attr("key")->value), ".password")) {
            if (auto* a = n.attr("value")) if (Command* c = add("proxy for packages", a->value, a->line, Command::Class::download)) c->notes.push_back("every package comes through it");
        }
        else if (parent && n.is("add") && parent->is("config") && n.attr("key") && lower(n.attr("key")->value) == "signaturevalidationmode" && n.attr("value") && lower(tidy(n.attr("value")->value)) == "accept") {
            if (Command* c = add("signatures of packages", "accept", n.line)) c->notes.push_back("packages without a signature are taken as well");
        }
        else if (parent && n.is("add") && parent->is("config") && n.attr("key") && lower(n.attr("key")->value) == "defaultpushsource") {
            if (auto* a = n.attr("value")) if (Command* c = add("where packages are sent", a->value, a->line)) c->notes.push_back("dotnet nuget push takes it when nothing else is named");
        }
        else if (n.is("trustedSigners")) signers(n);
        else if (parent && parent->is("PropertyGroup")) property(n);
        else if (parent && anyOf(*parent, {"ItemGroup", "ItemDefinitionGroup"})) item(n);
        else if (n.is("UsingTask")) usingTask(n);
        else if (parent && parent->is("packages") && n.is("package")) package(n);
        else if (n.is("Import")) import(n);
        else if (n.is("Sdk")) { if (auto* s = n.attr("Name")) sdk(s->value, s->line, n.attr("Version")); }
        else if (n.is("Project")) { if (auto* s = n.attr("Sdk")) sdk(s->value, s->line); }
        else if (inside) inTarget(n);
        if (inside && parent && parent->is("Target") && !out.targets.empty()) {
            BuildTarget& t = out.targets.back();
            t.tasks.insert(lower(n.name.substr(n.name.find_last_of('.') + 1)));
            if (n.is("CallTarget")) if (auto* a = n.attr("Targets")) t.depends += ";" + a->value;
        }
        if (n.is("Project")) if (auto* a = n.attr("InitialTargets")) out.targets.push_back({"", "*", a->value, ""});
        for (auto& k : n.kids) walk(k, &n, inside || n.is("Target"), mine);
        if (n.is("Target")) { target.clear(); within.clear(); }
    }

    Extracted& out;
    std::string condition, target, within;
    bool script = false;  // a project for JavaScript
    std::set<std::string> lists;  // the names of these, in lower case
};
}  // namespace

bool rewrittenName(const std::string& path) {
    if (path.find("$([") == std::string::npos && path.find("$(") == std::string::npos) return false;
    const std::string l = lower(path);
    for (auto* f : {"::concat(", "::changeextension(", ".insert(", ".remove(", ".substring(", "::format(", "::join(", "::substring(", "::unescape(", "::frombase64", "::readall", "::readlines(", "::getfiles(", "::enumeratefiles(", "::getfilesystementries("}) if (l.find(f) != std::string::npos) return true;
    // What is left of 'a.txt.props' when its ending is cut off, or of 'a.txt/b.props' without its last part.
    // With the name of a file behind it, or in front of a folder, that says nothing.
    auto named = [&](std::string t) {
        t.erase(0, std::min(t.find_first_not_of(')'), t.size()));
        // ".props" right behind it, but not ".Trim()"
        if (t.size() > 1 && t[0] == '.' && std::isalpha(static_cast<unsigned char>(t[1]))) if (const size_t e = t.find_first_of("(),'\" `", 1); e == std::string::npos || t[e] != '(') return true;
        return fileIn("$([)" + t).find("$([") != 0;
    };
    for (auto* f : {"::getfilenamewithoutextension(", "::getdirectoryname("}) for (size_t p = 0; (p = l.find(f, p)) != std::string::npos;) {
        const size_t from = p;
        p += std::string(f).size();
        for (int depth = 1; p < l.size() && depth; ++p) depth += l[p] == '(' ? 1 : l[p] == ')' ? -1 : 0;
        if (!named(l.substr(0, from)) && !named(l.substr(p))) return true;
    }
    for (auto* f : {".trim(", ".trimend(", ".trimstart(", ".split(", ".padleft(", ".padright("}) for (size_t p = 0; (p = l.find(f, p)) != std::string::npos;) {
        p += std::string(f).size();
        const size_t e = std::min(l.find(')', p), l.size());
        bool cuts = f[1] == 's' || f[1] == 'p';
        for (size_t k = p; k < e; ++k) cuts = cuts || std::isalnum(static_cast<unsigned char>(l[k])) || l[k] == '.';
        if (cuts && !named(l.substr(std::min(e + 1, l.size())))) return true;
        p = e;
    }
    // the second of two only counts when the first is empty
    for (size_t p = 0; (p = l.find("::valueordefault(", p)) != std::string::npos;) {
        p = l.find_first_not_of(" '\"`", p + 17);
        if (p != std::string::npos && l[p] != ',' && l[p] != '$') return true;
    }
    // Replace('/', '\\') is only another way to write it
    for (size_t p = 0; (p = l.find("replace(", p)) != std::string::npos;) {
        p += 8;
        for (const size_t e = std::min(l.find(')', p), l.size()); p < e; ++p) if (std::isalnum(static_cast<unsigned char>(l[p])) || l[p] == '.') return true;
    }
    return false;
}

// 'a', "b", c with the quotes gone. A comma inside of quotes or brackets does not count.
static std::vector<std::string> argumentsIn(const std::string& text) {
    std::vector<std::string> out(1);
    char quote = 0;
    int depth = 0;
    for (char c : text) {
        if (quote) { if (c == quote) quote = 0; else out.back() += c; continue; }
        if (!depth && (c == '\'' || c == '"' || c == '`')) { quote = c; continue; }
        if (!depth && c == ' ') continue;
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (c == ',' && !depth) out.emplace_back();
        else out.back() += c;
    }
    return out;
}
// Where the bracket ends that opens in front of this place
static size_t closing(const std::string& t, size_t from) {
    char quote = 0;
    for (int depth = 1; from < t.size(); ++from) {
        if (quote) { if (t[from] == quote) quote = 0; continue; }
        if (t[from] == '\'' || t[from] == '"' || t[from] == '`') quote = t[from];
        else if (t[from] == '(') ++depth;
        else if (t[from] == ')' && !--depth) return from;
    }
    return std::string::npos;
}
static void replaceAll(std::string& t, const std::string& what, const std::string& by) {
    if (!what.empty()) for (size_t at = 0; (at = t.find(what, at)) != std::string::npos && t.size() < 5000; at += by.size()) t.replace(at, what.size(), by);
}

bool propertyFunctions(std::string& value, const std::string& calls) {
    for (size_t at = 0; at < calls.size();) {
        if (calls[at] != '.') return false;
        const size_t open = calls.find('(', at), end = open == std::string::npos ? open : closing(calls, open + 1);
        if (end == std::string::npos) return false;
        const std::string name = lower(calls.substr(at + 1, open - at - 1));
        const auto a = argumentsIn(calls.substr(open + 1, end - open - 1));
        at = end + 1;
        auto number = [&](size_t i) { return i < a.size() && !a[i].empty() && a[i].size() < 6 && a[i].find_first_not_of("0123456789") == std::string::npos ? std::stoul(a[i]) : std::string::npos; };
        if (name == "replace" && a.size() > 1 && !a[0].empty()) replaceAll(value, a[0], a[1]);
        else if (startsWith(name, "trim")) {
            const std::string what = a[0].empty() ? " \t\r\n" : a[0];
            if (name != "trimend") value.erase(0, std::min(value.find_first_not_of(what), value.size()));
            if (name != "trimstart") value.erase(value.find_last_not_of(what) + 1);
        }
        else if (startsWith(name, "tolower") || startsWith(name, "toupper")) { if (name[2] == 'l') value = lower(value); }
        else if (name == "tostring" || name == "normalize") {}
        else if (name == "substring" && number(0) <= value.size()) value = value.substr(number(0), number(1));
        else if (name == "remove" && number(0) <= value.size()) value.erase(number(0), number(1));
        else if (name == "insert" && number(0) <= value.size() && a.size() > 1) value.insert(number(0), a[1]);
        else if ((name == "padright" || name == "padleft") && number(0) < 1000) {
            const std::string fill(number(0) > value.size() ? number(0) - value.size() : 0, a.size() > 1 && !a[1].empty() ? a[1][0] : ' ');
            value = name == "padright" ? value + fill : fill + value;
        }
        else if (name == "split" && !a[0].empty() && at < calls.size() && calls[at] == '[') {
            const size_t e = calls.find(']', at);
            if (e == std::string::npos || e < at + 2 || e > at + 4 || calls.find_first_not_of("0123456789", at + 1) != e) return false;
            size_t from = 0;
            for (size_t k = std::stoul(calls.substr(at + 1, e - at - 1)); k; --k) {
                from = value.find_first_of(a[0], from);
                if (from == std::string::npos) return false;
                ++from;
            }
            value = value.substr(from, value.find_first_of(a[0], from) - from);
            at = e + 1;
        }
        else return false;
    }
    return true;
}

static std::string fromBase64(const std::string& t) {
    static const std::string letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    unsigned bits = 0;
    int have = 0;
    for (char c : t) {
        const size_t v = letters.find(c);
        if (v == std::string::npos) break;
        bits = (bits << 6 | static_cast<unsigned>(v)) & 0xFFFFFF;
        if ((have += 6) >= 8) { have -= 8; out += static_cast<char>(bits >> have & 255); }
    }
    return out;
}

// What a function such as [System.IO.Path]::Combine gives back, as far as that can be told from its arguments
static bool worksOut(const std::string& function, const std::vector<std::string>& a, std::string& out) {
    auto all = [&](const char* between, size_t from = 0) {
        std::string t;
        for (size_t i = from; i < a.size(); ++i) t += (i > from ? between : "") + a[i];
        return t;
    };
    const size_t cut = a[0].find_last_of("/\\");
    if (function == "[system.io.path]::combine" || function == "[system.io.path]::getfullpath" || function == "[system.io.path]::join" || function == "[msbuild]::normalizepath" || function == "[msbuild]::normalizedirectory" || function == "[msbuild]::ensuretrailingslash") {
        out = all("/");
        // a whole path further back leaves out what stands in front of it
        if (function != "[system.io.path]::join") for (size_t i = a.size(); --i;) if (!a[i].empty() && std::string_view("/\\~$").find(a[i][0]) != std::string_view::npos && runsThere(all("/", i))) { out = all("/", i); break; }
    }
    else if (function == "[system.environment]::getenvironmentvariable") out = "$(" + a[0] + ")";
    else if (function == "[system.environment]::expandenvironmentvariables") {
        out = a[0];
        for (size_t p; (p = out.find('%')) != std::string::npos;) {
            const size_t to = out.find('%', p + 1);
            if (to == std::string::npos) break;
            out = out.substr(0, p) + "$(" + out.substr(p + 1, to - p - 1) + ")" + out.substr(to + 1);
        }
    }
    else if (function == "[system.string]::concat") out = all("");
    else if (function == "[system.string]::join" && a.size() > 1) out = all(a[0].c_str(), 1);
    else if (function == "[system.string]::copy" || function == "[system.string]::new" || function == "[system.convert]::tostring" || function == "[msbuild]::escape" || function == "[msbuild]::unescape") out = a[0];
    else if (function == "[system.string]::format") {
        out = a[0];
        for (size_t i = 1; i < a.size(); ++i) replaceAll(out, "{" + std::to_string(i - 1) + "}", a[i]);
    }
    else if (function == "[system.text.regularexpressions.regex]::replace" && a.size() > 2 && !a[1].empty() && a[1].find_first_of("\\^$.|?*+()[]{}") == std::string::npos) { out = a[0]; replaceAll(out, a[1], a[2]); }
    // the first one is empty when nothing gives it a value
    else if (function == "[msbuild]::valueordefault" && a.size() > 1) out = a[0].empty() || startsWith(a[0], "$(") ? a[1] : a[0];
    else if (function == "[msbuild]::makerelative" && a.size() > 1) out = a[1];
    else if (function == "[msbuild]::substringbyasciichars" && a.size() > 2) { out = a[0]; return propertyFunctions(out, ".substring(" + a[1] + "," + a[2] + ")"); }
    else if (function == "[msbuild]::convertfrombase64") out = fromBase64(a[0]);
    else if (function == "[system.io.path]::getdirectoryname") out = cut == std::string::npos ? "" : a[0].substr(0, cut);
    else if (function == "[system.io.path]::getfilename") out = a[0].substr(cut + 1);
    else if (function == "[system.io.path]::getfilenamewithoutextension") { out = a[0].substr(cut + 1); if (const size_t dot = out.rfind('.'); dot != std::string::npos) out.resize(dot); }
    else if (function == "[system.io.path]::changeextension" && a.size() > 1) {
        out = a[0];
        if (const size_t dot = out.rfind('.'); dot != std::string::npos && (cut == std::string::npos || dot > cut)) out.resize(dot);
        if (!a[1].empty()) out += (a[1][0] == '.' ? "" : ".") + a[1];
    }
    else return false;
    return true;
}

std::string plainPath(std::string path) {
    if (path.find('%') != std::string::npos) path = unescaped(path);
    if (path.find("$([") == std::string::npos) return path;
    size_t before = std::string::npos;
    for (int round = 0; round < 30; ++round) {
        // the innermost one first
        const size_t at = path.rfind("$([", before), open = at == std::string::npos ? at : path.find('(', at + 2);
        if (at == std::string::npos) break;
        const size_t end = open == std::string::npos ? open : closing(path, open + 1), last = end == std::string::npos ? end : closing(path, end + 1);
        std::string value;
        if (last != std::string::npos && worksOut(lower(path.substr(at + 2, open - at - 2)), argumentsIn(path.substr(open + 1, end - open - 1)), value) && propertyFunctions(value, path.substr(end + 1, last - end - 1)) && path.size() + value.size() < 5000) {
            path = path.substr(0, at) + value + path.substr(last + 1);
            before = std::string::npos;
        } else {
            if (!at) break;
            before = at - 1;
        }
    }
    return path;
}

bool compilerForNative(const std::string& option) {
    const std::string l = lower(tidy(option));
    return l.find("jitpath") != std::string::npos || startsWith(l, "@");
}

bool logsThere(const std::string& option) {
    const std::string l = lower(option);
    const size_t name = l.find_first_not_of("-/"), colon = l.find(':');
    if (!name || name == std::string::npos || colon == std::string::npos || colon <= name) return false;
    std::string what = l.substr(name, colon - name), to = option.substr(colon + 1);
    while (!what.empty() && std::isdigit(static_cast<unsigned char>(what.back()))) what.pop_back();
    if (what == "flp" || what == "fileloggerparameters") {
        const size_t file = lower(to).find("logfile=");
        if (file == std::string::npos) return false;
        to = to.substr(file + 8, to.find(';', file) == std::string::npos ? std::string::npos : to.find(';', file) - file - 8);
    } else if (what != "profileevaluation" && what != "prof" && what != "pp" && what != "preprocess" && what != "getresultoutputfile" && what != "orc" && what != "outputresultscache" && what != "ts" && what != "targets") return false;
    return runsThere(to);
}

const char* const withoutBuild = " without its build files";

bool packageSource(const std::string& l) {
    static const std::set<std::string> ok{"restoresources", "restoreadditionalprojectsources", "restorefallbackfolders", "restoreadditionalprojectfallbackfolders", "restorepackagespath", "restoreconfigfile", "restorerootconfigdirectory", "_workloadlibrarypacksfolder", "_fsharpcorelibrarypacksfolder"};
    return ok.count(l) > 0;
}

bool startingProperty(const std::string& l) { return event(l) || packageSource(l) || toolProperty(l); }

std::vector<std::pair<std::string, std::string>> handedProperties(const std::string& list) {
    std::vector<std::pair<std::string, std::string>> out;
    for (size_t from = 0; from <= list.size();) {
        const size_t e = std::min(list.find(';', from), list.size());
        const std::string one = tidy(unescaped(list.substr(from, e - from)));
        from = e + 1;
        const size_t eq = one.find('=');
        if (eq == std::string::npos) continue;
        const std::string name = tidy(one.substr(0, eq)), value = tidy(one.substr(eq + 1)), l = lower(name);
        if (!value.empty() && (startingProperty(l) || (l == "vcpkgadditionalinstalloptions" && vcpkgOptions(value)))) out.emplace_back(name, value);
    }
    return out;
}

bool vcpkgOptions(const std::string& options) {
    for (auto* o : {"--overlay-", "asset-sources=", "--vcpkg-root", "scripts-root", "builtin-ports-root", "builtin-registry-versions-dir", "registries-cache"}) if (options.find(o) != std::string::npos) return true;
    // "clear" alone only switches the usual ones off
    for (size_t p = 0; (p = options.find("binarysource", p)) != std::string::npos;) {
        p = options.find_first_not_of("= ", p + 12);
        if (p == std::string::npos) return false;
        if (options.compare(p, 5, "clear") != 0 || (p + 6 < options.size() && options[p + 5] == ';' && std::isalpha(static_cast<unsigned char>(options[p + 6])))) return true;
    }
    return false;
}

bool toolProperty(const std::string& l) {
    // imported by the .NET SDK or by the targets of Visual Studio
    static const std::set<std::string> imports{"aftermicrosoftnetsdktargets", "beforemicrosoftnetsdktargets", "beforetargetframeworkinferencetargets", "codeanalysistargets",
        "nugetrestoretargets", "nugetpropsfile", "directorypackagespropspath", "illinktargetspath", "vstesttargets", "mstesttoolstargets", "reportingservicestargets",
        "microsoftnetbuildextensionstargets", "restoretaskassemblyfile", "msbuildextensionspath", "msbuildextensionspath32", "msbuildextensionspath64", "msbuilduserextensionspath", "llvminstalldir", "csharpdesigntimetargetspath", "alternatecommonprops", "aftermicrosoftnetsdkprops", "aftertargetframeworkinferencetargets", "netcoresdkbundledclitoolsprops", "netcoresdkbundledmsbuildinformationprops",
        "webpublishprofilefile", "roslyntargetspath", "microsoftbuildtasksgitassemblyfile", "_microsoftsourcelinkcommonassemblyfile", "visualbasicdesigntimetargetspath", "fsharpdesigntimetargetspath", "languagetargets", "vctargetspath",
        // the folder in front of every import from a package, and what the SDK loads or starts itself
        "nugetpackageroot", "nugetconsoleprocessfilename", "nugetpacktaskassemblyfile", "fsharpbuildassemblyfile", "dotnetapicompattaskassembly", "vstesttaskassemblyfile", "microsoftnetbuildextensionstasksassembly",
        "containercustomtasksassembly", "_publishtaskassemblyfullpath", "_presentationbuildtasksassembly", "_sourcelinkgithubassemblyfile", "_sourcelinkgitlabassemblyfile", "_sourcelinkbitbucketassemblyfile", "_sourcelinkazurereposgitassemblyfile",
        "_blazorwebassemblyversionedtargetsfile", "_transformtargetsdir", "_computetargetsdir", "_copytargetsdir", "_dotnetclitooltargetsdir",
        // the program that gets the name of the project, which the SDK only copies
        "apphostsourcepath", "singlefilehostsourcepath",
        // the package that most projects with .proto files use starts these
        "protobuf_protocfullpath", "grpc_pluginfullpath",
        // the MSBuild files of vcpkg start what is there
        "userrootdir", "vctoolsinstalldir", "vcinstalldir", "windowssdkdir", "commonexecutablepath", "cudatoolkitcustomdir", "wixtoolpath", "wixtargetspath", "wixtaskspath", "wixtooldir", "wixextdir", "androidsdkdirectory", "androidndkdirectory", "javasdkdirectory",
        // publishing with a compiler for native code, and the tools that cut out unused code
        "ilctoolspath", "ilcbuildtaskspath", "cpplinker", "cppcompilerandlinker", "cppcompilerandlinkeralternative", "cpplibcreator", "objcopyname", "objcopynamealternative", "linkerflavor", "xcrun", "_commandprobe", "illinktasksassembly", "emscriptensdktoolspath",
        "vcpkgroot", "_zvcpkgroot", "_zvcpkgexecutable",
        // more parts of the SDK 10 that are taken from here when somebody names another file or folder
        "razorsdkcurrentversionprops", "razorsdkcurrentversiontargets", "staticwebassetssdkcurrentversionprops", "staticwebassetssdkcurrentversiontargets", "razordesigntimetargets",
        "_webassemblypropsfile", "_webassemblytargetsfile", "_blazorwebassemblypropsfile", "_blazorwebassemblytargetsfile", "netcoresdkbundledversionsprops", "ilcompilertargetspath",
        "fsharppropsshim", "fsharptargetsshim", "fsharpoverridestargetsshim", "dotnetfsccompilerpath", "msappxpackagetargets",
        "razorsdkdirectoryroot", "razorsdkbuildtasksdirectoryroot", "staticwebassetssdkdirectoryroot", "staticwebassetssdkbuildtasksdirectoryroot", "blazorwebassemblysdkdirectoryroot", "_buildtasksdirectory",
        // the analyzers beside the reference assemblies
        "netcoreroot", "netcoretargetingpackroot",
        "_publishtargetsdir", "_publishtasksdir", "_publishprofilesdir", "_publishprofilerootfolder", "publishprofilefullpath", "msdeploypath",
        // which packages, and which analyzers of them
        "projectassetsfile"};
    return endsWith(l, "toolexe") || endsWith(l, "toolpath") || l == "executablepath" || l == "compilerresponsefile" || imports.count(l) || startsWith(l, "custombefore") ||
        startsWith(l, "customafter") || startsWith(l, "forceimport") || startsWith(l, "vc_executablepath") || startsWith(l, "windowssdk_executablepath") || startsWith(l, "directorybuild") || startsWith(l, "_directorybuild") || startsWith(l, "_directorypackagesprops");
}

// <Microsoft.Build.Tasks.Exec/> and <Tasks.Exec/> are Exec
static void plainTasks(XmlNode& n, bool inside) {
    if (inside) if (const size_t dot = n.name.rfind('.'); dot != std::string::npos) n.name.erase(0, dot + 1);
    const bool target = lower(n.name) == "target";
    for (auto& k : n.kids) plainTasks(k, target);
}

// MSBuild takes %65vil for evil in every value and name. Letters, digits and what paths and options have are put back,
// all others would mean something else then: %3B is no end of an item in a list.
static void withoutEscapes(XmlNode& n) {
    auto plain = [](std::string& s) {
        if (s.find('%') == std::string::npos) return;
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            const std::string one = s[i] == '%' ? unescaped(std::string_view(s).substr(i, 3)) : "";
            const bool same = one.size() == 1 && (std::isalnum(static_cast<unsigned char>(one[0])) || std::string_view("._-/\\:").find(one[0]) != std::string_view::npos);
            out += same ? one[0] : s[i];
            if (same) i += 2;
        }
        s = std::move(out);
    };
    plain(n.text);
    for (auto& a : n.attrs) plain(a.value);
    for (auto& k : n.kids) withoutEscapes(k);
}

// The same with the properties of this file in their place, for what a task or an item is only asked about by its name
static void again(Extracted& out, const XmlNode& plain, const Vars* with) {
    readAgain(out, "$(", ")", [&](KnownValues& known, Extracted& more) {
        XmlNode root = plain;
        bool any = false;
        auto fill = [&](auto&& self, XmlNode& n) -> void {
            if (n.text.find("$(") != std::string::npos) any = known.fill(n.text) || any;
            for (auto& a : n.attrs) if (a.value.find("$(") != std::string::npos && lower(a.name) != "condition") any = known.fill(a.value) || any;
            for (auto& k : n.kids) self(self, k);
        };
        fill(fill, root);
        more.vars = Vars(Vars::Style::msbuild);
        if (any) Project(more).read(root);
        return any;
    }, with);
}

Extracted extractMsbuild(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    XmlResult x = parseXml(text);
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    for (auto& k : x.root.kids) if (k.is("Project")) withoutEscapes(k);
    plainTasks(x.root, false);
    Project(out).read(x.root);
    if (std::none_of(x.root.kids.begin(), x.root.kids.end(), [](const XmlNode& k) { return k.is("Project"); })) return out;
    again(out, x.root, nullptr);
    auto ask = [&](auto&& self, const XmlNode& n) -> void {
        auto in = [&](const std::string& t) { if (t.find("$(") != std::string::npos) for (auto& name : out.vars.names(t)) if (name[0] != '@' && name[0] != '%' && !out.vars.find(name)) out.asks.insert(out.vars.key(name)); };
        in(n.text);
        for (auto& a : n.attrs) if (lower(a.name) != "condition") in(a.value);
        for (auto& k : n.kids) self(self, k);
    };
    ask(ask, x.root);
    if (!out.asks.empty()) out.raw = std::make_shared<const std::string>(text);
    return out;
}

void msbuildAgain(Extracted& out, const Vars& known) {
    XmlResult x = parseXml(*out.raw);
    if (!x.error.empty()) return;
    for (auto& k : x.root.kids) if (k.is("Project")) withoutEscapes(k);
    plainTasks(x.root, false);
    again(out, x.root, &known);
}

// Numbers, frameworks and yes or no are in every project, and nothing is called like that
bool wordOfMsbuild(const std::string& value) {
    const std::string l = lower(value);
    if (l.size() < 2 || l.size() > 300 || l.find_first_not_of("0123456789.,;-+ ") == std::string::npos) return false;
    for (auto* no : {"true", "false", "enable", "disable", "latest", "preview", "default", "all", "none", "library", "exe", "debug", "release", "anycpu"}) if (l == no) return false;
    return !startsWith(l, "net4") && !startsWith(l, "net5") && !startsWith(l, "net6") && !startsWith(l, "net7") && !startsWith(l, "net8") && !startsWith(l, "net9") && !startsWith(l, "net1") && !startsWith(l, "netstandard") && !startsWith(l, "netcoreapp");
}

// Directory.Build.rsp holds options that every msbuild and dotnet build below its folder gets
// The words of a line in a response file. The first is without its quotes, the second has them.
static std::vector<std::pair<std::string, std::string>> responseWords(const std::string& l) {
    std::vector<std::pair<std::string, std::string>> out;
    bool quote = false, in = false;
    for (char c : l) {
        if (!quote && (c == ' ' || c == '\t')) { in = false; continue; }
        if (!in) { out.emplace_back(); in = true; }
        out.back().second += c;
        if (c == '"') quote = !quote;
        else out.back().first += c;
    }
    return out;
}

Extracted extractResponseFile(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    int line = 0;
    auto add = [&](const std::string& kind, const std::string& value, const char* note) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(value);
        c.line = line;
        if (note) c.notes.push_back(note);
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    };
    for (size_t from = 0; from < text.size();) {
        // .NET takes a carriage return for the end of a line
        const size_t end = std::min(text.find_first_of("\r\n", from), text.size());
        const std::string l = tidy(text.substr(from, end - from));
        from = end + (text.compare(end, 2, "\r\n") == 0 ? 2 : 1);
        ++line;
        if (startsWith(l, "#")) continue;
        for (auto& [w, written] : responseWords(l)) {
            if (startsWith(w, "@")) { add("response file", w, "that file was not read"); continue; }
            if (!startsWith(w, "-") && !startsWith(w, "/")) {
                // without a project on the command line this one is built
                add("project that MSBuild builds", w, nullptr);
                std::string to = w;
                std::replace(to.begin(), to.end(), '\\', '/');
                out.links.push_back({to, line, "", false, false, "", true});
                continue;
            }
            const size_t name = w.find_first_not_of("-/"), colon = std::min(w.find(':'), w.size());
            if (name == std::string::npos || colon <= name) continue;
            const std::string option = lower(w.substr(name, colon - name)), value = colon < w.size() ? w.substr(colon + 1) : "";
            if (logsThere(w)) add("log of MSBuild", w, "not part of the build, but something else can run it from there");
            if (option == "logger" || option == "l" || option == "distributedlogger" || option == "dl") add("MSBuild logger", value, "loaded into MSBuild");
            else if (option == "target" || option == "t") {
                std::string list = value;
                std::replace(list.begin(), list.end(), ';', ' ');
                for (auto& t : words(list)) out.vars.add("target " + t, "-target", line);
            } else if (option == "property" || option == "p" || option == "restoreproperty" || option == "rp") {
                // -p:A="b;c" is one value, -p:A=b;C=d and "-p:A=b;C=d" are two
                std::vector<std::string> all(1);
                bool quote = false;
                for (char c : startsWith(written, "\"") ? value : written.substr(std::min(written.find(':'), written.size() - 1) + 1)) {
                    if (c == '"') quote = !quote;
                    else if (!quote && (c == ';' || c == ',')) all.emplace_back();
                    else all.back() += c;
                }
                for (auto& raw : all) {
                    const std::string one = unescaped(raw);
                    const size_t eq = one.find('=');
                    if (eq == std::string::npos) continue;
                    out.vars.add(one.substr(0, eq), one.substr(eq + 1), line);
                    const std::string l = lower(one.substr(0, eq));
                    if ((l == "outdir" || l == "outputpath" || l == "baseoutputpath" || l == "publishdir" || l == "intermediateoutputpath" || l == "artifactspath" || l == "intdir" || l == "targetdir") && (runsThere(one.substr(eq + 1)) || gitFolder(one.substr(eq + 1)))) add("folder for the product " + one.substr(0, eq), one.substr(eq + 1), "not part of the build, but something else can run it from there");
                    if (toolProperty(l)) add("tool setting " + one.substr(0, eq), one.substr(eq + 1), nullptr);
                    else if (event(l)) add(one.substr(0, eq), one.substr(eq + 1), nullptr);
                    else if (packageSource(l)) add("package source", one.substr(eq + 1), nullptr);
                    else if ((l == "msbuildprojectextensionspath" || l == "baseintermediateoutputpath") && !tidy(one.substr(eq + 1)).empty()) {
                        add("folder of generated targets", one.substr(eq + 1), nullptr);
                        out.commands.back().need = Command::Need::outside;
                    }
                }
            }
        }
    }
    return out;
}

// The projects of a solution. MSBuild takes a file of any name for one, so those that nobody would look at are named.
Extracted extractSolution(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::msbuild);
    auto add = [&](const std::string& kind, const std::string& path, int line) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(path);
        c.line = line;
        c.need = Command::Need::outside;
        if (!c.text.empty()) out.commands.push_back(std::move(c));
    };
    auto project = [&](const std::string& path, int line, bool built) {
        add("project in a solution", path, line);
        out.links.push_back({tidy(path), line, built ? "" : "not built by the solution", false, false, "", true});
    };
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return out;
    // a .slnf picks some projects of a solution, with their paths from the folder of that one
    if (text[first] == '{') {
        std::string of;
        std::vector<std::pair<std::string, int>> picked;
        Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
            if (at.size() == 2 && at[0] == "solution" && at[1] == "path") { add("solution behind a filter", v, line); of = v; }
            else if (at.size() == 3 && at[0] == "solution" && at[1] == "projects") picked.emplace_back(v, line);
        }};
        j.comments = true;
        if (!j.file()) {
            out = {};
            out.error = j.error;
            out.errorLine = j.line;
            return out;
        }
        std::replace(of.begin(), of.end(), '\\', '/');
        of.resize(of.rfind('/') == std::string::npos ? 0 : of.rfind('/') + 1);
        for (auto& [p, at] : picked) {
            std::string to = of + tidy(p);
            std::replace(to.begin(), to.end(), '\\', '/');
            out.links.push_back({to, at, "", false, false, "", true});
        }
        return out;
    }
    if (text[first] == '<') {
        XmlResult x = parseXml(text);
        if (!x.error.empty()) {
            out.error = x.error;
            out.errorLine = x.errorLine;
            return out;
        }
        std::vector<const XmlNode*> todo{&x.root};
        for (size_t i = 0; i < todo.size(); ++i) {
            if (todo[i]->is("Project")) if (auto* a = todo[i]->attr("Path")) {
                bool built = true, some = false;
                for (auto& k : todo[i]->kids) if (auto* v = k.is("Build") ? k.attr("Project") : nullptr) {
                    const bool on = lower(tidy(v->value)) != "false";
                    // <Build Solution="Release|x64" Project="true"/> is enough
                    if (k.attr("Solution")) some = some || on;
                    else built = on;
                }
                built = built || some;
                project(a->value, a->line, built);
            }
            for (auto& k : todo[i]->kids) todo.push_back(&k);
        }
        return out;
    }
    struct Entry {
        std::string path, id;
        int line;
    };
    std::vector<Entry> all;
    std::set<std::string> built;
    bool chosen = false;
    int line = 0;
    for (size_t from = 0; from < text.size();) {
        // .NET takes a carriage return for the end of a line
        const size_t end = std::min(text.find_first_of("\r\n", from), text.size());
        const std::string l = tidy(text.substr(from, end - from));
        from = end + (text.compare(end, 2, "\r\n") == 0 ? 2 : 1);
        ++line;
        chosen = chosen || startsWith(l, "GlobalSection(ProjectConfigurationPlatforms)");
        // {id}.Debug|x64.Build.0 = Debug|x64
        if (startsWith(l, "{")) { if (const size_t e = l.find('}'); e != std::string::npos && l.find(".Build.0") != std::string::npos) built.insert(lower(l.substr(0, e + 1))); continue; }
        // Project("{kind}") = "name", "path", "{id}". Read from its end the way MSBuild does, since a name can have quotes in it.
        if (!startsWith(l, "Project(\"")) continue;
        std::vector<std::string> parts;  // the last one first
        size_t close = l.rfind('"');
        for (size_t p = close; parts.size() < 2 && p-- > 9;) {
            if (l[p] != ',') continue;
            const size_t left = l.find_last_not_of(' ', p - 1), right = l.find_first_not_of(' ', p + 1);
            if (l[left] != '"' || l[right] != '"' || right >= close) continue;
            parts.push_back(l.substr(right + 1, close - right - 1));
            close = left;
        }
        if (parts.size() < 2) continue;
        // The first kind left out is a folder that only the editor shows, the second a web site
        const std::string kind = lower(l.substr(9, l.find('"', 9) - 9));
        if (kind == "{2150e333-8fdc-42a3-9474-1a3956d46de8}" || kind == "{e24c65dc-7377-472b-9aba-bc803b73c61a}") continue;
        all.push_back({parts[1], lower(parts[0]), line});
    }
    for (auto& e : all) project(e.path, e.line, !chosen || built.count(e.id));
    return out;
}
