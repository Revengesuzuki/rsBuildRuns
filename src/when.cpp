// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

#include "compare.hpp"
#include "text.hpp"

// Visual Studio and other editors run a part of the build to find out what is in a C# project, as soon as it is opened.
// These are the targets that ran when those editors ask for were built with the settings they use, with the .NET SDK 10.0.116.
static const std::set<std::string> whenOpened{
    "_addoutputpathtoglobalpropertiestoremove", "_beforevbcscorecompile", "_calculateisvstesttestproject", "_checkforaspireworkloaddeprecation",
    "_checkforeoltargetframeworks", "_checkforeolworkloads", "_checkforlanguageandfeaturecombinationsupport", "_checkformissingworkload",
    "_checkfornotrecommendednetstandardversion", "_checkforobsoletedotnetclitoolreferences", "_checkfortransitivewindowsdesktopdependencies",
    "_checkforunsupportedcppnetcoreversion", "_checkforunsupportednetcoreversion", "_checkforunsupportednetstandardversion",
    "_checkforunsupportedtargetframework", "_checkforunsupportedtargetframeworkandfeaturecombination", "_checkforunsupportedtargetplatformidentifier",
    "_checkmicrosoftnetcompilerstoolsetframeworkpackagereference", "_checkmicrosoftnetsdkcompilerstoolsetpackageexists",
    "_codeanalysistreatwarningsaserrors", "_collecttargetframeworkfortelemetry", "_computenonexistentfileproperty", "_computepackagereferencepublish",
    "_computeskipanalyzers", "_computetoolpackinputstoprocessframeworkreferences", "_createapphost", "_createcomhost",
    "_defaultmicrosoftnetplatformlibrary", "_disablediagnostictracing", "_generatecompiledependencycache", "_generatecompileinputs",
    "_generatesourcelinkfile", "_getijwhostpaths", "_getprojectreferenceplatformproperties", "_getprojectreferencetargetframeworkproperties",
    "_getusersecretsassemblyattribute", "_handlepackagefileconflicts", "_initializesourcecontrolinformationfromsourcecontrolmanager",
    "_normalizetargetplatformversion", "_resolvecompilerversion", "_setembeddedfilesfromsourcecontrolmanageruntrackedfiles",
    "_setembeddedwin32manifestproperties", "_setexternalwin32manifestproperties", "_setpathmapfromsourceroots",
    "_setprefernativearm64win32manifestproperties", "_settargetframeworkmonikerattribute", "_sourcelinkhassingleprovider",
    "_splitprojectreferencesbyfileexistence", "_timestampaftercompile", "_timestampbeforecompile", "_touchlastbuildwithskipanalyzers",
    "_verifypackreleaseconfigurations", "addimplicitdefineconstants", "addsourcerevisiontoinformationalversion", "addtransitiveframeworkreferences",
    "addwindowssdkknownframeworkreferences", "adjustdefaultplatformtargetfornetframeworkexewithnonativecopylocalitems", "aftercompile",
    "afterresolvereferences", "applyimplicitversions", "assignlinkmetadata", "assignprojectconfiguration", "beforecompile", "beforeresolvereferences",
    "checkforduplicateitems", "checkforimplicitpackagereferenceoverrides", "collectframeworkreferences", "collectpackagedownloads",
    "collectpackagereferences", "compile", "corecompile", "coregenerateassemblyinfo", "createcompilergeneratedfilesoutputpath",
    "creategeneratedassemblyinfoinputscachefile", "expandsdkreferences", "findinvalidprojectreferences", "findreferenceassembliesforreferences",
    "generateadditionalsources", "generateassemblyinfo", "generatebindingredirects", "generatebindingredirectsupdateappconfig", "generateglobalusings",
    "generatemsbuildeditorconfigfile", "generatemsbuildeditorconfigfilecore", "generatemsbuildeditorconfigfileshouldrun",
    "generatenetcompatibledefineconstants", "generateplatformcompatibledefineconstants", "generatesourcelinkfile", "generatesupportedruntime",
    "generatetargetframeworkdefineconstants", "generatetargetframeworkmonikerattribute", "generatetargetplatformdefineconstants",
    "getassemblyattributes", "getassemblyversion", "getframeworkpaths", "getinstalledsdklocations", "getreferenceassemblypaths",
    "ignorejavascriptoutputassembly", "includetargetingpackreference", "includetransitiveprojectreferences", "initializesourcecontrolinformation",
    "initializesourcecontrolinformationfromsourcecontrolmanager", "prepareforbuild", "prepareprojectreferences", "processframeworkreferences",
    "resolveassemblyreferences", "resolveassemblyreferencesdesigntime", "resolvecodeanalysisruleset", "resolvecomreferences",
    "resolvecomreferencesdesigntime", "resolveframeworkreferences", "resolvekeysource", "resolvelockfileanalyzers", "resolvelockfilecopylocalfiles",
    "resolvelockfilereferences", "resolvenativereferences", "resolveoffbydefaultanalyzers", "resolvepackageassets",
    "resolvepackagedependenciesdesigntime", "resolvepackagedependenciesforbuild", "resolveprojectreferences", "resolveprojectreferencesdesigntime",
    "resolvereferences", "resolveruntimepackassets", "resolvesdkreferences", "resolvetargetingpackassets", "runproducecontentassets",
    "runresolvepackagedependencies", "setwin32manifestproperties", "shimreferencepathswhencommontargetsdoesnotunderstandreferenceassemblies",
    "sourcecontrolmanagerpublishtranslatedurls", "translateazurereposgiturlsinsourcecontrolinformation",
    "translatebitbucketgiturlsinsourcecontrolinformation", "translategithuburlsinsourcecontrolinformation",
    "translategitlaburlsinsourcecontrolinformation", "validateexecutablereferences",};

