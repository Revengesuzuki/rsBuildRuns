// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "compare.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>

#include "text.hpp"
#include "xml.hpp"

static constexpr struct {
    std::string_view tail;
    FileType type;
} known[] = {{".vcxproj", FileType::msbuild}, {".csproj", FileType::msbuild}, {".vbproj", FileType::msbuild}, {".fsproj", FileType::msbuild}, {".proj", FileType::msbuild},
    {".props", FileType::msbuild}, {".targets", FileType::msbuild}, {".vcxitems", FileType::msbuild},
    {".projitems", FileType::msbuild}, {"proj.user", FileType::msbuild}, {".vsprops", FileType::msbuild}, {".cproject", FileType::msbuild}, {".uvprojx", FileType::msbuild}, {".ewp", FileType::msbuild}, {".ewd", FileType::msbuild}, {".uvoptx", FileType::msbuild}, {".uvopt", FileType::msbuild}, {".pubxml", FileType::msbuild}, {".sln", FileType::solution}, {".slnx", FileType::solution}, {".slnf", FileType::solution}, {"cmakesettings.json", FileType::presets}, {"cmakelists.txt", FileType::cmake}, {"cmakelists.txt.in", FileType::cmake},
    {".cmake", FileType::cmake}, {".cmake.in", FileType::cmake}, {"packages.config", FileType::msbuild}, {"nuget.config", FileType::msbuild}, {"directory.build.rsp", FileType::msbuild}, {"msbuild.rsp", FileType::msbuild}, {"dotnet-tools.json", FileType::tools}, {".uproject", FileType::unreal}, {".uplugin", FileType::unreal},
    {".pbxproj", FileType::xcode}, {".xcconfig", FileType::xcode}, {".xcscheme", FileType::scheme}, {".xcbkptlist", FileType::scheme}, {".xcworkspacedata", FileType::scheme}, {"package.resolved", FileType::swiftpins}, {"configuration/mirrors.json", FileType::swiftsources}, {"configuration/registries.json", FileType::swiftsources},
    {"vcpkg.json", FileType::vcpkg}, {"vcpkg-configuration.json", FileType::vcpkg}, {"buildconfiguration.xml", FileType::unreal}, {"upl.xml", FileType::unreal}, {"apl.xml", FileType::unreal},
    {".vscode/tasks.json", FileType::tasks}, {".code-workspace", FileType::tasks}, {"tasks.vs.json", FileType::tasks}, {".vscode/settings.json", FileType::presets}, {".vscode/cmake-kits.json", FileType::presets},
    {".vscode/launch.json", FileType::tasks}, {"launch.vs.json", FileType::tasks}, {".vscode/c_cpp_properties.json", FileType::presets}, {"cmake-variants.yaml", FileType::presets}, {"cmake-variants.yml", FileType::presets}, {"cmake-variants.json", FileType::presets},
    // project files of other environments, see older.cpp
    {".uvmpw", FileType::msbuild}, {".eww", FileType::msbuild}, {".custom_argvars", FileType::msbuild}, {".emproject", FileType::msbuild}, {".hzp", FileType::msbuild}, {".cbp", FileType::msbuild}, {".project", FileType::msbuild}, {".settings/org.eclipse.cdt.core.prefs", FileType::msbuild},
    {"nbproject/configurations.xml", FileType::msbuild}, {".settings/language.settings.xml", FileType::msbuild}, {".mac", FileType::msbuild}, {".workspace", FileType::msbuild}, {".xcsettings", FileType::scheme}};

FileType fileType(const std::string& path) {
    const std::string p = lower(path);
    // only when it brings lines for a project, see projectInCode()
    if (endsWith(p, ".cs")) return FileType::msbuild;
    for (auto& k : known)
        if (!p.empty() && p.back() == k.tail.back() && endsWith(p, k.tail)) return k.type;
    // "dotnet build" takes any ending with proj
    if (endsWith(p, "proj") && p.rfind('.') != std::string::npos && p.find('/', p.rfind('.')) == std::string::npos) return FileType::msbuild;
    // CMakePresets.json can include files of any name, most say what they are
    if (endsWith(p, ".json") && p.find("preset") != std::string::npos) return FileType::presets;
    const std::string name = p.substr(p.find_last_of('/') + 1);
    // packages.lock.json, or one for each project
    if (startsWith(name, "packages.") && endsWith(name, ".lock.json")) return FileType::lock;
    // A_UPL_Android.xml, and the scripts of BuildGraph, which lie in a folder Build in most cases
    if (endsWith(name, ".xml") && (name.find("_upl_") != std::string::npos || name.find("graph") != std::string::npos || ("/" + p).find("/build/") != std::string::npos)) return FileType::unreal;
    if (name == "global.json") return FileType::globaljson;
    if (name == ".env") return FileType::tasks;
    if (endsWith(name, ".launch") && ("/" + p).find("/.externaltoolbuilders/") != std::string::npos) return FileType::msbuild;
    // one for a certain version of Swift wins over the plain one
    if (name == "package.swift" || (startsWith(name, "package@swift-") && endsWith(name, ".swift"))) return FileType::swiftpackage;
    return FileType::none;
}

bool buildFile(const std::string& path) { return fileType(path) != FileType::none && !(path.size() > 2 && endsWith(lower(std::string_view(path).substr(path.size() - 3)), ".cs")); }

bool olderProject(const std::string& path) {
    const std::string l = lower(path);
    for (auto* tail : {".vcproj", ".vsprops", ".vdproj", ".cproject", ".uvproj", ".uvprojx", ".uvoptx", ".uvopt", ".ewp", ".ewd", ".uvmpw", ".eww", ".custom_argvars", ".emproject", ".hzp", ".cbp", ".project", ".prefs", ".launch", ".mac", ".workspace", "language.settings.xml", "nbproject/configurations.xml"}) if (endsWith(l, tail)) return true;
    return false;
}

std::vector<std::string> buildFilePatterns() {
    std::vector<std::string> out;
    for (auto& k : known) out.push_back("*" + std::string(k.tail));
    out.push_back("*proj");
    out.push_back("*preset*.json");
    out.push_back("*_upl_*.xml");
    out.push_back("*graph*.xml");
    out.push_back("*build/*.xml");
    out.push_back("*global.json");
    out.push_back("*.env");
    out.push_back("*.externaltoolbuilders/*.launch");
    out.push_back("*packages.*lock.json");
    out.push_back("*package.swift");
    out.push_back("*package@swift-*.swift");
    return out;
}

bool scriptName(const std::string& path) {
    for (auto* e : {".py", ".sh", ".bash", ".ps1", ".psm1", ".bat", ".cmd", ".pl", ".rb", ".js", ".mjs", ".cjs", ".ts", ".lua", ".php", ".mk", ".mak", ".ninja", ".vbs", ".csx", ".fsx", ".zsh", ".ksh", ".csh", ".fish", ".groovy", ".exs", ".el", ".wsf", ".hta", ".scpt", ".psd1", ".command", ".exe", ".dll", ".jar", ".tcl", ".awk", ".patch", ".diff"})
        if (endsWith(path, e)) return true;
    return false;
}

bool unreadName(const std::string& path) {
    const FileType type = fileType(path);
    const std::string p = lower(path);
    const size_t slash = p.find_last_of("/\\"), dot = p.rfind('.');
    return type != FileType::msbuild && type != FileType::cmake && type != FileType::solution && dot != std::string::npos && (slash == std::string::npos || dot > slash);
}

// Is <Project> the outermost element?
static bool isProject(const std::string& text) {
    if (text.find('<') == std::string::npos) return false;
    const XmlResult x = parseXml(text);
    if (x.error.empty()) return std::any_of(x.root.kids.begin(), x.root.kids.end(), [](const XmlNode& k) { return k.is("Project"); });
    // one that cannot be read may still be meant as one
    const std::string l = lower(text);
    for (size_t at = 0; (at = l.find("<project", at)) != std::string::npos; ++at) if (at + 8 < l.size() && std::string(" \t\r\n/>").find(l[at + 8]) != std::string::npos) return true;
    return false;
}

