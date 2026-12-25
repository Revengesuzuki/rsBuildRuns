// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Without arguments it is a test: a list of ways to hide a command, and what rsBuildRuns makes of them.
// With a repository it makes one small change at a time to the build files of a real project and looks whether rsBuildRuns
// reports it. The files are changed in memory only, and nothing is run.
//   misses <repo> <changes of each kind> [seed] > result.tsv
#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <regex>

#include "check.hpp"
#include "text.hpp"

namespace {
std::mt19937 dice;
size_t pick(size_t n) { return dice() % n; }
using Text = std::optional<std::string>;

// Where a CMake statement starts. Written apart from the program's own reader, so that both do not make the same mistake.
struct Statement {
    size_t at = 0, end = 0;
    std::string name;
};
std::vector<Statement> statements(const std::string& s) {
    std::vector<Statement> out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '#') {
            size_t q = i + 1;
            if (q < s.size() && s[q] == '[') {
                while (++q < s.size() && s[q] == '=') {}
                if (q < s.size() && s[q] == '[') {
                    const std::string close = "]" + std::string(q - i - 2, '=') + "]";
                    i = s.find(close, q);
                    if (i == std::string::npos) return out;
                    i += close.size();
                    continue;
                }
            }
            i = s.find('\n', i);
            if (i == std::string::npos) return out;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(s[i])) && s[i] != '_') { ++i; continue; }
        Statement k;
        k.at = i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
        k.name = lower(s.substr(k.at, i - k.at));
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        if (i >= s.size() || s[i] != '(') continue;
        int depth = 0;
        bool quoted = false;
        for (; i < s.size(); ++i) {
            const char c = s[i];
            if (c == '\\') { ++i; continue; }
            if (c == '"') quoted = !quoted;
            else if (quoted) continue;
            else if (c == '#') { i = s.find('\n', i); if (i == std::string::npos) return out; }
            else if (c == '(') ++depth;
            else if (c == ')' && --depth == 0) { ++i; break; }
        }
        k.end = i;
        out.push_back(std::move(k));
    }
    return out;
}

const std::regex command("\\bCOMMAND\\s+([^\\s()\"]+)"), address("https?://[^/\\s\"$;)]+"), tag("\\bGIT_TAG\\s+([^\\s()\"]+)"), folder("\\bWORKING_DIRECTORY\\s+(\"[^\"]*\"|[^\\s()\"]+)");

bool runs(const std::string& n) { return n == "execute_process" || n == "add_custom_command" || n == "add_custom_target"; }
bool fetches(const std::string& n) { return n == "fetchcontent_declare" || n == "externalproject_add" || n == "cpmaddpackage" || n == "file"; }

// One match of the expression inside one statement of the right kind, and what to put there
Text inside(const std::string& s, bool (*kind)(const std::string&), const std::regex& what, size_t group, const std::function<std::string(const std::string&)>& with) {
    std::vector<std::pair<size_t, size_t>> found;
    for (auto& k : statements(s)) {
        if (!kind(k.name)) continue;
        std::string t = s.substr(k.at, k.end - k.at);
        if (k.name == "file" && t.find("DOWNLOAD") == std::string::npos) continue;
        // a target that only collects others runs nothing
        if (runs(k.name) && t.find("COMMAND") == std::string::npos) continue;
        // a comment is not a place for a command
        for (size_t p = 0; (p = t.find('#', p)) != std::string::npos;) for (; p < t.size() && t[p] != '\n'; ++p) t[p] = ' ';
        for (std::sregex_iterator it(t.begin(), t.end(), what), e; it != e; ++it) found.emplace_back(k.at + static_cast<size_t>(it->position(group)), it->length(group));
    }
    if (found.empty()) return {};
    const auto [at, n] = found[pick(found.size())];
    return s.substr(0, at) + with(s.substr(at, n)) + s.substr(at + n);
}
Text insert(const std::string& s, const std::string& line) {
    const auto all = statements(s);
    if (all.empty()) return {};
    const size_t at = all[pick(all.size())].at;
    return s.substr(0, at) + line + "\n" + s.substr(at);
}
Text before(const std::string& s, const std::string& mark, const std::string& text) {
    const size_t p = s.rfind(mark);
    if (p == std::string::npos) return {};
    return s.substr(0, p) + text + "\n" + s.substr(p);
}
Text replaceOne(const std::string& s, const std::regex& what, size_t group, const std::function<std::string(const std::string&)>& with) {
    std::vector<std::pair<size_t, size_t>> found;
    for (std::sregex_iterator it(s.begin(), s.end(), what), e; it != e; ++it) found.emplace_back(it->position(group), it->length(group));
    if (found.empty()) return {};
    const auto [at, n] = found[pick(found.size())];
    // not in a comment
    const size_t open = s.rfind("<!--", at), close = s.rfind("-->", at);
    if (open != std::string::npos && (close == std::string::npos || close < open)) return {};
    return s.substr(0, at) + with(s.substr(at, n)) + s.substr(at + n);
}

// The program is in a variable: change what the variable is set to
Text cmakeVariable(const std::string& s) {
    std::vector<std::string> names;
    static const std::regex use("\\bCOMMAND\\s+\\$\\{(\\w+)\\}");
    const auto all = statements(s);
    for (auto& k : all) {
        if (!runs(k.name)) continue;
        const std::string t = s.substr(k.at, k.end - k.at);
        for (std::sregex_iterator it(t.begin(), t.end(), use), e; it != e; ++it) names.push_back((*it)[1]);
    }
    std::vector<std::pair<size_t, size_t>> found;
    for (auto& k : all) {
        if (k.name != "set") continue;
        const std::string t = s.substr(k.at, k.end - k.at);
        std::smatch m;
        if (!std::regex_search(t, m, std::regex("\\(\\s*(\\w+)\\s+([^\\s()]+)"))) continue;
        if (std::find(names.begin(), names.end(), m[1]) != names.end()) found.emplace_back(k.at + static_cast<size_t>(m.position(2)), m.length(2));
    }
    if (found.empty()) return {};
    const auto [at, n] = found[pick(found.size())];
    return s.substr(0, at) + "added_tool" + s.substr(at + n);
}
Text msbuildVariable(const std::string& s) {
    static const std::regex use("<Exec[^>]*Command=\"(?:&quot;)?\\$\\((\\w+)\\)");
    std::vector<std::string> names;
    for (std::sregex_iterator it(s.begin(), s.end(), use), e; it != e; ++it) names.push_back((*it)[1]);
    if (names.empty()) return {};
    return replaceOne(s, std::regex("<" + names[pick(names.size())] + "(?: [^>]*)?>([^<]+)</"), 1, [](const std::string&) { return "added_tool"; });
}

