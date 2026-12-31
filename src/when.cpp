// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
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

// Does the target say that it does not run then?
static bool staysOut(const BuildTarget& t) {
    const std::string c = lower(t.condition);
    return c.find("designtimebuild") != std::string::npos && c.find("!=") != std::string::npos;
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

static bool any(const std::string& text, std::initializer_list<const char*> starts) {
    return std::any_of(starts.begin(), starts.end(), [&](const char* s) { return startsWith(text, s); });
}

static Command::When when(Project& p, const Command& c, const Opened& open) {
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
        if (any(kind, {"install(", "cpack"}) || (c.function >= 0 && !by.count("function " + p.read(file).functions[static_cast<size_t>(c.function)].name)) || (!c.target.empty() && !by.count("target " + c.target))) return When::asked;
        // a script that nothing here includes, mostly one for "cmake -P". What find_package looks up is not named by its file.
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (endsWith(name, ".cmake") && !by.count("file") && !startsWith(name, "find") && !endsWith(name, "config.cmake")) return When::asked;
        return any(kind, {"add_custom_", "externalproject_", "externaldata_", "protobuf_generate"}) ? When::built : When::configured;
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
    const Opened open = opened(p);
    for (auto& f : all) f.command.when = when(p, f.command, open);
}