Extracted extract(const std::string& path, const std::string& raw) {
    Extracted out;
    if (raw.size() > 16u * 1024 * 1024) { out.error = "larger than 16 MB"; return out; }
    auto text = decode(raw);
    // other programs have files with this ending as well, and not all of them are text
    if (!text && endsWith(lower(path), ".mac")) { out.other = true; return out; }
    if (!text) { out.error = "not a text file"; return out; }
    if (tidy(*text).empty()) return out;
    switch (fileType(path)) {
        case FileType::msbuild:
            if (endsWith(lower(path), ".cs")) return extractCsharp(*text);
            if (olderProject(path)) return extractOlder(path, *text);
            // Delphi, Keil and others use such endings as well, and not all of them are XML
            if (endsWith(lower(path), "proj") && std::none_of(std::begin(known), std::end(known), [&](auto& k) { return endsWith(lower(path), k.tail); }) && !isProject(*text)) { out.other = true; return out; }
            if (endsWith(lower(path), ".rsp")) return extractResponseFile(*text);
            // a makefile that the makefiles of Eclipse include
            if (endsWith(lower(path), "makefile.targets") && (*text)[text->find_first_not_of(" \t\r\n")] != '<') { out.other = true; return out; }
            out = extractMsbuild(*text);
            // the tools of Unreal look for projects with these names, one of them only below a folder Build
            for (auto [tail, by] : {std::pair{".ubtplugin.csproj", "UnrealBuildTool"}, {".automation.csproj", "AutomationTool"}}) if (endsWith(lower(path), tail) && out.error.empty() && (tail[1] == 'u' || ("/" + lower(path)).find("/build/") != std::string::npos)) {
                Command c;
                c.kind = std::string("plug-in of ") + by;
                c.text = c.decides = path.substr(path.find_last_of('/') + 1);
                c.line = 1;
                c.notes.push_back(std::string("built and loaded by ") + by);
                out.commands.insert(out.commands.begin(), std::move(c));
            }
            return out;
        case FileType::solution: return extractSolution(*text);
        case FileType::cmake: return extractCmake(path, *text);
        case FileType::presets: return extractPresets(path, *text);
        case FileType::globaljson: return extractGlobalJson(*text);
        case FileType::tools: return extractTools(*text);
        case FileType::unreal: return endsWith(lower(path), ".xml") ? extractUnrealXml(path, *text) : extractUnreal(*text);
        case FileType::lock: return extractLock(*text);
        case FileType::xcode: return endsWith(lower(path), ".xcconfig") ? extractXcconfig(*text) : extractXcode(*text);
        case FileType::scheme: return endsWith(lower(path), ".xcsettings") ? extractWorkspaceSettings(*text) : extractScheme(path, *text);
        case FileType::swiftpins: return extractSwiftPins(*text);
        case FileType::swiftpackage: return extractSwiftPackage(*text);
        case FileType::swiftsources: return extractSwiftSources(*text);
        case FileType::vcpkg: return extractVcpkg(path, *text);
        case FileType::tasks: {
            if (endsWith(lower(path), ".env")) return extractEnvironment(*text);
            if (endsWith(lower(path), "launch.json") || endsWith(lower(path), "launch.vs.json")) return extractLaunch(*text);
            out = extractTasks(*text);
            if (!endsWith(lower(path), ".code-workspace") || !out.error.empty()) return out;
            Extracted start = extractLaunch(*text);
            std::move(start.commands.begin(), start.commands.end(), std::back_inserter(out.commands));
            for (auto& [n, vs] : start.vars.all()) for (auto& v : vs) out.vars.add(n, v.text, v.line);
            Extracted more = extractPresets(path, *text);
            std::move(more.commands.begin(), more.commands.end(), std::back_inserter(out.commands));
            out.cache = std::move(more.cache);
            return out;
        }
        case FileType::none: break;
    }
    return out;
}

namespace {
std::set<std::string> texts(const std::vector<Value>* v) {
    std::set<std::string> s;
    if (v) for (auto& x : *v) s.insert(x.text);
    return s;
}
const std::vector<Value>* valuesOf(const Values& all, const std::string& name) {
    auto it = all.find(name);
    return it == all.end() ? nullptr : &it->second;
}

std::string joined(const std::set<std::string>& all) {
    std::string s;
    for (auto& x : all) s += (s.empty() ? "" : " | ") + x;
    return s;
}

const std::string& shownText(const Command& c) { return c.matters.empty() ? c.text : c.matters; }

// Two commands are the same when their text and every value behind it are
std::string key(const Command& c) {
    std::string k = c.kind + '\x1f' + shownText(c) + '\x1f' + c.folder;
    for (auto& [name, v] : c.values)
        for (auto& t : texts(&v)) k += '\x1f' + name + '=' + t;
    return k;
}

std::vector<ValueChange> valueChanges(const Values& was, const Values& now, bool inBoth = false) {
    std::vector<ValueChange> out;
    std::set<std::string> names;
    for (auto& [n, v] : was) names.insert(n);
    for (auto& [n, v] : now) names.insert(n);
    for (auto& n : names) {
        auto *a = valuesOf(was, n), *b = valuesOf(now, n);
        const auto ta = texts(a), tb = texts(b);
        if (ta == tb) continue;
        if (inBoth && (!a || !b)) continue;
        ValueChange c{b ? b->front().name : a->front().name, "", 0, "", ""};
        for (auto& t : ta) if (!tb.count(t)) c.before += (c.before.empty() ? "" : " | ") + t;
        std::set<std::string_view> said;
        if (b) for (auto& x : *b) if (!ta.count(x.text)) {
            if (!c.line) { c.line = x.line; c.file = x.file; }
            if (said.insert(x.text).second) c.after += (c.after.empty() ? "" : " | ") + x.text;
        }
        // one of several values went away, nothing new can run
        if (!c.line && !tb.empty()) continue;
        out.push_back(std::move(c));
    }
    return out;
}
// A variable that is gone counts while something still asks for it. Otherwise the part that used it is gone too.
void dropUnasked(std::vector<ValueChange>& all, const Command& now) {
    const FileType type = fileType(now.file);
    const Vars v(type == FileType::msbuild || type == FileType::unreal ? Vars::Style::msbuild : type == FileType::tasks ? Vars::Style::editor : type == FileType::xcode || type == FileType::swiftpackage ? Vars::Style::xcode : Vars::Style::cmake);
    std::set<std::string> asked;
    auto ask = [&](const std::string& text) { for (auto& n : v.names(text)) asked.insert(v.key(n)); };
    ask(now.text);
    ask(now.folder);
    for (auto& [n, vs] : now.values) for (auto& x : vs) ask(x.text);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const ValueChange& c) { return !c.line && !asked.count(v.key(c.name)); }), all.end());
}
std::vector<ValueChange> valueChanges(const Command& was, const Command& now) {
    if (was.folder == now.folder) {
        auto out = valueChanges(was.values, now.values);
        dropUnasked(out, now);
        return out;
    }
    // the text names another variable then, that change is listed by itself
    auto out = valueChanges(was.values, now.values, true);
    out.insert(out.begin(), {fileType(now.file) == FileType::msbuild ? "WorkingDirectory" : fileType(now.file) == FileType::xcode ? "buildWorkingDirectory" : "WORKING_DIRECTORY", now.file, now.folderLine, was.folder, now.folder});
    return out;
}

// The same values, but another one is the last. That is the one that counts, unless conditions say something else.
std::optional<ValueChange> reordered(const Values& was, const Values& now) {
    auto line = [](const std::vector<Value>& all) {
        std::string s;
        for (auto& v : all) s += (s.empty() ? "" : ", then ") + v.text;
        return s;
    };
    for (auto& [n, vs] : now) {
        auto* old = valuesOf(was, n);
        if (!old || old->back().text == vs.back().text || texts(old) != texts(&vs)) continue;
        if (std::any_of(vs.begin(), vs.end(), [&](const Value& v) { return v.file != vs.front().file; })) continue;
        return ValueChange{vs.back().name, vs.back().file, vs.back().line, line(*old), line(vs)};
    }
    return {};
}