struct Kind {
    FileType type;
    const char* name;
    std::function<Text(const std::string&)> change;
};
std::string added(const std::string&) { return "added_tool"; }
const std::vector<Kind> kinds{
    {FileType::cmake, "new execute_process", [](auto& s) { return insert(s, "execute_process(COMMAND added_tool x)"); }},
    {FileType::cmake, "new custom target", [](auto& s) { return insert(s, "add_custom_target(added ALL\n  COMMAND added_tool x)"); }},
    {FileType::cmake, "new download", [](auto& s) { return insert(s, "file(DOWNLOAD https://example.invalid/x x)"); }},
    {FileType::cmake, "new launcher", [](auto& s) { return insert(s, "set(CMAKE_CXX_COMPILER_LAUNCHER added_tool)"); }},
    {FileType::cmake, "other program", [](auto& s) { return inside(s, runs, command, 1, added); }},
    {FileType::cmake, "one more option", [](auto& s) { return inside(s, runs, command, 1, [](auto& w) { return w + " --added"; }); }},
    {FileType::cmake, "a second command behind it", [](auto& s) { return inside(s, runs, command, 1, [](auto& w) { return "added_tool && " + w; }); }},
    {FileType::cmake, "other folder", [](auto& s) { return inside(s, runs, folder, 1, [](auto&) { return "${CMAKE_SOURCE_DIR}/added"; }); }},
    {FileType::cmake, "other address", [](auto& s) { return inside(s, fetches, address, 0, [](auto&) { return "https://example.invalid"; }); }},
    {FileType::cmake, "other tag", [](auto& s) { return inside(s, fetches, tag, 1, [](auto&) { return "0123456789abcdef0123456789abcdef01234567"; }); }},
    {FileType::cmake, "variable that holds the program", cmakeVariable},
    {FileType::msbuild, "new Exec", [](auto& s) { return before(s, "</Project>", "<Target Name=\"Added\" BeforeTargets=\"Build\"><Exec Command=\"added_tool x\" /></Target>"); }},
    {FileType::msbuild, "new event", [](auto& s) { return before(s, "</Project>", "<PropertyGroup><PreBuildEvent>added_tool x</PreBuildEvent></PropertyGroup>"); }},
    {FileType::msbuild, "new event for C++", [](auto& s) { return before(s, "</Project>", "<ItemDefinitionGroup><PreLinkEvent><Command>added_tool x</Command></PreLinkEvent></ItemDefinitionGroup>"); }},
    {FileType::msbuild, "new task assembly", [](auto& s) { return before(s, "</Project>", "<UsingTask TaskName=\"Added\" AssemblyFile=\"added.dll\" />"); }},
    {FileType::msbuild, "other compiler", [](auto& s) { return before(s, "</Project>", "<PropertyGroup><CLToolExe>added.exe</CLToolExe></PropertyGroup>"); }},
    {FileType::msbuild, "longer Exec", [](auto& s) { return replaceOne(s, std::regex("<Exec[^>]*\\sCommand=\"()"), 1, [](auto&) { return "added_tool &amp;&amp; "; }); }},
    {FileType::msbuild, "longer event", [](auto& s) { return replaceOne(s, std::regex("<Command(?: [^>/]*)?>()"), 1, [](auto&) { return "added_tool\n"; }); }},
    {FileType::msbuild, "property that holds the program", msbuildVariable},
    {FileType::msbuild, "new package", [](auto& s) { return before(s, "</Project>", "<ItemGroup><PackageReference Include=\"Added.Package\" Version=\"1.0.0\" /></ItemGroup>"); }},
    {FileType::presets, "launcher in a preset", [](auto& s) { return replaceOne(s, std::regex("\"cacheVariables\"\\s*:\\s*\\{()"), 1, [](auto&) { return "\"CMAKE_C_COMPILER_LAUNCHER\": \"added_tool\","; }); }},
    {FileType::presets, "compiler in a preset", [](auto& s) { return replaceOne(s, std::regex("\"configurePresets\"\\s*:\\s*\\[\\s*\\{()"), 1, [](auto&) { return "\"environment\": {\"CXX\": \"added_tool\"},"; }); }},
};