static std::vector<std::string> names(Project& p, int file, const std::string& list) {
    std::vector<std::string> out;
    for (std::string t : list.find("$(") == std::string::npos ? std::set<std::string>{list} : p.filled(file, list)) {
        std::replace(t.begin(), t.end(), ';', ' ');
        for (auto& w : words(lower(t))) out.push_back(w);
    }
    return out;
}

// Does the target say that it does not run then? Only when nothing else in the condition can turn that around.
static bool staysOut(const BuildTarget& t) {
    std::string c = lower(t.condition);
    for (char& x : c) if (x == '(' || x == ')') x = ' ';
    const auto all = words(c);
    if (std::find(all.begin(), all.end(), "or") != all.end()) return false;
    c = lower(t.condition);
    std::erase_if(c, [](char x) { return x == '\'' || x == '"' || x == ' ' || x == '\t' || x == '\r' || x == '\n'; });
    const std::string says = "$(designtimebuild)!=true";
    for (size_t at = 0; (at = c.find(says, at)) != std::string::npos; at += says.size()) {
        const std::string rest = c.substr(at + says.size());
        if (c.find("!(") == std::string::npos && (rest.empty() || rest[0] == ')' || startsWith(rest, "and"))) return true;
    }
    return false;
}
static bool staysOut(Project& p, int file, const std::string& target) {
    bool any = false;
    for (auto& t : p.read(file).targets) if (t.name == target) { if (!staysOut(t)) return false; any = true; }
    return any;
}
// Stands for whatever a build is started with, for InitialTargets
static const char* const always = "*";

// The targets that run then, and the tasks in them. A name counts for all projects, whichever of them it stands in.
struct Opened {
    std::set<std::string> targets, tasks;
    // What an editor asks for in a C++ project is not known here, so those only count when it is sure
    bool runs(const std::string& target, bool cpp) const { return targets.count(target) || (!cpp && (whenOpened.count(target) || startsWith(target, "addglobalanalyzerconfigforpackage_"))); }
};
static bool cppProject(const std::string& path) { return endsWith(path, ".vcxproj") || endsWith(path, ".vcxitems"); }
static Opened opened(Project& p) {
    struct One {
        std::string name;
        std::vector<std::string> hooks, depends;
        const std::set<std::string>* tasks;
        bool cpp = false, runs = false;
    };
    std::vector<One> all;
    for (int f = 0; f < static_cast<int>(p.size()); ++f) for (auto& t : p.read(f).targets) {
        if (staysOut(t)) continue;
        all.push_back({lower(t.name), names(p, f, t.hooks), names(p, f, t.depends), &t.tasks, cppProject(lower(p.path(f)))});
    }
    std::unordered_map<std::string, std::vector<One*>> after, named;
    for (auto& t : all) {
        for (auto& h : t.hooks) after[h].push_back(&t);
        named[t.name].push_back(&t);
    }
    Opened o;
    std::vector<One*> todo;
    auto start = [&](One* t) { if (!t->runs) { t->runs = true; todo.push_back(t); } };
    for (auto& t : all) if (o.runs(t.name, t.cpp) || std::any_of(t.hooks.begin(), t.hooks.end(), [&](const std::string& h) { return h == always || o.runs(h, t.cpp); })) start(&t);
    while (!todo.empty()) {
        One* t = todo.back();
        todo.pop_back();
        o.tasks.insert(t->tasks->begin(), t->tasks->end());
        if (!t->name.empty()) t->depends.push_back(t->name);
        for (auto& d : t->depends) if (o.targets.insert(d).second) for (auto* list : {&after, &named}) if (const auto it = list->find(d); it != list->end()) for (One* x : it->second) start(x);
    }
    return o;
}