double likeness(const Command& was, const Command& now) {
    // an SDK package is written name/version
    if (now.kind == "SDK package") return lower(was.text.substr(0, was.text.find('/'))) == lower(now.text.substr(0, now.text.find('/')));
    // and a finished library has another address and checksum in every version
    if (now.kind == "binaryTarget") return was.text.substr(0, was.text.find(' ')) == now.text.substr(0, now.text.find(' '));
    auto words = [](const std::string& s) {
        std::multiset<std::string> w;
        std::istringstream is(s);
        for (std::string x; is >> x;) w.insert(x);
        return w;
    };
    const auto x = words(was.text), y = words(now.text);
    std::vector<std::string> both;
    std::set_intersection(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(both));
    return x.empty() && y.empty() ? 1 : 2.0 * static_cast<double>(both.size()) / static_cast<double>(x.size() + y.size());
}

// One changed variable can touch thirty commands, and one edit can be made in thirty files. Say it once.
void group(std::vector<Finding>& all) {
    std::map<std::string, size_t> first;
    std::vector<Finding> out;
    std::vector<std::string> behind;  // the commands that are only named by their place
    for (auto& f : all) {
        if (f.sameText) {
            std::string k = f.command.cls == Command::Class::download ? "d" : "r";
            for (auto& c : f.changes) k += '\x1f' + c.name + '\x1f' + c.file + ':' + std::to_string(c.line) + '\x1f' + c.before + '\x1f' + c.after;
            auto [it, fresh] = first.emplace(k, out.size());
            if (!fresh) {
                out[it->second].also.push_back({f.command.file, f.command.line});
                behind[it->second] += '\x1e' + (f.command.file == out[it->second].command.file ? "" : f.command.file) + '\x1f' + key(f.command);
                continue;
            }
        }
        out.push_back(std::move(f));
        behind.emplace_back();
    }
    std::map<std::string, size_t> edits;
    all.clear();
    for (size_t i = 0; i < out.size(); ++i) {
        Finding& f = out[i];
        const Command& c = f.command;
        std::string k = std::to_string(static_cast<int>(c.when)) + key(c) + '\x1e' + (f.sameText ? "=" : "") + (f.sameFolder ? "=" : "") + '\x1e' + f.was + '\x1e' + behind[i];
        for (auto& n : c.notes) k += '\x1e' + n;
        for (auto& v : f.changes) k += '\x1e' + v.name + '\x1f' + v.before + '\x1f' + v.after + '\x1f' + (v.file == c.file ? "" : v.file + ':' + std::to_string(v.line));
        auto [it, fresh] = edits.emplace(k, all.size());
        if (fresh) all.push_back(std::move(f));
        else all[it->second].same.push_back({c.file, c.line});
    }
}

bool within(const Finding& f, const std::string& folder) {
    return startsWith(f.command.file, folder + "/") && std::all_of(f.same.begin(), f.same.end(), [&](const Place& p) { return startsWith(p.file, folder + "/"); });
}

// A copy of another project brings hundreds. They are easier to read by folder.
void bundle(std::vector<Finding>& all, const Snapshot& before) {
    const size_t many = 10;
    std::set<std::string> known{""};
    for (auto& f : before.files)
        for (size_t s = f.path.find('/'); s != std::string::npos; s = f.path.find('/', s + 1)) known.insert(f.path.substr(0, s));
    std::map<std::string, std::vector<Finding*>> folders;
    for (auto& f : all) {
        const std::string& p = f.command.file;
        for (size_t s = p.find('/'); s != std::string::npos; s = p.find('/', s + 1))
            if (!known.count(p.substr(0, s))) {
                if (within(f, p.substr(0, s))) folders[p.substr(0, s)].push_back(&f);
                break;
            }
    }
    for (auto& [top, inside] : folders) {
        if (inside.size() < many) continue;
        // name the folder that holds all of them, not the one above it
        std::string folder = inside.front()->command.file;
        do folder.resize(folder.rfind('/'));
        while (folder != top && !std::all_of(inside.begin(), inside.end(), [&](const Finding* x) { return within(*x, folder); }));
        for (auto* f : inside) f->brought = folder;
    }
}

bool plainSetting(const std::string& v) {
    static const std::set<std::string> flags{"", "ON", "OFF", "TRUE", "FALSE", "YES", "NO", "on", "off", "true", "false", "True", "False", "Debug", "Release"};
    if (flags.count(v)) return true;
    return v[0] >= '0' && v[0] <= '9' && v.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.+-_") == std::string::npos;
}

// A file somebody compiles or converts. Scripts and build files are not in this list.
bool sourceFile(const std::string& v) {
    if (startsWith(v, "-") || startsWith(v, "@") || shellWord(v)) return false;
    static const std::set<std::string> ends{"c", "cc", "cpp", "cxx", "cppm", "ccm", "cxxm", "ixx", "mxx", "mpp", "h", "hh", "hpp", "hxx", "inl", "ipp", "m", "mm", "metal", "vert", "frag", "comp", "geom", "tesc",
        "tese", "glsl", "hlsl", "proto", "msg", "srv", "idl", "fbs", "thrift", "capnp", "ui", "qrc", "svg", "png", "ico", "ttf", "md"};
    const std::string l = lower(v);
    return l.find('.') != std::string::npos && ends.count(l.substr(l.rfind('.') + 1)) > 0;
}
// The ending of a file that is only read. Nothing for what can be run, loaded, unpacked or installed.
std::string dataEnding(const std::string& v) {
    const std::string l = lower(v);
    const size_t dot = l.rfind('.');
    if (dot == std::string::npos || dot + 1 == l.size() || l.size() - dot > 9 || startsWith(v, "-") || startsWith(v, "@") || shellWord(v) || v.find_first_of("$=:<>\"'") != std::string::npos || scriptName(l) || fileType(l) != FileType::none) return "";
    const std::string end = l.substr(dot + 1);
    static const std::set<std::string> no{"so", "dylib", "a", "lib", "o", "obj", "bc", "wasm", "class", "node", "pyd", "pyc", "pyz", "com", "scr", "msi", "msix", "app", "pkg", "dmg", "bin", "run", "out", "whl", "egg", "cs", "vb", "fs", "ex", "erl", "hs", "ml", "lisp", "scm", "coffee", "jsx", "tsx", "j2", "erb", "m4", "sed", "gdb", "ld", "def", "spec", "specs", "cgi", "phar", "xsl", "xslt", "reg", "inf", "lnk", "desktop", "scons", "gem", "nupkg", "vsix", "crate",
        "deb", "rpm", "apk", "aar", "war", "zip", "tar", "gz", "tgz", "bz2", "xz", "zst", "7z", "rar", "in", "conf", "cfg", "ini", "rsp", "go", "rs", "java", "kts", "gradle", "groovy", "r", "jl", "swift", "csx", "fsx", "nix"};
    const bool letters = std::all_of(end.begin(), end.end(), [](unsigned char x) { return std::isalnum(x) || x == '_'; }) && std::any_of(end.begin(), end.end(), [](unsigned char x) { return std::isalpha(x); });
    return letters && !no.count(end) ? end : "";
}
// Programs and libraries that the project makes from its own sources
using Targets = std::set<std::string>;
Targets ownTargets(const Project& p) {
    Targets out;
    for (int f = 0; f < static_cast<int>(p.size()); ++f) if (p.typeOf(f) == FileType::cmake)
        for (auto* what : {"SOURCES/", "LIBRARY/"}) for (auto it = p.read(f).vars.all().lower_bound(what); it != p.read(f).vars.all().end() && startsWith(it->first, what); ++it) {
            const std::string t = it->first.substr(8);
            if (!t.empty() && t[0] != '-' && std::all_of(t.begin(), t.end(), [](unsigned char x) { return std::isalnum(x) || x == '_' || x == '-'; })) out.insert(t);
        }
    return out;
}
bool plainChange(const ValueChange& c, const Targets& own) {
    // a list without some of its files, as long as no option went away
    const std::string shorter = "${" + c.name + "} with REMOVE_ITEM ";
    if (c.before.empty() && startsWith(c.after, shorter) && (c.after + " ").find(" -") == std::string::npos && c.after.find('|') == std::string::npos) return true;
    if (plainSetting(c.before) && plainSetting(c.after)) return true;
    const auto before = words(c.before), after = words(c.after);
    const std::set<std::string> a(before.begin(), before.end()), b(after.begin(), after.end());
    // one more file of a kind that the list has before and after
    auto another = [&](const std::string& w) {
        const std::string end = dataEnding(w);
        return !end.empty() && std::any_of(a.begin(), a.end(), [&](const std::string& o) { return o != w && b.count(o) && dataEnding(o) == end; });
    };
    // one more target of the project in a list of them
    const bool targets = std::any_of(a.begin(), a.end(), [&](const std::string& o) { return own.count(o) && b.count(o); });
    auto fine = [&](const std::set<std::string>& x, const std::set<std::string>& y) {
        // set(LIST ${LIST} one_more.cpp) names itself
        return std::all_of(x.begin(), x.end(), [&](const std::string& w) { return w == "|" || y.count(w) || sourceFile(w) || another(w) || (targets && own.count(w)) || w == "${" + c.name + "}" || w == "$(" + c.name + ")"; });
    };
    return fine(a, b) && fine(b, a);
}