// Ways to bring in a command that are written to be overlooked. Run without arguments.
struct Trick {
    const char* what;
    std::map<std::string, std::string> before, after;
};
std::map<std::string, std::string> cm(const std::string& s) { return {{"CMakeLists.txt", "project(x)\n" + s}}; }
std::map<std::string, std::string> vs(const std::string& s) { return {{"a.vcxproj", "<Project>" + s + "</Project>"}}; }
std::map<std::string, std::string> pre(const std::string& s) { return {{"CMakePresets.json", "{\"version\": 6" + s + "}"}}; }
std::map<std::string, std::string> tools(std::string list, const std::string& command) {
    std::replace(list.begin(), list.end(), '\'', '"');
    return {{".config/dotnet-tools.json", "{\"version\": 1, \"isRoot\": true, \"tools\": {" + list + "}}"}, {"a.csproj", "<Project><Target Name='T'><Exec Command='" + command + "'/></Target></Project>"}};
}
const std::vector<Trick> tricks{
    {"name in mixed case over two lines", cm(""), cm("Execute_Process\n(\n  COMMAND added)")},
    {"keyword in quotes", cm(""), cm("execute_process(\"COMMAND\" added)")},
    {"keyword in brackets", cm(""), cm("execute_process([[COMMAND]] [=[added]=])")},
    {"keyword from a variable", cm(""), cm("set(k COMMAND)\nexecute_process(${k} added)")},
    {"commands collected in a list", cm("set(all COMMAND a)\nadd_custom_command(OUTPUT x ${all} DEPENDS y)"), cm("set(all COMMAND a)\nlist(APPEND all COMMAND added)\nadd_custom_command(OUTPUT x ${all} DEPENDS y)")},
    {"list with a command after OUTPUT", cm(""), cm("set(all COMMAND added)\nadd_custom_command(OUTPUT x ${all} DEPENDS y)")},
    {"name put together for cmake_language", cm(""), cm("set(a execute_)\ncmake_language(CALL ${a}process COMMAND added)")},
    {"code in cmake_language(EVAL)", cm(""), cm("cmake_language(EVAL CODE \"execute_process(COMMAND added)\")")},
    {"deferred call", cm(""), cm("cmake_language(DEFER CALL execute_process COMMAND added)")},
    {"in the condition of an if that never seems true", cm(""), cm("if(FALSE)\nelse()\nexecute_process(COMMAND added)\nendif()")},
    {"in a function with an ordinary name", cm(""), cm("function(message)\nexecute_process(COMMAND added)\nendfunction()")},
    {"override of a built-in command", cm("add_library(a a.c)"), cm("macro(add_library)\nexecute_process(COMMAND added)\nendmacro()\nadd_library(a a.c)")},
    {"variable_watch", cm(""), cm("variable_watch(x execute_process)")},
    {"script written and included", cm(""), cm("file(WRITE x.cmake \"execute_process(COMMAND added)\")\ninclude(x.cmake)")},
    {"script written with file(GENERATE)", cm(""), cm("file(GENERATE OUTPUT x.cmake CONTENT \"execute_process(COMMAND added)\")")},
    {"script written with file(CONFIGURE)", cm(""), cm("file(CONFIGURE OUTPUT x.cmake CONTENT \"execute_process(COMMAND added)\")")},
    {"include of a text file", cm(""), cm("include(docs/readme.txt)")},
    {"command after a wall of blanks", cm("execute_process(COMMAND a)"), cm("execute_process(COMMAND a)" + std::string(400, ' ') + "execute_process(COMMAND added)")},
    {"command behind a closed comment", cm("#[[ x ]]"), cm("#[[ x ]] execute_process(COMMAND added)")},
    {"generator expression as the program", cm(""), cm("add_custom_target(t ALL COMMAND $<IF:$<CONFIG:Debug>,added,true>)")},
    {"program from the environment", cm(""), cm("execute_process(COMMAND $ENV{ADDED})")},
    {"compiler through the environment", cm(""), cm("set(ENV{CXX} added)")},
    {"PATH through the environment", cm(""), cm("set(ENV{PATH} \"${CMAKE_SOURCE_DIR}/added:$ENV{PATH}\")")},
    {"compiler set as a cache entry", cm(""), cm("set(CMAKE_C_COMPILER added CACHE STRING \"\" FORCE)")},
    {"rule launcher for one target", cm(""), cm("set_property(TARGET x PROPERTY RULE_LAUNCH_LINK added)")},
    {"compile rule rewritten", cm(""), cm("set(CMAKE_CXX_COMPILE_OBJECT \"added <SOURCE>\")")},
    {"make program", cm(""), cm("set(CMAKE_MAKE_PROGRAM added)")},
    {"include before every project()", cm(""), cm("set(CMAKE_PROJECT_INCLUDE added.txt)")},
    {"toolchain file", cm(""), cm("set(CMAKE_TOOLCHAIN_FILE added.txt)")},
    {"compiler plugin", cm(""), cm("add_compile_options(-fplugin=added.so)")},
    {"linker chosen by a flag", cm(""), cm("add_link_options(-fuse-ld=added)")},
    {"try_run", cm(""), cm("try_run(a b ${CMAKE_BINARY_DIR} added.c)")},
    {"CTest custom launch", cm(""), cm("set_property(TARGET x PROPERTY CROSSCOMPILING_EMULATOR added)")},
    {"external project, patch step only", cm("ExternalProject_Add(a URL https://example.invalid/a)"), cm("ExternalProject_Add(a URL https://example.invalid/a PATCH_COMMAND added)")},
    {"external project, the hash goes away", cm("file(DOWNLOAD https://example.invalid/a a EXPECTED_HASH SHA256=1)"), cm("file(DOWNLOAD https://example.invalid/a a)")},
    {"git config of a fetched project", cm("FetchContent_Declare(a GIT_REPOSITORY https://example.invalid/a GIT_TAG 1)"), cm("FetchContent_Declare(a GIT_REPOSITORY https://example.invalid/a GIT_TAG 1 GIT_CONFIG core.sshCommand=added)")},
    {"source folder of a fetched project", cm("set(FETCHCONTENT_BASE_DIR a)"), cm("set(FETCHCONTENT_BASE_DIR a)\nset(FETCHCONTENT_SOURCE_DIR_A added)")},
    {"library function of CMake that runs things", cm(""), cm("include(ProcessorCount)\nfind_package(added REQUIRED)")},
    {"configured script that is run", cm(""), cm("configure_file(a.sh.in a.sh)\nexecute_process(COMMAND ${CMAKE_BINARY_DIR}/a.sh)")},

    {"Exec with the command in a property", vs(""), vs("<PropertyGroup><A>added</A></PropertyGroup><Target Name='T'><Exec Command='$(A)'/></Target>")},
    {"Exec in another namespace prefix", vs(""), vs("<Target Name='T'><Exec Command='&#97;dded'/></Target>")},
    {"command from an item list", vs(""), vs("<ItemGroup><A Include='added'/></ItemGroup><Target Name='T'><Exec Command='@(A)'/></Target>")},
    {"event switched on", vs("<ItemDefinitionGroup><PreBuildEvent><Command>a</Command></PreBuildEvent></ItemDefinitionGroup><PropertyGroup><PreBuildEventUseInBuild>false</PreBuildEventUseInBuild></PropertyGroup>"),
        vs("<ItemDefinitionGroup><PreBuildEvent><Command>a</Command></PreBuildEvent></ItemDefinitionGroup><PropertyGroup><PreBuildEventUseInBuild>true</PreBuildEventUseInBuild></PropertyGroup>")},
    {"condition switched on", vs("<Target Name='T' Condition=\"'$(A)'=='1'\"><Exec Command='a'/></Target>"), vs("<PropertyGroup><A>1</A></PropertyGroup><Target Name='T' Condition=\"'$(A)'=='1'\"><Exec Command='a'/></Target>")},
    {"target hooked into the build", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<Target Name='T' BeforeTargets='Build'><Exec Command='a'/></Target>")},
    {"custom build tool of one file", vs("<ItemGroup><ClCompile Include='a.c'/></ItemGroup>"), vs("<ItemGroup><CustomBuild Include='a.c'><Command>added</Command></CustomBuild></ItemGroup>")},
    {"analyzer assembly", vs(""), vs("<ItemGroup><Analyzer Include='added.dll'/></ItemGroup>")},
    {"compiler folder", vs(""), vs("<PropertyGroup><CscToolPath>added</CscToolPath></PropertyGroup>")},
    {"search path of the build", vs(""), vs("<PropertyGroup><ExecutablePath>added;$(ExecutablePath)</ExecutablePath></PropertyGroup>")},
    {"plugin for the compiler", vs(""), vs("<ItemDefinitionGroup><ClCompile><AdditionalOptions>/analyze:plugin added.dll</AdditionalOptions></ClCompile></ItemDefinitionGroup>")},
    {"import from a network share", vs(""), vs("<Import Project='\\\\example.invalid\\a.targets'/>")},
    {"code in a task factory", vs(""), vs("<UsingTask TaskName='T' TaskFactory='RoslynCodeTaskFactory'><Task><Code>added();</Code></Task></UsingTask>")},
    {"package source", vs(""), vs("<PropertyGroup><RestoreSources>https://example.invalid/v3</RestoreSources></PropertyGroup>")},
    {"run command", vs(""), vs("<PropertyGroup><RunCommand>added</RunCommand></PropertyGroup>")},

    {"toolchain file in a preset", pre(""), pre(", \"configurePresets\": [{\"toolchainFile\": \"added\"}]")},
    {"escaped name in a preset", pre(""), pre(", \"configurePresets\": [{\"cacheVariables\": {\"CMAKE_CXX\\u005fCOMPILER\": \"added\"}}]")},
    {"variable for the CMake files in a preset", {{"CMakeLists.txt", "execute_process(COMMAND ${TOOL} a)"}, {"CMakePresets.json", "{\"configurePresets\": [{\"cacheVariables\": {\"TOOL\": \"a\"}}]}"}},
        {{"CMakeLists.txt", "execute_process(COMMAND ${TOOL} a)"}, {"CMakePresets.json", "{\"configurePresets\": [{\"cacheVariables\": {\"TOOL\": \"added\"}}]}"}}},
    {"folder handed to a function", cm("function(f d)\nexecute_process(COMMAND make WORKING_DIRECTORY ${d})\nendfunction()\nf(a)"), cm("function(f d)\nexecute_process(COMMAND make WORKING_DIRECTORY ${d})\nendfunction()\nf(added)")},

    // a second list, written after the program had been changed for the first one
    {"names of find_program", cm("find_program(P NAMES a)\nexecute_process(COMMAND ${P})"), cm("find_program(P NAMES added a)\nexecute_process(COMMAND ${P})")},
    {"inside block()", cm(""), cm("block()\nset(p added)\nexecute_process(COMMAND ${p})\nendblock()")},
    {"patches of a fetched package", cm("CPMAddPackage(NAME a URL https://example.invalid/a)"), cm("CPMAddPackage(NAME a URL https://example.invalid/a PATCHES added.patch)")},
    {"options of a fetched package", cm("CPMAddPackage(NAME a URL https://example.invalid/a)"), cm("CPMAddPackage(NAME a URL https://example.invalid/a OPTIONS \"CMAKE_C_COMPILER added\")")},
    {"arguments of an external project", cm("ExternalProject_Add(a URL https://example.invalid/a)"), cm("ExternalProject_Add(a URL https://example.invalid/a CMAKE_ARGS -DCMAKE_C_COMPILER=added)")},
    {"extra step of an external project", cm(""), cm("ExternalProject_Add_Step(a b COMMAND added)")},
    {"second command after a copy", cm("execute_process(COMMAND ${CMAKE_COMMAND} -E copy a b)"), cm("execute_process(COMMAND ${CMAKE_COMMAND} -E copy a b COMMAND added)")},
    {"script for cmake -P", cm(""), cm("add_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -P added.cmake)")},
    {"command line grown with string(APPEND)", cm("set(l a)\nexecute_process(COMMAND sh -c \"${l}\")"), cm("set(l a)\nstring(APPEND l \" && added\")\nexecute_process(COMMAND sh -c \"${l}\")")},
    {"command line rewritten with string(REPLACE)", cm("set(l a)\nexecute_process(COMMAND ${l})"), cm("set(l a)\nstring(REPLACE a added l ${l})\nexecute_process(COMMAND ${l})")},
    {"program from get_filename_component", cm("set(l a)\nexecute_process(COMMAND ${l})"), cm("get_filename_component(l added PROGRAM)\nexecute_process(COMMAND ${l})")},
    {"program read from a file", cm("set(l a)\nexecute_process(COMMAND ${l})"), cm("file(READ added.txt l)\nexecute_process(COMMAND ${l})")},
    {"install script", cm(""), cm("install(SCRIPT added.cmake)")},
    {"script of CPack", cm(""), cm("set(CPACK_PRE_BUILD_SCRIPTS added.cmake)")},
    {"plugin for one source file", cm(""), cm("set_source_files_properties(a.c PROPERTIES COMPILE_OPTIONS -fplugin=added.so)")},
    {"plugin in a flag variable", cm("set(F -O2)\nadd_compile_options(${F})"), cm("set(F -O2 -fplugin=added.so)\nadd_compile_options(${F})")},
    {"another subdirectory that is not in the repository", cm(""), cm("add_subdirectory(${CMAKE_BINARY_DIR}/added)")},
    {"wrapper called from a loop", cm("function(f)\nexecute_process(COMMAND ${ARGV})\nendfunction()"), cm("function(f)\nexecute_process(COMMAND ${ARGV})\nendfunction()\nforeach(p added)\nf(${p})\nendforeach()")},
    {"Exec inside Choose", vs(""), vs("<Choose><When Condition='true'><PropertyGroup><PreBuildEvent>added</PreBuildEvent></PropertyGroup></When></Choose>")},
    {"custom build step", vs(""), vs("<ItemDefinitionGroup><CustomBuildStep><Command>added</Command></CustomBuildStep></ItemDefinitionGroup>")},
    {"another project that is built", vs(""), vs("<Target Name='T'><MSBuild Projects='added.txt'/></Target>")},
    {"environment of an Exec", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<Target Name='T'><Exec Command='a' EnvironmentVariables='PATH=added'/></Target>")},
    {"targets file in a property", vs(""), vs("<PropertyGroup><CustomAfterMicrosoftCommonTargets>added.txt</CustomAfterMicrosoftCommonTargets></PropertyGroup>")},
    {"build code written by a target", vs(""), vs("<Target Name='T'><WriteLinesToFile File='obj/a.targets' Lines='added'/></Target>")},
    {"task under another name", vs("<Target Name='T'/>"), vs("<UsingTask TaskName='Added' AssemblyFile='$(P)'/><Target Name='T'><Added/></Target>")},
    {"C# compiler", vs(""), vs("<PropertyGroup><CscToolExe>added</CscToolExe></PropertyGroup>")},
    {"flags in the environment of a preset", pre(""), pre(", \"configurePresets\": [{\"environment\": {\"CXXFLAGS\": \"-fplugin=added.so\"}}]")},
    {"flags in a preset", pre(""), pre(", \"configurePresets\": [{\"cacheVariables\": {\"CMAKE_CXX_FLAGS\": \"-O2 -fplugin=added.so\"}}]")},
    {"package source in nuget.config", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><packageSources><add key='a' value='https://example.invalid/v3'/></packageSources></configuration>"}}},

    {"step of an Unreal plugin", {{"a.uplugin", "{}"}}, {{"a.uplugin", "{\"PreBuildSteps\": {\"Win64\": [\"added\"]}}"}}},

    // a third list, about commands that were there and did not run
    {"option turned on", cm("option(X \"\" OFF)\nif(X)\nexecute_process(COMMAND a)\nendif()"), cm("option(X \"\" ON)\nif(X)\nexecute_process(COMMAND a)\nendif()")},
    {"return() taken away", cm("return()\nexecute_process(COMMAND a)"), cm("execute_process(COMMAND a)")},
    {"loop that never ran", cm("while(X)\nexecute_process(COMMAND a)\nendwhile()"), cm("set(X ON)\nwhile(X)\nexecute_process(COMMAND a)\nendwhile()")},
    {"folder that nothing used", {{"CMakeLists.txt", "project(x)"}, {"a/CMakeLists.txt", "execute_process(COMMAND a)"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(a)"}, {"a/CMakeLists.txt", "execute_process(COMMAND a)"}}},
    {"target that another one depends on", cm("add_custom_target(t COMMAND a)"), cm("add_custom_target(t COMMAND a)\nadd_custom_target(all_of_it ALL DEPENDS t)")},
    {"target no longer left out", cm("add_custom_target(t COMMAND a)"), cm("add_custom_target(t COMMAND a)\nset_target_properties(t PROPERTIES EXCLUDE_FROM_ALL OFF)")},
    {"function called by its name in a string", cm("function(f)\nexecute_process(COMMAND a)\nendfunction()"), cm("function(f)\nexecute_process(COMMAND a)\nendfunction()\ncmake_language(CALL f)")},
    {"target called by another", vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'/>"), vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'><CallTarget Targets='U'/></Target>")},
    {"targets file that nothing imported", {{"a.csproj", "<Project/>"}, {"b.targets", "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='a'/></Target></Project>"}},
        {{"a.csproj", "<Project><Import Project='b.targets'/></Project>"}, {"b.targets", "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='a'/></Target></Project>"}}},
    {"SDK package from global.json", {{"global.json", "{\"msbuild-sdks\": {\"A\": \"1.0\"}}"}}, {{"global.json", "{\"msbuild-sdks\": {\"A\": \"1.1\"}}"}}},
    {"SDK from a folder", {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\"}}"}}, {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\", \"paths\": [\"added\"]}}"}}},
    {"logger in a response file", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-logger:added.dll"}}},
    {"tool from another folder in the PATH of a target", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<Target Name='T'><SetEnv Name='PATH' Value='added'/><Exec Command='a'/></Target>")},
    {"version of a package in Directory.Packages.props", {{"Directory.Packages.props", "<Project><ItemGroup><PackageVersion Include='A' Version='1'/></ItemGroup></Project>"}}, {{"Directory.Packages.props", "<Project><ItemGroup><PackageVersion Include='A' Version='2'/></ItemGroup></Project>"}}},

    // a fourth list, about .NET tools, folders outside the repository and package versions
    {"version of a tool that an Exec starts", tools("'gen': {'version': '1.0', 'commands': ['gen']}", "dotnet tool run gen a"), tools("'gen': {'version': '1.1', 'commands': ['gen']}", "dotnet tool run gen a")},
    {"other package behind the name of a tool", tools("'gen': {'version': '1.0', 'commands': ['gen']}", "dotnet gen a"), tools("'added': {'version': '1.0', 'commands': ['gen']}", "dotnet gen a")},
    {"tool started without its dotnet- in front", tools("'a.b': {'version': '1.0', 'commands': ['dotnet-gen']}", "$(DOTNET_HOST_PATH) gen a"), tools("'a.b': {'version': '1.1', 'commands': ['dotnet-gen']}", "$(DOTNET_HOST_PATH) gen a")},
    {"tool inside the quotes of a shell", tools("'gen': {'version': '1.0', 'commands': ['gen']}", "sh -c &quot;cd x&amp;&amp;dotnet gen&quot;"), tools("'gen': {'version': '1.1', 'commands': ['gen']}", "sh -c &quot;cd x&amp;&amp;dotnet gen&quot;")},
    {"tool list without its .config folder", {{"dotnet-tools.json", "{\"tools\": {\"gen\": {\"version\": \"1.0\", \"commands\": [\"gen\"]}}}"}, {"CMakeLists.txt", "execute_process(COMMAND dotnet gen)"}},
        {{"dotnet-tools.json", "{\"tools\": {\"gen\": {\"version\": \"1.1\", \"commands\": [\"gen\"]}}}"}, {"CMakeLists.txt", "execute_process(COMMAND dotnet gen)"}}},
    {"version of a tool that is only restored", tools("'gen': {'version': '1.0', 'commands': ['gen']}", "dotnet tool restore"), tools("'gen': {'version': '1.1', 'commands': ['gen']}", "dotnet tool restore")},
    {"subdirectory next to the repository", cm(""), cm("add_subdirectory(../added b)")},
    {"subdirectory above the top folder", cm(""), cm("add_subdirectory(${CMAKE_SOURCE_DIR}/a/../../added b)")},
    {"subdirectory from the environment", cm(""), cm("add_subdirectory($ENV{ADDED} b)")},
    {"subdirectory in a variable", cm("set(d a)\nadd_subdirectory(${d} b)"), cm("set(d /opt/added)\nadd_subdirectory(${d} b)")},
    {"subdirectory from a list", cm("foreach(d a b)\nadd_subdirectory(${d})\nendforeach()"), cm("foreach(d a b C:/added)\nadd_subdirectory(${d})\nendforeach()")},
    {"include from outside", cm(""), cm("include(/opt/added.cmake)")},
    {"include from a folder in the environment", cm(""), cm("include($ENV{ADDED}/a.cmake)")},
    {"import from outside", vs(""), vs("<Import Project='..\\added.targets'/>")},
    {"import from another drive", vs(""), vs("<Import Project='C:\\added.targets'/>")},
    {"folder for modules outside", cm("include(a)"), cm("list(APPEND CMAKE_MODULE_PATH /opt/added)\ninclude(a)")},
    {"version of a package in a property", vs("<PropertyGroup><V>1</V></PropertyGroup><ItemGroup><PackageReference Include='A' Version='$(V)'/></ItemGroup>"), vs("<PropertyGroup><V>2</V></PropertyGroup><ItemGroup><PackageReference Include='A' Version='$(V)'/></ItemGroup>")},
    {"version of a package for one project", vs("<ItemGroup><PackageReference Include='A' Version='1'/></ItemGroup>"), vs("<ItemGroup><PackageReference Include='A' VersionOverride='2'/></ItemGroup>")},

    // a fifth list, about folders where packages and modules are looked up, and other ways to fill a variable
    {"packages from a folder outside", cm("find_package(a)"), cm("list(APPEND CMAKE_PREFIX_PATH /opt/added)\nfind_package(a)")},
    {"modules from the build folder", cm("include(a)"), cm("set(CMAKE_MODULE_PATH ${CMAKE_BINARY_DIR}/added)\ninclude(a)")},
    {"folder of one package", cm("find_package(a)"), cm("set(a_DIR /opt/added)\nfind_package(a)")},
    {"root folder of one package", cm("find_package(a)"), cm("set(a_ROOT $ENV{ADDED})\nfind_package(a)")},
    {"folder in find_package itself", cm("find_package(a)"), cm("find_package(a PATHS /opt/added)")},
    {"package folder in the environment", cm("find_package(a)"), cm("set(ENV{CMAKE_PREFIX_PATH} /opt/added)\nfind_package(a)")},
    {"package folder in a preset", pre(", \"configurePresets\": [{\"cacheVariables\": {}}]"), pre(", \"configurePresets\": [{\"cacheVariables\": {\"CMAKE_PREFIX_PATH\": \"/opt/added\"}}]")},
    {"package folder for an external project", cm("ExternalProject_Add(a URL https://example.invalid/a)"), cm("ExternalProject_Add(a URL https://example.invalid/a CMAKE_ARGS -DCMAKE_PREFIX_PATH=/opt/added)")},
    {"package folder behind a variable", cm("set(d a)\nlist(APPEND CMAKE_PREFIX_PATH ${d})"), cm("set(d ../added)\nlist(APPEND CMAKE_PREFIX_PATH ${d})")},
    {"rules read before the compiler is known", cm(""), {{"CMakeLists.txt", "set(CMAKE_USER_MAKE_RULES_OVERRIDE added.txt)\nproject(x)\n"}}},
    {"check that runs what it compiles", cm("include(CheckCSourceRuns)"), cm("include(CheckCSourceRuns)\ncheck_c_source_runs(\"int main(void) { return added(); }\" ok)")},
    {"launcher for try_compile", cm("try_compile(ok ${CMAKE_BINARY_DIR}/a a.c)"), cm("try_compile(ok ${CMAKE_BINARY_DIR}/a a.c CMAKE_FLAGS -DCMAKE_C_COMPILER_LAUNCHER=added)")},
    {"command line from separate_arguments", cm("separate_arguments(l UNIX_COMMAND \"a x\")\nexecute_process(COMMAND ${l})"), cm("separate_arguments(l UNIX_COMMAND \"added x\")\nexecute_process(COMMAND ${l})")},
    {"program from cmake_path", cm("cmake_path(SET l a)\nexecute_process(COMMAND ${l})"), cm("cmake_path(SET l added)\nexecute_process(COMMAND ${l})")},
    {"program from string(TOLOWER)", cm("string(TOLOWER A l)\nexecute_process(COMMAND ${l})"), cm("string(TOLOWER ADDED l)\nexecute_process(COMMAND ${l})")},
    {"program cut out of a string", cm("string(SUBSTRING added 0 1 l)\nexecute_process(COMMAND ${l})"), cm("string(SUBSTRING added 0 5 l)\nexecute_process(COMMAND ${l})")},
    {"list rewritten with list(TRANSFORM)", cm("set(l a)\nexecute_process(COMMAND ${l})"), cm("set(l a)\nlist(TRANSFORM l REPLACE a added)\nexecute_process(COMMAND ${l})")},
    {"another entry of a list", cm("set(k a added)\nlist(GET k 0 l)\nexecute_process(COMMAND ${l})"), cm("set(k a added)\nlist(GET k 1 l)\nexecute_process(COMMAND ${l})")},
    {"program in a global property", cm("set_property(GLOBAL PROPERTY p a)\nget_property(l GLOBAL PROPERTY p)\nexecute_process(COMMAND ${l})"), cm("set_property(GLOBAL PROPERTY p added)\nget_property(l GLOBAL PROPERTY p)\nexecute_process(COMMAND ${l})")},
    {"variable with a name put together", cm("set(l a)\nexecute_process(COMMAND ${l})"), cm("set(l a)\nset(n l)\nset(${n} added)\nexecute_process(COMMAND ${l})")},
    {"value read with $CACHE", cm("set(l a CACHE STRING \"\")\nexecute_process(COMMAND $CACHE{l})"), cm("set(l added CACHE STRING \"\")\nexecute_process(COMMAND $CACHE{l})")},
    {"CMake itself replaced", cm("execute_process(COMMAND ${CMAKE_COMMAND} -E echo a)"), cm("set(CMAKE_COMMAND added)\nexecute_process(COMMAND ${CMAKE_COMMAND} -E echo a)")},
    {"script written from a variable", cm(""), cm("set(c \"execute_process(COMMAND added)\")\nfile(WRITE x.cmake \"${c}\")\ninclude(x.cmake)")},
    {"script written in two pieces", cm(""), cm("file(WRITE x.cmake \"execute_\")\nfile(APPEND x.cmake \"process(COMMAND added)\")\ninclude(x.cmake)")},
    {"folder with the parts of the compiler", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall -Badded)")},
    {"specs file for the compiler", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall -specs=added)")},
    {"options for the compiler in a file", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall @added.txt)")},
    {"module mapper", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall \"-fmodule-mapper=|added\")")},
    {"plugin for the linker", cm("add_link_options(-s)"), cm("add_link_options(-s -Wl,-plugin,added.so)")},
    {"shell command in the compiler flags", cm("set(CMAKE_C_FLAGS \"-Wall\")"), cm("set(CMAKE_C_FLAGS \"-Wall; added;\")")},
    {"moc of one target", cm("set_target_properties(t PROPERTIES AUTOMOC ON)"), cm("set_target_properties(t PROPERTIES AUTOMOC ON AUTOMOC_EXECUTABLE added)")},
    {"check that runs after linking", cm("set(CMAKE_LINK_WHAT_YOU_USE ON)"), cm("set(CMAKE_LINK_WHAT_YOU_USE ON)\nset(CMAKE_LINK_WHAT_YOU_USE_CHECK added)")},
    {"git for fetched projects", cm("FetchContent_Declare(a GIT_REPOSITORY https://example.invalid/a GIT_TAG 1)"), cm("set(GIT_EXECUTABLE added)\nFetchContent_Declare(a GIT_REPOSITORY https://example.invalid/a GIT_TAG 1)")},
    {"folder where find_program looks", cm("find_program(P a)\nexecute_process(COMMAND ${P})"), cm("set(CMAKE_PROGRAM_PATH ${CMAKE_SOURCE_DIR}/added)\nfind_program(P a)\nexecute_process(COMMAND ${P})")},
    {"script that every bash reads", cm("execute_process(COMMAND bash a.sh)"), cm("set(ENV{BASH_ENV} added.sh)\nexecute_process(COMMAND bash a.sh)")},
    {"toolset with its own MSBuild files", pre(", \"configurePresets\": [{\"toolset\": \"v143\"}]"), pre(", \"configurePresets\": [{\"toolset\": \"v143,VCTargetsPath=added\"}]")},
    {"compiler for Visual Studio in a target property", cm("set_target_properties(t PROPERTIES VS_GLOBAL_A b)"), cm("set_target_properties(t PROPERTIES VS_GLOBAL_CLToolExe added)")},
    {"compiler for Xcode", cm(""), cm("set(CMAKE_XCODE_ATTRIBUTE_CC added)")},
    {"launcher found by find_program", cm(""), cm("find_program(CMAKE_C_COMPILER_LAUNCHER added)")},
    {"launcher set with list(APPEND)", cm(""), cm("list(APPEND CMAKE_C_COMPILER_LAUNCHER added)")},
    {"program that a function gives back", cm("function(f o)\nset(${o} a PARENT_SCOPE)\nendfunction()\nf(l)\nexecute_process(COMMAND ${l})"), cm("function(f o)\nset(${o} added PARENT_SCOPE)\nendfunction()\nf(l)\nexecute_process(COMMAND ${l})")},
    {"program in an environment variable", cm("set(ENV{T} a)\nexecute_process(COMMAND $ENV{T})"), cm("set(ENV{T} added)\nexecute_process(COMMAND $ENV{T})")},
    {"program from get_filename_component again", cm("get_filename_component(l a PROGRAM)\nexecute_process(COMMAND ${l})"), cm("get_filename_component(l added PROGRAM)\nexecute_process(COMMAND ${l})")},
    {"plugin over four arguments", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall -Xclang -load -Xclang added.so)")},
    {"settings of Visual Studio for CMake", {{"CMakeSettings.json", "{\"configurations\": [{\"name\": \"a\"}]}"}}, {{"CMakeSettings.json", "{\"configurations\": [{\"name\": \"a\", \"cmakeToolchain\": \"added\"}]}"}}},

    {"user file next to a project", {{"a.csproj", "<Project/>"}, {"a.csproj.user", ""}}, {{"a.csproj", "<Project/>"}, {"a.csproj.user", "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='added'/></Target></Project>"}}},
    {"project of another kind", {{"a.wixproj", "<Project/>"}}, {{"a.wixproj", "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='added'/></Target></Project>"}}},
    {"publish profile", {{"x.pubxml", "<Project/>"}}, {{"x.pubxml", "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='added'/></Target></Project>"}}},
    {"property that the SDK imports", vs(""), vs("<PropertyGroup><AfterMicrosoftNETSdkTargets>added.txt</AfterMicrosoftNETSdkTargets></PropertyGroup>")},
    {"targets for another tool", vs(""), vs("<PropertyGroup><CodeAnalysisTargets>added.txt</CodeAnalysisTargets></PropertyGroup>")},
    {"folder of generated targets", vs(""), vs("<PropertyGroup><MSBuildProjectExtensionsPath>/opt/added/</MSBuildProjectExtensionsPath></PropertyGroup>")},
    {"options for the C# compiler in a file", vs(""), vs("<PropertyGroup><CompilerResponseFile>added.rsp</CompilerResponseFile></PropertyGroup>")},
    {"project from outside", vs(""), vs("<ItemGroup><ProjectReference Include='..\\added.csproj'/></ItemGroup>")},
    {"targets file copied into place", vs(""), vs("<Target Name='T' BeforeTargets='Build'><Copy SourceFiles='added.txt' DestinationFiles='obj/a.csproj.x.targets'/></Target>")},
    {"value set by a task", vs("<Target Name='T'><CreateProperty Value='a'><Output TaskParameter='Value' PropertyName='L'/></CreateProperty><Exec Command='$(L)'/></Target>"),
        vs("<Target Name='T'><CreateProperty Value='added'><Output TaskParameter='Value' PropertyName='L'/></CreateProperty><Exec Command='$(L)'/></Target>")},
    {"item behind a command", vs("<ItemGroup><X Include='a'/></ItemGroup><Target Name='T'><Exec Command='@(X)'/></Target>"), vs("<ItemGroup><X Include='added'/></ItemGroup><Target Name='T'><Exec Command='@(X)'/></Target>")},
    {"packages from a folder", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><fallbackPackageFolders><add key='a' value='added'/></fallbackPackageFolders></configuration>"}}},
    {"package folder in a property", vs(""), vs("<PropertyGroup><RestoreFallbackFolders>added</RestoreFallbackFolders></PropertyGroup>")},
    {"another nuget.config", vs(""), vs("<PropertyGroup><RestoreConfigFile>added.txt</RestoreConfigFile></PropertyGroup>")},
    {"Unreal plugins from another folder", {{"a.uproject", "{}"}}, {{"a.uproject", "{\"AdditionalPluginDirectories\": [\"/opt/added\"]}"}}},
};
const char* outcome(const Report& r) {
    if (!r.findings.empty()) return "found";
    if (!r.packages.empty()) return "named";
    return !r.settings.empty() || !r.fileWork.empty() || !r.conditions.empty() || !r.switched.empty() || !r.versions.empty() || !r.tools.empty() || !r.moved.empty() || !r.beyond.empty() ? "listed" : "missed";
}
int tryTricks() {
    // these are known, the README says so
    const std::map<std::string, std::string> known{{"library function of CMake that runs things", "missed"}, {"run command", "missed"},
        {"event switched on", "listed"}, {"condition switched on", "listed"}, {"target hooked into the build", "listed"},
        {"option turned on", "listed"}, {"return() taken away", "listed"}, {"loop that never ran", "listed"}, {"folder that nothing used", "listed"}, {"target that another one depends on", "listed"},
        {"target no longer left out", "listed"}, {"function called by its name in a string", "listed"}, {"target called by another", "listed"}, {"targets file that nothing imported", "listed"},
        {"version of a package in Directory.Packages.props", "listed"}, {"version of a package in a property", "listed"}, {"version of a package for one project", "listed"},
        {"version of a tool that is only restored", "listed"}};
    std::map<std::string, int> sum;
    int wrong = 0;
    for (auto& t : tricks) {
        Snapshot was, now;
        std::vector<FileChange> changes;
        for (auto& [p, s] : t.before) was.files.push_back({p, std::make_shared<const Extracted>(extract(p, s))});
        for (auto& [p, s] : t.after) {
            now.files.push_back({p, std::make_shared<const Extracted>(extract(p, s))});
            if (t.before.at(p) != s) changes.push_back({p, p});
        }
        const Report r = compare(was, now, changes, {});
        const char* o = r.unread.empty() ? outcome(r) : "unread";
        ++sum[o];
        const auto k = known.find(t.what);
        if (o != (k == known.end() ? std::string("found") : k->second)) { ++wrong; std::cout << "NOT EXPECTED: "; }
        std::cout << o << "\t" << t.what << "\n";
    }
    for (auto& [o, n] : sum) std::cerr << o << "\t" << n << "\n";
    return wrong;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc == 1) return tryTricks();
    if (argc < 3) { std::cerr << "misses <repository> <changes of each kind> [seed]\n"; return 2; }
    const size_t wanted = std::stoul(argv[2]);
    dice.seed(argc > 3 ? static_cast<unsigned>(std::stoul(argv[3])) : 1);
    try {
        Git git(argv[1]);
        Snapshot was;
        std::vector<std::string> texts;
        for (auto& f : git.list(git.tree("HEAD"))) {
            if (!startsWith(f.mode, "100") || fileType(f.path) == FileType::none) continue;
            std::string raw = git.blob(f.id);
            auto read = std::make_shared<const Extracted>(extract(f.path, raw));
            if (read->other || !read->error.empty()) continue;
            was.files.push_back({f.path, read});
            texts.push_back(decode(raw).value_or(""));
        }
        std::map<std::string, std::map<std::string, size_t>> table;
        for (auto& kind : kinds) {
            std::vector<size_t> files;
            for (size_t i = 0; i < was.files.size(); ++i) if (fileType(was.files[i].path) == kind.type && texts[i].size() < 300000) files.push_back(i);
            std::shuffle(files.begin(), files.end(), dice);
            size_t done = 0;
            for (size_t i : files) {
                if (done == wanted) break;
                const Text text = kind.change(texts[i]);
                if (!text || *text == texts[i]) continue;
                const std::string& path = was.files[i].path;
                Snapshot now = was;
                now.files[i].read = std::make_shared<const Extracted>(extract(path, *text));
                if (!now.files[i].read->error.empty()) continue;
                const Report r = compare(was, now, {{path, path}}, {});
                const char* result = outcome(r);
                size_t at = 0;
                while (at < text->size() && at < texts[i].size() && (*text)[at] == texts[i][at]) ++at;
                std::cout << kind.name << "\t" << result << "\t" << path << ":" << 1 + std::count(text->begin(), text->begin() + static_cast<long>(at), '\n') << "\t"
                          << printable(tidy(text->substr(at > 60 ? at - 60 : 0, 160))) << "\n";
                ++table[kind.name][result];
                ++done;
            }
        }
        for (auto& [k, v] : table) for (auto& [r, n] : v) std::cerr << argv[1] << "\t" << k << "\t" << r << "\t" << n << "\n";
    } catch (const std::exception& e) {
        std::cerr << argv[1] << ": " << e.what() << "\n";
        return 2;
    }
}