// A function with one of these names runs in its place
static const std::set<std::string> ofCmake{
    "add_compile_definitions", "add_compile_options", "add_custom_command", "add_custom_target", "add_definitions", "add_dependencies", "add_executable", "add_library", "add_link_options",
    "add_subdirectory", "add_test", "aux_source_directory", "build_command", "cmake_file_api", "cmake_host_system_information", "cmake_instrumentation", "cmake_language", "cmake_minimum_required",
    "cmake_parse_arguments", "cmake_path", "cmake_pkg_config", "cmake_policy", "configure_file", "create_test_sourcelist", "define_property", "enable_language", "enable_testing", "execute_process",
    "exec_program", "export", "file", "find_file", "find_library", "find_package", "find_path", "find_program", "fltk_wrap_ui", "get_cmake_property", "get_directory_property",
    "get_filename_component", "get_property", "get_source_file_property", "get_target_property", "get_test_property", "include", "include_directories", "include_external_msproject",
    "include_guard", "include_regular_expression", "install", "install_files", "install_programs", "install_targets", "link_directories", "link_libraries", "list", "load_cache", "load_command",
    "make_directory", "mark_as_advanced", "math", "message", "option", "project", "qt_wrap_cpp", "qt_wrap_ui", "remove", "remove_definitions", "separate_arguments", "set",
    "set_directory_properties", "set_property", "set_source_files_properties", "set_target_properties", "set_tests_properties", "site_name", "source_group", "string", "subdir_depends", "subdirs",
    "target_compile_definitions", "target_compile_features", "target_compile_options", "target_include_directories", "target_link_directories", "target_link_libraries", "target_link_options",
    "target_precompile_headers", "target_sources", "try_compile", "try_run", "unset", "use_mangled_mesa", "utility_source", "variable_requires", "variable_watch", "write_file"};

// Scripts of CMake that something names without a plain include()
struct Mentions {
    std::set<std::string> scripts;      // by the last part of their path, in the value of a variable or a preset
    std::vector<std::string> endings;   // include(x-${a}.cmake) can be any of these
    std::set<std::string> functions;    // that a statement calls in its own way, as variable_watch() does
};
static void scriptsIn(const std::string& text, std::set<std::string>& out) {
    const std::string l = lower(text);
    for (size_t at = 0; (at = l.find(".cmake", at)) != std::string::npos; at += 6) {
        const size_t from = l.find_last_of("/\\ \t\n;\"'()<>{}=,:|", at);
        out.insert(l.substr(from == std::string::npos ? 0 : from + 1, at + 6 - (from == std::string::npos ? 0 : from + 1)));
    }
}
static Mentions mentions(Project& p, const std::vector<Finding>& all) {
    Mentions m;
    for (int f = 0; f < static_cast<int>(p.size()); ++f) {
        for (auto& [n, vs] : p.read(f).vars.all()) for (auto& v : vs) scriptsIn(v.text, m.scripts);
        for (auto& v : p.read(f).cache) scriptsIn(v.text, m.scripts);
        if (p.typeOf(f) == FileType::cmake) for (auto& l : p.read(f).links) if (!l.below) if (const size_t v = l.target.rfind('}'); v != std::string::npos && l.target.find('/', v) == std::string::npos) {
            bool open = false;
            for (auto& t : p.filled(f, l.target)) if (t.find('$') == std::string::npos && t.find('*') == std::string::npos) scriptsIn(endsWith(lower(t), ".cmake") ? t : t + ".cmake", m.scripts); else open = true;
            if (open) m.endings.push_back(lower(l.target.substr(v + 1)));
        }
    }
    for (auto& f : all) if (f.command.kind == "variable_watch" || startsWith(f.command.kind, "cmake_language")) for (auto& w : words(lower(f.command.text))) m.functions.insert(w);
    return m;
}

static bool any(const std::string& text, std::initializer_list<const char*> starts) {
    return std::any_of(starts.begin(), starts.end(), [&](const char* s) { return startsWith(text, s); });
}