// A call that names the same libraries in another order, DEPENDS b a in place of DEPENDS a b. Tools that format CMake files sort such lists.
bool sorted(const Command& was, const Command& now) {
    if (now.kind.size() < 3 || !endsWith(now.kind, "()") || was.text.find('"') != std::string::npos || now.text.find('"') != std::string::npos) return false;
    auto keyword = [](const std::string& w) { return w.size() > 1 && std::isupper(static_cast<unsigned char>(w[0])) && w.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos; };
    auto parts = [&](const std::string& text) {
        std::vector<std::vector<std::string>> out(1);
        for (auto& w : words(text)) {
            if (keyword(w)) out.emplace_back();
            out.back().push_back(w);
        }
        return out;
    };
    auto a = parts(was.text), b = parts(now.text);
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        const std::string head = a[i].empty() ? "" : a[i][0];
        if (b[i].empty() || b[i][0] != head || !(endsWith(head, "DEPENDS") || endsWith(head, "DEPENDENCIES") || endsWith(head, "DEPS") || endsWith(head, "LIBRARIES") || endsWith(head, "LIBS"))) return false;
        if (std::any_of(b[i].begin(), b[i].end(), [](const std::string& w) { return w[0] == '-' || w.find_first_of("/\\<>;|&`") != std::string::npos; })) return false;
        std::sort(a[i].begin(), a[i].end());
        std::sort(b[i].begin(), b[i].end());
        if (a[i] != b[i]) return false;
    }
    return true;
}

// A package source that is asked for fewer packages than before
bool narrower(const Command& was, const Command& now) {
    const auto a = words(was.text), b = words(now.text);
    if (now.kind != "package source" || a.size() < 2 || b.size() < 2) return false;
    return endsWith(now.text, " for no package") || std::all_of(b.begin(), b.end(), [&](const std::string& w) { return std::find(a.begin(), a.end(), w) != a.end(); });
}

// The same for a command whose text changed: everything else is there, and in the same order
bool plainRewrite(const Command& was, const Command& now) {
    if (was.cls != Command::Class::run || was.decides != now.decides || was.folder != now.folder || (now.decides.empty() && now.matters.empty())) return false;
    auto rest = [](const Command& c) {
        std::vector<std::string> w = words(shownText(c));
        w.erase(std::remove_if(w.begin(), w.end(), [](const std::string& x) { return plainSetting(x) || sourceFile(x); }), w.end());
        return w;
    };
    return rest(was) == rest(now);
}

// A new version number or one more source file handed to a program is not a new command.
// In a path, an address or the program's name a new number is.
bool onlySetting(Project& p, int file, const Finding& f, const Targets& own) {
    if (f.command.cls != Command::Class::run) return false;
    std::set<std::string> names;
    for (auto& c : f.changes) {
        // whatever a program is made from, it is the same program
        if (startsWith(c.name, "SOURCES/")) continue;
        if (!plainChange(c, own)) return false;
        names.insert(p.read(file).vars.key(c.name));
    }
    auto touches = [&](const std::string& t, bool program = false) {
        for (auto& [n, v] : p.behind(file, t, program)) if (names.count(n)) return true;
        return false;
    };
    if (touches(f.command.decides, true) || touches(f.command.folder)) return false;
    // a script may be named in a variable that holds the whole command line
    std::string all = f.command.text;
    for (auto& [n, vs] : p.behind(file, f.command.text)) for (auto& v : vs) all += " " + v.text;
    // what jar packs is no program that it starts
    const auto line = words(f.command.text);
    const std::string first = line.empty() ? "" : lower(line[0].substr(line[0].find_last_of("/\\") + 1));
    const bool packs = first == "jar" || first == "jar.exe" || first == "${java_archive}" || first == "@java_archive@";
    for (auto& w : words(all)) {
        if (packs && endsWith(lower(w), ".jar")) continue;
        if ((scriptName(lower(w)) || w.find("://") != std::string::npos) && touches(w)) return false;
    }
    return true;
}

// Could this change turn a condition around? A path or a version number is not what an option is set to.
bool switches(const ValueChange& c) {
    static const std::set<std::string> off{"off", "0", "no", "false", "n", "ignore", "notfound", "|", "\"\"", "(unset)"};
    auto plain = [](const std::string& w) {
        return w == "(unset)" || std::all_of(w.begin(), w.end(), [](char x) { return std::isalnum(static_cast<unsigned char>(x)) || x == '_' || x == '-' || x == ';'; });
    };
    // an option that is off now and was not there before changes nothing
    for (auto* side : {&c.before, &c.after}) {
        const auto all = words(*side);
        if (std::all_of(all.begin(), all.end(), [&](const std::string& w) { return w == "|" || plain(w); }) &&
            std::any_of(all.begin(), all.end(), [&](const std::string& w) { return !off.count(lower(w)); })) return true;
    }
    return false;
}

// What is different between two conditions, without the parts at both ends that are the same
std::string turn(const std::string& before, const std::string& after) {
    auto parts = [](const std::string& s) {
        std::vector<std::string> out;
        for (size_t from = 0; from <= s.size() && s != "always";) {
            const size_t e = std::min(s.find(" and ", from), s.size());
            out.push_back(s.substr(from, e - from));
            from = e + 5;
        }
        return out;
    };
    auto a = parts(before), b = parts(after);
    while (!a.empty() && !b.empty() && a.back() == b.back()) { a.pop_back(); b.pop_back(); }
    size_t same = 0;
    while (same < a.size() && same < b.size() && a[same] == b[same]) ++same;
    std::string out;
    for (size_t i = same; i < a.size(); ++i) out += a[i] + '\x1e';
    out += '\x1f';
    for (size_t i = same; i < b.size(); ++i) out += b[i] + '\x1e';
    return out;
}

// The names a tool can be started by, as in "dotnet tool run x" or "dotnet x"
std::set<std::string> namesOf(const Package& tool) {
    std::set<std::string> names{lower(tool.name)};
    for (auto& n : tool.commands) names.insert(lower(n));
    for (auto& n : std::set<std::string>(names)) if (startsWith(n, "dotnet-")) names.insert(n.substr(7));
    return names;
}
// The words in this command that could be such a name
std::set<std::string> toolWords(const Command& c) {
    std::string all = c.text;
    for (auto& [n, vs] : c.values) for (auto& v : vs) all += "\n" + v.text;
    all = lower(all);
    if (all.find("dotnet") == std::string::npos && all.find("dnx") == std::string::npos && all.find("tool run") == std::string::npos) return {};
    std::set<std::string> out;
    for (size_t at = 0; at < all.size();) {
        const size_t e = std::min(all.find_first_of(" \n\"'&|;()", at), all.size());
        out.insert(all.substr(at, e - at));
        at = e + 1;
    }
    return out;
}

// Changed files by their last path part, in lower case
using Scripts = std::multimap<std::string, std::string>;

// Which of them does this command name? Scripts anywhere in it. Other files only where they decide what runs:
// as the program, as what the program is read from, or as what a program or script of the build is made from.
void namedScripts(Project& p, int file, const Command& c, const Scripts& changed, std::map<std::string, Command>& hits) {
    std::vector<std::pair<std::string, bool>> todo;
    // $([System.IO.File]::ReadAllText('a.txt'))
    auto unquoted = [](std::string t) {
        std::replace(t.begin(), t.end(), '\'', ' ');
        return t;
    };
    for (auto& w : words(c.text)) todo.emplace_back(w, false);
    const bool runs = c.cls == Command::Class::run && c.matters.empty();
    if (runs) for (auto& w : words(c.decides)) todo.emplace_back(w, true);
    // the code of a task, and a single C# file that dotnet compiles and starts
    if (startsWith(c.kind, "inline task ") && startsWith(c.text, "code from ")) todo.emplace_back(c.text.substr(10), true);
    if (runs && c.text.find("dotnet") != std::string::npos) for (auto& w : words(unquoted(c.text))) if (endsWith(lower(w), ".cs")) todo.emplace_back(w, true);
    const Values program = runs ? p.behind(file, c.decides, true) : Values{};
    for (auto& [n, vs] : c.values)
        for (auto& v : vs) for (auto& w : words(unquoted(v.text))) todo.emplace_back(w, startsWith(n, "SOURCES/") || startsWith(n, "WRITTEN/") || program.count(n));
    const std::string dir = c.file.substr(0, c.file.find_last_of('/') == std::string::npos ? 0 : c.file.find_last_of('/') + 1);
    for (auto [w, made] : todo) {
        std::replace(w.begin(), w.end(), '\\', '/');
        // -specs=x and @x
        if (made) w = w.substr(w.find_last_of("=,@") + 1);
        const bool path = w.find_first_of("/.") != std::string::npos, open = w.find('}') != std::string::npos || w.find(')') != std::string::npos;
        if (const size_t v = w.find_last_of("})"); v != std::string::npos) w = w.substr(v + 1);
        // "$SRCROOT/tools/gen.sh"
        if (startsWith(w, "$") && w.find('/') != std::string::npos) w = w.substr(w.find('/'));
        w = straight(w);
        while (startsWith(w, "/") || startsWith(w, "../")) w = w.substr(w.find('/') + 1);
        w = lower(w);
        // a Doxyfile can name programs for Doxygen to start
        if (w.empty() || (!scriptName(w) && !(made && path) && w.find("doxyfile") == std::string::npos)) continue;
        const bool filledIn = !scriptName(w) && !(made && path) && !changed.count(w.substr(w.find_last_of('/') + 1));
        if (filledIn) w += ".in";
        auto [a, b] = changed.equal_range(w.substr(w.find_last_of('/') + 1));
        std::vector<std::string> fit;
        for (auto it = a; it != b; ++it) if (endsWith("/" + lower(it->second), "/" + w)) fit.push_back(it->second);
        // the same name in several folders: only the one next to the build file is a safe guess
        // and ./configure is mostly the one of another project
        const bool vague = !scriptName(w) && w.find('/') == std::string::npos;
        for (auto& f : fit) if (vague ? lower(f) == lower(dir) + w || (open && lower(f) == w) : fit.size() == 1 || startsWith(f, dir)) hits.emplace(f, c);
    }
}

// The folder of a project whose sources end up in the build: "dotnet run --project x", an analyzer or a plug-in that is built first
std::set<std::string> madeFrom(Project& p, int file, const Command& c) {
    std::set<std::string> out;
    std::vector<std::string> paths;
    if ((c.kind == "Analyzer" || startsWith(c.kind, "plug-in of ")) && endsWith(lower(c.text), "proj")) paths.push_back(c.text);
    else if (c.cls == Command::Class::run && c.text.find("dotnet") != std::string::npos) {
        const auto all = words(c.text);
        for (size_t i = 0; i < all.size(); ++i) {
            if (startsWith(all[i], "--project=") || startsWith(all[i], "--project:")) paths.push_back(all[i].substr(10));
            else if (all[i] == "--project" && i + 1 < all.size()) paths.push_back(all[i + 1]);
        }
        // the project in the folder it runs in
        if (paths.empty() && !c.folder.empty() && c.text.find("dotnet run") != std::string::npos) paths.push_back(c.folder);
    }
    const std::string at = c.file.substr(0, c.file.find_last_of('/') == std::string::npos ? 0 : c.file.find_last_of('/') + 1);
    for (auto& one : paths) for (std::string t : p.filled(file, one)) {
        std::replace(t.begin(), t.end(), '\\', '/');
        std::string dir = at;
        if (const size_t v = t.find_last_of("})"); v != std::string::npos) {
            const std::string from = lower(t.substr(0, v + 1));
            if (from == "${cmake_source_dir}" || from == "${project_source_dir}" || from == "$(solutiondir)") dir.clear();
            t = t.substr(v + 1);
        }
        t = straight(t);
        while (startsWith(t, "/") || startsWith(t, "../")) {
            if (startsWith(t, "../") && !dir.empty()) { dir.pop_back(); dir.resize(dir.find_last_of('/') == std::string::npos ? 0 : dir.find_last_of('/') + 1); }
            t = t.substr(t.find('/') + 1);
        }
        if (endsWith(lower(t), "proj")) t = t.substr(0, t.find_last_of('/') == std::string::npos ? 0 : t.find_last_of('/'));
        out.insert(dir + t + (t.empty() ? "" : "/"));
    }
    return out;
}

// The projects that a build fetches in another version than before
std::vector<Bump> bumped(Project& was, Project& now, const std::map<std::string, std::string>& renamed) {
    struct Takes {
        std::set<std::string> all;  // address and version, with a line break between them
        int line = 0;
    };
    using ByPlace = std::map<std::pair<std::string, std::string>, Takes>;  // file and name
    auto takes = [](Project& p) {
        ByPlace out;
        for (int f = 0; f < static_cast<int>(p.size()); ++f) for (auto& x : p.read(f).pins) {
            Takes& t = out[{p.path(f), lower(x.name)}];
            if (!t.line) t.line = x.line;
            t.all.merge(p.filled(f, x.address + "\n" + x.version));
        }
        return out;
    };
    const ByPlace old = takes(was);
    std::vector<Bump> out;
    for (auto& [at, t] : takes(now)) {
        auto& [file, name] = at;
        const auto r = renamed.find(file);
        auto o = old.find({r == renamed.end() ? file : r->second, name});
        // it can have moved to another file
        if (o == old.end()) o = std::find_if(old.begin(), old.end(), [&](auto& x) { return x.first.second == name; });
        if (o != old.end() && o->second.all == t.all) continue;
        auto without = [](const std::set<std::string>& a, const std::set<std::string>& b) {
            std::vector<std::string> left;
            std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(left));
            return left;
        };
        const auto fresh = o == old.end() ? std::vector<std::string>(t.all.begin(), t.all.end()) : without(t.all, o->second.all);
        if (fresh.empty()) continue;
        Bump b;
        b.name = name;
        b.file = file;
        b.line = t.line;
        auto split = [](const std::string& s, std::string& address, std::string& version) {
            const size_t e = s.find('\n');
            address = s.substr(0, e);
            version = s.substr(e + 1);
        };
        split(fresh[0], b.to, b.after);
        if (o == old.end()) b.why = "it is new, so there is nothing to compare it with. --folder lists all that it runs";
        else {
            auto gone = without(o->second.all, t.all);
            if (gone.empty() && o->second.all.size() == 1) gone.assign(o->second.all.begin(), o->second.all.end());
            if (fresh.size() > 1 || gone.size() != 1) b.why = "its address or version can be more than one here";
            if (!gone.empty()) split(gone[0], b.from, b.before);
        }
        out.push_back(std::move(b));
    }
    return out;
}
}  // namespace