// loose: gets the name of the script when nothing here includes it
static Command::When when(Project& p, const Command& c, const Opened& open, const Mentions& named, std::string& loose) {
    using When = Command::When;
    const std::string kind = lower(c.by.empty() ? c.kind : c.by), path = lower(c.file);
    const int file = p.find(c.file);
    if (any(kind, {"task that starts"})) return When::opened;
    // a name for a program or a folder, or an option. What uses it stands somewhere else.
    if (any(kind, {"tool setting", "search folder", "compiler option", "environment", "package folder", "name of the product", "folder for the product"})) return When::setting;
    if (file < 0) return When::built;
    const FileType type = p.typeOf(file);
    const Values by = p.callers(file, c);
    if (type == FileType::cmake) {
        const std::string function = c.function >= 0 ? p.read(file).functions[static_cast<size_t>(c.function)].name : "";
        const bool called = c.function < 0 || by.count("function " + function) || ofCmake.count(lower(function)) || named.functions.count(lower(function));
        if (any(kind, {"install(", "cpack"}) || !called || (!c.target.empty() && !by.count("target " + c.target))) return When::asked;
        const When runs = any(kind, {"add_custom_", "externalproject_", "externaldata_", "protobuf_generate"}) ? When::built : When::configured;
        // a script that nothing here includes, mostly one for "cmake -P". What find_package and enable_language look up is not named by its file.
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (!endsWith(name, ".cmake") || by.count("file") || startsWith(name, "find") || startsWith(name, "cmake") || forPorts(c.file)) return runs;
        for (auto* end : {"config.cmake", "configversion.cmake", "config-version.cmake"}) if (endsWith(name, end)) return runs;
        for (auto* folder : {"platform/", "compiler/"}) if (("/" + path).find(std::string("/") + folder) != std::string::npos) return runs;
        for (auto& end : named.endings) if (endsWith(name, end) || endsWith(name, end + ".cmake")) return runs;
        loose = name;
        return runs;
    }
    if (type == FileType::tasks || type == FileType::scheme) return When::asked;
    if (type == FileType::presets || type == FileType::vcpkg || type == FileType::swiftpackage || type == FileType::swiftpins || type == FileType::swiftsources || type == FileType::globaljson || type == FileType::tools)
        return kind.find("plug-in") != std::string::npos ? When::built : When::configured;
    if (type != FileType::msbuild || olderProject(path)) return When::built;
    if (any(kind, {"analyzer", "comfilereference"})) return When::opened;
    if (endsWith(path, "nuget.config") || kind == "sdk package" || kind == "package source") return When::configured;
    if (!c.within.empty()) {
        if (open.runs(lower(c.within), cppProject(path)) && !staysOut(p, file, c.within)) return When::opened;
        return !c.target.empty() && !by.count("target " + c.target) ? When::asked : When::built;
    }
    if (any(kind, {"usingtask", "inline task "})) {
        const std::string task = startsWith(kind, "inline task ") ? kind.substr(12) : lower(c.text.substr(0, c.text.find(" from ")));
        if (open.tasks.count(task.substr(task.find_last_of('.') + 1))) return When::opened;
    }
    return When::built;
}

void tellWhen(Project& p, std::vector<Finding>& all) {
    using When = Command::When;
    const Opened open = opened(p);
    const Mentions named = mentions(p, all);
    std::vector<std::string> loose(all.size());
    std::vector<std::set<std::string>> starts(all.size());
    std::set<std::string> left;
    for (size_t i = 0; i < all.size(); ++i) {
        all[i].command.when = when(p, all[i].command, open, named, loose[i]);
        if (!loose[i].empty()) left.insert(loose[i]);
    }
    if (left.empty()) return;
    for (size_t i = 0; i < all.size(); ++i) {
        const Command& c = all[i].command;
        scriptsIn(c.text, starts[i]);
        for (auto& [n, vs] : c.values) for (auto& v : vs) scriptsIn(v.text, starts[i]);
    }
    // A script runs when the command does that starts it, and that one can stand in such a script as well.
    std::map<std::string, When> known;
    for (bool more = true; more;) {
        more = false;
        for (size_t i = 0; i < all.size(); ++i) {
            const Command& c = all[i].command;
            const auto in = known.find(loose[i]);
            if (!loose[i].empty() && in == known.end()) continue;
            When at = c.when == When::setting ? When::configured : c.when;
            if (!loose[i].empty() && in->second > at) at = in->second;
            for (auto& s : starts[i]) if (left.count(s) && s != loose[i]) if (auto [it, fresh] = known.emplace(s, at); fresh || at < it->second) { it->second = at; more = true; }
        }
    }
    for (size_t i = 0; i < all.size(); ++i) if (!loose[i].empty()) {
        When& now = all[i].command.when;
        if (now == When::setting) continue;
        const auto by = known.find(loose[i]);
        // one that is only in a variable can be for anything, a toolchain or what project() includes
        const When from = by != known.end() ? by->second : named.scripts.count(loose[i]) ? When::configured : When::asked;
        if (from > now) now = from;
    }
}