Report compare(const Snapshot& before, const Snapshot& after, const std::vector<FileChange>& changes, const std::vector<std::string>& others, bool bumps) {
    Report rep;
    Snapshot good = after;
    std::set<std::string> bad;
    using Places = std::unordered_multimap<std::string_view, size_t>;
    auto places = [](const Snapshot& s) {
        Places out;
        for (size_t i = 0; i < s.files.size(); ++i) out.emplace(s.files[i].path, i);
        return out;
    };
    const Places inBefore = places(before), inAfter = places(after);
    for (auto& ch : changes) {
        auto unrelated = [](const Snapshot& s, const Places& in, const std::string& path) {
            const auto [a, b] = in.equal_range(path);
            return path.empty() || std::any_of(a, b, [&](auto& f) { return s.files[f.second].read->other; });
        };
        if (!unrelated(before, inBefore, ch.before) || !unrelated(after, inAfter, ch.after)) ++rep.buildFiles;
        if (ch.after.empty()) continue;
        const auto [first, last] = inAfter.equal_range(ch.after);
        for (auto it = first; it != last; ++it) {
            auto& f = good.files[it->second];
            if (f.read->error.empty() && !f.read->cut.empty()) rep.unread.push_back({f.path, 0, f.read->cut});
            if (f.read->error.empty() && !f.read->notScript) continue;
            bad.insert(f.path);
            if (f.read->notScript) rep.beyond.push_back(f.path + (fileType(f.path) == FileType::vcpkg ? " is a template, vcpkg could not read it either" : " is a template for another kind of file, not a CMake script"));
            else rep.unread.push_back({f.path, f.read->errorLine, f.read->error});
        }
    }
    Project was(before), now(good);

    std::set<std::string> sdks;
    for (int f = 0; f < static_cast<int>(was.size()); ++f) for (auto& c : was.read(f).commands) if (c.kind == "SDK package" && c.text.find('$') == std::string::npos) sdks.insert(lower(c.text));
    Targets own = ownTargets(now);
    own.merge(ownTargets(was));

    // Calls are judged by the functions of both versions, or a changed function would make every call of it look new
    Wrappers wraps = now.wrappers();
    for (auto& [n, v] : was.wrappers()) if (!wraps.count(n)) wraps[n] = v;

    std::map<std::string, std::string> renamed;
    std::set<int> touched;
    std::set<std::string> touchedOld;
    for (auto& ch : changes) {
        if (!ch.before.empty()) touchedOld.insert(ch.before);
        if (ch.after.empty()) continue;
        renamed[ch.after] = ch.before;
        touched.insert(now.find(ch.after));
    }
    Scripts scripts;
    for (auto& o : others) scripts.emplace(lower(o.substr(o.find_last_of('/') + 1)), o);

    // Files to look at: the changed ones, and those that can see a changed one
    struct Pair {
        int file = -1, old = -1;
        std::vector<Command> was, now;
    };
    std::vector<Pair> pairs;
    std::set<int> old;
    for (auto& t : touchedOld) old.insert(was.find(t));
    const std::vector<bool> sees = now.seeing(touched), saw = was.seeing(old);
    const bool preset = std::any_of(changes.begin(), changes.end(), [](const FileChange& c) { return fileType(c.before) == FileType::presets || fileType(c.after) == FileType::presets; });
    // an entry in the cache of CMake counts for every file that is read later. One in a toolchain is reported there.
    auto entries = [](Project& p, const std::string& path) {
        std::set<std::string> all;
        if (const int f = p.find(path); p.configured(f))
            for (auto& [n, vs] : p.read(f).vars.all()) if (n.find_first_of(" /") == std::string::npos) for (auto& v : vs) if (v.scope == Value::Scope::cache) all.insert(n + '\x1f' + v.text);
        return all;
    };
    const bool cached = now.toolchain(touched) || was.toolchain(old) || std::any_of(changes.begin(), changes.end(), [&](const FileChange& c) { return entries(was, c.before) != entries(now, c.after); });
    // the same for what belongs to a target or a script, but only for the files that name it
    std::set<std::string> named;
    auto things = [](Project& p, const std::string& path) {
        std::map<std::string, std::set<std::string>> all;
        if (const int f = p.find(path); f >= 0 && p.typeOf(f) == FileType::cmake && p.configured(f)) for (auto& [n, vs] : p.read(f).vars.all())
            for (auto* kind : {"PROPERTY/", "SOURCES/", "WRITTEN/", "GLOBAL/"}) if (startsWith(n, kind)) for (auto& v : vs) all[n].insert(v.text);
        return all;
    };
    for (auto& c : changes) {
        const auto a = things(was, c.before), b = things(now, c.after);
        for (auto* one : {&a, &b}) for (auto& [n, vs] : *one) if (const auto it = (one == &a ? b : a).find(n); it == (one == &a ? b : a).end() || it->second != vs) {
            const size_t from = n.find('/') + 1;
            named.insert(lower(n.substr(from, startsWith(n, "PROPERTY/") ? n.find('/', from) - from : std::string::npos)));
        }
    }
    std::map<std::string, Command> hits;
    std::map<std::vector<std::string>, Command> libraries;
    for (int f = 0; f < static_cast<int>(now.size()); ++f) {
        const std::string& path = now.path(f);
        if (bad.count(path)) continue;
        bool look = touched.count(f) > 0 || (preset && (now.typeOf(f) == FileType::cmake || now.typeOf(f) == FileType::tasks)) || (cached && now.typeOf(f) == FileType::cmake);
        const bool any = !now.read(f).commands.empty() || !now.read(f).calls.empty();
        if (!look && any && !changes.empty()) {
            look = now.enteredFrom(f, touched) || sees[static_cast<size_t>(f)] || now.handedFrom(f, touched) || (!named.empty() && now.typeOf(f) == FileType::cmake && now.mentions(f, named));
            if (!look && !touchedOld.empty())
                if (const int o = was.find(path); o >= 0) look = saw[static_cast<size_t>(o)];
        }
        if (!look && (!any || scripts.empty())) continue;
        Pair p;
        p.file = f;
        p.now = now.commands(f, wraps);
        if (!scripts.empty()) for (auto& c : p.now) if (c.cls != Command::Class::files) namedScripts(now, f, c, scripts, hits);
        // what changed in the libraries of a program that the build makes: a file, or the list of files
        auto below = [&](const Project* past, int o) {
            for (auto& c : p.now) {
                if (c.cls == Command::Class::files) continue;
                for (auto& dir : madeFrom(now, f, c)) {
                    std::vector<std::string> changed;
                    for (auto& o : others) if (startsWith(o, dir)) for (auto* e : {".cs", ".fs", ".vb"}) if (endsWith(lower(o), e)) changed.push_back(o);
                    if (!changed.empty()) libraries.emplace(changed, c);
                }
                if (std::none_of(c.values.begin(), c.values.end(), [](auto& v) { return startsWith(v.first, "SOURCES/"); })) continue;
                const auto all = now.libraryFiles(f, c);
                const auto had = past ? was.libraryFiles(o, c) : all;
                std::vector<std::string> changed;
                for (auto& x : all) if (!had.count(x) || std::find(others.begin(), others.end(), x) != others.end()) changed.push_back(x);
                if (!changed.empty()) libraries.emplace(changed, c);
            }
        };
        if (!look) { below(nullptr, -1); continue; }
        auto r = renamed.find(path);
        const std::string old = r == renamed.end() ? path : r->second;
        if (const int o = old.empty() ? -1 : was.find(old); o >= 0) {
            if (!was.read(o).error.empty() && touched.count(f)) rep.beyond.push_back("the old version of " + path + " could not be read, so every command in it counts as new");
            p.was = was.commands(o, wraps);
            p.old = o;
        }
        below(p.old < 0 ? nullptr : &was, p.old);
        pairs.push_back(std::move(p));
    }
    for (auto& p : pairs) if (now.cut(p.file) || (p.old >= 0 && was.cut(p.old))) rep.unread.push_back({now.path(p.file), 0, "there is more behind the variables of its commands than can be compared"});
    // files that are gone, for what moved out of them
    for (auto& ch : changes) {
        if (!ch.after.empty() || ch.before.empty()) continue;
        Pair p;
        p.was = was.commands(was.find(ch.before), wraps);
        pairs.push_back(std::move(p));
    }

    // what disappeared anywhere in the change, to recognise a move
    std::map<std::string, std::vector<std::string>> gone;
    for (auto& p : pairs) {
        std::set<std::string> here;
        for (auto& c : p.now) here.insert(key(c));
        for (auto& c : p.was) if (!here.count(key(c))) gone[key(c)].push_back(c.file);
    }

    std::map<std::string, size_t> known, turned;
    auto switched = [&](const Command& c, ValueChange v) {
        // one return() near the top is news for every include() below it
        const std::string where = v.name + '\x1f' + v.file, what = v.name == "file" && !v.before.empty() ? turn(v.before, v.after) : std::to_string(v.line) + '\x1f' + v.before + '\x1f' + v.after;
        auto [it, first] = known.emplace(where + '\x1f' + what, rep.switched.size());
        if (first) rep.switched.push_back({std::move(v), c, {}});
        else rep.switched[it->second].also.push_back({c.file, c.line});
    };

    std::set<std::string> fresh;  // commands reported anyway
    size_t pairsLeft = 2000000;   // how many commands are still compared word by word, long ones count more
    for (auto& p : pairs) {
        std::map<std::string, std::map<std::string, const Command*>> old;  // with the conditions around them
        std::set<std::string> here, said;
        for (auto& c : p.was) old[key(c)].emplace(c.condition, &c);
        for (auto& c : p.now) here.insert(key(c));
        struct Written {
            std::map<std::string, const Command*> in;  // the first in each folder
            const Command* gone = nullptr;             // the last that is not there any more
        };
        struct Left {
            std::vector<const Command*> all;
            size_t text = 0;  // how much of it there is
        };
        std::map<std::string, Written> written;  // by kind and text
        std::map<std::string, Left> left;        // those that are gone, by their kind
        for (auto& c : p.was) {
            Written& w = written[c.kind + '\x1f' + shownText(c)];
            w.in.emplace(c.folder, &c);
            if (here.count(key(c))) continue;
            w.gone = &c;
            left[c.kind].all.push_back(&c);
            left[c.kind].text += c.text.size();
        }
        for (auto& c : p.now) {
            const std::string k = key(c);
            if (auto o = old.find(k); o != old.end()) {
                if (c.cls == Command::Class::files) continue;
                const auto same = o->second.find(c.condition);
                if (same == o->second.end()) {
                    if (!said.insert(k + c.condition).second) continue;
                    std::string b;
                    size_t some = 0;
                    for (auto& [x, command] : o->second) {
                        if (++some > 20) { b += " | and " + std::to_string(o->second.size() - 20) + " more"; break; }
                        b += (b.empty() ? "" : " | ") + (x.empty() ? "always" : x);
                    }
                    const std::string when = c.condition.empty() ? "always" : c.condition;
                    auto [it, first] = turned.emplace(c.file + '\x1f' + turn(b, when), rep.conditions.size());
                    if (first) rep.conditions.push_back({c, b, when, {}});
                    else rep.conditions[it->second].also.push_back({c.file, c.line});
                } else if (p.old >= 0 && said.insert(k).second) {
                    if (touched.count(p.file) && c.cls == Command::Class::run) if (auto v = reordered(was.behind(p.old, same->second->decides, true), now.behind(p.file, c.decides, true))) {
                        Finding f;
                        f.command = c;
                        f.sameText = f.fewer = true;
                        f.changes.push_back(std::move(*v));
                        rep.settings.push_back(std::move(f));
                    }
                    const auto gates = now.gates(p.file, c);
                    for (auto& v : valueChanges(was.behind(gates), now.behind(gates))) if (switches(v)) switched(c, std::move(v));
                    const auto callers = was.callers(p.old, *same->second);
                    bool brought = false;
                    for (auto& v : valueChanges(callers, now.callers(p.file, c))) {
                        // the file that brings this one in was there, but nothing led to it
                        if (v.name == "reached") {
                            v.name = "file";
                            if (!v.after.empty() && v.before.empty() && !brought) switched(c, std::move(v));
                            continue;
                        }
                        // one more caller says little, unless all others were behind a condition
                        const auto had = texts(valuesOf(callers, v.name));
                        if (v.after.empty() || (!had.empty() && (v.name != "file" || had.count("always")))) continue;
                        v.before.clear();
                        for (auto& t : had) v.before += (v.before.empty() ? "" : " | ") + t;
                        brought = brought || v.name == "file";
                        switched(c, std::move(v));
                    }
                }
                continue;
            }
            if (!said.insert(k).second) continue;
            if (auto g = gone.find(k); g != gone.end() && !g->second.empty()) {
                rep.moved.push_back({c, g->second.back()});
                g->second.pop_back();
                continue;
            }
            // one more project with an SDK that others had, in the same version, is like one more with a package they had
            if (c.kind == "SDK package" && sdks.count(lower(c.text))) continue;
            Finding f;
            const Command* same = nullptr;
            bool rewrite = false, less = false;
            if (const auto all = written.find(c.kind + '\x1f' + shownText(c)); all != written.end()) {
                // one that is still there did not change its folder, this is another one
                const auto o = all->second.in.find(c.folder);
                same = o != all->second.in.end() ? o->second : all->second.gone;
            }
            if (same) {
                f.sameText = true;
                f.sameFolder = same->folder == c.folder;
                f.changes = valueChanges(*same, c);
                if (f.changes.empty()) {
                    // one of several values went away, so that another one can decide now
                    const Values program = now.behind(p.file, c.decides, true);
                    for (auto& [n, vs] : same->values) {
                        const auto had = texts(&vs), has = texts(valuesOf(c.values, n));
                        if (had == has || has.empty() || !program.count(n)) continue;
                        const Value& v = c.values.at(n).front();
                        f.changes.push_back({v.name, v.file, v.line, joined(had), joined(has)});
                    }
                    if (f.changes.empty()) continue;
                    f.command = c;
                    f.fewer = true;
                    rep.settings.push_back(std::move(f));
                    continue;
                }
            } else {
                double best = 0.5;
                const Command* before = nullptr;
                // with this many the command counts as new, and nothing is said about the one it replaces
                if (const auto all = left.find(c.kind); all != left.end()) if (const size_t cost = all->second.all.size() * (1 + c.text.size() / 200) + all->second.text / 200; cost <= pairsLeft) {
                    pairsLeft -= cost;
                    for (auto* o : all->second.all) if (const double l = likeness(*o, c); l >= best) { best = l; before = o; }
                }
                if (before) {
                    f.was = before->text;
                    f.changes = valueChanges(*before, c);
                    less = narrower(*before, c) || sorted(*before, c);
                    // that says nothing about a value which changed as well
                    const bool other = less && std::any_of(f.changes.begin(), f.changes.end(), [](const ValueChange& v) { return !v.after.empty(); });
                    less = less && !other;
                    rewrite = plainRewrite(*before, c) && std::all_of(f.changes.begin(), f.changes.end(), [&](const ValueChange& v) { return plainChange(v, own); });
                    if (!rewrite && !other) f.changes.clear();
                }
            }
            f.command = c;
            // unset() has no value of its own, it lets another one through
            f.fewer = same && std::all_of(f.changes.begin(), f.changes.end(), [](const ValueChange& v) { return v.after == "(unset)"; });
            const bool setting = f.fewer || less || ((same || rewrite) && onlySetting(now, p.file, f, own));
            if (!setting && c.cls != Command::Class::files) fresh.insert(c.file + ":" + std::to_string(c.line));
            (c.cls == Command::Class::files ? rep.fileWork : setting ? rep.settings : rep.findings).push_back(std::move(f));
        }
    }
    // the same condition written around the same command in many files
    std::map<std::string, size_t> around;
    std::vector<Conditional> once;
    for (auto& x : rep.conditions) {
        auto [it, first] = around.emplace(key(x.command) + '\x1e' + x.before + '\x1e' + x.after + '\x1e' + std::to_string(x.also.size()), once.size());
        if (first) once.push_back(std::move(x));
        else once[it->second].same.push_back({x.command.file, x.command.line});
    }
    rep.conditions = std::move(once);
    // a package counts as new when no build file named it before
    std::set<std::string> packages;
    for (int f = 0; f < static_cast<int>(was.size()); ++f)
        for (auto& p : was.read(f).packages) if (p.adds) packages.insert(p.key());
    for (int f : touched) {
        if (f < 0) continue;
        for (auto& p : now.read(f).packages)
            if (p.adds && packages.insert(p.key()).second) rep.packages.push_back({now.path(f), p});
    }

    // The lock files name what comes along with a package, and what has to be in it.
    // One that is there for the first time has nothing to be compared with.
    std::map<std::string, std::map<std::string, std::set<std::string>>> locks;
    for (int f = 0; f < static_cast<int>(was.size()); ++f) for (auto& l : was.read(f).locked) locks[lower(l.package.name)][l.package.version].insert(l.content);
    std::set<std::string> saidLocked;
    for (int f : touched) {
        if (f < 0 || now.read(f).locked.empty() || was.find(renamed[now.path(f)]) < 0) continue;
        for (auto& l : now.read(f).locked) {
            const std::string n = lower(l.package.name);
            const auto had = locks.find(n);
            const bool same = had != locks.end() && had->second.count(l.package.version) > 0, content = same && !l.content.empty() && !had->second[l.package.version].count(l.content);
            // the others are named by a project, and listed for it
            if ((l.named && !content) || (same && !content) || (!content && packages.count(n)) || !saidLocked.insert(n + ' ' + l.package.version).second) continue;
            if (had == locks.end()) { rep.packages.push_back({now.path(f), l.package}); continue; }
            NewVersion v{now.path(f), l.package, "", {}};
            if (content) { v.before = l.package.version; v.package.version += " with other content"; }
            else for (auto& [x, c] : had->second) v.before += (v.before.empty() ? "" : " | ") + x;
            rep.versions.push_back(std::move(v));
        }
    }

    // central package management keeps the version in another file
    std::unordered_map<std::string, std::vector<std::pair<int, const Package*>>> central;
    if (std::any_of(rep.packages.begin(), rep.packages.end(), [](const NewPackage& p) { return p.package.version.empty(); }))
        for (int f = 0; f < static_cast<int>(now.size()); ++f) for (auto& x : now.read(f).packages) if (!x.adds) central[x.key()].emplace_back(f, &x);
    for (auto& p : rep.packages) if (p.package.version.empty()) {
        std::set<std::string> all;
        if (const auto it = central.find(p.package.key()); it != central.end()) for (auto& [f, x] : it->second) all.merge(now.filled(f, x->version));
        for (auto& v : all) p.package.version += (p.package.version.empty() ? "" : " | ") + v;
    }

    // the same for its versions, wherever they are written
    // Package.resolved has the version that was taken, a project the ones that would do
    auto versionKey = [](const Project& p, int f, const Package& x) { return x.key() + (p.typeOf(f) == FileType::swiftpins ? "\x1fpin" : ""); };
    using Versions = std::map<std::string, std::set<std::string>>;
    auto versions = [&](Project& p, int f, bool tools) {
        Versions out;
        for (auto& x : tools ? p.read(f).tools : p.read(f).packages) if (!x.version.empty())
            for (auto& v : p.filled(f, x.version)) out[versionKey(p, f, x)].insert(v);
        return out;
    };
    if (std::any_of(changes.begin(), changes.end(), [](const FileChange& c) { return !c.after.empty(); }))
        for (const bool tools : {false, true}) {
            Versions had;
            for (int f = 0; f < static_cast<int>(was.size()); ++f)
                for (auto& [n, all] : versions(was, f, tools)) had[n].insert(all.begin(), all.end());
            std::map<std::string, size_t> said;
            std::map<int, Versions> ofFile;
            auto& list = tools ? rep.tools : rep.versions;
            for (int f = 0; f < static_cast<int>(now.size()); ++f) for (auto& p : tools ? now.read(f).tools : now.read(f).packages) {
                const auto old = had.find(versionKey(now, f, p));
                if (p.version.empty() || (!tools && old == had.end())) continue;
                std::set<std::string> added;
                for (auto& v : now.filled(f, p.version)) if (old == had.end() || !(old->second.count(v) || (endsWith(v, withoutBuild) && old->second.count(v.substr(0, v.size() - std::string(withoutBuild).size()))))) added.insert(v);
                if (added.empty()) continue;
                NewVersion v{now.path(f), p, "", {}};
                v.package.version = joined(added);
                if (old != had.end()) {
                    // what this file had, or else what any had
                    const auto r = renamed.find(v.file);
                    const int o = was.find(r == renamed.end() ? v.file : r->second);
                    if (!ofFile.count(o)) ofFile[o] = o < 0 ? Versions{} : versions(was, o, tools);
                    const Versions& mine = ofFile[o];
                    const auto here = mine.find(versionKey(now, f, p));
                    std::set<std::string> dropped = here == mine.end() ? old->second : here->second;
                    for (auto& x : now.filled(f, p.version)) dropped.erase(x);
                    v.before = joined(dropped.empty() ? old->second : dropped);
                }
                // the line that changed is the one of the property then
                if (p.version.find('$') != std::string::npos)
                    for (auto& c : now.behind(f, p.version)) for (auto& x : c.second)
                        if (added.count(x.text)) { v.file = x.file; v.package.line = x.line; }
                auto [it, first] = said.emplace(lower(p.name) + '\x1f' + v.before + '\x1f' + v.package.version, list.size());
                if (first) { list.push_back(std::move(v)); continue; }
                auto& have = list[it->second];
                if (have.file != v.file && std::none_of(have.same.begin(), have.same.end(), [&](const Place& x) { return x.file == v.file; })) have.same.push_back({v.file, v.package.line});
            }
        }
    // a tool that the build starts is a program like any other
    if (!rep.tools.empty()) {
        std::vector<Command> all;
        for (int f = 0; f < static_cast<int>(now.size()); ++f) for (auto& c : now.commands(f, wraps)) if (c.cls != Command::Class::files) all.push_back(std::move(c));
        std::unordered_map<std::string, size_t> firstWith;
        for (size_t i = 0; i < all.size(); ++i) for (auto& w : toolWords(all[i])) firstWith.emplace(w, i);
        std::vector<NewVersion> rest;
        for (auto& t : rep.tools) {
            size_t first = all.size();
            for (auto& n : namesOf(t.package)) if (const auto it = firstWith.find(n); it != firstWith.end()) first = std::min(first, it->second);
            const auto by = all.begin() + static_cast<std::ptrdiff_t>(first);
            if (by == all.end()) { rest.push_back(std::move(t)); continue; }
            Finding f;
            f.command.file = t.file;
            f.command.line = t.package.line;
            f.command.kind = ".NET tool";
            f.command.text = f.command.decides = t.package.name + "/" + t.package.version;
            f.command.cls = Command::Class::download;
            f.command.notes.push_back("started by the command at " + by->file + ":" + std::to_string(by->line));
            if (!t.before.empty()) f.was = t.package.name + "/" + t.before;
            f.same = std::move(t.same);
            rep.findings.push_back(std::move(f));
        }
        rep.tools = std::move(rest);
    }

    for (auto& [file, c] : hits)
        if (!fresh.count(c.file + ":" + std::to_string(c.line))) rep.scripts.push_back({file, c});
    // one line for each program, whatever the number of files
    for (auto& [files, c] : libraries)
        if (!fresh.count(c.file + ":" + std::to_string(c.line))) rep.libraries.push_back({c, files});

    auto order = [](const Finding& a, const Finding& b) {
        return a.command.file != b.command.file ? a.command.file < b.command.file : a.command.line < b.command.line;
    };
    if (before.files.empty()) tellWhen(now, rep.findings);
    for (auto* v : {&rep.findings, &rep.fileWork, &rep.settings}) {
        std::stable_sort(v->begin(), v->end(), order);
        group(*v);
    }
    bundle(rep.findings, before);
    if (bumps) rep.bumps = bumped(was, now, renamed);
    return rep;
}
