// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <map>
#include <memory>

#include "expect.hpp"
#include "folder.hpp"
#include "report.hpp"
#include "text.hpp"

// Every command in here is harmless, and none of them is ever run.

// path to content, for both versions
using Files = std::map<std::string, std::string>;
static Report two(const Files& before, const Files& after, const std::vector<std::string>& others = {}) {
    Snapshot a, b;
    std::vector<FileChange> ch;
    for (auto& [p, t] : before) a.files.push_back({p, std::make_shared<Extracted>(extract(p, t))});
    for (auto& [p, t] : after) {
        b.files.push_back({p, std::make_shared<Extracted>(extract(p, t))});
        auto old = before.find(p);
        if (old == before.end()) ch.push_back({"", p});
        else if (old->second != t) ch.push_back({p, p});
    }
    for (auto& [p, t] : before) if (!after.count(p)) ch.push_back({p, ""});
    return compare(a, b, ch, others);
}
static Report diff(const std::string& path, const std::string& before, const std::string& after) {
    Files a, b;
    if (!before.empty()) a[path] = before;
    if (!after.empty()) b[path] = after;
    return two(a, b);
}
static Report renamed(const std::string& from, const std::string& to, const std::string& text) {
    Snapshot a, b;
    a.files.push_back({from, std::make_shared<Extracted>(extract(from, text))});
    b.files.push_back({to, std::make_shared<Extracted>(extract(to, text))});
    return compare(a, b, {{from, to}}, {});
}
static std::string found(const Report& r) {
    std::string s;
    for (auto& f : r.findings) s += std::to_string(f.command.line) + " " + f.command.kind + " | " + f.command.text + (f.sameText ? " | variable" : "") + (f.command.unknown ? " | unknown" : "") + "\n";
    return s;
}
static std::string cmake(const std::string& after, const std::string& before = "project(x)\n") { return found(diff("CMakeLists.txt", before, after)); }
static std::string proj(const std::string& after, const std::string& before = "<Project></Project>") { return found(diff("a.vcxproj", before, after)); }

static void msbuild() {
    same(proj("<Project>\n<ItemDefinitionGroup><PreBuildEvent>\n<Command>echo a</Command></PreBuildEvent></ItemDefinitionGroup></Project>"), "3 PreBuildEvent | echo a\n", "vcxproj event");
    same(proj("<Project><PropertyGroup>\n<PostBuildEvent>\n\n  echo a\n  echo b</PostBuildEvent></PropertyGroup></Project>"), "4 PostBuildEvent | echo a\necho b\n", "csproj event keeps its lines");
    same(proj("<Project><Target Name=\"T\">\n<Exec\n  Command=\"echo a &amp; echo &#98;\"/></Target></Project>"), "3 Exec | echo a & echo b\n", "Exec with entities");
    same(proj("<project><target name='T'><EXEC command='echo a'/></target></project>"), "1 Exec | echo a\n", "names in another case");
    same(proj("<Project><ItemGroup><CustomBuild Include='x' Command='echo a'/></ItemGroup></Project>"), "1 CustomBuild | echo a\n", "command as an attribute");
    same(proj("<Project><PropertyGroup><NMakeBuildCommandLine>nmake /f x</NMakeBuildCommandLine></PropertyGroup></Project>"), "1 NMakeBuildCommandLine | nmake /f x\n", "NMake project");
    same(proj("<Project><Target Name='T'><DownloadFile SourceUrl='https://example.invalid/a'/></Target></Project>"), "1 DownloadFile | https://example.invalid/a\n", "DownloadFile");
    same(proj("<Project><UsingTask TaskName='T' TaskFactory='F'><Task>\n<Code><![CDATA[return 1 < 2;]]></Code></Task></UsingTask></Project>"), "2 inline task T | return 1 < 2;\n", "inline task");
    same(proj("<Project><PropertyGroup><CLToolExe>other.exe</CLToolExe></PropertyGroup></Project>"), "1 tool setting CLToolExe | other.exe\n", "compiler replaced");
    same(proj("<Project><Import Project='$(VCTargetsPath)\\Microsoft.Cpp.props'/><Import Project='build\\more.props'/></Project>"), "", "ordinary imports");
    same(proj("<Project><Import Project='build\\notes.txt'/></Project>"), "1 Import | build\\notes.txt\n", "import under another name");
    same(proj("<Project Sdk='Microsoft.NET.Sdk'></Project>"), "", "Microsoft SDK");
    same(proj("<Project Sdk='Some.Sdk/1.0'></Project>"), "1 SDK package | Some.Sdk/1.0\n", "other SDK");
    same(proj("<Project><!-- <Exec Command='echo a'/> --><Target><Message Text='hi'/></Target></Project>"), "", "comment");
    same(proj("<Project><Target><Exec Command='$(Tool) a'/></Target></Project>"), "1 Exec | $(Tool) a | unknown\n", "program not known");
    same(proj("<Project><Target><Exec Command='\"$(ProjectDir)a.cmd\" x'/></Target></Project>"), "1 Exec | \"$(ProjectDir)a.cmd\" x\n", "folder set by Visual Studio");
    same(proj("<Project><Target><Exec Command='echo a'/></Target></Project>", "<Project>\n\n<Target><Exec Command='echo   a'/></Target></Project>"), "", "only the layout changed");
    same(proj("<Project><Target><Exec Command='echo&#10;a'/></Target></Project>", "<Project><Target><Exec Command='echo a'/></Target></Project>"), "1 Exec | echo\na\n", "a line break makes it two commands");

    Report r = diff("a.csproj", "<Project><PropertyGroup><Url>https://example.invalid/1</Url></PropertyGroup><Target><DownloadFile SourceUrl='$(Url)'/></Target></Project>",
        "<Project><PropertyGroup>\n<Url>https://example.invalid/2</Url></PropertyGroup><Target><DownloadFile SourceUrl='$(url)'/><DownloadFile SourceUrl='$(Url)'/></Target></Project>");
    check(r.findings.size() == 2 || r.findings.size() == 1, "property behind a download");
    check(!r.findings.empty() && !r.findings.back().changes.empty() && r.findings.back().changes[0].name == "Url" && r.findings.back().changes[0].line == 2, "names the property and its line");

    r = diff("a.vcxproj", "", "<Project><Target><Exec Command='echo a" + std::string(200, ' ') + "echo b'/></Target></Project>");
    check(r.findings.size() == 1 && r.findings[0].command.notes.size() == 1 && r.findings[0].command.text == "echo a echo b", "padding is folded and mentioned");
}

static void cmakeFiles() {
    same(cmake("execute_process(COMMAND git describe OUTPUT_VARIABLE v)\n"), "1 execute_process | git describe\n", "execute_process");
    same(cmake("execute_process(\n  COMMAND a\n  COMMAND b c)\n"), "2 execute_process | a\n3 execute_process | b c\n", "a pipe of two");
    same(cmake("EXECUTE_PROCESS(\"COMMAND\" a)\n"), "1 execute_process | a\n", "quoted keyword still counts");
    same(cmake("execute_process(COMMAND a TARGET b)\n"), "1 execute_process | a TARGET b\n", "words of another command do not end this one");
    same(cmake("execute_process(${args})\n"), "1 execute_process | ${args} | unknown\n", "everything in a variable");
    same(cmake("add_custom_command(TARGET x POST_BUILD ${cmds})\n"), "1 add_custom_command | TARGET x POST_BUILD ${cmds} | unknown\n", "command in a variable");
    same(cmake("add_custom_command(OUTPUT x APPEND DEPENDS ${files})\n"), "", "only dependencies");
    same(cmake("add_custom_target(t ALL\n  run it DEPENDS y)\n"), "2 add_custom_target | run it\n", "target without COMMAND");
    same(cmake("add_custom_target(t DEPENDS y)\nadd_custom_target(${t} ALL DEPENDS ${y})\n"), "", "target that runs nothing");
    same(cmake("file(DOWNLOAD ${CMAKE_MATCH_1} f)\n"), "1 file(DOWNLOAD) | ${CMAKE_MATCH_1} | unknown\n", "address taken from a match");
    same(cmake("# execute_process(COMMAND a)\n#[[ execute_process(COMMAND b)\n]]\nmessage([=[execute_process(COMMAND c)]=])\n"), "", "comments and text");
    same(cmake("add_test(NAME t COMMAND a)\n"), "", "tests are not part of the build");
    same(cmake("add_custom_command(OUTPUT x COMMAND $(MAKE) all)\n"), "1 add_custom_command | $(MAKE) all\n", "make's own variable");

    same(cmake("file(DOWNLOAD\n  https://example.invalid/a f EXPECTED_HASH SHA256=1)\n"), "2 file(DOWNLOAD) | https://example.invalid/a EXPECTED_HASH SHA256=1\n", "file(DOWNLOAD)");
    same(cmake("FetchContent_Declare(a\n  GIT_REPOSITORY https://example.invalid/a.git\n  GIT_TAG v1)\n"), "2 FetchContent_Declare | GIT_REPOSITORY https://example.invalid/a.git GIT_TAG v1\n", "FetchContent");
    same(cmake("FetchContent_Declare(a SOURCE_DIR ${here}/a)\n"), "", "a local folder is not a download");
    same(cmake("FetchContent_Declare(a ${args})\n"), "1 FetchContent_Declare | a ${args} | unknown\n", "source in a variable set elsewhere");
    same(cmake("ExternalProject_Add(a URL https://example.invalid/a.zip URL_HASH SHA256=1 PATCH_COMMAND p 1 COMMAND q BUILD_COMMAND \"\")\n"),
        "1 ExternalProject_Add PATCH_COMMAND | p 1\n1 ExternalProject_Add PATCH_COMMAND | q\n1 ExternalProject_Add | URL https://example.invalid/a.zip URL_HASH SHA256=1\n", "ExternalProject");
    same(cmake("CPMAddPackage(\"gh:a/b@1\")\n"), "1 CPM package | gh:a/b@1\n", "CPM short form");

    same(cmake("set(CMAKE_CXX_COMPILER_LAUNCHER w)\nif(CMAKE_CXX_COMPILER_LAUNCHER AND x)\nendif()\n"), "1 tool setting CMAKE_CXX_COMPILER_LAUNCHER | w\n", "launcher set, not only asked for");
    same(cmake("set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE \"w a\")\nset_target_properties(t PROPERTIES FOLDER f CXX_CLANG_TIDY tidy)\n"),
        "1 tool setting RULE_LAUNCH_COMPILE | \"w a\"\n2 tool setting CXX_CLANG_TIDY | tidy\n", "launchers through properties");
    same(cmake("install(CODE \"\n  execute_process(COMMAND a \\\"b\\\")\")\n"), "2 install(CODE) execute_process | a b\n", "install(CODE)");
    same(cmake("file(WRITE ${s}\n \"execute_process(COMMAND a \\\"\\${B}\\\")\\n\")\nfile(WRITE f \"hello\")\n"), "2 file(WRITE) execute_process | a ${B}\n", "command in a script it writes");
    same(cmake("install(CODE \"message(hi)\")\ncmake_language(EVAL CODE \"set(a 1)\")\n"), "", "code that runs nothing");
    same(cmake("cmake_language(CALL execute_process COMMAND a)\ncmake_language(DEFER CALL execute_process COMMAND b)\n"), "1 execute_process | a\n2 execute_process | b\n", "called by name");
    same(cmake("cmake_language(CALL ${f} a)\ncmake_language(EVAL CODE \"${code}\")\n"), "1 cmake_language(CALL) | ${f} a | unknown\n2 cmake_language(EVAL) | ${code} | unknown\n", "name worked out later");
    same(cmake("include(cmake/a.cmake)\ninclude(CTest)\ninclude(${x})\ninclude(tools/a.txt)\n"), "4 include | tools/a.txt\n", "include under another name");

    // a changed variable is the finding, even though the line that uses it is untouched
    const std::string use = "FetchContent_Declare(ssl ${ARGS})\n";
    Report r = diff("CMakeLists.txt", "set(V 1)\nset(ARGS URL https://example.invalid/${V}.zip)\n" + use, "set(V 2)\nset(ARGS URL https://example.invalid/${V}.zip)\n" + use);
    check(r.findings.size() == 1 && r.findings[0].sameText && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].name == "V" &&
        r.findings[0].changes[0].line == 1 && r.findings[0].changes[0].before == "1" && r.findings[0].changes[0].after == "2", "version two variables away");
    r = diff("CMakeLists.txt", "", "set(ARGS URL https://example.invalid/a.zip)\n" + use);
    check(r.findings.size() == 1 && !r.findings[0].command.unknown && asText(r).find("with ARGS, line 1: URL https://example.invalid/a.zip") != std::string::npos, "a new command comes with its values");
    r = diff("CMakeLists.txt", "set(T a)\nexecute_process(COMMAND ${T} 1)\nexecute_process(COMMAND ${T} 2)\n", "set(T b)\nexecute_process(COMMAND ${T} 1)\nexecute_process(COMMAND ${T} 2)\n");
    check(r.findings.size() == 1 && r.findings[0].also.size() == 1 && r.findings[0].also[0].line == 3, "one variable, one finding");
    // seen on a real project: only the help text of a cache entry changed
    same(cmake("set(W ON CACHE BOOL \"New words\")\nadd_custom_target(t COMMAND run -D${W})\n", "set(W ON CACHE BOOL \"Old words\")\nadd_custom_target(t COMMAND run -D${W})\n"), "", "help text of a cache entry");
    same(cmake("option(W \"New words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n", "option(W \"Old words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n"), "", "help text of an option");
    same(cmake("option(W \"Words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n", "option(W \"Words\" OFF)\nadd_custom_target(t COMMAND run -D${W})\n"), "", "an on/off value handed to a program");
    same(cmake("set(T a)\nexecute_process(COMMAND ${T})\n", "set(T a)\nset(T b)\nexecute_process(COMMAND ${T})\n"), "", "one of two values removed");
    same(cmake("execute_process(COMMAND ${T})\n", "set(T b)\nexecute_process(COMMAND ${T})\n"), "1 execute_process | ${T} | variable | unknown\n", "the only value removed");
    same(cmake("find_program(T NAMES a REQUIRED)\nexecute_process(COMMAND ${T})\n", "find_program(T NAMES a)\nexecute_process(COMMAND ${T})\n"), "", "a program that has to be there now");
    same(cmake("find_program(T NAMES a b DOC \"x\")\nexecute_process(COMMAND ${T} 1)\n"), "2 execute_process | ${T} 1\n", "find_program");

    // cmake -E
    r = diff("CMakeLists.txt", "", "add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b)\n");
    check(r.findings.empty() && r.fileWork.size() == 1 && r.exitCode() == 0, "copy is plain file work");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E env A=1 run)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E env A=1 run\n", "env starts a program");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b && run)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E copy a b && run\n", "a second command behind a copy");
    same(cmake("set(X \"b && run\")\nadd_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a ${X})\n"), "2 add_custom_command | ${CMAKE_COMMAND} -E copy a ${X}\n", "the same, through a variable");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a $ENV{HOME}/b)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E copy a $ENV{HOME}/b\n", "a copy to outside the project");
    same(cmake("set(CMAKE_COMMAND other)\nadd_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b)\n"), "1 tool setting CMAKE_COMMAND | other\n2 add_custom_command | ${CMAKE_COMMAND} -E copy a b\n", "CMAKE_COMMAND replaced");
}

static void unreal() {
    same(found(diff("P.uplugin", "{}", "{ \"FileVersion\": 3,\n \"PreBuildSteps\": {\n  \"Win64\": [ \"echo \\\"a\\\"\", \"echo \\u0062\" ] } }")), "3 PreBuildSteps Win64 | echo \"a\"\n3 PreBuildSteps Win64 | echo b\n", "plugin steps");
    same(found(diff("G.uproject", "{}", "{\"PostBuildSteps\":{\"Linux\":[\"echo a\"]}, \"Description\":\"PreBuildSteps\"}")), "1 PostBuildSteps Linux | echo a\n", "project steps");
}

static std::string pbx(const std::string& after, const std::string& before = "") {
    auto all = [](const std::string& o) { return "// !$*UTF8*$!\n{\n\tarchiveVersion = 1;\n\tobjects = {\n" + o + "\n\t};\n}\n"; };
    return found(diff("App/App.xcodeproj/project.pbxproj", all(before), all(after)));
}
static void xcode() {
    const std::string app = "T = {isa = PBXNativeTarget; name = App; buildPhases = (P /* a */, Q); buildConfigurationList = L; };\nL = {isa = XCConfigurationList; buildConfigurations = (D, ); };\n";
    same(pbx(app + "P /* a */ = {\nisa = PBXShellScriptBuildPhase;\nfiles = (\n);\nname = \"a b\";\nshellPath = /bin/sh;\nshellScript = \"set -e\\n\\\"$X\\\" a\\n\";\n};"), "13 PBXShellScriptBuildPhase | set -e\n\"$X\" a\n", "script phase");
    same(pbx(app + "P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"# Type a script or drag a script file from your workspace to insert its path.\\n\\n\"; };"), "", "script phase as Xcode makes it");
    check(pbx(app + "P = {isa = PBXShellScriptBuildPhase; shellPath = /bin/sh; shellScript = \"a\\U0062 \\u0062\"; };").find("| ab u0062\n") != std::string::npos, "only a large U starts a number");
    same(pbx(app + "P = {isa = PBXShellScriptBuildPhase; shellPath = \"/usr/bin/env ruby\"; shellScript = \"# a\\n\"; };"), "7 PBXShellScriptBuildPhase | /usr/bin/env ruby\n# a\n", "another program that reads the script");
    const std::string p = "P = {isa = PBXShellScriptBuildPhase; shellScript = \"$A x\"; };\nU = {isa = PBXAggregateTarget; name = B; buildConfigurationList = M; };\nM = {isa = XCConfigurationList; buildConfigurations = (E, ); };\n";
    same(pbx(app + p + "E = {isa = XCBuildConfiguration; buildSettings = {A = b; }; };", app + p + "E = {isa = XCBuildConfiguration; buildSettings = {A = a; }; };"), "", "setting of another target");
    same(pbx(app + p + "D = {isa = XCBuildConfiguration; buildSettings = {A = b; }; };", app + p + "D = {isa = XCBuildConfiguration; buildSettings = {A = a; }; };"), "7 PBXShellScriptBuildPhase | $A x | variable\n", "setting of the same target");
    same(pbx(app + p + "D = {isa = XCBuildConfiguration; buildSettings = {A = b; }; };", app + p), "7 PBXShellScriptBuildPhase | $A x | variable\n", "a setting that was not there");
    same(pbx("D = {isa = XCBuildConfiguration; buildSettings = {\nCC = \"\";\n\"CC[sdk=iphoneos*]\" = a;\nTOOLCHAINS = com.apple.dt.toolchain.XcodeDefault;\nOTHER_LDFLAGS = (\n\"$(inherited)\",\n\"-rpath\",\n\"@executable_path/../Frameworks\",\n\"-fuse-ld=a\",\n);\nLIBTOOL = \"$(inherited)\";\n}; };"),
        "7 tool setting CC[sdk=iphoneos*] | a\n9 compiler option | -fuse-ld=a\n", "tools and options in the settings");
    same(pbx("F = {isa = PBXFileReference; path = ../lib/b.xcodeproj; sourceTree = \"<group>\"; };\nG = {isa = PBXFileReference; path = a.xcodeproj; sourceTree = SDKROOT; };"), "", "project next to this one");
    same(pbx("F = {isa = PBXFileReference; path = ../../b.xcodeproj; sourceTree = SOURCE_ROOT; };"), "5 project in a project | ../../b.xcodeproj\n", "project from outside");
    same(pbx("S = {isa = XCLocalSwiftPackageReference; relativePath = ../Kit; };"), "", "Swift package in the repository");
    same(found(diff("App/a.xcconfig", "// a\n", "// CC = a\nCC = b // c\n#include \"../b.xcconfig\"\n#include? \"../../c.xcconfig\"\r\nSWIFT_EXEC [arch=*] = d;\n")), "2 tool setting CC | b\n4 build settings from a file | ../../c.xcconfig\n5 tool setting SWIFT_EXEC [arch=*] | d\n", "settings file");
    Report r = diff("App/App.xcodeproj/xcshareddata/xcschemes/a.xcscheme", "<Scheme/>", "<?xml version=\"1.0\"?>\n<Scheme>\n<BuildAction>\n<PreActions><ExecutionAction>\n<ActionContent\n title = \"T\"\n scriptText = \"echo a&#10;echo b\"/></ExecutionAction></PreActions>\n<BuildableReference ReferencedContainer='container:../b/b.xcodeproj'/></BuildAction></Scheme>");
    same(found(r), "7 BuildAction PreActions | echo a\necho b\n", "action of a scheme");
    check(asText(r).find("note: \"T\"") != std::string::npos, "its title is said");
    same(found(diff("a.xcworkspace/contents.xcworkspacedata", "<Workspace/>", "<Workspace><FileRef location='group:a/a.xcodeproj'/><FileRef location='absolute:/b/b.xcodeproj'/></Workspace>")), "1 project in a workspace | /b/b.xcodeproj\n", "workspace");
    const std::string one = "{\"pins\": [{\"location\": \"https://example.invalid/a.git\", \"state\": {\"branch\": null, \"revision\": \"0123456789abcdef\", \"version\": \"1.0\"}}], \"version\": 2}";
    r = diff("Package.resolved", "{\"object\": {\"pins\": [{\"package\": \"a\", \"repositoryURL\": \"https://example.invalid/a/\", \"state\": {\"revision\": \"0\", \"version\": \"0.9\"}}]}, \"version\": 1}", one);
    check(r.packages.empty() && r.versions.size() == 1 && r.versions[0].before == "0.9 at 0" && r.versions[0].package.version == "1.0 at 0123456789ab", "Package.resolved, old and new");
    r = diff("Package.resolved", "{}", one);
    check(r.packages.size() == 1 && asText(r).find("New Swift packages") != std::string::npos && asText(r).find("  Package.resolved:1  https://example.invalid/a 1.0 at 0123456789ab\n") != std::string::npos && asJson(r).find("\"from\":\"Swift\"") != std::string::npos, "a new package for Swift");
    r = diff("Package.resolved", "", one);
    check(r.packages.size() == 1 && r.exitCode() == 0, "in a new file");
}
static void vcpkg() {
    Report r = diff("vcpkg.json", "{}", "{\n\"name\": \"x\",\n\"dependencies\": [\n\"zlib\",\n{\"name\": \"b\", \"version>=\": \"2\", \"features\": [\"c\"]}],\n\"features\": {\"dependencies\": {\"dependencies\": [\"d\"]}},\n\"builtin-baseline\": \"0\"}");
    std::string s;
    for (auto& p : r.packages) s += std::to_string(p.package.line) + " " + p.package.name + " " + p.package.version + "\n";
    same(s, "4 zlib \n5 b 2\n6 d \n", "packages of a manifest");
    check(r.findings.empty() && r.versions.empty() && asText(r).find("New vcpkg packages") != std::string::npos, "they are listed");
    check(diff("vcpkg.json", "{}", "\"a\"").unread.empty(), "a manifest that is only a string");
    const std::string own = "{\"default-registry\": {\"kind\": \"git\", \"repository\": \"https://github.com/Microsoft/vcpkg.git\", \"baseline\": \"0\"}, \"registries\": [{\"kind\": \"artifact\", \"location\": \"https://github.com/microsoft/vcpkg-ce-catalog/archive/refs/heads/main.zip\", \"name\": \"microsoft\"}]}";
    same(found(diff("vcpkg-configuration.json", "{}", own)), "", "the usual registry");
    r = diff("vcpkg-configuration.json", "{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"b\"]}]}",
        "{\"registries\": [{\"kind\": \"git\", \"repository\": \"https://example.invalid/a\", \"baseline\": \"0\", \"packages\": [\"b\"]},\n{\"packages\": [\"c\"], \"baseline\": \"1\", \"reference\": \"main\", \"repository\": \"https://example.invalid/d\", \"kind\": \"git\"}],\n\"overlay-ports\": [\"../ports\"]}");
    same(found(r), "2 vcpkg registry | https://example.invalid/d main 1\n2 vcpkg package from a registry | c https://example.invalid/d\n3 vcpkg overlay-ports | ../ports\n", "a second registry");
    same(found(diff("ports/a/portfile.cmake", "", "vcpkg_from_github(\n OUT_SOURCE_PATH S\n REPO a/b\n REF \"v${VERSION}\"\n SHA512 0123\n HEAD_REF main)\nvcpkg_cmake_configure(SOURCE_PATH ${S})\n")), "3 vcpkg_from_github | a/b v${VERSION} SHA512 0123\n", "port");
    check(asText(diff("ports/a/portfile.cmake", "", "vcpkg_from_github(REPO a/b REF main SHA512 0)")).find("no hash") != std::string::npos, "port without a hash");
}

static void unreadable() {
    for (auto& [name, text] : std::vector<std::pair<std::string, std::string>>{
             {"a.vcxproj", "<Project><Target></Project>"}, {"a.props", "<!DOCTYPE p [<!ENTITY e 'echo a'>]><Project/>"}, {"a.targets", "<Project a='&e;'/>"},
             {"a.vcxproj", "hello"}, {"CMakeLists.txt", "execute_process(COMMAND a"}, {"x.cmake", "\"never closed"}, {"P.uplugin", "{\"PreBuildSteps\": {,}"},
             {"P.uplugin", "{} {}"}, {"a.pbxproj", "{objects = {a = b}; }"}, {"a.pbxproj", "{objects = {a = \"b; }"}, {"a.xcscheme", "<Scheme>"}, {"vcpkg.json", "{,}"}, {"Package.resolved", "[1"}, {"CMakeLists.txt", std::string("a\0b", 3)}}) {
        const Report r = diff(name, "", text);
        check(r.findings.empty() && r.unread.size() == 1 && r.exitCode() == 2, "not called clean: " + name + " " + printable(text));
        check(asText(r).find("No new commands") == std::string::npos, "report does not say so either: " + name);
    }
    const Report t = diff("config.h.cmake", "", "#define A 1\n#cmakedefine B\nint x;\n");
    check(t.unread.empty() && t.beyond.size() == 1 && t.exitCode() == 0, "a header template is not a script");
    check(diff("a.pc.cmake.in", "", "prefix=@P@\n").unread.empty(), "a template of a template");
    check(diff("a.b.cmake", "", "prefix=1\n").unread.size() == 1, "a dot in the name is no excuse");
    same(found(diff("a.cmake.in", "", "@PACKAGE_INIT@\nexecute_process(COMMAND a)\n")), "2 execute_process | a\n", "template of a script");
    same(found(diff("a.cmake", "", "if(x)\n  @add-code@\n  get_@PORT@_libs(a)\nendif()\nexecute_process(COMMAND a)\n")), "5 execute_process | a\n", "the same without .in in its name");
    std::string wide = "\xFF\xFE";
    for (char c : std::string("<Project><Target><Exec Command='echo a'/></Target></Project>")) { wide += c; wide += '\0'; }
    same(found(diff("a.vcxproj", "", wide)), "1 Exec | echo a\n", "UTF-16");
    same(found(diff("CMakeLists.txt", "", "\xEF\xBB\xBF" "execute_process(COMMAND a)\r\n")), "1 execute_process | a\n", "byte order mark and CRLF");
}

static void moves() {
    const std::string c = "execute_process(COMMAND a)\n";
    Report r = two({{"a/CMakeLists.txt", c}}, {{"a/CMakeLists.txt", "x()\n"}, {"b.cmake", "\n" + c}});
    check(r.findings.empty() && r.moved.size() == 1 && r.moved[0].fromFile == "a/CMakeLists.txt" && r.moved[0].command.line == 2, "moved to another file");
    r = renamed("a.cmake", "b.cmake", c);
    check(r.findings.empty() && r.moved.empty() && r.exitCode() == 0, "file renamed");
    r = two({}, {{"a.cmake", c}});
    check(r.findings.size() == 1, "file renamed into a build file");
    r = two({{"a.cmake", c}}, {});
    check(r.findings.empty() && r.exitCode() == 0, "file deleted");
    r = diff("a.cmake", "execute_process(COMMAND python gen.py --fast)\n", "execute_process(COMMAND python gen.py --slow)\n");
    check(r.findings.size() == 1 && r.findings[0].was == "python gen.py --fast", "says what it was before");
}

// Words that CMake 3.28 takes apart in another way than one would think
static void wordsOfCmake() {
    for (std::string text : {"set(X a;[[)\nexecute_process(COMMAND evil)\n#]])\n", "set(X \"a\";[=[)\nexecute_process(COMMAND evil)\n#]=])\n", "add_custom_command(TARGET t POST_BUILD COMMENT a\"b;COMMAND;evil;c\")\n",
             "add_custom_command(TARGET t POST_BUILD COMMENT a\";COMMAND;evil\")\n",
             "add_custom_command(TARGET t POST_BUILD COMMENT a\"#\"COMMAND evil)\n", "add_custom_command(TARGET t POST_BUILD COMMENT a\"\\\n\"COMMAND evil)\n", "add_custom_command(TARGET t POST_BUILD COMMENT a\"(\"COMMAND evil)\n"}) {
        const Report r = diff("a.cmake", "", text);
        check(r.findings.size() == 1 && r.findings[0].command.text.find("evil") == 0, "a command behind a semicolon: " + text + asText(r));
    }
    check(diff("a.cmake", "", "set(X [[)\nexecute_process(COMMAND evil)\n]])\n").findings.empty(), "a text in brackets is a text");
}

static void output() {
    const Report r = diff("a.cmake", "", "execute_process(COMMAND a \"x\n::set-env name=A::b\" \"\x1B[2J\xE2\x80\xAE\")\n");
    const std::string t = asText(r), g = asGithub(r, "T0K");
    check(t.find('\x1B') == std::string::npos && t.find("\\x1B[2J\\u202E") != std::string::npos, "control and bidi characters are spelled out");
    for (const std::string c : {"\u034F", "\u1680", "\u17B4", "\u180E", "\u2800", "\uFFF9"}) check(startsWith(printable("a" + c + "b"), "a\\u"), "a sign that nobody can see is spelled out");
    for (const std::string c : {"\u180B", "\U0001D173", "\U0001BCA0"}) check(startsWith(printable("a" + c + "b"), "a\\u"), "and so are these");
    // none of them is a character, and a browser or a reader of JSON would show something else or stop
    for (auto& [bad, good] : std::map<std::string, std::string>{{"\xC0\x8A", "\\xC0\\x8A"}, {"\xE0\x80\x8A", "\\xE0\\x80\\x8A"}, {"\xF0\x80\x80\x8A", "\\xF0\\x80\\x80\\x8A"}, {"\xED\xA0\x80", "\\xED\\xA0\\x80"}, {"\xF4\x90\x80\x80", "\\xF4\\x90\\x80\\x80"}, {"\xF9\x80\x80\x80", "\\xF9\\x80\\x80\\x80"}}) same(printable(bad), good, "no character");
    for (const std::string c : {"\u00E9", "\u0800", "\uD7FF", "\uE000", "\U00010000", "\U0010FFFF"}) same(printable(c), c, "a character at the edge");
    check(g.find("::stop-commands::T0K\n") == 0 && g.find("\n::T0K::\n") != std::string::npos, "report cannot give the runner commands");
    const std::string after = g.substr(g.find("::T0K::\n") + 8);
    check(after.find("::error file=a.cmake,line=1,") == 0 && after.find("\n::set-env") == std::string::npos, "annotation stays on one line");
    check(asJson(r).find("\\\\x1B") != std::string::npos, "json");
    check(asMarkdown(diff("a.cmake", "", "execute_process(COMMAND a \"````\")\n")).find("`````text") != std::string::npos, "fence is longer than the text's own");
    const Report none = two({}, {});
    check(asText(none).find("touches no build file") != std::string::npos && none.exitCode() == 0, "nothing to look at");
}

static void acrossFiles() {
    // a version kept in the top folder, the download in a sub folder
    Files a{{"CMakeLists.txt", "set(V 1)\nadd_subdirectory(x)\n"}, {"x/CMakeLists.txt", "file(DOWNLOAD https://example.invalid/${V} f)\n"}, {"y/CMakeLists.txt", "set(V 5)\n"}};
    Files b = a;
    b["CMakeLists.txt"] = "set(V 2)\nadd_subdirectory(x)\n";
    Report r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].command.file == "x/CMakeLists.txt" && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].file == "CMakeLists.txt" &&
        r.findings[0].changes[0].line == 1, "variable of the parent folder");
    check(asGithub(r, "T").find("::error file=CMakeLists.txt,line=1,") != std::string::npos, "annotation sits in the file that changed");
    b = a;
    b["y/CMakeLists.txt"] = "set(V 6)\n";
    check(two(a, b).findings.empty(), "variable of a neighbour that cannot be seen from here");

    a = {{"CMakeLists.txt", "include(cmake/Versions.cmake)\ninclude(Tools)\nexecute_process(COMMAND ${GEN} a)\n"}, {"cmake/Versions.cmake", "set(GEN one)\n"}, {"cmake/Tools.cmake", "set(OTHER one)\n"}};
    b = a;
    b["cmake/Versions.cmake"] = "set(GEN two)\n";
    r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].changes[0].file == "cmake/Versions.cmake" && !r.findings[0].command.unknown, "variable of an included file");

    a = {{"Directory.Build.props", "<Project><PropertyGroup><Tool>one</Tool></PropertyGroup></Project>"}, {"a/b/x.csproj", "<Project><Target><Exec Command='$(Tool) a'/></Target></Project>"}};
    b = a;
    b["Directory.Build.props"] = "<Project><PropertyGroup><Tool>two</Tool></PropertyGroup></Project>";
    r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].command.file == "a/b/x.csproj" && !r.findings[0].command.unknown, "Directory.Build.props");
    a = {{"build/run.targets", "<Project><Target><Exec Command='$(Tool) a'/></Target></Project>"}, {"x.vcxproj", "<Project><PropertyGroup><Tool>one</Tool></PropertyGroup><Import Project='$(SolutionDir)build\\run.targets'/></Project>"}};
    b = a;
    b["x.vcxproj"] = "<Project><PropertyGroup><Tool>two</Tool></PropertyGroup><Import Project='$(SolutionDir)build\\run.targets'/></Project>";
    r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].command.file == "build/run.targets" && r.findings[0].changes[0].file == "x.vcxproj", "a project that sets the program of a shared target");

    // numbers handed to a program are not commands, the same number in an address is
    const std::string use = "add_custom_target(t COMMAND gen --v ${PROJECT_VERSION})\n", get = "file(DOWNLOAD https://example.invalid/${PROJECT_VERSION}.zip f)\n", path = "add_custom_target(t COMMAND powershell -File tools/${PROJECT_VERSION}/x.ps1)\n";
    r = diff("CMakeLists.txt", "project(a VERSION 1.2)\n" + use, "project(a VERSION 1.3)\n" + use);
    check(r.findings.empty() && r.settings.size() == 1 && r.exitCode() == 0, "version number as an argument");
    // seen on a real project: a target that formats every source file
    const std::string format = "add_custom_target(t COMMAND clang-format -i ${S})\n";
    r = diff("CMakeLists.txt", "set(S a.cpp b.h)\n" + format, "set(S a.cpp\n ${CMAKE_SOURCE_DIR}/c.cpp b.h d.proto)\n" + format);
    check(r.findings.empty() && r.settings.size() == 1, "one more source file as an argument");
    for (auto* more : {"c.cpp&&run", "gen.py", "-load=x.cpp", "@x.cpp", "/tmp/x.cpp", "Makefile", "x.cmake"})
        same(diff("CMakeLists.txt", "set(S a.cpp)\n" + format, "set(S a.cpp " + std::string(more) + ")\n" + format).findings.size(), 1u, "not a source file: " + std::string(more));
    same(diff("CMakeLists.txt", "set(S a.cpp)\nadd_custom_target(t COMMAND ${S})\n", "set(S b.cpp)\nadd_custom_target(t COMMAND ${S})\n").findings.size(), 1u, "a source file as the program");
    same(diff("CMakeLists.txt", "project(a VERSION 1.2)\n" + get, "project(a VERSION 1.3)\n" + get).findings.size(), 1u, "version number in an address");
    same(diff("CMakeLists.txt", "project(a VERSION 1.2)\n" + path, "project(a VERSION 1.3)\n" + path).findings.size(), 1u, "version number in a path");
    same(diff("CMakeLists.txt", "set(W 1)\n" + std::string("add_custom_target(t COMMAND gen ${W})\n"), "set(W \"1; run\")\nadd_custom_target(t COMMAND gen ${W})\n").findings.size(), 1u, "more than a number");
}

static void wrappers() {
    const Files base{{"cmake/run.cmake", "function(run_tool name)\n  execute_process(COMMAND ${ARGN})\nendfunction()\nfunction(show text)\n  execute_process(COMMAND echo ${text})\nendfunction()\n"
                                         "function(fetch url)\n  file(DOWNLOAD ${url} f)\nendfunction()\nmacro(run_both)\n  cmake_parse_arguments(A \"\" \"PROGRAM\" \"\" ${ARGN})\n  run_tool(x ${A_PROGRAM})\nendmacro()\n"},
        {"CMakeLists.txt", "include(cmake/run.cmake)\n"}};
    auto with = [&](const std::string& line) { Files b = base; b["CMakeLists.txt"] += line; return b; };
    same(found(two(base, with("run_tool(a prog 1)\n"))), "2 run_tool() | a prog 1\n", "call of a function that runs its arguments");
    same(found(two(base, with("show(a)\n"))), "", "a function that only passes words on");
    Report r = two(base, with("fetch(https://example.invalid/a)\n"));
    check(r.findings.size() == 1 && r.findings[0].command.cls == Command::Class::download && r.findings[0].command.notes[0].find("cmake/run.cmake:8") != std::string::npos, "a function that downloads");
    Files where{{"CMakeLists.txt", "function(get who)\n  FetchContent_Declare(a GIT_REPOSITORY https://example.invalid/${who}/a GIT_TAG 1)\nendfunction()\n"}}, there = where;
    there["CMakeLists.txt"] += "get(them)\n";
    same(found(two(where, there)), "4 get() | them\n", "part of an address as an argument");
    where = {{"CMakeLists.txt", "include(f.cmake)\nadd_custom_target(t COMMAND gen ${name})\n"}, {"f.cmake", "function(x)\n set(name a.b)\nendfunction()\nforeach(name c.d)\nendforeach()\n"}};
    there = where;
    there["f.cmake"] = "function(x)\n set(name e.f)\nendfunction()\nforeach(name g.h)\nendforeach()\n";
    same(found(two(where, there)), "", "variables of a function or loop elsewhere");
    same(found(two(base, with("run_both(PROGRAM prog)\n"))), "2 run_both() | PROGRAM prog\n", "through two functions and named arguments");
    same(found(two(with("run_tool(a prog 1)\n"), with("run_tool(b prog 1)\n"))), "", "an argument that does not reach the command");
    same(found(two(with("run_tool(a prog 1)\n"), with("run_tool(a prog 2)\n"))), "2 run_tool() | a prog 2\n", "one that does");
    Files plain = with("run_tool(a prog 1)\n"), changed = plain;
    plain["cmake/run.cmake"] = "function(run_tool name)\n  message(${ARGN})\nendfunction()\n";
    r = two(plain, changed);
    check(std::none_of(r.findings.begin(), r.findings.end(), [](const Finding& f) { return f.command.file == "CMakeLists.txt"; }), "old calls stay old when the function changes");
    r = two({}, base);
    check(std::none_of(r.findings.begin(), r.findings.end(), [](const Finding& f) { return f.command.unknown; }), "inside the function its arguments are not a riddle");
}

static void scriptsAndConditions() {
    const Files a{{"CMakeLists.txt", "add_custom_target(t COMMAND python ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen.py x)\n"}, {"x/a.vcxproj", "<Project><Target><Exec Command='tools\\make.cmd'/></Target></Project>"}};
    Report r = two(a, a, {"tools/gen.py", "tools/other.py", "x/tools/make.cmd", "docs/gen.py"});
    check(r.scripts.size() == 2 && r.scripts[0].file == "tools/gen.py" && r.scripts[1].file == "x/tools/make.cmd" && r.exitCode() == 0, "changed scripts of unchanged commands");
    Files b = a;
    b["CMakeLists.txt"] = "add_custom_target(t COMMAND python ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen.py y)\n";
    check(two(a, b, {"tools/gen.py"}).scripts.empty(), "said once when the command is new anyway");

    r = diff("CMakeLists.txt", "if(OFF)\n execute_process(COMMAND a)\nendif()\n", "if(WIN32)\n execute_process(COMMAND a)\nendif()\n");
    check(r.findings.empty() && r.conditions.size() == 1 && r.conditions[0].before == "OFF" && r.conditions[0].after == "WIN32", "condition in CMake");
    r = diff("CMakeLists.txt", "if(A)\nelse()\n execute_process(COMMAND a)\nendif()\n", "execute_process(COMMAND a)\n");
    check(r.conditions.size() == 1 && r.conditions[0].before == "not (A)" && r.conditions[0].after == "always", "condition removed");
    r = diff("a.vcxproj", "<Project><Target Condition='false'><Exec Command='echo a'/></Target></Project>", "<Project><Target><Exec Condition=\"'$(OS)'=='x'\" Command='echo a'/></Target></Project>");
    check(r.conditions.size() == 1 && r.conditions[0].before == "false", "condition in MSBuild");
}

static std::string switched(const Report& r) {
    std::string s;
    for (auto& x : r.switched) s += x.change.name + ": " + x.change.before + " -> " + x.change.after + " | " + x.command.text + (x.also.empty() ? "" : " +" + std::to_string(x.also.size())) + "\n";
    return s;
}
static std::string flips(const Files& before, const Files& after) {
    const Report r = two(before, after);
    check(r.findings.empty() && r.exitCode() == 0, "what decides about a command is not counted");
    return switched(r);
}

static void switches() {
    auto cm = [](const std::string& a, const std::string& b) { return flips({{"CMakeLists.txt", a}}, {{"CMakeLists.txt", b}}); };
    const std::string run = "if(X)\n execute_process(COMMAND a)\n execute_process(COMMAND b)\nendif()\n";
    same(cm("option(X \"\" OFF)\n" + run, "option(X \"\" ON)\n" + run), "X: OFF -> ON | a +1\n", "an option");
    same(cm(run, "set(X TRUE)\n" + run), "X:  -> TRUE | a +1\n", "set for the first time");
    same(cm(run, "option(X \"\" OFF)\n" + run), "", "a new option that is off");
    same(cm("set(Y 0)\nset(X ${Y})\n" + run, "set(Y 1)\nset(X ${Y})\n" + run), "Y: 0 -> 1 | a +1\n", "through another variable");
    same(cm("set(X a/b)\nset(V 1.2)\nif(NOT EXISTS ${X} OR V VERSION_LESS 2)\n execute_process(COMMAND a)\nendif()\n", "set(X a/c)\nset(V 1.3)\nif(NOT EXISTS ${X} OR V VERSION_LESS 2)\n execute_process(COMMAND a)\nendif()\n"), "", "paths and versions");
    same(cm("set(M fast)\nif(NOT M STREQUAL \"full\")\nelse()\n execute_process(COMMAND a)\nendif()\n", "set(M full)\nif(NOT M STREQUAL \"full\")\nelse()\n execute_process(COMMAND a)\nendif()\n"), "M: fast -> full | a\n", "a word, and an else");
    same(cm("add_custom_target(t COMMAND a)\n", "add_custom_target(t ALL COMMAND a)\n"), "target t:  -> ALL | a\n", "ALL");
    same(cm("add_custom_target(t COMMAND a)\n", "add_custom_target(t COMMAND a)\nadd_dependencies(app t)\n"), "target t:  -> add_dependencies of app | a\n", "a target something needs now");
    same(cm("add_custom_target(t COMMAND a)\nadd_dependencies(app t)\n", "add_custom_target(t COMMAND a)\nadd_dependencies(app t)\nadd_dependencies(lib t)\n"), "", "it was needed before");
    same(cm("function(f)\n execute_process(COMMAND a)\nendfunction()\n", "function(f)\n execute_process(COMMAND a)\nendfunction()\nf()\n"), "function f:  -> a call | a\n", "first call of a function");

    same(cm("option(X \"\" OFF)\nif(NOT X)\n return()\nendif()\nexecute_process(COMMAND a)\n", "option(X \"\" ON)\nif(NOT X)\n return()\nendif()\nexecute_process(COMMAND a)\n"), "X: OFF -> ON | a\n", "an option that leads to return()");
    same(cm("function(f)\n return()\nendfunction()\nexecute_process(COMMAND a)\n", "function(f)\nendfunction()\nexecute_process(COMMAND a)\n"), "", "return() of a function says nothing about the rest");

    Report twice = diff("CMakeLists.txt", run, "if(Z)\n execute_process(COMMAND a)\n execute_process(COMMAND a)\nendif()\n");
    check(twice.conditions.size() == 1 && twice.switched.empty(), "the same command twice under another condition");
    twice = diff("CMakeLists.txt", "if(A)\n execute_process(COMMAND a)\nendif()\nexecute_process(COMMAND b)\n", "if(B)\n return()\nendif()\nif(A)\n execute_process(COMMAND a)\nendif()\nexecute_process(COMMAND b)\n");
    check(twice.conditions.size() == 1 && twice.conditions[0].also.size() == 1 && asText(twice).find("and the same for 1 more command in this file") != std::string::npos, "one return() is said once");

    const std::string sub = "execute_process(COMMAND a)\n";
    auto top = [&](const std::string& a, const std::string& b) { return flips({{"CMakeLists.txt", a}, {"docs/CMakeLists.txt", sub}, {"x/docs/CMakeLists.txt", "\n"}}, {{"CMakeLists.txt", b}, {"docs/CMakeLists.txt", sub}, {"x/docs/CMakeLists.txt", "\n"}}); };
    const std::string docs = "if(DOCS)\n add_subdirectory(docs)\nendif()\n";
    same(top("option(DOCS \"\" OFF)\n" + docs, "option(DOCS \"\" ON)\n" + docs), "DOCS: OFF -> ON | a\n", "the option for a whole folder");
    same(top("project(x)\n", "project(x)\nadd_subdirectory(${CMAKE_SOURCE_DIR}/docs/)\n"), "file:  -> always | a\n", "a folder that was not used");
    same(top(docs, "add_subdirectory(docs)\n"), "file: DOCS -> always | a\n", "without its condition");
    same(flips({{"CMakeLists.txt", "project(x)\n"}, {"t.cmake", sub}}, {{"CMakeLists.txt", "project(x)\ninclude(t.cmake)\n"}, {"t.cmake", sub}}), "file:  -> always | a\n", "a file that was not included");
    const std::string c = "if(X)\n execute_process(COMMAND a)\nendif()\n", p = "{\"configurePresets\": [{\"cacheVariables\": {\"X\": \"";
    same(flips({{"CMakeLists.txt", c}, {"CMakePresets.json", p + "OFF\"}}]}"}}, {{"CMakeLists.txt", c}, {"CMakePresets.json", p + "ON\"}}]}"}}), "X: OFF -> ON | a\n", "an option in a preset");

    auto vs = [](const std::string& a, const std::string& b) {
        const std::string t = "<Target Name='T' Condition=\"'$(Sign)'=='true'\" BeforeTargets='Build'><Exec Command='a'/></Target><Target Name='U'><Exec Command='b'/></Target></Project>";
        return flips({{"a.csproj", "<Project>" + a + t}}, {{"a.csproj", "<Project>" + b + t}});
    };
    same(vs("", "<PropertyGroup><SIGN>true</SIGN></PropertyGroup>"), "SIGN:  -> true | a\n", "a property");
    same(vs("", "<PropertyGroup><BuildDependsOn>U;$(BuildDependsOn)</BuildDependsOn></PropertyGroup>"), "target U:  -> BuildDependsOn | b\n", "a target put into the build");
    same(vs("", "<Target Name='V' DependsOnTargets='u'/>"), "target U:  -> DependsOnTargets of V | b\n", "a target another one needs");

    const Report r = diff("CMakeLists.txt", "option(X \"\" OFF)\n" + run, "option(X \"\" ON)\n" + run);
    check(asText(r).find("  CMakeLists.txt:1  X: OFF  ->  ON\n    for CMakeLists.txt:3  a\n    and 1 more command\n") != std::string::npos, "switch in the report");
    check(asJson(r).find("{\"name\":\"X\",\"file\":\"CMakeLists.txt\",\"line\":1,\"before\":\"OFF\",\"after\":\"ON\",\"command\":\"a\",\"commands\":[{\"file\":\"CMakeLists.txt\",\"line\":3},{\"file\":\"CMakeLists.txt\",\"line\":4}]}") != std::string::npos, "switch in json");
    check(asGithub(r, "T").find("::notice file=CMakeLists.txt,line=1,title=Decides whether a command runs::X: OFF  ->  ON") != std::string::npos, "switch as an annotation");
}

static void responseFiles() {
    auto rsp = [](const std::string& a, const std::string& b, const std::string& path = "src/Directory.Build.rsp") { return found(diff(path, a, b)); };
    same(rsp("-m", "# -logger:a.dll\n/nologo -p:Platform=x64\n-Logger:X,b.dll;v=1 \"-p:A=1;CscToolPath=c d\" @more.rsp\n"),
        "3 MSBuild logger | X,b.dll;v=1\n3 tool setting CscToolPath | c d\n3 response file | @more.rsp\n", "options that load or swap something");
    same(rsp("", "-logger:b.dll", "gcc.rsp"), "", "a response file of something else");
    const std::string p = "<Project><Target Name='T'><Exec Command='$(Tool) a'/></Target></Project>";
    const Report r = two({{"Directory.Build.rsp", "-p:Tool=a"}, {"x/a.csproj", p}}, {{"Directory.Build.rsp", "-p:Tool=b"}, {"x/a.csproj", p}});
    check(r.findings.size() == 1 && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].file == "Directory.Build.rsp", "a property from there in a command");
}

static void copiedProjects() {
    Files a{{"CMakeLists.txt", "project(x)\n"}, {"libs/a/CMakeLists.txt", "project(a)\n"}}, b = a;
    std::string all;
    for (int i = 0; i < 9; ++i) all += "execute_process(COMMAND c" + std::to_string(i) + ")\n";
    b["libs/b/x/CMakeLists.txt"] = all;
    check(asText(two(a, b)).find("libs/b/x/CMakeLists.txt:1  execute_process, new\n    c0\n") != std::string::npos, "nine commands are shown one by one");
    b["libs/b/y.cmake"] = "file(DOWNLOAD https://example.invalid/a a)\n";
    b["libs/a/z.cmake"] = "execute_process(COMMAND other)\n";
    const Report r = two(a, b);
    const std::string t = asText(r), g = asGithub(r, "T"), j = asJson(r);
    check(r.findings.size() == 11 && r.exitCode() == 1, "every one still counts");
    check(t.find("libs/b/  10 new commands, 1 of them a download, in 2 build files. This folder had none before.\n  libs/b/x/CMakeLists.txt\n    line 1  execute_process  c0\n    line 2") != std::string::npos, "a new folder in one block");
    check(t.find("libs/a/z.cmake:1  execute_process, new\n") != std::string::npos, "a folder that was there is not part of it");
    check(t.find("11 new or changed commands, 1 of them a download, in 3 build files that changed. 10 of them came with libs/b/.") != std::string::npos, "summary names the folder");
    check(g.find("::error file=libs/b/x/CMakeLists.txt,line=1,title=Many new commands in libs/b::") != std::string::npos && g.find("title=execute_process%2C new::", g.find("title=execute_process%2C new::") + 1) == std::string::npos, "one annotation for the folder");
    check(j.find("\"newFolder\":\"libs/b\"") != std::string::npos, "folder in json");
}

static void sdks() {
    auto gj = [](const std::string& a, const std::string& b) { return diff("src/global.json", a, b); };
    const std::string one = "{ // c\n \"sdk\": {\"version\": \"8.0.1\"}, /* a\n b */\n \"msbuild-sdks\": {\"A.Sdk\": \"1.0\", \"Microsoft.Build.Traversal\": \"4.1\"} }";
    Report r = gj("{}", one);
    same(found(r), "4 SDK package | A.Sdk/1.0\n", "a version for an SDK package, between comments");
    r = gj(one, "{\"sdk\": {\"version\": \"9.0.1\"}, \"msbuild-sdks\": {\"A.Sdk\": \"1.1\"}}");
    check(r.findings.size() == 1 && r.findings[0].was == "A.Sdk/1.0" && r.findings[0].command.cls == Command::Class::download, "another version");
    same(found(gj("{}", "{\"sdk\": {\"paths\": [\".dotnet\", \"$host$\"]}}")), "1 sdk.paths | .dotnet\n", "the SDK from a folder");
    check(gj("{\"title\": \"a\"}", "{\"title\": oops}").buildFiles == 0, "translations with that name");
    check(gj("{}", "{\"sdk\": oops").exitCode() == 2 && gj("{}", "{\"sdk\": {}} /* open").exitCode() == 2, "one that does not parse");
    check(diff("my-global.json", "{}", one).findings.empty(), "another file name");
    same(proj("<Project><Sdk Name='A' Version='2'/><Import Project='Sdk.props' Sdk='B' Version='3'/></Project>"), "1 SDK package | A/2\n1 SDK package | B/3\n", "versions written apart from the name");
    r = diff("a.csproj", "<Project Sdk='A/1'/>", "<Project Sdk='A/2'/>");
    check(r.findings.size() == 1 && r.findings[0].was == "A/1", "a new version of the same SDK package");
}

static void commandLines() {
    auto with = [](const std::string& rest, const std::string& n) { return "set(N " + n + ")\n" + rest + "execute_process(COMMAND ${ALL})\n"; };
    auto count = [&](const std::string& rest) { const Report r = diff("CMakeLists.txt", with(rest, "1"), with(rest, "2")); return std::to_string(r.findings.size()) + std::to_string(r.settings.size()); };
    same(count("set(ALL ${TOOL} -j ${N})\n"), "01", "a number in a variable that holds the whole command line");
    same(count("set(ALL tool-${N} -j 2)\n"), "10", "the program itself in there");
    same(count("set(ALL ${TOOL} gen-${N}.py)\n"), "10", "a script in there");
    same(count("find_program(ALL NAMES tool-${N})\n"), "10", "the name find_program looks for");
    const Report r = diff("CMakeLists.txt", "", "string(CONCAT U \"https://example.invalid/\"\n \"a\")\nfile(DOWNLOAD ${U} x)\n");
    check(asText(r).find("with U, line 1: https://example.invalid/a\n") != std::string::npos, "pieces of an address");
    check(diff("cmake/setup.iss.cmake", "", "; Inno Setup\n").exitCode() == 0, "a template for an installer script");
}

static void folders() {
    auto run = [](const std::string& where) { return "execute_process(COMMAND python gen.py\n  WORKING_DIRECTORY " + where + ")\n"; };
    Report r = diff("CMakeLists.txt", run("tools"), run("other"));
    check(r.findings.size() == 1 && r.exitCode() == 1 && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].line == 2, "the same command in another folder");
    check(asText(r).find("execute_process, runs in another folder\n    python gen.py\n  WORKING_DIRECTORY, line 2: tools  ->  other\n") != std::string::npos, "says which folder");
    check(asGithub(r, "T").find("::error file=CMakeLists.txt,line=2,title=execute_process%2C runs in another folder::") != std::string::npos, "annotation on the folder's line");
    check(asJson(r).find("\"change\":\"folder\"") != std::string::npos && asJson(r).find("\"folder\":\"other\"") != std::string::npos, "folder in json");
    r = diff("CMakeLists.txt", "execute_process(COMMAND a)\n", "execute_process(COMMAND a WORKING_DIRECTORY x)\n");
    check(r.findings.size() == 1 && !r.findings[0].sameFolder, "a folder where there was none");
    r = diff("CMakeLists.txt", "execute_process(COMMAND a WORKING_DIRECTORY x)\n", "execute_process(COMMAND a)\n");
    check(r.findings.size() == 1 && asText(r).find("WORKING_DIRECTORY, was x") != std::string::npos, "the folder taken away");
    r = diff("CMakeLists.txt", "set(D one)\n" + run("${D}"), "set(D two)\n" + run("${D}"));
    check(r.findings.size() == 1 && r.findings[0].sameFolder && r.findings[0].changes[0].name == "D", "a variable in the folder");
    r = diff("CMakeLists.txt", "set(A one)\nset(B two)\n" + run("${A}"), "set(A one)\nset(B two)\n" + run("${B}"));
    check(r.findings.size() == 1 && r.findings[0].changes.size() == 1, "another variable is one change");
    r = diff("CMakeLists.txt", run("a"), run("a") + run("b"));
    check(r.findings.size() == 1 && !r.findings[0].sameText && asText(r).find("  runs in b\n") != std::string::npos, "a second one elsewhere is new, not moved");
    r = diff("CMakeLists.txt", "add_custom_target(t COMMAND a COMMAND b WORKING_DIRECTORY x)\n", "add_custom_target(t COMMAND a COMMAND b WORKING_DIRECTORY y)\n");
    check(r.findings.size() == 1 && r.findings[0].also.size() == 1, "one folder for two commands");
    r = diff("CMakeLists.txt", "add_custom_target(t COMMAND ${CMAKE_COMMAND} -E touch a WORKING_DIRECTORY /x)\n", "add_custom_target(t COMMAND ${CMAKE_COMMAND} -E touch a WORKING_DIRECTORY /y)\n");
    check(r.findings.empty() && r.fileWork.size() == 1, "file work in another folder");
    r = diff("a.csproj", "<Project><Target><Exec Command='make.cmd' WorkingDirectory='a'/></Target></Project>", "<Project><Target><Exec Command='make.cmd'\n WorkingDirectory='b'/></Target></Project>");
    check(r.findings.size() == 1 && r.findings[0].changes[0].name == "WorkingDirectory" && r.findings[0].changes[0].line == 2, "folder of an Exec");
}

static void presets() {
    auto one = [](const std::string& fields) { return "{\"version\": 6, \"configurePresets\": [{\"name\": \"a\",\n" + fields + "}]}"; };
    auto seen = [&](const std::string& fields) { return found(diff("CMakePresets.json", one("\"generator\": \"Ninja\""), one(fields))); };
    same(seen("\"cacheVariables\": {\"CMAKE_CXX_COMPILER_LAUNCHER\": \"w\",\n \"CMAKE_C_COMPILER\": {\"type\": \"FILEPATH\", \"value\": \"c\"}, \"FOO\": \"x\", \"BAR\": true}"),
        "2 preset setting CMAKE_CXX_COMPILER_LAUNCHER | w\n3 preset setting CMAKE_C_COMPILER | c\n", "cache variables that name a program");
    same(seen("\"toolchainFile\": \"t.cmake\", \"cmakeExecutable\": \"c\""), "2 preset toolchainFile | t.cmake\n2 preset cmakeExecutable | c\n", "toolchain and another cmake");
    same(seen("\"environment\": {\"CXX\": \"c\", \"USER\": \"h\", \"PATH\": \"${sourceDir}/bin:$penv{PATH}\"}"), "2 preset environment CXX | c\n2 preset environment PATH | ${sourceDir}/bin:$penv{PATH}\n", "environment");
    same(seen("\"cacheVariables\": {\"CMAKE_PROJECT_TOP_LEVEL_INCLUDES\": \"x.cmake\", \"CMAKE_BUILD_TYPE\": \"Debug\", \"USE_CLANG_TIDY\": \"ON\"}"), "2 preset setting CMAKE_PROJECT_TOP_LEVEL_INCLUDES | x.cmake\n", "CMake code brought in by a preset");
    same(seen("\"vendor\": {\"toolchainFile\": \"x\"}, \"description\": \"CMAKE_C_COMPILER\""), "", "what CMake does not read");
    same(found(diff("CMakePresets.json", "{}", "{\"buildPresets\": [{\"nativeToolOptions\": [\"-k\", \"/p:CLToolExe=x\"]}], \"testPresets\": [{\"environment\": {\"CC\": \"x\"}}]}")), "1 preset nativeToolOptions | /p:CLToolExe=x\n", "build presets, but no tests");
    Report r = diff("CMakePresets.json", one("\"environment\": {\"T\": \"a\"},\n\"cacheVariables\": {\"CMAKE_C_COMPILER\": \"$env{T}\"}"), one("\"environment\": {\"T\": \"b\"},\n\"cacheVariables\": {\"CMAKE_C_COMPILER\": \"$env{T}\"}"));
    check(r.findings.size() == 1 && r.findings[0].sameText && r.findings[0].changes[0].name == "T" && r.findings[0].changes[0].line == 2, "through the environment of the preset");
    Files a{{"CMakePresets.json", "{\"include\": [\"cmake/presets/base.json\"], \"configurePresets\": [{\"toolchainFile\": \"$env{T}/x\"}]}"}, {"cmake/presets/base.json", one("\"environment\": {\"T\": \"a\"}")}}, b = a;
    b["cmake/presets/base.json"] = one("\"environment\": {\"T\": \"b\"}");
    r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].changes[0].file == "cmake/presets/base.json", "through an included file");
    same(found(diff("CMakePresets.json", "{}", "{\"include\": [\"more-presets.json\",\n\"linux.json\"]}")), "2 include | linux.json\n", "include under another name");
    r = diff("CMakePresets.json", "", "{\"configurePresets\": [}");
    check(r.unread.size() == 1 && r.exitCode() == 2, "broken presets are not clean");
    r = diff("sound/presets/a.json", "", "[1, 2");
    check(r.unread.empty() && r.buildFiles == 0 && r.exitCode() == 0, "another kind of preset");
}

static void packages() {
    auto project = [](const std::string& items) { return "<Project><ItemGroup>\n" + items + "</ItemGroup></Project>"; };
    const std::string a = "<PackageReference Include='A' Version='1'/>";
    Report r = diff("x.csproj", project(a), project(a + "\n<PackageReference Include='Some.Thing'><Version>2.1</Version></PackageReference>"));
    check(r.findings.empty() && r.exitCode() == 0 && r.packages.size() == 1 && r.packages[0].package.name == "Some.Thing" && r.packages[0].package.version == "2.1" && r.packages[0].package.line == 3, "new package");
    check(asText(r).find("  x.csproj:3  Some.Thing 2.1\n") != std::string::npos && asGithub(r, "T").find("::notice file=x.csproj,line=3,title=New NuGet package::Some.Thing 2.1") != std::string::npos &&
        asJson(r).find("\"name\":\"Some.Thing\"") != std::string::npos, "named in every format");
    check(diff("x.csproj", project(a), project("<PackageReference Include='a' Version='2'/>")).packages.empty(), "another version of a known one");
    check(two({{"x.csproj", project(a)}}, {{"x.csproj", project(a)}, {"y.csproj", project(a)}}).packages.empty(), "a package another project already has");
    check(diff("x.csproj", project(a), project(a + "<PackageReference Update='B' Version='2'/><PackageVersion Include='C' Version='1'/>")).packages.empty(), "lines that bring nothing");
    same(diff("Directory.Packages.props", "", project("<GlobalPackageReference Include='G;H' Version='1'/>")).packages.size(), 2u, "packages for every project");
    r = diff("packages.config", "<packages/>", "<?xml version='1.0'?>\n<packages>\n<package id='N' version='3' targetFramework='native'/></packages>");
    check(r.packages.size() == 1 && r.packages[0].package.name == "N" && r.packages[0].package.line == 3, "packages.config");
}

// Said once, but only when it is the same edit
static void manyFiles() {
    auto exec = [](const std::string& c, const std::string& more = "") { return "<Project>\n" + more + "<Target Name='T'><Exec Command='" + c + "'/></Target></Project>"; };
    Files a, b;
    for (auto* n : {"a", "b", "c"}) { a[std::string(n) + "/x.csproj"] = "<Project/>"; b[std::string(n) + "/x.csproj"] = exec("run it"); }
    Report r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].same.size() == 2, "a new command in three files");
    const std::string t = asText(r);
    check(t.find("a/x.csproj:2  Exec, new\n    run it\n  the same edit in 2 more files:\n    b/x.csproj:2\n    c/x.csproj:2\n") != std::string::npos, "all places are named");
    check(t.find("1 new or changed command, 1 of them in more than one file, in 3 build files that changed.") != std::string::npos, "counted once, and said so");
    check(asJson(r).find("\"same\":[{\"file\":\"b/x.csproj\",\"line\":2},{\"file\":\"c/x.csproj\",\"line\":2}]") != std::string::npos, "in json");
    const std::string g = asGithub(r, "T");
    check(g.find("::error ") == g.rfind("::error "), "one annotation");

    b["c/x.csproj"] = exec("run  it now");
    r = two(a, b);
    check(r.findings.size() == 2 && r.findings[0].same.size() == 1, "another text stands by itself");
    b["c/x.csproj"] = exec("run it\xE2\x80\x8B");
    same(two(a, b).findings.size(), 2u, "also when the difference cannot be seen");
    a["a/x.csproj"] = exec("run it"), b["a/x.csproj"] = exec("run it"), a["b/x.csproj"] = exec("run it before"), b["c/x.csproj"] = exec("run it");
    same(two(a, b).findings.size(), 2u, "new here, changed there");

    // the variable is set in every file
    auto with = [&](const std::string& v) { return exec("$(Tool) a", "<PropertyGroup><Tool>" + v + "</Tool></PropertyGroup>\n"); };
    a = {{"a.csproj", with("one")}, {"b.csproj", "\n" + with("one")}};
    b = {{"a.csproj", with("two")}, {"b.csproj", "\n" + with("two")}};
    r = two(a, b);
    check(r.findings.size() == 1 && r.findings[0].same.size() == 1 && r.findings[0].sameText, "the same new value in two files");
    b["b.csproj"] = with("three");
    same(two(a, b).findings.size(), 2u, "another value");
    a["b.csproj"] = with("zero"), b["b.csproj"] = with("two");
    same(two(a, b).findings.size(), 2u, "another value before");

    // one variable changes two commands in each file, one of them is not the same
    auto pair = [](const std::string& v, const std::string& last) { return "set(V " + v + ")\nfile(DOWNLOAD https://example.invalid/${V} a)\nfile(DOWNLOAD https://example.invalid/" + last + "/${V} a)\n"; };
    r = two({{"a/CMakeLists.txt", pair("1", "x")}, {"b/CMakeLists.txt", pair("1", "x")}}, {{"a/CMakeLists.txt", pair("2", "x")}, {"b/CMakeLists.txt", pair("2", "x")}});
    check(r.findings.size() == 1 && r.findings[0].also.size() == 1 && r.findings[0].same.size() == 1, "two commands behind one variable, in two files");
    r = two({{"a/CMakeLists.txt", pair("1", "x")}, {"b/CMakeLists.txt", pair("1", "y")}}, {{"a/CMakeLists.txt", pair("2", "x")}, {"b/CMakeLists.txt", pair("2", "y")}});
    same(r.findings.size(), 2u, "the second one differs");

    // what is only listed
    a = {{"a.csproj", exec("a")}, {"b.csproj", exec("a")}};
    b = a;
    for (auto& [p, x] : b) x.replace(x.find("<Target"), 7, "<Target Condition=\"'$(X)' == ''\"");
    r = two(a, b);
    check(r.conditions.size() == 1 && r.conditions[0].same.size() == 1 && asText(r).find("    and the same in 1 more file\n") != std::string::npos, "a condition in two files");

    // a new folder and one that was there
    a = {{"old/x.csproj", "<Project/>"}};
    b.clear();
    for (int i = 0; i < 12; ++i) b["lib/p" + std::to_string(i) + "/x.csproj"] = exec("run " + std::to_string(i));
    b["old/x.csproj"] = exec("run 3");
    r = two(a, b);
    size_t block = 0;
    for (auto& f : r.findings) block += !f.brought.empty();
    check(r.findings.size() == 12 && block == 11, "one that is also elsewhere stays out of the block");
}

static void dotnetTools() {
    auto list = [](const std::string& v, const std::string& id = "Some.Gen") { return "{\n\"version\": 1, \"isRoot\": true,\n\"tools\": {\n\"" + id + "\": {\n\"version\": \"" + v + "\",\n\"commands\": [\"gen\"], \"rollForward\": false}}}"; };
    const std::string path = ".config/dotnet-tools.json";
    auto exec = [](const std::string& c) { return "<Project>\n<Target Name='T'><Exec Command='" + c + "'/></Target></Project>"; };
    Report r = two({{path, list("1.0")}, {"a.csproj", exec("dotnet tool run gen -- a")}}, {{path, list("1.1")}, {"a.csproj", exec("dotnet tool run gen -- a")}});
    same(asText(r), std::string(".config/dotnet-tools.json:5  .NET tool, changed\n    Some.Gen/1.1\n  before: Some.Gen/1.0\n  note: started by the command at a.csproj:2\n\n"
        "1 new or changed command, 1 of them a download, in 1 build file that changed.\n"), "a tool the build starts");
    for (auto* c : {"dotnet tool restore", "generate dotnet", "dotnet build gen.csproj", "gen a"}) {
        r = two({{path, list("1.0")}, {"a.csproj", exec(c)}}, {{path, list("1.1")}, {"a.csproj", exec(c)}});
        check(r.findings.empty() && r.exitCode() == 0 && r.tools.size() == 1 && r.tools[0].before == "1.0" && r.tools[0].package.version == "1.1" && r.tools[0].package.line == 5, std::string("not started by: ") + c);
    }
    check(asText(r).find("  .config/dotnet-tools.json:5  Some.Gen 1.0  ->  1.1\n") != std::string::npos && asJson(r).find("\"tools\":[\n  {\"file\":\".config/dotnet-tools.json\",\"line\":5,\"name\":\"Some.Gen\",\"before\":\"1.0\",\"after\":\"1.1\"") != std::string::npos, "listed");
    r = diff(path, "", list("1.0"));
    check(r.findings.empty() && r.tools.size() == 1 && asText(r).find("Some.Gen is new, 1.0\n") != std::string::npos, "a new tool");
    check(diff(path, list("1.0"), list("1.0", "some.gen")).tools.empty(), "the name in another case");
    check(two({{path, list("1.0")}}, {{path, list("1.0")}, {"b/.config/dotnet-tools.json", list("1.0")}}).tools.empty(), "a second list with the same version");
    same(diff(path, list("1.0"), "{\"tools\": [").exitCode(), 2, "a list that does not parse");
    r = two({{path, list("1.0")}, {"a.csproj", exec("a")}}, {{path, list("1.0")}, {"a.csproj", exec("dotnet gen")}});
    check(r.findings.size() == 1 && r.tools.empty(), "a new command for a known tool");
}

static void outsideFolders() {
    const Files inside{{"CMakeLists.txt", "project(x)\n"}, {"src/app/CMakeLists.txt", "project(y)\n"}, {"src/lib/CMakeLists.txt", "project(z)\n"}, {"cmake/a.cmake", "set(A 1)\n"}, {"src/x.props", "<Project/>"}, {"src/app/a.vcxproj", "<Project/>"}};
    auto in = [&](const std::string& file, const std::string& text) { Files b = inside; b[file] = text; return found(two(inside, b)); };
    for (auto* ok : {"add_subdirectory(../lib b)", "add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../src/lib b)", "add_subdirectory(${CMAKE_SOURCE_DIR}/src/lib)", "add_subdirectory(${PROJECT_SOURCE_DIR}/../../src/lib b)",
             "add_subdirectory(third_party/x)", "add_subdirectory(${x_SOURCE_DIR} ${x_BINARY_DIR})", "add_subdirectory(${NOT_SET}/../../..)", "set(D ../lib)\nadd_subdirectory(${D} b)", "set(D \"\" CACHE PATH \"\")\nadd_subdirectory(${D}/x b)",
             "include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/a.cmake)", "include(GNUInstallDirs)", "include(${CMAKE_ROOT}/Modules/x.cmake)"})
        same(in("src/app/CMakeLists.txt", ok), "", std::string("stays inside: ") + ok);
    const std::string end = " b)";
    for (auto* out : {"../../../lib", "${CMAKE_CURRENT_SOURCE_DIR}/../../../x", "${CMAKE_CURRENT_LIST_DIR}/x/../../../../y", "../../..", "/usr/src/gtest", "C:/x", "$ENV{HOME}/x", "${CMAKE_SOURCE_DIR}/../x", "${CMAKE_BINARY_DIR}/x"})
        same(in("src/app/CMakeLists.txt", "add_subdirectory(" + (out + end)), "1 add_subdirectory | " + std::string(out) + "\n", std::string("leaves it: ") + out);
    same(in("cmake/a.cmake", "include(../../x.cmake)\n"), "1 include | ../../x.cmake\n", "a script that includes from outside");
    same(in("cmake/a.cmake", "add_subdirectory(../../src/lib b)\n"), "", "relative to a folder nobody knows, but there is one like it");
    for (auto* ok : {"..\\x.props", "$(MSBuildThisFileDirectory)..\\..\\src\\x.props", "$(VCTargetsPath)\\x.props", "$(SolutionDir)..\\..\\..\\x.props", "$([MSBuild]::GetPathOfFileAbove(x.props))"})
        same(in("src/app/a.vcxproj", "<Project><Import Project='" + std::string(ok) + "'/></Project>"), "", std::string("import inside: ") + ok);
    for (auto* out : {"..\\..\\..\\x.props", "$(MSBuildThisFileDirectory)..\\..\\..\\x.props", "D:\\x.props", "/opt/x.props"})
        same(in("src/app/a.vcxproj", "<Project><Import Project='" + std::string(out) + "'/></Project>"), "1 Import | " + std::string(out) + "\n", std::string("import from outside: ") + out);

    Report r = diff("CMakeLists.txt", "set(D a)\nadd_subdirectory(${D} b)\n", "set(D ../a)\nadd_subdirectory(${D} b)\n");
    check(r.findings.size() == 1 && r.findings[0].command.line == 2 && asText(r).find("note: the CMake code there is run, and it is not in this repository") != std::string::npos, "a variable that leads outside now");
    r = diff("CMakeLists.txt", "add_subdirectory(../a b)\n", "add_subdirectory(../a b)\nproject(x)\n");
    check(r.findings.empty(), "one that was there before");
}

static void searchFolders() {
    const Files inside{{"CMakeLists.txt", "project(x)\nfind_package(Foo)\n"}, {"src/app/CMakeLists.txt", "project(y)\n"}, {"src/app/a.csproj", "<Project/>"}, {"src/lib/b.csproj", "<Project/>"}, {"CMakePresets.json", "{}"}};
    auto in = [&](const std::string& file, const std::string& text) { Files b = inside; b[file] = text; return found(two(inside, b)); };
    for (auto* ok : {"list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)", "list(APPEND CMAKE_MODULE_PATH ../../cmake cmake)", "set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH} ${QT_DIR})", "list(APPEND CMAKE_PREFIX_PATH $ENV{CMAKE_PREFIX_PATH})",
             "list(APPEND CMAKE_PREFIX_PATH /usr/local /opt/homebrew/opt/qt)", "set(Bar_DIR /opt/bar)", "set(Foo_SOURCE_DIR /opt/foo)", "find_package(Foo HINTS ${CMAKE_SOURCE_DIR}/lib $ENV{Foo_ROOT} NO_DEFAULT_PATH)", "find_path(P a.h PATHS /opt/x)",
             "ExternalProject_Add(a SOURCE_DIR a CMAKE_ARGS -DCMAKE_PREFIX_PATH=${CMAKE_BINARY_DIR}/i)", "list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)"})
        same(in("src/app/CMakeLists.txt", ok), "", std::string("nothing new to look up: ") + ok);
    same(in("src/app/CMakeLists.txt", "list(APPEND CMAKE_MODULE_PATH cmake\n  \"${CMAKE_SOURCE_DIR}/../x\")"), "1 search folder CMAKE_MODULE_PATH | cmake ${CMAKE_SOURCE_DIR}/../x\n", "one of two folders is outside");
    same(in("src/app/CMakeLists.txt", "set(CMAKE_PREFIX_PATH \"a;/opt/x\" CACHE STRING \"\")"), "1 search folder CMAKE_PREFIX_PATH | \"a;/opt/x\"\n", "a list in quotes");
    same(in("src/app/CMakeLists.txt", "set(ENV{CMAKE_PREFIX_PATH} \"a:C:/x:$ENV{CMAKE_PREFIX_PATH}\")"), "1 search folder ENV{CMAKE_PREFIX_PATH} | a:C:/x:$ENV{CMAKE_PREFIX_PATH}\n", "a list for the environment");
    same(in("src/app/CMakeLists.txt", "set(FOO_ROOT /opt/x)"), "1 search folder FOO_ROOT | /opt/x\n", "another file asks for the package");
    same(in("src/app/CMakeLists.txt", "find_package(Foo REQUIRED\n HINTS lib $ENV{X} PATH_SUFFIXES b)"), "2 find_package | Foo HINTS lib $ENV{X}\n", "find_package with a folder from the environment");
    same(in("src/app/CMakeLists.txt", "ExternalProject_Add(a SOURCE_DIR a CMAKE_ARGS -DCMAKE_PREFIX_PATH:PATH=/opt/x)"), "1 ExternalProject_Add setting CMAKE_PREFIX_PATH | -DCMAKE_PREFIX_PATH:PATH=/opt/x\n", "handed to another project");
    auto preset = [&](const std::string& fields) { return in("CMakePresets.json", "{\"configurePresets\": [{" + fields + "}]}"); };
    same(preset("\"cacheVariables\": {\"CMAKE_PREFIX_PATH\": \"${sourceDir}/lib;$penv{CMAKE_PREFIX_PATH}\", \"CMAKE_MODULE_PATH\": \"${sourceDir}/cmake\"}, \"toolset\": {\"value\": \"v143,host=x64\"}"), "", "a preset that stays inside");
    same(preset("\"cacheVariables\": {\"CMAKE_PREFIX_PATH\": \"$env{QT}\"}"), "1 preset setting CMAKE_PREFIX_PATH | $env{QT}\n", "a preset with a folder from the environment");
    same(preset("\"environment\": {\"QT\": \"${sourceDir}/qt\", \"CMAKE_PREFIX_PATH\": \"$env{QT}\"}"), "", "but the preset says itself what that is");
    same(preset("\"toolset\": {\"value\": \"v143,VCTargetsPath=x\"}"), "1 preset toolset | v143,VCTargetsPath=x\n", "toolset with targets of its own");

    auto refers = [&](const std::string& to) { return in("src/app/a.csproj", "<Project><ItemGroup><ProjectReference Include='" + to + "'/></ItemGroup></Project>"); };
    same(refers("..\\lib\\b.csproj"), "", "a project next to it");
    same(refers("..\\..\\..\\b\\b.csproj"), "1 ProjectReference | ..\\..\\..\\b\\b.csproj\n", "a project outside");
    for (auto* ok : {"obj\\x\\", "$(MSBuildThisFileDirectory)..\\..\\artifacts\\obj\\", "$(SolutionDir)..\\obj"})
        same(in("src/app/a.csproj", "<Project><PropertyGroup><BaseIntermediateOutputPath>" + std::string(ok) + "</BaseIntermediateOutputPath></PropertyGroup></Project>"), "", std::string("generated targets inside: ") + ok);
}

static void foldersOfOtherFiles() {
    Files a{{"CMakeLists.txt", "project(x)\nadd_subdirectory(src/app)"}, {"src/app/standalone.cmake", "get_filename_component(ROOT ${CMAKE_CURRENT_LIST_DIR}/../.. ABSOLUTE)\nset(UP ${CMAKE_CURRENT_LIST_DIR}/../../..)"}, {"src/app/CMakeLists.txt", "include(standalone.cmake)"}, {"CMakePresets.json", "{}"}}, b = a;
    a["one.cmake"] = "include(src/app/standalone.cmake)\n";
    b["one.cmake"] = "include(src/app/standalone.cmake)\ninclude(${ROOT}/cmake/x.cmake)";
    same(found(two(a, b)), "", "starts in the folder of the file that sets it");
    b["one.cmake"] = "include(src/app/standalone.cmake)\ninclude(${UP}/x.cmake)";
    same(found(two(a, b)), "2 include | ${UP}/x.cmake\n", "and leaves the repository from there");
}

static void moreWaysToFill() {
    auto runs = [](const std::string& fill) { return found(diff("CMakeLists.txt", "set(k a b)\n" + fill + "\nexecute_process(COMMAND ${l})", "set(k added b)\n" + fill + "\nexecute_process(COMMAND ${l})")); };
    for (auto* fill : {"string(TOLOWER ${k} l)", "string(STRIP \"${k}\" l)", "string(SUBSTRING \"${k}\" 0 3 l)", "string(REGEX MATCH \"^[a-z]+\" l ${k})", "string(JSON l GET ${k} x)", "string(REPEAT ${k} 1 l)", "list(GET k 0 l)", "list(SUBLIST k 0 1 l)",
             "list(JOIN k \" \" l)", "list(POP_FRONT k l)", "list(TRANSFORM k STRIP OUTPUT_VARIABLE l)", "separate_arguments(l NATIVE_COMMAND PROGRAM ${k})", "get_filename_component(l ${k} PROGRAM)", "cmake_path(SET l NORMALIZE ${k})", "cmake_path(APPEND k x OUTPUT_VARIABLE l)",
             "file(TO_CMAKE_PATH ${k} l)", "file(REAL_PATH ${k} l)", "file(READ ${k} l)", "set_property(GLOBAL PROPERTY p ${k})\nget_property(l GLOBAL PROPERTY p)", "set(n l)\nset(${n} ${k})", "foreach(n l m)\nset(${n} ${k})\nendforeach()",
             "function(f out)\nset(r ${k})\nset(${out} ${r} PARENT_SCOPE)\nendfunction()\nf(l)"})
        check(runs(fill).find("execute_process | ${l} | variable") != std::string::npos, std::string("followed through ") + fill);
    same(cmake("execute_process(COMMAND $ENV{T})", "project(x)"), "1 execute_process | $ENV{T}\n", "the environment is not called unknown");
    Files a{{"a.cmake", "set_property(GLOBAL PROPERTY p a)"}, {"b/CMakeLists.txt", "get_property(l GLOBAL PROPERTY p)\nexecute_process(COMMAND ${l})"}}, b = a;
    b["a.cmake"] = "set_property(GLOBAL PROPERTY p b)";
    same(found(two(a, b)), "", "a file that nobody includes is not looked at");
    b["b/CMakeLists.txt"] = a["b/CMakeLists.txt"] = "include(../a.cmake)\nget_property(l GLOBAL PROPERTY p)\nexecute_process(COMMAND ${l})";
    same(found(two(a, b)), "3 execute_process | ${l} | variable\n", "a global property set in another file");
    // CMake code that is written first and run later
    same(cmake("file(WRITE ${CMAKE_BINARY_DIR}/v.cmake \"set(V ${V})\")\nfile(APPEND ${CMAKE_BINARY_DIR}/v.cmake \"set(W 1)\")"), "", "a file with settings");
    same(cmake("set(c \"execute_process(COMMAND a)\")\nfile(WRITE x.txt \"${c}\")"), cmake("\nfile(WRITE x.txt \"execute_process(COMMAND a)\")"), "the same as when it is written there");

    // seen on a real project: the code brings its own function
    auto fetch = [](const std::string& url) { return "file(WRITE x.cmake [=[\nfunction(f url)\nfile(DOWNLOAD ${url} a EXPECTED_HASH SHA256=1)\nendfunction()\nf(" + url + ")\n]=])\n"; };
    same(cmake(fetch("https://example.invalid/b"), fetch("https://example.invalid/a")), "5 f() | https://example.invalid/b\n", "a function inside code that is written to a file");
    same(cmake("file(WRITE x.cmake [=[\nset(P b)\nexecute_process(COMMAND ${P})]=])", "file(WRITE x.cmake [=[\nset(P a)\nexecute_process(COMMAND ${P})]=])"), "3 file(WRITE) execute_process | ${P} | variable\n", "a variable in there");

    // the list a command starts with, not the ones it is given
    auto items = [](const std::string& command, const std::string& value) { return "<Project><ItemGroup><A Include='" + value + "'/></ItemGroup><Target Name='T'>\n<Exec Command='" + command + "'/></Target></Project>"; };
    same(proj(items("@(A)", "b"), items("@(A)", "a")), "2 Exec | @(A) | variable | unknown\n", "another program in the list");
    same(proj(items("%(A.Identity) x", "b"), items("%(A.Identity) x", "a")), "2 Exec | %(A.Identity) x | variable | unknown\n", "one by one");
    same(proj(items("c @(A)", "b"), items("c @(A)", "a")), "", "a list of files for a program");
    Files p{{"a.csproj", "<Project/>"}, {"a.csproj.user", "<Project/>"}, {"b.csproj", "<Project/>"}}, q = p;
    q["a.csproj.user"] = "<Project><PropertyGroup><LocalDebuggerCommand>x</LocalDebuggerCommand><ShowAllFiles>true</ShowAllFiles></PropertyGroup></Project>";
    same(found(two(p, q)), "", "ordinary settings of a user");
    p["a.csproj"] = q["a.csproj"] = "<Project><Target Name='T'><Exec Command='$(P)'/></Target></Project>";
    q["a.csproj.user"] = "<Project><PropertyGroup><P>b</P></PropertyGroup></Project>";
    same(found(two(p, q)), "1 Exec | $(P) | variable\n", "a property from the user file");
}

static void seventhGroup() {
    Report r = diff("CMakeLists.txt", "set(S a.cc)\nadd_custom_target(sort COMMAND sort.sh ${S})", "set(S a.cc)\nset(S ${S} b.cc)\nadd_custom_target(sort COMMAND sort.sh ${S})");
    check(r.findings.empty() && r.settings.size() == 1, "one more source file, put behind the list it was in");
    r = diff("CMakeLists.txt", "set(S a.cc)\nadd_custom_target(sort COMMAND sort.sh ${S})", "set(S a.cc)\nset(S ${S} --run)\nadd_custom_target(sort COMMAND sort.sh ${S})");
    check(r.findings.size() == 1, "but an option is not a source file");
}

static void compilerParts() {
    for (auto* ok : {"add_link_options(-Wl,-Bsymbolic -Bstatic --specs=nosys.specs -Wl,-plugin-opt=O2)", "set_target_properties(t PROPERTIES INSTALL_RPATH @rpath INSTALL_NAME_DIR @rpath)", "target_link_options(t PRIVATE @loader_path/x)", "set(ARGS -S . -Bbuild)", "set(PLUGINS --plugin a)",
             "set(CMAKE_C_FLAGS \"/W4;/EHsc;-O2\")", "set(CMAKE_C_FLAGS ${CMAKE_C_FLAGS} -Wall)", "set(CMAKE_C_FLAGS \"-I$(VCInstallDir)\")", "set(CMAKE_JAVA_COMPILE_FLAGS -source 1.8)"})
        same(cmake(ok), "", std::string("ordinary flags: ") + ok);
    same(cmake("target_compile_options(t PRIVATE -Wall\n $<$<CONFIG:Debug>:-Bparts>)"), "2 compiler option | $<$<CONFIG:Debug>:-Bparts>\n", "inside a generator expression");
    same(cmake("add_compile_options(\"SHELL:-Xclang -load -Xclang a.so\")"), "1 compiler option | -load -Xclang a.so\n", "behind SHELL:");
    same(cmake("target_link_options(t PRIVATE LINKER:-plugin,a.so)"), "1 compiler option | LINKER:-plugin,a.so\n", "behind LINKER:");
    same(cmake("set(CMAKE_C_FLAGS -Wall added)"), "1 shell command in CMAKE_C_FLAGS | -Wall added\n", "a list becomes several commands");
    same(cmake("set(CMAKE_C_FLAGS \"$(pkg-config --cflags x)\")"), "1 shell command in CMAKE_C_FLAGS | \"$(pkg-config --cflags x)\"\n", "$() for the shell");
    same(cmake("set_target_properties(t PROPERTIES COMPILE_FLAGS \"-Wall `a`\")"), "1 shell command in COMPILE_FLAGS | \"-Wall `a`\"\n", "the same for one target");
    same(cmake("set(CMAKE_XCODE_ATTRIBUTE_CC[variant=Debug] a)"), "1 tool setting CMAKE_XCODE_ATTRIBUTE_CC[variant=Debug] | a\n", "Xcode, for one configuration");
    same(cmake("set(CMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH YES)\nset_target_properties(t PROPERTIES VS_GLOBAL_KEYWORD x)"), "", "settings that name no program");
}

static void visualStudioSettings() {
    auto in = [](const std::string& fields) { return found(diff("CMakeSettings.json", "{}", "{\"environments\": [{\"environment\": \"a\", \"CXX\": \"c\", \"USER\": \"h\"}],\n\"configurations\": [{\"name\": \"x\", \"generator\": \"Ninja\",\n" + fields + "}]}")); };
    const std::string first = "1 setting environment CXX | c\n";
    same(in("\"cmakeCommandArgs\": \"-DA=1\", \"buildCommandArgs\": \"-v\""), first, "ordinary settings");
    same(in("\"cmakeCommandArgs\": \"-DCMAKE_C_COMPILER=c\""), first + "3 setting cmakeCommandArgs | -DCMAKE_C_COMPILER=c\n", "compiler in the arguments");
    same(in("\"variables\": [{\"name\": \"A\", \"value\": \"1\"}, {\"name\": \"CMAKE_CXX_COMPILER_LAUNCHER\", \"value\": \"l\"}]"), first + "3 setting CMAKE_CXX_COMPILER_LAUNCHER | l\n", "cache variables");
    same(in("\"remotePrebuildCommand\": \"r\""), first + "3 setting remotePrebuildCommand | r\n", "a command on another computer");
}

static void versions() {
    auto central = [](const std::string& v) { return "<Project><ItemGroup>\n<PackageVersion Include='A' Version='" + v + "'/></ItemGroup></Project>"; };
    const std::string use = "<Project><ItemGroup>\n<PackageReference Include='A'/></ItemGroup></Project>", props = "Directory.Packages.props";
    Report r = two({{props, central("1")}, {"a.csproj", use}}, {{props, central("2")}, {"a.csproj", use}});
    check(r.exitCode() == 0 && r.packages.empty() && r.versions.size() == 1 && asText(r).find("  Directory.Packages.props:2  A 1  ->  2\n") != std::string::npos && asJson(r).find("\"name\":\"A\",\"before\":\"1\",\"after\":\"2\"") != std::string::npos, "a new version in the central file");
    r = two({{"a.csproj", "<Project/>"}}, {{props, central("2")}, {"a.csproj", use}});
    check(r.versions.empty() && r.packages.size() == 1 && r.packages[0].package.version == "2", "a new package gets its version from there");
    r = two({{"a.csproj", "<Project><ItemGroup><PackageReference Include='A' Version='1'/></ItemGroup></Project>"}}, {{props, central("1")}, {"a.csproj", use}});
    check(r.versions.empty() && r.packages.empty(), "only moved to the central file");

    const std::string old = "<Project><ItemGroup><PackageReference Include='A' Version='1'/></ItemGroup></Project>";
    auto set = [&](const std::string& v) { std::string s = old; return s.replace(s.find("'1'"), 3, "'" + v + "'"); };
    r = two({{"a.csproj", old}, {"b.csproj", old}, {"c.csproj", old}}, {{"a.csproj", set("2")}, {"b.csproj", set("2")}, {"c.csproj", set("3")}});
    check(r.versions.size() == 2 && r.versions[0].same.size() == 1 && asText(r).find("  a.csproj:1  A 1  ->  2, and the same in 1 more file\n") != std::string::npos, "in several projects");
    r = two({{"a.csproj", old}, {"b.csproj", set("2")}}, {{"a.csproj", set("2")}, {"b.csproj", set("2")}});
    check(r.versions.empty(), "a version that another project has");

    const std::string by = "<Project><ItemGroup><PackageReference Include='A' Version='[$(V)]'/><PackageReference Include='B' Version='5'/></ItemGroup></Project>";
    auto prop = [](const std::string& v) { return "<Project><PropertyGroup>\n\n<V>" + v + "</V></PropertyGroup></Project>"; };
    r = two({{"Directory.Build.props", prop("1")}, {"a.csproj", by}, {"b.csproj", by}}, {{"Directory.Build.props", prop("2")}, {"a.csproj", by}, {"b.csproj", by}});
    check(r.versions.size() == 1 && r.versions[0].package.version == "[2]" && r.versions[0].before == "[1]", "a version in a property");
}

// Functions with named arguments: what does not reach the command is not a finding, what does is one
static void namedArguments() {
    const Files base{{"f.cmake", "function(sample name)\n"
                                 "  set(one AUTHOR TOOL)\n"
                                 "  cmake_parse_arguments(S \"QUIET\" \"${one}\" \"FILES;FLAGS;LIBS\" ${ARGN})\n"
                                 "  add_executable(${name} ${S_FILES} ${S_UNPARSED_ARGUMENTS})\n"
                                 "  if(S_TOOL)\n    set(run ${S_TOOL})\n  else()\n    set(run pack)\n  endif()\n"
                                 "  foreach(f ${S_FILES})\n    add_custom_command(OUTPUT ${f}.o COMMAND ${run} ${S_FLAGS} ${f})\n  endforeach()\n"
                                 "endfunction()\n"
                                 "function(outer name)\n  cmake_parse_arguments(PARSE_ARGV 1 O \"\" \"WITH;TITLE\" \"\")\n  sample(${name} TOOL ${O_WITH} AUTHOR ${O_TITLE})\nendfunction()\n"
                                 "function(env_run)\n  execute_process(COMMAND ${CMAKE_COMMAND} -E env A=1 ${ARGN})\nendfunction()\n"
                                 "function(script file mode)\n  execute_process(COMMAND python -u ${file} ${mode})\nendfunction()\n"
                                 "function(appended)\n  list(APPEND cmd ${ARGV0})\n  list(APPEND cmd x)\n  execute_process(COMMAND ${cmd})\nendfunction()\n"
                                 "function(strange)\n  cmake_parse_arguments(T \"${given}\" \"\" \"\" ${ARGN})\n  execute_process(COMMAND ${T_RUN})\nendfunction()\n"},
        {"CMakeLists.txt", "include(f.cmake)\n"}};
    auto with = [&](const std::string& line) { Files b = base; b["CMakeLists.txt"] += line + "\n"; return b; };
    auto added = [&](const std::string& line) { return two(base, with(line)).findings.size(); };
    auto changed = [&](const std::string& from, const std::string& to) { return two(with(from), with(to)).findings.size(); };

    same(added("sample(a FILES a.cpp LIBS b AUTHOR me)"), 0u, "a sample that brings no command of its own");
    same(changed("sample(a FILES a.cpp LIBS b)", "sample(a FILES a.cpp b.cpp LIBS c QUIET)"), 0u, "a longer list of files");
    same(changed("sample(a AUTHOR me TOOL x FILES a.cpp)", "sample(b AUTHOR you TOOL x FILES a.cpp)"), 0u, "a name and an author");
    same(added("outer(a TITLE x)"), 0u, "the same through a second function");

    same(added("sample(a FILES a.cpp TOOL other)"), 1u, "a program under its keyword");
    same(added("sample(a TOOL other FILES a.cpp)"), 1u, "in another order");
    same(changed("sample(a TOOL x FILES a.cpp)", "sample(a TOOL y FILES a.cpp)"), 1u, "another program");
    same(added("sample(a FILES a.cpp FLAGS -load=x)"), 1u, "an option for a program that stays the same");
    same(added("sample(a FILES a.cpp ${more})"), 0u, "a variable inside a list");
    same(added("set(more b.cpp TOOL other)\nsample(a FILES a.cpp ${more})"), 1u, "unless it brings the program along");
    same(added("sample(a ${more})"), 1u, "a variable that may hold a program");
    // a tool that formats CMake files sorts such lists
    same(changed("env_run(run x DEPENDS lib_b lib_a lib_c)", "env_run(run x DEPENDS lib_a lib_b lib_c)"), 0u, "the same libraries in another order");
    same(changed("env_run(run x DEPENDS lib_b lib_a)", "env_run(run x DEPENDS lib_a evil)"), 1u, "another one among them");
    same(changed("env_run(run x lib_b lib_a)", "env_run(run lib_a lib_b x)"), 1u, "arguments in another order");
    same(changed("env_run(run DEPENDS -b -a)", "env_run(run DEPENDS -a -b)"), 1u, "options in another order");
    same(added("outer(a WITH other)"), 1u, "a program through two functions");
    same(added("env_run(other a)"), 1u, "a program behind cmake -E env");
    same(added("script(gen.py fast)"), 1u, "a script for an interpreter");
    same(changed("script(gen.py fast)", "script(gen.py slow)"), 1u, "an argument next to it");
    same(added("appended(other)"), 1u, "a command put together with list(APPEND)");
    same(added("strange(RUN other)"), 1u, "keywords that cannot be told");
    Files v = with("set(X x-1)\nsample(a TOOL ${X} FILES a.cpp)"), w = with("set(X x-2)\nsample(a TOOL ${X} FILES a.cpp)");
    same(two(v, w).findings.size(), 1u, "a variable in the program");
    v = with("set(P 1)\nsample(a TOOL x-${P} FILES a.cpp)"), w = with("set(P 2)\nsample(a TOOL x-${P} FILES a.cpp)");
    same(two(v, w).findings.size(), 1u, "a number in the program's name");
    v = with("set(T one)\nsample(a TOOL x AUTHOR ${T})"), w = with("set(T two)\nsample(a TOOL x AUTHOR ${T})");
    same(two(v, w).findings.size(), 0u, "a variable that does not get there");

    Report r = diff("CMakeLists.txt", "add_custom_target(t COMMAND fmt -i a.cpp 1)\n", "add_custom_target(t COMMAND fmt -i a.cpp b.cpp 2)\n");
    check(r.findings.empty() && r.settings.size() == 1 && asText(r).find("    before: fmt -i a.cpp 1\n") != std::string::npos, "a source file more in the text itself");
    for (auto* to : {"fmt -i a.cpp -x", "-i fmt a.cpp", "fmt2 -i a.cpp", "fmt -i a.cpp b.py", "fmt -i a.cpp && run"})
        same(diff("CMakeLists.txt", "add_custom_target(t COMMAND fmt -i a.cpp)\n", "add_custom_target(t COMMAND " + std::string(to) + ")\n").findings.size(), 1u, "more than that: " + std::string(to));
}

// Seen in the projects of the sixth group
static void sixthGroup() {
    const std::string copy = "add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E ${op} a b)\n";
    Report r = diff("CMakeLists.txt", "set(op copy_if_different)\n" + copy, "set(op copy_if_different)\nif(D)\nset(op copy_directory)\nendif()\n" + copy);
    check(r.findings.empty() && r.fileWork.size() == 1, "a copy whose kind is in a variable");
    for (auto* op : {"env", "chdir", "\"copy;a;b;COMMAND;run\"", "${NOT_SET}", "$ENV{X}"})
        same(diff("CMakeLists.txt", "set(op copy_if_different)\n" + copy, "set(op " + std::string(op) + ")\n" + copy).findings.size(), 1u, std::string("something else in it: ") + op);
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E ${op} a b)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E ${op} a b\n", "nothing sets it");

    auto run = [](const std::string& props) { return "<Project><PropertyGroup>" + props + "</PropertyGroup><Target Name='T'><Exec Command='$(Tool) a'/></Target></Project>"; };
    const std::string plain = "<Tool>one</Tool>", more = "<Boot>two</Boot><Tool Condition='x'>$(Boot)</Tool>";
    same(diff("a.csproj", run(more + plain), run(plain)).findings.size(), 0u, "a way to find the program is gone, and its variable with it");
    r = diff("a.csproj", run(more + plain), run("<Tool Condition='x'>$(Boot)</Tool>" + plain));
    check(r.findings.size() == 1 && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].line == 0, "only the variable is gone");
}

// What the readers for less common places must leave alone. What they must find is in misses.cpp.
static void quiet() {
    same(cmake("set(ENV{LANG} C)\nset(USE_CLANG_TIDY ON)\nset(Python3_EXECUTABLE ${x})\n"), "", "settings that pick no tool");
    same(cmake("file(GENERATE OUTPUT a.txt CONTENT \"$<CONFIG>\")\nfile(CONFIGURE OUTPUT a.h CONTENT \"#define A\")\n"), "", "files without a command in them");
    same(cmake("add_compile_options(-Wall -fno-plt)\nset(CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS} -O2\")\ncheck_cxx_compiler_flag(-fuse-ld=x ok)\n"), "", "ordinary options, and one that is only tried");
    same(cmake("add_custom_command(OUTPUT ${out} DEPENDS ${in} COMMAND a)\nset(in b.c)\nset(out b.o)\n"), "1 add_custom_command | a\n", "lists of files next to a command");
    same(cmake("ExternalProject_Add(a URL https://example.invalid/a URL_HASH SHA256=1 CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER})\n"),
        "1 ExternalProject_Add | URL https://example.invalid/a URL_HASH SHA256=1\n", "the own compiler passed on");
    same(proj("<Project><PropertyGroup><PreBuildEventUseInBuild>true</PreBuildEventUseInBuild></PropertyGroup><Target Name='T' BeforeTargets='Build'><MSBuild Projects='a.csproj;b.sln'/><WriteLinesToFile File='a.txt' Lines='x'/></Target></Project>"), "", "targets that run nothing");
    same(found(diff("nuget.config", "<configuration/>", "<configuration><packageSources><add key='n' value='https://api.nuget.org/v3/index.json'/></packageSources></configuration>")), "", "the usual package source");

    const std::string f = "function(f d)\n  execute_process(COMMAND git describe WORKING_DIRECTORY ${d})\nendfunction()\n";
    same(cmake(f + "f(b)\n", f + "f(a)\n"), "", "a function that asks git about a folder");

    // a preset gives values to the CMake files
    auto preset = [](const std::string& v) { return "{\"configurePresets\": [{\"cacheVariables\": {\"T\": \"" + v + "\"}}]}"; };
    auto both = [&](const std::string& script, const std::string& a, const std::string& b) { return two({{"CMakeLists.txt", script}, {"CMakePresets.json", preset(a)}}, {{"CMakeLists.txt", script}, {"CMakePresets.json", preset(b)}}); };
    Report r = both("set(T x CACHE STRING \"\")\nexecute_process(COMMAND ${T})\n", "a", "b");
    check(r.findings.size() == 1 && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].file == "CMakePresets.json" && !r.findings[0].command.unknown, "a preset over a cache entry");
    check(both("set(T x)\nexecute_process(COMMAND ${T})\n", "a", "b").findings.empty(), "a plain set() wins over the preset");
    r = both("execute_process(COMMAND gen ${T})\n", "1", "2");
    check(r.findings.empty() && r.settings.size() == 1, "a number from a preset");
}

// The same for what came with 0.8.0
static void quietToo() {
    // properties
    same(cmake("set_target_properties(a b PROPERTIES FOLDER x VERSION 1)\nset_property(TARGET a APPEND PROPERTY LABELS y)\nget_target_property(t a TYPE)\nset_directory_properties(PROPERTIES EP_BASE x)\n"), "", "properties that name no program");
    const std::string read = "get_target_property(l a TOOL)\nexecute_process(COMMAND ${l})\n";
    same(cmake("set_target_properties(a PROPERTIES TOOL x)\nset_target_properties(b PROPERTIES TOOL z)\n" + read, "set_target_properties(a PROPERTIES TOOL x)\nset_target_properties(b PROPERTIES TOOL y)\n" + read), "", "the same property of another target");
    same(cmake("set_target_properties(a PROPERTIES TOOL x FOLDER z)\n" + read, "set_target_properties(a PROPERTIES TOOL x FOLDER y)\n" + read), "", "another property of the same target");
    same(cmake(read), "2 execute_process | ${l} | unknown\n", "a property nothing here sets");
    check(asText(diff("CMakeLists.txt", "project(x)\n", read)).find("comes from ${l}, which") != std::string::npos, "and the variable is named, not the property");
    const std::string loop = "foreach(t a b)\nget_target_property(l ${t} TOOL)\nexecute_process(COMMAND ${l})\nendforeach()\n";
    same(cmake("set_target_properties(b PROPERTIES TOOL y)\n" + loop, "set_target_properties(b PROPERTIES TOOL x)\n" + loop), "4 execute_process | ${l} | variable\n", "a target from a loop");

    // files that are written or copied
    same(cmake("configure_file(a.h.in a.h)\nconfigure_file(a.cmake.in a.cmake)\nconfigure_file(a.sh.in a.sh)\nfile(COPY a.txt DESTINATION b)\nfile(WRITE a.sh \"x\")\nfile(RENAME a.txt b.txt)\n"), "", "ordinary copies, and a script nobody starts");
    same(cmake("file(WRITE ${CMAKE_BINARY_DIR}/v.cmake \"set(V 1)\\ninclude(other)\")\n"), "", "a written file with settings");
    same(cmake("file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/v.cmake CONTENT \"include(${CMAKE_BINARY_DIR}/w.cmake)\")\n"), "", "a written file that reads another one");
    for (auto* to : {".git/hooks/post-merge", "${CMAKE_SOURCE_DIR}/.git/hooks/x", "$ENV{HOME}/.profile"}) same(diff("CMakeLists.txt", "project(x)\n", "file(WRITE " + std::string(to) + " \"x\")\n").findings.size(), 1u, std::string("written to ") + to);

    // options and settings
    same(cmake("add_link_options(-Wl,-rpath,@loader_path/x -Wl,-exported_symbols_list,@x@)\nset(BUILD_FLAGS --config Release)\ntarget_link_libraries(a -lm ${x} \"b;c\")\nadd_definitions(-DA -DB=\"x;y\" -Wall)\n"), "", "ordinary options with an @ or a ;");
    same(cmake("set(CMAKE_REQUIRED_LIBRARIES m dl)\nset(CMAKE_CXX_STANDARD_LIBRARIES \"-lkernel32 -luser32\")\nset(HOSTNAME x)\n"), "", "libraries for a check");
    same(cmake("check_cxx_compiler_flag(-fuse-ld=mold ok)\ncheck_c_compiler_flag(-Wall ok)\n"), "", "a linker that is only asked for");
    same(cmake("set(PROTOBUF_PROTOC_EXECUTABLE protobuf::protoc)\nset(Python3_EXECUTABLE $<TARGET_FILE:py>)\n"), "", "programs that are targets");
    same(cmake("set(F -Wall)\nset(G -O2)\nadd_compile_options(${F} ${G} ${H} \"$<$<CONFIG:Debug>:${F}>\")\n"), "", "options in variables");
    same(cmake("set(F -Badded)\nadd_compile_options(${F})\n"), "2 compiler option | ${F}\n", "a short option in a variable whose name says nothing");
    same(cmake("set(CMAKE_CXX_FLAGS -Badded)\nadd_compile_options(${CMAKE_CXX_FLAGS})\n"), "1 compiler option | -Badded\n", "said once when it was found where it is written");
    same(cmake("foreach(L C CXX)\nset(CMAKE_${L}_FLAGS_X y)\nset(${L}_NAME z)\nendforeach()\n"), "", "names put together for something else");

    // projects somewhere else
    same(cmake("try_compile(ok ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}/a.c)\ntry_compile(ok SOURCES /x/a.c)\ntry_compile(ok ${CMAKE_BINARY_DIR}/b ${CMAKE_BINARY_DIR}/a x)\ntry_compile(ok b a/b x CMAKE_FLAGS -DA=1)\n"), "", "try_compile of a file or of a project in here");
    same(cmake("ExternalProject_Add(a SOURCE_DIR ${CMAKE_BINARY_DIR}/a)\nExternalProject_Add(b SOURCE_DIR ${CMAKE_SOURCE_DIR}/b CMAKE_COMMAND ${CMAKE_COMMAND})\n"), "", "external projects in here");
    same(cmake("function(_execute_process)\nendfunction()\n_execute_process(COMMAND a)\n"), "", "a function that only looks like the second name of a command");
    same(cmake("set(q a.cmake)\ninclude(${q})\ninclude(GNUInstallDirs)\ninclude(${d}/x)\n"), "", "includes with an ordinary name");

    // Visual Studio and .NET
    same(proj("<Project><Import Project='$(VCTargetsPath)\\ImportAfter\\*'/><Import Project='$(A)'/><ItemGroup><ProjectReference Include='b.shfbproj'/><ProjectReference Include='c.vcxproj' OutputItemType='Content'/></ItemGroup></Project>"), "", "imports and references as usual");
    const std::string sln = "Project(\"{2150E333-8FDC-42A3-9474-1A3956D46DE8}\") = \"docs\", \"docs.txt\", \"{1}\"\nEndProject\nProject(\"{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}\") = \"a\", \"src\\a.vcxproj\", \"{2}\"\nEndProject\n";
    same(found(diff("a.sln", "x\n", sln)), "", "a solution with a folder and a project");
    same(found(diff("b/a.slnx", "<Solution/>", "<Solution><Folder Name='/docs/'><File Path='a.txt'/></Folder><Project Path='../a/a.csproj'/></Solution>")), "", "a solution next to its projects");
    Report r = diff("a.addedproj", "x\n", "not XML at all\n");
    check(r.findings.empty() && r.unread.empty() && r.buildFiles == 0, "another kind of file with proj at its end");
    r = diff("a.addedproj", "x\n", "<?xml version='1.0'?>\n<Settings><Project><Target Name='T'><Exec Command='a'/></Target></Project></Settings>");
    check(r.findings.empty() && r.buildFiles == 0, "one with a Project deeper inside");
    same(diff("a.addedproj", "x\n", "<?xml version='1.0'?><!-- <a> -->\n<Project\n><Target Name='T'><Exec Command='a'/></Target></Project>").findings.size(), 1u, "and one that is a project");
    same(diff("a.csproj", "<Project/>", "<Projekt").exitCode(), 2, "a broken project is still said");
    same(std::to_string(static_cast<int>(fileType("a.xcodeproj/project.pbxproj"))), std::to_string(static_cast<int>(FileType::xcode)), "a project of Xcode");
    same(found(diff("nuget.config", "<configuration/>", "<configuration><packageSources><add key='nuget.org' value='https://api.nuget.org/v3/index.json'/></packageSources><packageSourceMapping><packageSource key='nuget.org'><package pattern='*'/></packageSource></packageSourceMapping></configuration>")), "", "the usual source with a pattern");
    same(found(diff("CMakePresets.json", "{\"version\": 6}", "{\"version\": 6, \"include\": [\"cmake/presets.json\"], \"buildPresets\": [{\"nativeToolOptions\": [\"-j8\", \"-k\"], \"targets\": \"all\"}], \"packagePresets\": [{\"variables\": {\"CPACK_PACKAGE_NAME\": \"x\"}}]}")), "", "ordinary fields of presets");

    auto nuget = [](const std::string& a, const std::string& b) {
        return "<configuration><packageSources><add key='a' value='https://a.invalid/'/><add key='b' value='https://b.invalid/'/></packageSources><packageSourceMapping><packageSource key='a'>" + a + "</packageSource><packageSource key='b'>" + b + "</packageSource></packageSourceMapping></configuration>";
    };
    const std::string p1 = "<package pattern='A.*'/>", p2 = "<package pattern='B.*'/>";
    same(diff("nuget.config", nuget(p1 + p2, ""), nuget(p1, "")).findings.size(), 0u, "a source for fewer packages");
    same(diff("nuget.config", nuget(p1, p2), nuget(p1, "")).findings.size(), 0u, "a source for none");
    same(diff("nuget.config", nuget(p1 + p2, ""), nuget(p1, p2)).findings.size(), 1u, "a package from the other source");

    // unset() at the end of a file does not hide what another file sets
    const std::string end = "include(v)\nexecute_process(COMMAND ${V})\nunset(V)\n";
    same(two({{"a.cmake", end}, {"v.cmake", "set(V 1)\n"}}, {{"a.cmake", end}, {"v.cmake", "set(V 2)\n"}}).findings.size(), 1u, "a variable that is cleaned up");

    // seen in the projects of the eighth group
    const std::string gen = "execute_process(COMMAND gen ${files})\n";
    r = diff("CMakeLists.txt", "set(files a.msg)\n" + gen, "set(files a.msg b.msg)\n" + gen);
    check(r.findings.empty() && r.settings.size() == 1, "one more message for a generator");
    r = diff("CMakeLists.txt", "set(files a.yaml b.yaml)\n" + gen, "set(files a.yaml b.yaml)\nlist(REMOVE_ITEM files b.yaml)\n" + gen);
    check(r.findings.empty() && r.settings.size() == 1, "one file less");
    // data files, when the list has others of that kind
    for (auto* more : {"c.json", "x/c.json"}) {
        r = diff("CMakeLists.txt", "set(files a.json b.json)\n" + gen, "set(files a.json b.json " + std::string(more) + ")\n" + gen);
        check(r.findings.empty() && r.settings.size() == 1, std::string("one more data file: ") + more);
    }
    for (auto* more : {"c.py", "c.whl", "c.so", "c.xyz", "/x/c.json", "--c.json", "c", "https://example.invalid/c.json"})
        same(diff("CMakeLists.txt", "set(files a.json b.json)\n" + gen, "set(files a.json b.json " + std::string(more) + ")\n" + gen).findings.size(), 1u, std::string("something else in the list: ") + more);
    same(diff("CMakeLists.txt", "set(files a.json)\n" + gen, "set(files b.json)\n" + gen).findings.size(), 1u, "another file instead");
    same(diff("CMakeLists.txt", "set(files --safe b.yaml)\n" + gen, "set(files --safe b.yaml)\nlist(REMOVE_ITEM files --safe)\n" + gen).findings.size(), 1u, "one option less");
    same(cmake("string(REPLACE \"/\" \";\" l ${name})\nlist(GET l 0 v)\nset(d ${CMAKE_SOURCE_DIR}/boards/${v})\nadd_subdirectory(${d}/x)\nstring(REPLACE \"\\\\\" \"/\" e ${name})\nadd_subdirectory(${e})\n"), "", "a path that was cut at its slashes");
    same(cmake("string(REPLACE a /opt/added d a)\nadd_subdirectory(${d})\n"), "2 add_subdirectory | ${d}\n", "a path put in by string(REPLACE)");

    // which value counts
    const std::string use = "execute_process(COMMAND ${l} ${x})\n";
    r = diff("CMakeLists.txt", "set(l a)\nset(x 1)\nset(x 2)\n" + use, "set(l a)\nset(x 2)\nset(x 1)\n" + use);
    check(r.findings.empty() && r.settings.empty(), "another order for an argument");
    r = diff("CMakeLists.txt", "set(l a)\nset(l b)\n" + use, "set(l b)\nset(l a)\n" + use);
    check(r.findings.empty() && r.settings.size() == 1 && asText(r).find("l: a, then b  ->  b, then a") != std::string::npos, "another order for the program");
    r = diff("CMakeLists.txt", "set(l a)\nset(x 1)\nset(x 2)\n" + use, "set(l a)\nset(x 2)\n" + use);
    check(r.findings.empty() && r.settings.empty(), "one value less for an argument");
}

// What came with 0.10.0 and has to stay quiet
static void quietAgain() {
    same(cmake("set(ENV{MAKEFLAGS} -j8)\nset(ENV{RUSTFLAGS} \"-C target-cpu=native\")\nset(ENV{GOFLAGS} -mod=vendor)\nset(ENV{RUSTUP_TOOLCHAIN} nightly)\nset(ENV{CCACHE_DIR} ${CMAKE_BINARY_DIR}/ccache)\nset(ENV{CFLAGS} \"-O2 -g\")\n"), "", "ordinary values of the environment");
    same(cmake("set(CMAKE_CXX_COMPILE_OPTIONS_VISIBILITY -fvisibility=)\nset(DOXYGEN_GENERATE_HTML YES)\ndoxygen_add_docs(d a.c)\nbison_target(p p.y p.c COMPILE_FLAGS -v)\n"), "", "ordinary settings");
    same(cmake("configure_file(Makefile.in Makefile)\nconfigure_file(x.props.in x.props)\nfile(WRITE ${CMAKE_BINARY_DIR}/Directory.Build.props \"<Project/>\")\n"), "", "written files that start nothing");
    auto swift = [](const std::string& s) { return diff("Package.swift", "let package = Package(name: \"a\")", s); };
    same(found(swift("// Process()\n/* a /* Process() */ system(1) */\nlet package = Package(name: \"system(1)\", targets: [.target(name: \"a\", swiftSettings: [.define(\"A\"), .unsafeFlags([\"-O\"])]), .testTarget(name: \"b\", dependencies: [\"a\"])])")), "", "an ordinary package");
    same(found(swift("func system(_ x: String) {}\n")), "", "a function with that name");
    same(found(swift(".plugin(name: \"a\", capability: .command(intent: .custom(verb: \"a\", description: \"\")))")), "", "a plug-in that somebody has to call");
    same(found(swift("let a = \"x\nlet b = #\"\"\"\n ((( ")), "", "one that is broken");
    same(found(swift("let u = \"https://example.invalid/\"\nlet p = Package(targets: [.binaryTarget(name: \"b\", url: u, checksum: \"1\")])")), "2 binaryTarget | b https://example.invalid/ 1\n", "an address in a constant");
    const Report r = two({{"Package.swift", "let p = [.binaryTarget(name: \"b\", url: \"https://a.invalid/1\", checksum: \"1\")]"}}, {{"Package.swift", "let p = [.binaryTarget(name: \"b\", url: \"https://a.invalid/2\", checksum: \"2\")]"}});
    check(r.findings.size() == 1 && r.findings[0].was == "b https://a.invalid/1 1", "another version of a finished library");
    same(found(diff("a.xcconfig", "A = b\n", "A = b \\\n  c // d \\\nCC\n = x;\n")), "", "a value over two lines");
    same(found(diff("a.xcconfig", "A = b\n", "A = b\r\nCC = x \\\r\n y; // z\r\n")), "2 tool setting CC | x y\n", "and with the other line ends");
    const std::string lib = "add_library(l l.c)\nadd_executable(gen g.c)\ntarget_link_libraries(gen PRIVATE l m)\nadd_custom_command(OUTPUT x COMMAND gen)\nadd_executable(app l2.c)\n";
    same(two({{"CMakeLists.txt", lib}}, {{"CMakeLists.txt", lib}}, {"l.c"}).libraries.size(), 1u, "a file of a library in a program that runs");
    same(two({{"CMakeLists.txt", lib}}, {{"CMakeLists.txt", lib}}, {"l2.c", "x/l.c"}).libraries.size(), 0u, "files of nothing that runs");
}

// What the tenth list of misses.cpp is about, from the other side: the plain use of the same things says nothing
static void plainUses() {
    same(proj("<Project><Import Project=\"$([MSBuild]::GetPathOfFileAbove('Directory.Build.props', '$(MSBuildThisFileDirectory)../'))\"/><Import Project=\"$([System.IO.Path]::Combine('$(MSBuildThisFileDirectory)', 'a.targets'))\"/><Import Project=\"a.props;b.targets;\"/></Project>"), "", "imports of files that are read");
    same(proj("<Project><ItemGroup><ProjectReference Include=\"b.csproj\" Properties=\"Configuration=Release\"><AdditionalProperties>TargetFramework=net10.0;A=b</AdditionalProperties></ProjectReference></ItemGroup></Project>"), "", "ordinary properties for another project");
    same(proj("<Project><Target Name=\"T\"><CreateProperty Value=\"a\"><Output TaskParameter=\"Value\" PropertyName=\"Name\"/></CreateProperty><CreateItem Include=\"a.txt\"><Output TaskParameter=\"Include\" ItemName=\"Files\"/></CreateItem><Copy SourceFiles=\"a.sh\" DestinationFiles=\"$(OutDir)/a.sh\"/></Target></Project>"), "", "values and files that mean nothing to MSBuild");
    same(proj("<Project><UsingTask TaskName=\"G\" TaskFactory=\"RoslynCodeTaskFactory\" AssemblyFile=\"$(MSBuildToolsPath)\\Microsoft.Build.Tasks.Core.dll\"><Task><Code>return true;</Code></Task></UsingTask></Project>"), "1 inline task G | return true;\n", "code with the factory of MSBuild is one finding");
    const std::string props = "<Project><PropertyGroup><Tool>", end = "</Tool></PropertyGroup></Project>";
    const Files up{{"a/b/c.csproj", "<Project><Target Name=\"T\"><Exec Command=\"$(Tool) x\"/></Target></Project>"}, {"a/Directory.Build.props", "<Project><Import Project=\"$([MSBuild]::GetPathOfFileAbove('Directory.Build.props', '$(MSBuildThisFileDirectory)../'))\"/></Project>"}, {"a/b/x/Directory.Build.props", "<Project/>"}};
    Files was = up, now = up;
    was["Directory.Build.props"] = props + "a" + end;
    now["Directory.Build.props"] = props + "b" + end;
    const Report r = two(was, now);
    check(r.findings.size() == 1 && r.findings[0].changes.size() == 1 && r.findings[0].changes[0].file == "Directory.Build.props", "a property two folders up, through GetPathOfFileAbove");

    auto preset = [](const std::string& variables) { return found(two({{"CMakeLists.txt", "find_package(b)"}, {"CMakePresets.json", "{\"version\": 6}"}}, {{"CMakeLists.txt", "find_package(b)"}, {"CMakePresets.json", "{\"version\": 6, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {" + variables + "}}], \"buildPresets\": [{\"name\": \"a\", \"nativeToolOptions\": [\"-j8\", \"-k\", \"VERBOSE=1\", \"/m\", \"-p:Configuration=Release\"]}]}"}})); };
    same(preset("\"c_DIR\": \"/x\", \"b_DIR\": \"${sourceDir}/b\", \"FETCHCONTENT_BASE_DIR\": \"${sourceDir}/deps\", \"VCPKG_INSTALL_OPTIONS\": \"--debug\""), "", "folders in the repository and one that nothing asks for");
    same(cmake("set(FETCHCONTENT_BASE_DIR ${CMAKE_BINARY_DIR}/deps)\nset(ENV{http_proxy} \"\")\nadd_library(p::b ALIAS b)\nlink_libraries(m)\n"), "", "the build folder and an empty proxy");
    same(found(two({{"a.uproject", "{}"}}, {{"a.uproject", "{\"EngineAssociation\": \"{8F0C4F1A-0000-0000-0000-000000000000}\"}"}})), "", "the id of an engine");
    same(two({{"src/A.Automation/A.Automation.csproj", "<Project/>"}}, {{"src/A.Automation/A.Automation.csproj", "<Project/>"}, {"src/B.Automation/B.Automation.csproj", "<Project/>"}}).findings.size(), 0u, "a project that has nothing to do with Unreal");

    auto swift = [](const std::string& t) { return found(diff("Package.swift", "let package = Package(name: \"a\")", t)); };
    same(swift("let system = 1\nlet x: [String] = [\"system\", \"a\"]\nfunc f(process: Int, system: Int) {}\nf(process: 1, system: 2)\nlet package = Package(name: \"a\", products: [.plugin(name: \"P\", targets: [\"P\"])], targets: [.systemLibrary(name: \"s\"), .target(name: \"a\", resources: [.copy(\"x\"), .process(\"y\")])])"), "", "names that only look like it");
    same(swift("let settings: [SwiftSetting] = [\n    .enableUpcomingFeature(\"A\"),\n    .unsafeFlags([\"-O\"]),\n]\nfor t in package.targets { t.swiftSettings = settings }\npackage.targets.forEach { $0.dependencies += [\"b\"] }"), "", "settings for all targets");
    same(swift("let a = b\nlet b = a\nlet u = \"\\(u)\\(a)\"\nlet p = [.binaryTarget(name: \"b\", url: u, checksum: a)]"), "4 binaryTarget | b \\(u)\\(a) a\n", "names that name each other");
    same(swift("let p = Process()\np.arguments = [\"a\"]\n\n\n\n\n\n\n\n\np.launchPath = \"/x\"\nlet q = 1"), "1 code in Package.swift | let p = Process()\np.arguments = [\"a\"]\np.launchPath = \"/x\"\n", "one program is one finding");
}

// What came with 0.12.0, mostly the cases that must stay quiet
static void solutions() {
    const std::string kind = "Project(\"{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}\") = ";
    auto sln = [&](const std::string& after) { return found(diff("s/a.sln", "Global\n", "\n" + after + "\nEndProject\nGlobal\n")); };
    same(sln(kind + "\"a\", \"b\\a.csproj\", \"{1}\""), "", "project of the solution");
    same(sln(kind + "\"a\", \"..\\..\\a.csproj\", \"{1}\""), "2 project in a solution | ..\\..\\a.csproj\n", "project outside");
    same(sln(kind + "\"a\", \"a.csproj\" , \"a.txt\", \"{1}\""), "2 project in a solution | a.txt\n", "a name with quotes in it");
    same(sln("Project(\"{2150e333-8fdc-42a3-9474-1a3956d46de8}\") = \"docs\", \"..\\..\\docs.txt\", \"{1}\""), "", "a folder of the solution");
    same(sln("Project(\"\") = \""), "", "half a line");
    same(sln("Project(\",\",\",\",\","), "", "only quotes");
    same(diff("a.slnf", "", "{,}").unread.size(), size_t(1), "a filter that does not parse");
    same(found(diff("a.slnf", "", "{\"solution\": {\"path\": \"b\\\\a.sln\", \"projects\": [\"..\\\\x.csproj\"]}}")), "", "a filter for a solution that is here");
    const std::string exec = "<Project><Target Name='T' BeforeTargets='Build'><Exec Command='a'/></Target></Project>";
    // two projects of one solution do not see the properties of each other
    const Files both{{"a.slnx", "<Solution><Project Path='a/a.csproj'/><Project Path='b/b.csproj'/></Solution>"}, {"a/a.csproj", "<Project><Target Name='T'><Exec Command='$(X)'/></Target></Project>"}, {"b/b.csproj", "<Project/>"}};
    Files after = both;
    after["b/b.csproj"] = "<Project><PropertyGroup><X>a</X></PropertyGroup></Project>";
    same(found(two(both, after)), "", "property of another project in the solution");
    // one more solution for a project says nothing
    Files more{{"a.slnx", "<Solution><Project Path='a.csproj'/></Solution>"}, {"a.csproj", exec}};
    Files second = more;
    second["b.slnx"] = "<Solution><Project Path='./a.csproj'/></Solution>";
    same(two(more, second).switched.size(), size_t(0), "a project in a second solution");
    same(two({{"a.csproj", exec}}, more).switched.size(), size_t(1), "a project in its first solution");
}
static void propertiesOfOthers() {
    same(proj("<Project><Target><MSBuild Projects='b.csproj' Properties='Configuration=Release;Platform=$(P)'/><MSBuild Projects='$(X);@(Y)' Properties='$(Z)'/></Target></Project>"), "", "ordinary properties");
    same(proj("<Project><PropertyGroup><Z>A=1;B=2</Z></PropertyGroup><Target><MSBuild Projects='b.csproj' Properties='$(Z)'/></Target></Project>"), "", "ordinary properties in a property");
    same(proj("<Project><Import Project=\"$(Dir.Replace('\\','/'))/a.props\"/><Import Project=\"$([MSBuild]::GetPathOfFileAbove('a.props', '$(MSBuildThisFileDirectory)../'))\"/></Project>"), "", "import with other slashes");
    same(proj("<Project><Import Project=\"$(Name.Substring(1))\"/></Project>"), "1 Import | $(Name.Substring(1))\n", "import with a name nobody can read");
    same(found(diff("Directory.Build.rsp", "", "-p:A=1,B=2;C=3\n-p:X=a%2Cb\n")), "", "ordinary options");
    // the next file of that name, not the one next to this file
    const Files above{{"a/x.props", "<Project><Import Project=\"$([MSBuild]::GetPathOfFileAbove('x.props', '$(MSBuildThisFileDirectory)../'))\"/><Target Name='T'><Exec Command='$(X)'/></Target></Project>"}, {"x.props", "<Project/>"}};
    Files after = above;
    after["x.props"] = "<Project><PropertyGroup><X>a</X></PropertyGroup></Project>";
    same(found(two(above, after)), "1 Exec | $(X) | variable\n", "property from the file above");
    same(found(diff("nuget.config", "", "<configuration><packageSources><add key='b' value='https://example.invalid/b' allowInsecureConnections='true' disableTLSCertificateValidation='false'/></packageSources></configuration>")), "1 package source | https://example.invalid/b\n", "an address with encryption");
}
static void certificates() {
    same(cmake("project(x)\nset(CMAKE_TLS_VERIFY ON)\nset(ENV{NODE_TLS_REJECT_UNAUTHORIZED} 1)\nset(ENV{npm_config_strict_ssl} true)"), "", "certificates that are checked");
    same(cmake("project(x)\nset(CMAKE_TLS_VERIFY false)"), "2 tool setting CMAKE_TLS_VERIFY | false\n", "certificates that are not checked");
    same(cmake("project(x)\nfile(DOWNLOAD https://example.invalid/a b TLS_VERIFY ON EXPECTED_HASH SHA256=0)", "project(x)\nfile(DOWNLOAD https://example.invalid/a b EXPECTED_HASH SHA256=0)"), "", "check that is on anyway");
    same(cmake("project(x)\nset(VCPKG_INSTALL_OPTIONS --binarysource=clear --clean-after-build)"), "", "vcpkg without finished packages");
}
static void otherLanguages() {
    same(cmake("project(x)\nset(CMAKE_OBJCXX_COMPILER ${CMAKE_CXX_COMPILER})"), "", "the same compiler for another language");
    same(cmake("project(x)\nset(CMAKE_OBJCXX_COMPILER ${CMAKE_CXX_COMPILER})\nforeach(CMAKE_CXX_COMPILER a)\nendforeach()"), "2 tool setting CMAKE_OBJCXX_COMPILER | ${CMAKE_CXX_COMPILER}\n3 tool setting CMAKE_CXX_COMPILER | a\n", "a compiler that a loop sets");
    same(diff("a/vcpkg.json", "", "# text\n{}").exitCode(), 0, "template of a vcpkg.json");
    same(diff("a/vcpkg.json", "", "{\"name\": @NAME@}").exitCode(), 2, "vcpkg.json that does not parse");
}
static void settingsOfXcode() {
    same(pbx("D = {isa = XCBuildConfiguration; buildSettings = {SDKROOT = macosx; CONFIGURATION_BUILD_DIR = \"$(BUILD_DIR)/x\"; SYMROOT = build; ENABLE_USER_SCRIPT_SANDBOXING = NO; }; };"), "", "ordinary settings");
    same(pbx("C = {isa = PBXCopyFilesBuildPhase; dstPath = \"\"; dstSubfolderSpec = 10; files = (); };"), "", "frameworks copied into the product");
    same(pbx("F = {isa = PBXFileReference; lastKnownFileType = folder; path = assets; sourceTree = \"<group>\"; };"), "", "folder of the project");
    same(found(diff("a.xcworkspace/contents.xcworkspacedata", "", "<Workspace><FileRef location='group:Packages/b'/><FileRef location='group:../README.md'/><FileRef location='group:a.xcodeproj'/></Workspace>")), "", "ordinary workspace");
}
static void manifests() {
    auto swift = [](const std::string& s) { return found(diff("Package.swift", "", s)); };
    same(swift("let a = 4 / 2, b = 8 / 4\nlet c = [1/2, 3/4]\nlet system = \"x\"\nlet d = system\nfunc f(system: Bool = true, open: Int) {}\nenum E { case system }\nlet e = E.system"), "", "names that start nothing");
    same(swift("let a = #/\"\"\"/#\nlet b = /\"\"\"/\nlet c = \"\\(f(\"(\", \"\\(\")\")\"))\"\nsystem(\"a\")").substr(0, 25), "4 code in Package.swift |", "quotes and brackets that end nothing");
    // both start within eight lines, so they are one finding
    same(diff("Package.swift", "", "import Foundation\nsystem(\"a\")\n\n\nsystem(\"b\")\n").findings.size(), size_t(1), "two commands close together");
    same(diff("Package.swift", "", "import Foundation\nsystem(\"a\")\n" + std::string(20, '\n') + "system(\"b\")\n").findings.size(), size_t(2), "two commands apart");
    const std::string lib = "func lib(_ name: String, sum: String = \"0\") -> Target {\n    .binaryTarget(name: name, url: \"https://example.invalid/\\(name).zip\", checksum: sum)\n}\nlet package = Package(name: \"a\", targets: [";
    same(found(diff("Package.swift", lib + "lib(\"a\")])", lib + "lib(\"a\"), lib(\"b\", sum: \"1\")])")), "2 binaryTarget | a | b https://example.invalid/a | b.zip 0 | 1\n", "a call of a function of the manifest");
    for (auto* broken : {"\"\\(", "\"\\(\"\\(\"\\(", "let (a, b", "func f<", "func f(", "for x in", "x.map {", "[].map { a, b", "#/", "`", "{ in }", "let (a) = (", "@_silgen_name(\"", "$", ".{", "let a: B, c: D ="}) swift(broken);
}

// What the .NET SDK and CMake read without being told, and the ordinary uses next to it
static void readUnasked() {
    // usual ways to write a path
    for (auto* path : {"$([MSBuild]::GetPathOfFileAbove('Directory.Build.props', '$([System.IO.Path]::GetDirectoryName($(MSBuildThisFileDirectory)))'))", "$([System.IO.Path]::GetDirectoryName($(MSBuildThisFileFullPath)))\\b.props",
            "$(X.TrimEnd('\\'))\\b.props", "$([System.IO.Path]::GetFileNameWithoutExtension($(MSBuildProjectFile))).props", "$([MSBuild]::GetDirectoryNameOfFileAbove($(MSBuildThisFileDirectory), 'b.props'))\\b.props", "$(X.Trim())"})
        same(proj("<Project><Import Project=\"" + std::string(path) + "\"/></Project>"), "", "an import as many write it: " + std::string(path));
    for (auto* path : {"$([System.IO.Path]::GetFileNameWithoutExtension('b.txt.props'))", "$(X.TrimEnd('.props'))", "$(X.Split('|')[0])", "$(X.PadRight(9))"})
        same(diff("a.vcxproj", "<Project/>", "<Project><Import Project=\"" + std::string(path) + "\"/></Project>").findings.size(), 1u, "an import whose name is made: " + std::string(path));

    auto items = [](const std::string& s) { return "<Project><ItemGroup>" + s + "</ItemGroup></Project>"; };
    same(proj(items("<KnownILCompilerPack Update='Microsoft.DotNet.ILCompiler' ILCompilerPackVersion='10.0.1'/><KnownFrameworkReference Update='Microsoft.NETCore.App' TargetingPackName='Microsoft.NETCore.App.Ref' RuntimePackNamePatterns='runtime.**RID**.x'/><KnownFiles Include='a'/>")), "", "packs of Microsoft");
    same(proj(items("<KnownILCompilerPack Update='a'\n ILCompilerPackNamePattern='b.**RID**' ILCompilerPackVersion='2'/>")), "2 SDK package | b.**RID**/2\n", "a pack of somebody else");
    const std::string a1 = items("<PackageReference Include='a' Version='1'/>"), left = items("<PackageReference Include='a' Version='1' ExcludeAssets='build;runtime'/>");
    same(diff("a.csproj", a1, left).versions.size(), 0u, "build files that are left out now");
    Report r = diff("a.csproj", left, a1);
    check(r.versions.size() == 1 && r.versions[0].before == "1 without its build files" && r.versions[0].package.version == "1", "build files that are taken again");
    same(diff("a.csproj", left, items("<PackageReference Include='a' Version='2' ExcludeAssets='build;runtime'/>")).versions.size(), 1u, "another version without build files");
    same(diff("a.csproj", items("<PackageReference Include='a' Version='1'><IncludeAssets>runtime; build; analyzers</IncludeAssets></PackageReference>"), a1).versions.size(), 0u, "assets that hold the build files");
    r = diff("a.csproj", items("<P Include='a'/><PackageReference Include='@(P)' Version='1'/>"), items("<P Include='a;b'/><PackageReference Include='@(P)' Version='1'/>"));
    check(r.packages.size() == 1 && r.packages[0].package.name == "b", "a package in a list");
    same(diff("a.csproj", items("<PackageReference Include='a' Version='1'/>"), items("<PackageReference Include='a' Version='1'/><PackageDownload Include='a' Version='[1]'/>")).versions.size(), 0u, "the same version in square brackets");
    same(diff("a.csproj", items("<P Include='a.proj'/>") , items("<P Include='a.proj;b.proj'/>")).findings.size(), 0u, "a list nobody asks for");
    auto list = [](const std::string& s) { return "<Project><ItemGroup><P Include='" + s + "'/></ItemGroup><Target Name='T'><MSBuild Projects='@(P)'/></Target></Project>"; };
    same(diff("a.csproj", list("a.proj"), list("a.proj;b\\c.csproj;d\\**\\*.csproj")).findings.size(), 0u, "projects of the repository in a list");
    same(proj("<Project><Target Name='T'><XmlPoke XmlInputPath='app.config' Query='/a' Value='b'/><Move SourceFiles='a.dll' DestinationFiles='bin/b.dll'/></Target></Project>"), "", "tasks that only change data");
    same(proj("<Project><UsingTask TaskName='Q' TaskFactory='RoslynCodeTaskFactory' AssemblyFile='$(MSBuildToolsPath)\\x.dll'><Task><Reference Include='System.Xml'/><Code>a</Code></Task></UsingTask></Project>"), "1 inline task Q | a\n", "an assembly of .NET beside the code of a task");
    same(found(diff("nuget.config", "<configuration/>", "<configuration><config><add key='http_proxy.user' value='a'/>\n<add key='http_proxy' value='http://b'/></config></configuration>")), "2 proxy for packages | http://b\n", "a proxy in nuget.config");

    const std::string known = "<Project Sdk='B.Sdk/1'/>", plain = "<Project Sdk='Microsoft.NET.Sdk'/>";
    same(two({{"a.csproj", known}, {"b.csproj", plain}}, {{"a.csproj", known}, {"b.csproj", known}}).findings.size(), 0u, "an SDK that another project had");
    same(two({{"a.csproj", known}, {"b.csproj", plain}}, {{"a.csproj", known}, {"b.csproj", "<Project Sdk='B.Sdk/2'/>"}}).findings.size(), 1u, "another version of an SDK that another project had");

    // everything counts as off that CMake does not take for on
    for (auto* on : {"ON", "1", "yes", "True", "Y"}) same(cmake("set(CMAKE_TLS_VERIFY " + std::string(on) + ")\n"), "", "certificates are checked: " + std::string(on));
    for (auto* off : {"OFF", "0", "ignore", "NOTFOUND", "maybe", "2"}) same(diff("CMakeLists.txt", "", "set(CMAKE_TLS_VERIFY " + std::string(off) + ")\n").findings.size(), 1u, "certificates are not checked: " + std::string(off));
    same(cmake("set(ENV{DOTNET_CLI_HOME} ${CMAKE_BINARY_DIR}/dotnet)\n"), "", "a home for dotnet in the build folder");
    same(cmake("find_package(Java)\nset(JAVA_HOME $ENV{JAVA_HOME})\nset(Python3_ROOT_DIR /added)\n"), "", "folders nobody asks for, or that were there");
    same(cmake("find_package(a CONFIGS a-config.cmake b.txt NAMES c.d)\n"), "1 find_package CONFIGS | b.txt\n", "the file of a package");
    same(cmake("vcpkg_add_to_path(\"${PERL_PATH}\")\n"), "", "a tool of vcpkg in the PATH");
    same(diff("CMakeLists.txt", "find_package(b)\n", "set(CMAKE_PREFIX_PATH \"" + std::string(2100, 'a') + ";/added\")\nfind_package(b)\n").findings.size(), 1u, "a value too long to fill in");

    // one more program of the project for a command that is made for each
    const std::string own = "add_executable(a a.c)\nadd_library(b b.c)\nadd_executable(c c.c)\n", each = "foreach(t ${all})\nadd_custom_command(TARGET ${t} POST_BUILD COMMAND strip ${t})\nendforeach()\n";
    r = diff("CMakeLists.txt", own + "set(all a b)\n" + each, own + "set(all a b c)\n" + each);
    check(r.findings.empty() && r.settings.size() == 1, "one more target in a list");
    for (auto* more : {"d", "/bin/c", "c.py", "--c"}) same(diff("CMakeLists.txt", own + "set(all a b)\n" + each, own + "set(all a b " + more + ")\n" + each).findings.size(), 1u, std::string("something else in a list of targets: ") + more);
    const std::string runs = "foreach(t ${all})\nadd_custom_command(TARGET a POST_BUILD COMMAND ${t})\nendforeach()\n";
    same(diff("CMakeLists.txt", own + "set(all a b)\n" + runs, own + "set(all a b c)\n" + runs).findings.size(), 1u, "one more target that is started");
    same(diff("CMakeLists.txt", own + "set(all x)\n" + each, own + "set(all c)\n" + each).findings.size(), 1u, "a list that had no targets");

    // a function that looks at what is left over once more
    const std::string twice = "function(add)\ncmake_parse_arguments(p \"X\" \"NAME\" \"DIRS;RUN\" ${ARGN})\ncmake_parse_arguments(p \"INTERFACE\" \"\" \"\" ${p_UNPARSED_ARGUMENTS})\nadd_custom_command(TARGET ${p_NAME} POST_BUILD COMMAND a ${p_RUN})\nendfunction()\n";
    same(diff("CMakeLists.txt", twice + "add(NAME x DIRS INTERFACE a RUN -b)\n", twice + "add(NAME x DIRS INTERFACE a c RUN -b)\n").findings.size(), 0u, "an argument that ends up in no command");
    same(diff("CMakeLists.txt", twice + "add(NAME x DIRS INTERFACE a RUN -b)\n", twice + "add(NAME x DIRS INTERFACE a RUN -b INTERFACE -c)\n").findings.size(), 1u, "an argument behind a word that is only looked for later");

    // presets
    auto one = [](const std::string& s) { return "{\"version\": 6, \"configurePresets\": [{\"name\": \"a\", " + s + "}]}"; };
    auto preset = [&](const std::string& before, const std::string& after) { return diff("CMakePresets.json", one(before), one(after)); };
    const std::string tool = ", \"toolchainFile\": \"a.cmake\"";
    r = preset("\"condition\": {\"type\": \"equals\", \"lhs\": \"x\", \"rhs\": \"b\"}" + tool, "\"condition\": {\"type\": \"equals\", \"lhs\": \"x\", \"rhs\": \"c\"}" + tool);
    check(r.findings.empty() && r.conditions.size() == 1 && r.conditions[0].before == "with the condition type equals lhs x rhs b", "another condition for a preset");
    same(preset("\"condition\": null" + tool, "\"condition\": null" + tool).conditions.size(), 0u, "no condition");
    const std::string remote = "\"vendor\": {\"microsoft.com/VisualStudioRemoteSettings/CMake/1.0\": {\"rsyncCommandArgs\": [";
    same(found(preset("\"binaryDir\": \"b\"", remote + "\"-t\", \"--delete\", \"--exclude=a\"]}}")), "", "ordinary options for rsync");
    same(found(preset("\"binaryDir\": \"b\"", remote + "\"-ae\", \"b c\"]}}")), "1 preset rsyncCommandArgs | -ae b c\n", "a shell for rsync in the next word");
    same(found(preset("\"binaryDir\": \"b\"", remote + "\"--rsh=b\"]}}")), "1 preset rsyncCommandArgs | --rsh=b\n", "a shell for rsync");
    same(diff("CMakePresets.json", one("\"binaryDir\": \"${presetName}\"" + tool), "{\"version\": 6, \"configurePresets\": [{\"name\": \"a\", \"binaryDir\": \"${presetName}\"" + tool + "}, {\"name\": \"b\", \"inherits\": \"a\"}]}").findings.size(), 0u, "one more preset");

    // Xcode and Swift
    auto set = [](const std::string& s) { return pbx("D = {isa = XCBuildConfiguration; buildSettings = {" + s + "}; name = Debug; };"); };
    same(set("SDKROOT = \"$(DEVELOPER_DIR)/Platforms/a.sdk\"; SYMROOT = \"$(SRCROOT)/build\"; CONFIGURATION_BUILD_DIR = \"$(BUILD_DIR)/x\"; DEPLOYMENT_LOCATION = NO;"), "", "ordinary folders in a project of Xcode");
    std::string deep = "\"a\"";
    for (int i = 0; i < 120; ++i) deep = "\"\\(" + deep + ")\"";
    check(!diff("Package.swift", "let a = 1\n", "let a = " + deep + "\n_ = system(\"b\")\n").unread.empty(), "a manifest nobody can read");
    same(found(diff("Package.swift", "let a = 1\n", "struct E { let name = \"b\" }\nlet p = Package(name: \"a\", targets: [.target(name: x.name)])\nlet s = try! String(contentsOf: URL(fileURLWithPath: \"a\"))\n")), "", "a manifest that starts nothing");
}

// What 0.14.0 reads for the first time, and its everyday neighbours
static void writtenByTheBuild() {
    auto cm = [](const std::string& s) { return found(diff("CMakeLists.txt", "project(x)\n", "project(x)\n" + s)); };
    // the name of a target picks a script that the function writes itself, or a .cmake file in the build folder
    const std::string own = "function(lib n)\nadd_library(${n} ${ARGN})\nfile(GENERATE OUTPUT \"$<TARGET_FILE:${n}>.gen\" CONTENT \"execute_process(COMMAND ${CMAKE_CXX_COMPILER} -c ${n}.h)\")\nadd_custom_command(TARGET ${n} POST_BUILD COMMAND ${CMAKE_COMMAND} -P \"$<TARGET_FILE:${n}>.gen\")\nendfunction()\n",
        folder = "function(lib n)\nadd_library(${n} ${ARGN})\nadd_custom_command(TARGET ${n} POST_BUILD COMMAND ${CMAKE_COMMAND} -P ${CMAKE_BINARY_DIR}/deps/$<CONFIG>/${n}.cmake)\nendfunction()\n";
    for (auto& f : {own, folder})
        same(diff("CMakeLists.txt", f + "lib(a a.c)\n", f + "lib(a a.c)\nlib(b b.c)\n").findings.size(), 0u, "one more library with a script of its own");
    same(diff("CMakeLists.txt", folder + "lib(a a.c)\n", folder + "lib(a a.c)\nlib(../b b.c)\n").findings.size(), 1u, "a name that leads out of the folder");
    const std::string elsewhere = "function(lib n)\nadd_custom_command(TARGET ${n} POST_BUILD COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/${n}.cmake)\nendfunction()\n";
    same(diff("CMakeLists.txt", elsewhere + "lib(a)\n", elsewhere + "lib(b)\n").findings.size(), 1u, "a name that picks a script of the project");

    // places where files land
    same(cm("set(D share/x)\ninstall(FILES a DESTINATION ${D})\nset(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)\nset_target_properties(t PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${D}/bin)\nfile(WRITE ${D}/a.txt b)\nadd_custom_target(c COMMAND ${CMAKE_COMMAND} -E copy a.cmake ${D}/b.cmake)\n"), "", "ordinary folders for what is built");
    same(cm("set(CMAKE_FASTBUILD_ENV_OVERRIDES \"TMP=x\")\nset(CACHE{A} TYPE STRING HELP b VALUE c)\nset_target_properties(t PROPERTIES VS_GLOBAL_Keyword Win32Proj)\ncmake_pkg_config(IMPORT a PC_PATH ${CMAKE_SOURCE_DIR}/pc)\n"), "", "ordinary settings");
    same(cm("vcpkg_configure_make(SOURCE_PATH a OPTIONS --enable-static --with-cc=a \"CFLAGS=-O2\")\nvcpkg_extract_source_archive(S ARCHIVE a)\n"), "", "ordinary options for a package");

    same(cm("install(CODE \"execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink a \\$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/b)\")\nfind_file(F a.dll PATHS $ENV{X}/bin C:/x)\nadd_custom_target(d COMMAND ${CMAKE_COMMAND} -E copy ${F} b)\n"), "", "a link among installed files and a library that find_file knows");

    // MSBuild
    auto ms = [](const std::string& s) { return found(diff("a.csproj", "<Project/>", "<Project>" + s + "</Project>")); };
    same(ms("<PropertyGroup><P>out/</P></PropertyGroup><Target Name='T'><Copy SourceFiles='@(X)' DestinationFiles=\"@(X->'$(P)%(Filename)%(Extension)')\"/><Copy SourceFiles='a.dll' DestinationFolder='$(P)'/><WriteLinesToFile File='$(P)a.txt' Lines='b'/><Unzip SourceFiles='a.zip' DestinationFolder='$(P)'/></Target>"), "", "tasks that only copy");
    same(ms("<Import Project=\"$([MSBuild]::ValueOrDefault('$(P)', 'b.props'))\"/>"), "", "a property with a default as an import");
    same(diff("a.proj", "<Project/>", "<Project><Target Name='S'><MSBuild Projects='b.proj' Targets='T'/></Target></Project>").switched.size(), 0u, "a target of a project that is not here");

    // lock files
    auto lock = [](const std::string& s) { return "{\"version\": 1, \"dependencies\": {\"net8.0\": {" + s + "}}}"; };
    const std::string a = "\"a\": {\"type\": \"Direct\", \"resolved\": \"1.0\", \"contentHash\": \"x\"}", b = "\"b\": {\"type\": \"Transitive\", \"resolved\": \"1.0\", \"contentHash\": \"y\"}", b2 = "\"b\": {\"type\": \"Transitive\", \"resolved\": \"2.0\", \"contentHash\": \"z\"}";
    same(diff("packages.lock.json", lock(a), lock(a + ", " + b)).packages.size(), 1u, "a package that comes along");
    same(diff("packages.lock.json", lock(b), lock(b + ", " + a)).packages.size(), 0u, "one that a project names");
    same(diff("packages.lock.json", lock(b), lock(b2)).versions.size(), 1u, "another version of one that comes along");
    same(diff("packages.lock.json", lock(a), lock("\"a\": {\"type\": \"Direct\", \"resolved\": \"1.0\", \"contentHash\": \"w\"}")).versions.size(), 1u, "other content");
    same(diff("packages.lock.json", "", lock(a + ", " + b)).packages.size(), 0u, "a lock file that is new");
    check(!diff("packages.lock.json", lock(a), "{\"version\"").unread.empty(), "a lock file nobody can read");

    // Unreal and Xcode
    same(found(diff("Saved/UnrealBuildTool/BuildConfiguration.xml", "<Configuration/>", "<Configuration><BuildConfiguration><MaxParallelActions>8</MaxParallelActions></BuildConfiguration></Configuration>")), "", "a number for UnrealBuildTool");
    same(found(diff("a/B_UPL.xml", "<root/>", "<root><androidManifestUpdates><addPermission android:name='c'/></androidManifestUpdates><prebuildCopies><copyFile src='a.png' dst='b.png'/></prebuildCopies></root>")), "", "a plug-in without code for Gradle");
    same(pbx("D = {isa = XCBuildConfiguration; buildSettings = {DEPLOYMENT_LOCATION = \"$(X)\"; X = NO; BUILD_DIR = \"$(SRCROOT)/build\"; }; name = Debug; };"), "", "ordinary folders of Xcode");
}

// Everyday lines that look like what 0.16.0 reads for the first time
static void valuesByOtherWays() {
    auto cm = [](const std::string& s) { return found(diff("CMakeLists.txt", "project(x)\n", "project(x)\n" + s)); };
    auto ms = [](const std::string& s) { return found(diff("a.csproj", "<Project />", "<Project>" + s + "</Project>")); };
    same(cm("file(TO_CMAKE_PATH \"${CMAKE_TOOLCHAIN_FILE}\" CMAKE_TOOLCHAIN_FILE)\nget_filename_component(CMAKE_TOOLCHAIN_FILE ${CMAKE_TOOLCHAIN_FILE} ABSOLUTE)\nstring(REPLACE \"/W3\" \"/W4\" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\")\nstring(REPLACE \";\" \" \" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS}\")\n"), "", "values that stay what they were");
    same(cm("string(REGEX MATCH \"a|b\" D ${CMAKE_CURRENT_SOURCE_DIR})\nstring(REPLACE \"/\" \";\" E \"${D}\")\nadd_custom_target(b COMMAND ${CMAKE_COMMAND} -E copy a ${CMAKE_BINARY_DIR}/${D}/${E}/a)\n"), "", "a copy into a folder that string() cuts out");
    same(cm("set(OP copy)\nif(UNIX)\nset(OP create_symlink)\nendif()\nset(A a${X})\nexecute_process(COMMAND ${CMAKE_COMMAND} -E ${OP} ${A} b WORKING_DIRECTORY ${D})\n"), "", "a link with its name in a variable");
    same(cm("foreach(f FooConfig.cmake foo.h)\nconfigure_file(cmake/${f}.in ${CMAKE_BINARY_DIR}/${f})\nendforeach()\nset(N foo.h)\nconfigure_file(a.txt ${CMAKE_BINARY_DIR}/${N})\n"), "", "files that are filled in under a name in a variable");
    same(cm("function(put d)\nfile(COPY a DESTINATION ${d})\nendfunction()\nput(${CMAKE_BINARY_DIR}/a)\ninstall(FILES a DESTINATION lib RENAME b)\nset_target_properties(a PROPERTIES SUFFIX .so OUTPUT_NAME ${N})\nexport(TARGETS a FILE ${CMAKE_BINARY_DIR}/a.cmake)\n"), "", "ordinary folders and names");
    same(ms("<PropertyGroup><D>bin</D><OutDir>$(D)</OutDir><Q>$([System.IO.Path]::Combine('a', 'b'))</Q></PropertyGroup><ItemGroup><LinkerArg Include=\"-lm\" /><IlcArg Include=\"--stacktracedata\" /><RuntimeHostConfigurationOption Include=\"System.GC.Server\" Value=\"true\" /><X Include=\"a\" /></ItemGroup><Target Name=\"a\"><Copy SourceFiles=\"a\" DestinationFiles=\"@(X)\" /><Csc Sources=\"a.cs\" OutputAssembly=\"$(D)/a.dll\" /></Target>"), "", "ordinary folders and options of MSBuild");
}

// What 0.15.0 reads for the first time, and its everyday neighbours
static void packagesAndPlaces() {
    auto cm = [](const std::string& s) { return found(diff("CMakeLists.txt", "project(x)\n", "project(x)\n" + s)); };
    same(cm("set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS \"WriteRegStr HKLM a b\")\nset(CPACK_RPM_SPEC_MORE_DEFINE \"%define _build_id_links none\")\nset(CPACK_WIX_EXTENSIONS WixUtilExtension)\nset(CPACK_INSTALL_CMAKE_PROJECTS \"${CMAKE_BINARY_DIR};a;ALL;/\")\nset(CPACK_PACKAGE_NAME ${PROJECT_NAME})\n"), "", "settings of a package that start nothing");
    same(cm("set(CMAKE_INSTALL_PREFIX ${CMAKE_BINARY_DIR}/out)\nset(CMAKE_INSTALL_BINDIR bin)\nset(D lib)\nset(CMAKE_INSTALL_LIBDIR ${D})\n"), "", "ordinary folders for the installation");
    same(cm("set_target_properties(a PROPERTIES PREFIX \"\" OUTPUT_NAME b)\nset_target_properties(a PROPERTIES OUTPUT_NAME plugins/b)\n"), "", "ordinary names of a product");
    same(cm("file(REMOVE_RECURSE ${CMAKE_BINARY_DIR}/a)\nset(CMAKE_OSX_SYSROOT macosx)\ninstall(FILES a DESTINATION /etc/a)\n"), "", "files that stay where they belong");
    same(cm("add_custom_target(a COMMAND ${CMAKE_COMMAND} -E copy a_1.0~rc1.deb b)\nstring(REGEX REPLACE \"^(a|b);$\" \"x\" F \"${G}\")\nadd_custom_target(b COMMAND ${CMAKE_COMMAND} -E copy ${F} b)\n"), "", "a copy with a ~ in the name, or with a pattern behind the name");
    same(cm("string(REGEX REPLACE \"a\" \"x && run\" F \"${G}\")\nadd_custom_target(b COMMAND ${CMAKE_COMMAND} -E copy ${F} b)\n"), "3 add_custom_target | ${CMAKE_COMMAND} -E copy ${F} b\n", "a copy with a command that string() puts in");
    same(cm("execute_process(COMMAND a OUTPUT_FILE ${CMAKE_BINARY_DIR}/log.txt)\n"), "2 execute_process | a\n", "the output of a command in a file");
    same(cm("cmake_language(CALL message STATUS a)\n"), "", "a call of a command that starts nothing");
    same(found(diff("CMakePresets.json", "{}", "{\"version\": 6, \"buildPresets\": [{\"nativeToolOptions\": [\"-I\"], \"name\": \"a\"}, {\"nativeToolOptions\": [\"all\"], \"name\": \"b\"}]}")).find("all") == std::string::npos, true, "the options of one preset behind those of another");
    same(proj("<Project><PropertyGroup><OutDir>$(SolutionDir)bin\\</OutDir><AssemblyName>$(MSBuildProjectName)</AssemblyName><DocumentationFile>$(OutDir)a.xml</DocumentationFile></PropertyGroup></Project>"), "", "ordinary folders and names of a product");
    same(proj("<Project><ItemGroup><None Include=\"..\\a.txt\" Link=\"data\\a.txt\" CopyToOutputDirectory=\"Always\" /><Compile Include=\"..\\a.cs\" Link=\"..\\a.cs\" /></ItemGroup></Project>"), "", "ordinary links to files");
    same(proj("<Project><Target Name=\"Mine\"><Delete Files=\"$(OutDir)a\" /><RemoveDir Directories=\"obj\" /></Target></Project>"), "", "files of the build that are deleted");
}

// What looks like one of the hiding places and is not
static void harmless() {
    const struct {
        const char *what, *path, *before, *after;
    } all[] = {
        {"strip only", "CMakeLists.txt", "", "string(STRIP \"${CMAKE_CXX_COMPILER_LAUNCHER}\" CMAKE_CXX_COMPILER_LAUNCHER)"},
        {"remove item", "CMakeLists.txt", "", "list(REMOVE_ITEM CMAKE_MODULE_PATH /tmp/x)"},
        {"filter", "CMakeLists.txt", "", "list(FILTER CMAKE_PREFIX_PATH EXCLUDE REGEX \"^/tmp\")"},
        {"transform pattern", "CMakeLists.txt", "", "list(TRANSFORM CMAKE_MODULE_PATH REPLACE \"/tmp/x$\" \"\")"},
        {"native path", "CMakeLists.txt", "", "file(TO_CMAKE_PATH \"$ENV{CMAKE_PREFIX_PATH}\" CMAKE_PREFIX_PATH)"},
        {"flag replace", "CMakeLists.txt", "", "string(REPLACE \"/W3\" \"/W4\" CMAKE_CXX_FLAGS \"${CMAKE_CXX_FLAGS}\")\nstring(REGEX REPLACE \"-O[0-3]|-g\" \"\" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\")\nstring(REGEX REPLACE \"(^| )-Werror( |$)\" \" \" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\")"},
        {"flag regex shell like", "CMakeLists.txt", "", "string(REGEX REPLACE \"a;b && c\" \" \" CMAKE_C_FLAGS \"${CMAKE_C_FLAGS}\")"},
        {"generated file with config", "CMakeLists.txt", "", "file(GENERATE OUTPUT \"${CMAKE_BINARY_DIR}/$<CONFIG>/x.txt\" CONTENT x)"},
        {"generated target file dir", "CMakeLists.txt", "", "file(GENERATE OUTPUT \"$<TARGET_FILE_DIR:a>/x.txt\" INPUT a.txt)"},
        {"copy function", "CMakeLists.txt", "", "function(put d)\n  file(COPY a DESTINATION ${d}/share)\nendfunction()\nput(${CMAKE_BINARY_DIR})"},
        {"rpm macros usual", "CMakeLists.txt", "", "set(CPACK_RPM_SPEC_MORE_DEFINE \"%define _build_id_links none\\n%define __jar_repack 0\\n%global __requires_exclude ^x$\\n%define __spec_install_post /bin/true\")"},
        {"cuda version", "CMakeLists.txt", "", "set(CMAKE_GENERATOR_TOOLSET \"v143,cuda=11.8,host=x64\")"},
        {"sdk from microsoft", "CMakeLists.txt", "", "set(CMAKE_DOTNET_SDK \"Microsoft.NET.Sdk\")"},
        {"vcpkg manifest dir", "CMakeLists.txt", "", "set(VCPKG_MANIFEST_DIR ${CMAKE_SOURCE_DIR}/deps)"},
        {"vcpkg flags", "CMakeLists.txt", "", "set(VCPKG_CXX_FLAGS \"/utf-8 /permissive-\")"},
        {"replace in readme", "ports/a/portfile.cmake", "set(X 1)", "vcpkg_replace_string(\"${SOURCE}/src/a.h\" \"a\" \"b\")"},
        {"ms combine", "a.csproj", "<Project></Project>", "<Project><PropertyGroup><OutDir>$([System.IO.Path]::Combine('$(MSBuildProjectDirectory)','bin','$(Configuration)'))</OutDir><B>$([System.String]::Format('{0}.{1}','1','2'))</B></PropertyGroup></Project>"},
        {"ms additional options", "a.vcxproj", "<Project></Project>", "<Project><ItemDefinitionGroup><ClCompile><AdditionalOptions>/bigobj /utf-8 /Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions></ClCompile><Link><AdditionalOptions>/ignore:4099 -Brepro %(AdditionalOptions)</AdditionalOptions></Link></ItemDefinitionGroup></Project>"},
        {"ms sysroot in repo", "a.csproj", "<Project></Project>", "<Project><PropertyGroup><SysRoot>$(CustomRoot)</SysRoot></PropertyGroup></Project>"},
        {"nuget org", "nuget.config", "<configuration></configuration>", "<configuration><packageSources><clear /><add key=\"nuget.org\" value=\"https://api.nuget.org/v3/index.json\" protocolVersion=\"3\" /></packageSources></configuration>"},
        {"preset usual", "CMakePresets.json", "{\"version\":3,\"configurePresets\":[{\"name\":\"a\"}]}", "{\"version\":3,\"configurePresets\":[{\"name\":\"a\",\"binaryDir\":\"${sourceDir}/out/${presetName}\",\"installDir\":\"$env{OUT}/install\",\"toolset\":{\"value\":\"v143,host=x64\",\"strategy\":\"external\"},\"environment\":{\"OUT\":\"${sourceDir}/out\",\"FLAGS\":\"-O2\"},\"cacheVariables\":{\"CMAKE_CXX_FLAGS\":\"$env{FLAGS} -Wall\"}}],\"buildPresets\":[{\"name\":\"b\",\"nativeToolOptions\":[\"/m\",\"-j8\"]}]}"},
        {"swift usual", "Package.swift", "import PackageDescription\nlet package = Package(name: \"a\")", "import PackageDescription\nimport Foundation\nlet root = URL(fileURLWithPath: #filePath).deletingLastPathComponent()\nlet v = try? String(contentsOf: root.appendingPathComponent(\"VERSION\"), encoding: .utf8)\nlet on = ProcessInfo.processInfo.environment[\"X\"] != nil\nlet flags: [SwiftSetting] = on ? [.unsafeFlags([\"-Ounchecked\"])] : []\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", path: \"Sources/open\", swiftSettings: flags, linkerSettings: [.linkedLibrary(\"socket\")])])\nfor t in package.targets { t.swiftSettings = (t.swiftSettings ?? []) + [.enableUpcomingFeature(\"x\")] }"},
    };
    for (auto& t : all) same(found(diff(t.path, t.before, t.after)), "", t.what);
    // these made the program read what is not there
    same(cmake("string(REGEX)\n"), "", "string(REGEX) with nothing behind it");
    same(found(diff("Directory.Build.rsp", "-m\n", "-m\n-p:MSBuildProjectExtensionsPath=\n")), "", "option without a value");
}

// Tasks of editors, older projects, BuildGraph, breakpoints and what ends a line
void otherEnvironments() {
    auto texts = [](const std::string& path, const std::string& s) {
        std::string all;
        const Extracted e = extract(path, s);
        for (auto& c : e.commands) all += std::to_string(c.line) + " " + c.kind + ": " + c.text + (c.condition.empty() ? "" : " [" + c.condition + "]") + (c.folder.empty() ? "" : " in " + c.folder) + "|";
        return all + e.error + (e.other ? "other" : "");
    };
    same(texts("a/.vscode/tasks.json", "{\n // x\n \"tasks\": [\n  {\"label\": \"a\", \"command\": \"make\", \"args\": [\"-j\", \"a b\"],\n   \"options\": {\"cwd\": \"sub\"}, \"windows\": {\"command\": \"nmake\"},},\n ],\n}"),
        "4 task: make -j \"a b\"\nWindows: nmake -j \"a b\" in sub|", "task with another command for Windows");
    same(texts("a/.vscode/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"a\", \"problemMatcher\": \"$gcc\", \"presentation\": {\"reveal\": \"always\"}, \"runOptions\": {\"runOn\": \"default\"}}]}"), "1 task: a|", "task without anything special");
    same(texts("tasks.json", "{\"tasks\": [{\"command\": \"a\"}]}"), "", "a file of that name elsewhere is not one of VS Code");
    same(texts(".vscode/settings.json", "{\"editor.tabSize\": 4, \"cmake.sourceDirectory\": \"x\", \"cmake.configureSettings\": {\"BUILD_TESTING\": \"ON\"}}"), "", "settings that start nothing");
    same(texts(".vscode/settings.json", "{\"editor.tabSize\": 4}"), "other", "settings without CMake");
    same(texts(".vscode/settings.json", R"({"cmake.cmakePath": "cmake", "cmake.sourceDirectory": "${workspaceFolder}/src", "cmake.configureArgs": ["-DBUILD_TESTING=ON"], "cmake.buildDirectory": "${workspaceFolder}/build",
        "terminal.integrated.profiles.windows": {"PowerShell": {"source": "PowerShell"}, "x": {"path": "C:\\Program Files\\Git\\bin\\bash.exe", "args": ["--login", "-i"]}}, "terminal.integrated.defaultProfile.linux": "bash",
        "terminal.integrated.env.linux": {"FOO": "1"}, "C_Cpp.default.compilerPath": "/usr/bin/g++", "makefile.makePath": "make"})"), "", "settings of an ordinary project");
    same(texts(".vscode/c_cpp_properties.json", R"({"configurations": [{"name": "Win32", "compilerPath": "C:\\Program Files\\x\\cl.exe", "includePath": ["${workspaceFolder}/**"]}, {"compilerPath": "gcc"}], "version": 4})"), "", "compiler of the system");
    same(texts(".vscode/launch.json", R"({"configurations": [{"name": "a", "type": "cppdbg", "program": "${workspaceFolder}/a", "miDebuggerPath": "/usr/bin/gdb", "preLaunchTask": "b",
        "setupCommands": [{"description": "x", "text": "-enable-pretty-printing", "ignoreFailures": true}, {"text": "-gdb-set disassembly-flavor intel"}]}]})"), "", "debugger of the system");
    same(texts(".vscode/tasks.json", "{\"tasks\": [\n{\"type\": \"cmake\", \"label\": \"a\", \"command\": \"build\", \"targets\": [\"all\"], \"group\": \"build\", \"detail\": \"x\"},\n{\"type\": \"cppbuild\", \"label\": \"b\", \"command\": \"/usr/bin/g++\", \"args\": [\"-g\"], \"isBackground\": false},\n{\"type\": \"npm\", \"script\": \"b\", \"path\": \"c\"}]}"),
        "2 task: cmake build all|3 task: /usr/bin/g++ -g|4 task: npm b in c|", "tasks of three kinds");
    same(texts("cmake-variants.yaml", "buildType:\n  default: debug\n  description: The build type\n  choices:\n    debug:\n      short: Debug\n      long: 'Not # optimized'\n      buildType: Debug\n    lto:\n      short: LTO\n      linkage: static\n      settings:\n        A: 1\n        CMAKE_CXX_FLAGS: \"-O2 -fplugin=x\"   # why not\n      env: {B: c, PATH: d}\n"),
        "14 compiler option: -fplugin=x|15 environment of a variant, PATH: d|", "variants of CMake");
    same(texts("cmake-variants.yaml", "a:\n- b\n- c: d\n  e: [f, {g: h}]\ni: |\n  j\n   k\n\n  l\nm: n\n  o\n"), "", "YAML with lists and texts");
    same(texts("cmake-variants.yaml", "a:\n  b: c\n d: e\n"), "a line that is not where it should be", "YAML with a line out of place");
    same(texts("cmake-variants.yaml", "a: {b: c\n"), "a bracket that is never closed", "YAML with an open bracket");
    same(texts("a.cbp", "<CodeBlocks_project_file><Project><Option title='a'/><MakeCommands><Build command='$make -f $makefile $target'/></MakeCommands><Compiler><Add option='-Wall'/></Compiler><Unit filename='a.c'><Option compilerVar='CC'/></Unit></Project></CodeBlocks_project_file>"), "", "ordinary project of Code::Blocks");
    same(texts("a.project", "<CodeLite_Project Name='a'>\n<Configuration><Compiler Options='-g;-O0'/><PreBuild>\n<Command Enabled='yes'>a</Command>\n<Command Enabled='no'>b</Command></PreBuild><CustomBuild Enabled='no'>\n<BuildCommand>c</BuildCommand><CleanCommand/></CustomBuild></Configuration></CodeLite_Project>"),
        "3 Command: a|4 Command: b [switched off]|5 BuildCommand: c [switched off]|", "project of CodeLite");
    same(texts("a/makefile.targets", "post-build: ; x\n") + texts("a/makefile.targets", " <Project><Target Name='a'><Exec Command='x'/></Target></Project>"), "other1 Exec: x|", "makefile of Eclipse with a name that MSBuild has");
    same(texts("b/cmake_install.cmake", "file(WRITE \"/home/a/b/install_local_manifest.txt\" \"${CMAKE_INSTALL_MANIFEST_CONTENT}\")\nfile(WRITE \"/home/a/b/x\" \"${CMAKE_INSTALL_MANIFEST_CONTENT}\")"), "2 file(WRITE): ${CMAKE_INSTALL_MANIFEST_CONTENT} /home/a/b/x|", "build folder that somebody checked in");
    same(texts(".project", "<projectDescription><name>a</name><buildSpec><buildCommand><name>org.eclipse.jdt.core.javabuilder</name><arguments/></buildCommand></buildSpec></projectDescription>"), "", "ordinary project of Eclipse");
    same(texts(".cproject", "<cproject><configuration artifactName='${ProjName}' preannouncebuildStep='Making it'/><tool commandLinePattern='${COMMAND} ${cross_toolchain_flags} ${FLAGS} -c ${OUTPUT_FLAG} ${OUTPUT_PREFIX}${OUTPUT} ${INPUTS}'><option valueType='includePath'><listOptionValue value='&quot;${workspace_loc:/a}&quot;'/></option></tool></cproject>"), "", "ordinary tools of Eclipse");
    same(texts("a.emProject", "<!DOCTYPE CrossStudio_Project_File>\n<solution Name='a'><project Name='a'>\n<configuration Name='Release' post_build_command='x' debug_start_command='y' linker_additional_options='-lm'/></project></solution>"), "3 post_build_command: x|", "project of Embedded Studio");
    same(texts("nbproject/configurations.xml", "<configurationDescriptor>\n<makeCustomizationPreStepEnabled>false</makeCustomizationPreStepEnabled>\n<makeCustomizationPreStep>a</makeCustomizationPreStep></configurationDescriptor>"), "3 makeCustomizationPreStep: a [switched off]|", "project of MPLAB X");
    same(texts("a.xcodeproj/project.xcworkspace/xcshareddata/WorkspaceSettings.xcsettings", "<?xml version=\"1.0\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist><dict><key>BuildSystemType</key><string>Latest</string><key>CustomBuildProductsPath</key><string>Build/Products</string></dict></plist>"), "", "settings of an ordinary workspace");
    same(texts("a.vcxproj", "<Project>\n<PropertyGroup><PlatformToolset>v143</PlatformToolset><QtMsBuild Condition='x'>$(MSBuildProjectDirectory)\\QtMsBuild</QtMsBuild></PropertyGroup></Project>"), "", "ordinary project for C++");
    same(texts("MSBuild.rsp", "-p:PreBuildEvent=\"a;b\"\n\"-p:PreBuildEvent=c;OutDir=d\""), "1 PreBuildEvent: a;b|2 PreBuildEvent: c|", "properties with quotes in a response file");
    same(texts("a.vcproj", "<VisualStudioProject>\n<Tool Name='VCPreBuildEventTool' CommandLine='a' ExcludedFromBuild='true'/>\n<Tool Name='VCCLCompilerTool' AdditionalOptions='/bigobj'/></VisualStudioProject>"), "2 VCPreBuildEventTool: a [switched off]|", "older project of Visual Studio");
    same(texts("a.vdproj", "\"x\"\n{\n\"PostBuildEvent\" = \"8:a \\\"b\\\\c\\\"\"\n}\n"), "3 PostBuildEvent: a \"b\\c\"|", "setup project");
    same(texts(".cproject", "<cproject>\n<configuration postbuildStep='a'/><tool command=''/><target><buildCommand>make</buildCommand><buildArguments/><buildTarget>all</buildTarget></target></cproject>"), "2 postbuildStep: a|2 buildCommand: make all|", "project of Eclipse");
    same(texts("a.uvprojx", "<Project><BeforeMake><RunUserProg1>0</RunUserProg1><RunUserProg2>1</RunUserProg2><UserProg1Name/><UserProg2Name>b</UserProg2Name></BeforeMake></Project>"), "1 BeforeMake: b|", "project of Keil");
    same(texts("Build/a.xml", "<BuildGraph>\n<Do If=\"'$(X)' == 'y'\"><Spawn Exe='a' Arguments='b' If='c' WorkingDir='d'/></Do><Copy From='a' To='b'/></BuildGraph>"), "2 BuildGraph Spawn: a b ['$(X)' == 'y' and c] in d|", "script of BuildGraph");
    same(texts("build/pom.xml", "<project/>"), "other", "other XML in a folder build");
    same(texts("build/a.xml", "<!DOCTYPE a SYSTEM 'a.dtd'><a>&b;<c></a>"), "other", "XML in a folder build that does not parse");
    check(fileType("a/user_upload.xml") == FileType::none, "a file for an upload has nothing to do with Unreal");
    same(texts("a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointContent shouldBeEnabled='No'><ActionContent consoleCommand='po $arg1'/><ActionContent consoleCommand='expr (int)system(\"a\")'/></BreakpointContent></Bucket>"),
        "1 debugger command of a breakpoint: expr (int)system(\"a\") [switched off]|", "breakpoints");
    // a carriage return alone
    same(extract("a.sln", "# x\rProject(\"{1}\") = \"a\", \"../a.csproj\", \"{2}\"\r\n").links.size(), size_t{1}, "carriage return in a solution");
    same(texts("MSBuild.rsp", "# x\r-nologo a.proj\r\n-logger:b.dll"), "2 project that MSBuild builds: a.proj|3 MSBuild logger: b.dll|", "carriage return in a response file");
    same(texts("global.json", "{// x\r\"msbuild-sdks\": {\"a\": \"1\"}\n}"), "1 SDK package: a/1|", "carriage return in global.json");
    check(!extract("global.json", "{'msbuild-sdks': {}}").error.empty(), "global.json with single quotes is not taken for something else");
}
// What everybody has in such files, and one line more in each of them
static void usualSettings() {
    auto texts = [](const std::string& path, const std::string& text) { const Report r = diff(path, "", text); return r.unread.empty() ? found(r) : r.unread[0].why; };
    const std::string launch = R"({"version": "0.2.0", "configurations": [{"name": "a", "type": "cppdbg", "request": "launch", "program": "${command:cmake.launchTargetPath}", "MIMode": "gdb", "miDebuggerPath": "gdb", "env": {"PATH": "x"},
        "setupCommands": [{"text": "-enable-pretty-printing", "ignoreFailures": true}, {"text": "-gdb-set disassembly-flavor intel"}, {"text": "thread apply all bt"}]},
        {"type": "cortex-debug", "configFiles": ["interface/stlink.cfg", "target/stm32f4x.cfg"], "serverArgs": ["-s", "a"]}, {"type": "go", "buildFlags": "-tags=a -race", "mode": "debug"}], "inputs": [{"id": "a", "type": "promptString"}]})";
    same(texts(".vscode/launch.json", launch), "", "usual settings of a debugger");
    same(texts(".vs/launch.vs.json", R"({"version": "0.2.1", "defaults": {}, "configurations": [{"type": "default", "project": "CMakeLists.txt", "projectTarget": "a.exe", "name": "a.exe"}]})"), "", "what Visual Studio writes into launch.vs.json");
    same(texts(".vs/launch.vs.json", "{\"configurations\": [{\"type\": \"cppgdb\",\n\"preDebugCommand\": \"a\"}]}"), "2 command in front of the debugger | a\n", "command in front of a debugger");
    same(texts(".vscode/launch.json", "{\"configurations\": [{\"type\": \"cppdbg\", \"pipeTransport\": {\n\"pipeProgram\": \"ssh\", \"pipeArgs\": [\"-T\", \"a b\"], \"debuggerPath\": \"/usr/bin/gdb\"}}]}"), "2 connection of the debugger | ssh -T \"a b\"\n", "connection with its arguments");
    same(texts(".cproject", "<cproject><option superClass='a.targetboard' value='10 || Debug || true || Executable || arm-none-eabi- || 0'/><option value='-Wall -DX=&quot;a&quot;'/><option value='&quot;${workspace_loc:/${ProjName}/inc}&quot;'/>"
        "<runAction command='gcc' arguments='-E -P -v -dD ${plugin_state_location}/specs.c' useDefault='true'/><runAction command='${COMMAND}' arguments=''/>"
        "<runAction command='sh' arguments=\"-c 'gcc -E -P -v -dD &quot;${plugin_state_location}/${specs_file}&quot;'\"/></cproject>"), "", "usual options of Eclipse");
    same(texts("a/.settings/language.settings.xml", "<?xml version='1.0' encoding='UTF-8' standalone='no'?><project><configuration id='a' name='Debug'><extension point='org.eclipse.cdt.core.LanguageSettingsProvider'>"
        "<provider class='org.eclipse.cdt.managedbuilder.language.settings.providers.GCCBuiltinSpecsDetector' console='false' env-hash='1' id='b' parameter='${COMMAND} ${FLAGS} -E -P -v -dD &quot;${INPUTS}&quot;' prefer-non-shared='true'/>"
        "<provider class='org.eclipse.cdt.managedbuilder.language.settings.providers.GCCBuildCommandParser' parameter='(gcc)|([gc]\\+\\+)|(clang)'/></extension></configuration></project>"), "", "how Eclipse asks a compiler for its folders");
    same(texts(".settings/org.eclipse.cdt.core.prefs", "eclipse.preferences.version=1\n# a\nenvironment/project/1/CPATH_X/delimiter=\\:\nenvironment/project/1/PATH/operation=append\nenvironment/project/1/PATH/value=C\\:\\\\a\n"), "5 environment of the build, PATH | C:\\a\n", "environment of a project");
    same(texts("a.cbp", "<CodeBlocks_project_file><Project><Option makefile='a.mk'/><Option makefile_is_custom='0'/><MakeCommands><Build command='$make -f $makefile $target'/><CompileFile command='$make -f $makefile $file'/><Clean command='$make -f $makefile clean$target'/>"
        "<AskRebuildNeeded command='$make -q -f $makefile $target'/><SilentBuild command='$make -s -f $makefile $target'/></MakeCommands></Project></CodeBlocks_project_file>"), "", "how Code::Blocks calls make");
    check(extract("a.mac", "maxima: 1$\n").other && extract("a.mac", std::string("a\0b", 3)).other, "a .mac file of another program");
    check(extract("a.workspace", "ACTIVE_WINDOW = 1\n").other, "a .workspace of another program");
    same(texts("a.mac", "/* __system1(\"a\") */\nf()\n{\n  __message \"__system1(x)\";\n  __system2(\"a b\", // c\n    x);\n}\n"), "5 macro for the debugger of IAR | __system2(\"a b\", x)\n", "macro of IAR");
    same(texts("nbproject/configurations.xml", "<configurationDescriptor><property key='a' value='-mcpu=a'/><property key='b' value='a;b'/><commandLine>-Wall -DA=1</commandLine></configurationDescriptor>"), "", "usual options of MPLAB X");
    same(texts(".vscode/settings.json", R"({"cmake.debugConfig": {"stopAtEntry": true, "MIMode": "gdb"}, "clangd.path": "/usr/bin/clangd", "clangd.arguments": ["--query-driver=/usr/bin/arm-none-eabi-gcc", "-j=4"], "python.defaultInterpreterPath": "python3", "rust-analyzer.check.command": "clippy"})"), "", "usual settings of extensions");
    // names that name each other, which kept 0.19.0 busy for ever
    same(texts("Package.swift", "let a = a + b + [\"x\"]\nlet b = a + a + b\nlet package = Package(name: \"a\", targets: [.target(name: \"a\", plugins: a + b)])"), "1 Swift package plug-in | x\n", "plug-ins in names that name each other");
    // CMake
    same(texts("CMakeLists.txt", "find_program(GNUPLOT_EXECUTABLE gnuplot)\nset(COMMON -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_BUILD_TYPE=Release)\nmy_function(a -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE} -DB=1)\nset(PYTHON3 a)\nset(NINJA b)"), "", "the own compiler passed on");
    same(texts("CMakeLists.txt", "my_function(a\n  -DCMAKE_TOOLCHAIN_FILE=b.cmake)"), "2 my_function() setting CMAKE_TOOLCHAIN_FILE | -DCMAKE_TOOLCHAIN_FILE=b.cmake\n", "toolchain handed to a function");
}

static void settingsOfExtensions() {
    auto texts = [](const std::string& path, const std::string& s) {
        std::string all;
        const Extracted e = extract(path, s);
        for (auto& c : e.commands) all += std::to_string(c.line) + " " + c.kind + ": " + c.text + (c.condition.empty() ? "" : " [" + c.condition + "]") + (c.folder.empty() ? "" : " in " + c.folder) + "|";
        return all + e.error + (e.other ? "other" : "");
    };
    same(texts(".vscode/settings.json", R"x({"editor.formatOnSave": true, "editor.defaultFormatter": "esbenp.prettier-vscode", "files.associations": {"*.h": "cpp"}, "python.analysis.extraPaths": ["./src"], "python.analysis.stubPath": "./typings", "python.testing.pytestArgs": ["tests"], "typescript.tsdk": "node_modules/typescript/lib", "cmake.buildDirectory": "${workspaceFolder}/build", "rust-analyzer.check.command": "clippy", "rust-analyzer.cargo.features": ["a"], "rust-analyzer.check.extraArgs": ["--all-features"], "go.lintTool": "golangci-lint", "go.lintFlags": ["--fast"], "go.testFlags": ["-v", "-race"], "go.buildTags": "x", "go.testEnvVars": {"A": "b"}, "clangd.arguments": ["--compile-commands-dir=build", "--header-insertion=never"], "clangd.fallbackFlags": ["-std=c++20", "-I${workspaceFolder}/include"], "C_Cpp.default.compilerPath": "/usr/bin/gcc", "C_Cpp.default.includePath": ["./a"], "cSpell.words": ["a b"], "cSpell.customDictionaries": {"x": {"path": "./dict.txt"}}, "eslint.workingDirectories": ["./a"], "prettier.configPath": "./.prettierrc", "java.project.sourcePaths": ["src"], "java.configuration.updateBuildConfiguration": "interactive", "java.format.settings.url": "./x.xml", "java.compile.nullAnalysis.mode": "automatic", "cortex-debug.variableUseNaturalFormat": true, "swift.sourcekit-lsp.supported-languages": ["c"], "makefile.extensionOutputFolder": "./.vscode", "dotnet.defaultSolution": "a.sln", "omnisharp.enableRoslynAnalyzers": true, "git.ignoreLimitWarning": true, "workbench.colorCustomizations": {"titleBar.activeBackground": "#fff"}, "terminal.integrated.defaultProfile.linux": "bash", "black-formatter.args": ["--line-length", "100"], "mypy-type-checker.args": ["--config-file=mypy.ini"], "pylint.args": ["--rcfile=.pylintrc"], "flake8.args": ["--config=.flake8"], "sonarlint.connectedMode.project": {"projectKey": "a", "connectionId": "b"}, "commentTranslate.hover.enabled": false, "psi-header.templates": [{"language": "*", "template": ["a b"]}], "markdownlint.config": {"MD013": false}, "material-icon-theme.files.associations": {"a": "b"}, "todo-tree.general.tags": ["TODO"], "github.copilot.enable": {"*": true}, "chat.tools.terminal.autoApprove": {"npm test": true}, "lldb.showDisassembly": "never", "lldb.launch.sourceLanguages": ["cpp"], "Lua.workspace.library": ["./lib"], "Lua.runtime.version": "Lua 5.4", "Lua.runtime.path": ["?.lua", "./src/?.lua"], "stylelint.configFile": "./a.json", "jest.jestCommandLine": "npm test --", "jest.rootPath": "web", "deno.importMap": "./import_map.json", "latex-workshop.latex.outDir": "./out", "restructuredtext.confPath": "${workspaceFolder}/docs", "esbonio.sphinx.confDir": "", "yaml.schemas": {"./s.json": "*.yml"}})x"), "", "settings of extensions that start nothing");
    same(texts(".vscode/settings.json", R"({"a.b": {"toolPath": "/usr/bin/a"}, "c.commands": [{"command": "workbench.action.reload"}]})"), "other", "a program of the system and a command of the editor");
    same(texts(".vscode/settings.json", R"({"go.buildFlags": ["-toolexec", "./x"]})"), "1 setting go.buildFlags: -toolexec ./x|", "options of one setting are one line");
    check(!goStarts("-ldflags=\"-s -w\" -o bin/a -tags x") && goStarts("-ldflags=\"-s -extld=a\"") && goStarts("-o .git/hooks/pre-commit"), "options for go");
    check(!ownScript("interface/stlink.cfg") && ownScript("target/../../x.cfg") && ownScript("x.cfg"), "scripts for OpenOCD");
    same(texts(".vscode/launch.json", R"({"configurations": [{"type": "cppdbg", "miDebuggerServerAddress": "localhost:1234", "setupCommands": [{"text": "set logging file gdb.log"}, {"text": "set print pretty on"}]}]})"), "", "a debugger that starts nothing else");
}

static void codeWithoutProject() {
    // the encoding of the first line counts for some programs, and in these the text could be another one
    for (std::string text : {"<?xml version=\"1.0\" encoding=\"UTF-7\"?><configuration/>", "<?xml version='1.0' encoding='shift_jis'?><configuration><!-- \x81--><a/></configuration>", "<?xml version=\"1.0\" encoding=\"gb2312\"?><configuration a=\"\x81\"/>", "<?xml version=\"1.0\" encoding=\"iso-2022-jp\"?><configuration/>"})
        check(!extract("nuget.config", text).error.empty(), "an encoding that says something else: " + printable(text));
    for (std::string text : {"<?xml version=\"1.0\" encoding=\"shift_jis\"?><configuration a=\"\x83\x5D\xB1\"/>", "<?xml version=\"1.0\" encoding=\"gb2312\"?><configuration a=\"\xC4\xE3\"/>", "<?xml version=\"1.0\" encoding=\"Windows-1252\"?><configuration a=\"\xE9\"/>", "<?xml version=\"1.0\" encoding=\"euc-jp\"?><configuration a=\"\x8F\xB0\xA1\"/>", "<?xml version=\"1.0\" encoding=\"utf-8\"?><configuration/>"})
        same(extract("nuget.config", text).error, std::string(), "an encoding that is fine: " + printable(text));
    // MSBuild does not look at it
    same(extract("a.csproj", "<?xml version=\"1.0\" encoding=\"gb2312\"?><Project a=\"\xE4\xBD\xA0\"/>").error, std::string(), "the encoding of a project");
    check(!extract("vcpkg.json", "").notScript && !extract("vcpkg.json", " \n").notScript, "an empty vcpkg.json");
    check(projectInCode("a.cs", "#!/usr/bin/env dotnet\n#:package A@1\nx();") && !projectInCode("a.cs", "using A;\n#:package A@1\n") && !projectInCode("a.fs", "#:package A@1\n") && !projectInCode("a.cs", "#nullable enable\nclass A {}\n"), "C# that is built without a project");
    const Extracted e = extract("a.cs", "// a\r\n/* b\r\n*/\r\n#:property X=a & \"b\"\r\n#:package A@1.0\r\n\r\n#:property PreBuildEvent=$(X)\r\nx();\r\n#:property PostBuildEvent=c\r\n");
    check(!e.commands.empty() && std::all_of(e.commands.begin(), e.commands.end(), [](const Command& c) { return c.line == 7; }) && e.commands[0].text == "$(X)", "its build event");
    check(e.packages.size() == 1 && e.packages[0].name == "A" && e.packages[0].version == "1.0" && e.packages[0].line == 5, "its package");
    const auto* x = e.vars.find("X");
    check(x && x->size() == 1 && (*x)[0].text == "a & \"b\"", "its property");
}

// Found by damaging texts at random, 0.22.0 did not come to an end here before it was finished
void brokenLinkerOption() {
    check(loadingOptions("-Xlinkerx --plugin=x", true).size() == 1, "a word that only starts like -Xlinker");
    check(loadingOptions("-Xlinker", true).empty(), "-Xlinker with nothing behind it");
}

// Paths, words and values that are written another way in 0.23.0
static void spelledAnotherWay() {
    same(straight("a/./b//c/../d/"), "a/b/d", "a path the short way");
    same(straight("../a/..\\b"), "../b", "a path that leads up first");
    same(straight("/a/../../b"), "/../b", "a path from the top");
    same(straight("${X}/../a"), "${X}/../a", "nobody knows what is above a variable");
    same(cmake("set(how COPY)\nfile(${how} a DESTINATION ${CMAKE_SOURCE_DIR}/.git/hooks)\n"), "2 file(COPY) | a ${CMAKE_SOURCE_DIR}/.git/hooks\n", "the word behind file( in a variable");
    same(cmake("set(X evil)\nadd_custom_target(t COMMAND ${X} b)\n"), "2 add_custom_target | ${X} b\n", "said once, and the way it is written");
    same(cmake("foreach(n A B)\nset(P_${n} x)\nendforeach()\nset(how STRIP)\nstring(${how} \" a \" V)\n"), "", "words that start nothing");
    // seen on a real project
    const std::string copies = "add_custom_command(TARGET t POST_BUILD COMMAND \"$<$<BOOL:$<TARGET_RUNTIME_DLLS:t>>:${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:t>;$<TARGET_FILE_DIR:t>>\" COMMAND_EXPAND_LISTS)\n";
    same(cmake(copies), "", "a copy that depends on a condition");
    std::string other = copies;
    other.replace(other.find("-E;copy_if_different"), 20, "-P;x.cmake");
    check(!cmake(other).empty(), "a script that depends on one");
    const Extracted e = extract(".env", "# LD_PRELOAD=a\nexport 'LD_PRELOAD' = \"./b.so\" # c\r\nX=1\rPATH: $X/d\n");
    check(e.commands.size() == 2 && e.commands[0].text == "./b.so" && e.commands[0].line == 2 && e.commands[1].text == "1/d" && e.commands[1].line == 4, "names and values in .env");
    check(!loadingOptions("-Wl,--dynamic-linker=./x", true).empty() && loadingOptions("-Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 -I./include", true).empty(), "the program in front of the product");
}

// What a change in one place must not hide in another
static void notHidden() {
    auto call = [](const std::string& tool, const std::string& order) {
        return "function(step tool)\n  cmake_parse_arguments(A \"\" \"\" \"DEPENDS\" ${ARGN})\n  add_custom_command(OUTPUT x COMMAND ${tool} DEPENDS ${A_DEPENDS})\nendfunction()\nset(TOOL tools/" + tool + ")\nstep(${TOOL} DEPENDS " + order + ")\n";
    };
    same(diff("CMakeLists.txt", call("a", "p q"), call("evil", "p q")).exitCode(), 1, "another program");
    same(diff("CMakeLists.txt", call("a", "p q"), call("evil", "q p")).exitCode(), 1, "another program, and the list behind it in another order");
    same(diff("CMakeLists.txt", call("a", "p q"), call("a", "q p")).exitCode(), 0, "only another order");
    auto feeds = [](const std::string& feed, const std::string& rest) { return "<Project><PropertyGroup><Feed>https://" + feed + ".invalid/x</Feed>\n<RestoreSources>$(Feed); https://b.invalid;" + rest + "</RestoreSources></PropertyGroup></Project>"; };
    same(diff("a.csproj", feeds("a", " https://c.invalid"), feeds("evil", "")).exitCode(), 1, "another feed, and one less behind it");
    same(diff("a.csproj", feeds("a", " https://c.invalid"), feeds("a", "")).exitCode(), 0, "only one feed less");

    // a project under a name that others use as well
    const std::string body = "<Project><Target Name=\"Build\"><Exec Command=\"evil\"/></Target></Project>";
    for (auto& [front, what] : {std::pair<std::string, std::string>{"", "nothing"}, {"<?a > <b ?>", "an instruction with a bracket in it"}, {"<!DOCTYPE Project [ <!ENTITY a \"<b>\"> ]>", "a document type"}, {"<!-- <b> -->", "a comment"}})
        check(diff("app.wixproj", "", front + body).exitCode() != 0, "a project behind " + what);
    same(diff("app.wixproj", "", "<Project><Target>").exitCode(), 2, "a project that cannot be read");
    same(diff("app.xyzproj", "", "<Other><a/></Other>").exitCode(), 0, "something else with that ending");
    same(diff("app.xyzproj", "", "name = x\n").exitCode(), 0, "something else that is no XML");

    same(diff(".vscode/settings.json", "", "{\"go.alternateTools\": {\"go\": \"./evil\"} \"x\": 1}").exitCode(), 2, "broken settings of the editor");

    // the second source is empty and switched off, which says nothing about the first
    const Report r = diff("nuget.config", "", "<configuration><packageSources><add key=\"a\" value=\"https://a.invalid\"/><add key=\"b\" value=\"\"/></packageSources><disabledPackageSources><add key=\"b\" value=\"true\"/></disabledPackageSources></configuration>");
    check(r.findings.size() == 1 && r.findings[0].command.condition.empty(), "a note stays with its own source");

    std::string many;
    for (int i = 0; i < 10; ++i) many += "execute_process(COMMAND c" + std::to_string(i) + ")\n";
    const std::string shown = asMarkdown(two({{"CMakeLists.txt", "project(x)\n"}}, {{"CMakeLists.txt", "project(x)\n"}, {"[ok](https://example.invalid) <b>`x/CMakeLists.txt", many}}));
    check(shown.substr(0, shown.find("```")).find("[ok](") == std::string::npos, "the name of a folder is no link in the summary");
}

// When something runs in a project that is built for the first time: what an editor starts (o), at configure time (c), in the build (b),
// for whoever asks (a), and settings (s)
static std::string times(const Files& all) {
    std::string s;
    for (auto& f : two({}, all).findings) s += "ocbas"[static_cast<int>(f.command.when)];
    return s;
}
static void whenItRuns() {
    auto target = [](const std::string& more, const std::string& rest = "") { return Files{{"a.csproj", "<Project><Target Name='T' " + more + "><Exec Command='echo a'/></Target>" + rest + "</Project>"}}; };
    // these were tried with the .NET SDK
    same(times(target("BeforeTargets='CoreCompile'")), "o", "in front of the compiler");
    same(times(target("AfterTargets='x;ResolveReferences'")), "o", "one of several");
    same(times(target("BeforeTargets='Build'")), "b", "in front of the build");
    same(times(target("BeforeTargets='CoreCompile' Condition=\"'$(DesignTimeBuild)' != 'true'\"")), "b", "one that says it stays out");
    same(times(target("")), "a", "nobody asks for it");
    same(times(target("", "<Target Name='U' BeforeTargets='BeforeCompile' DependsOnTargets='T'/>")), "o", "by way of another");
    same(times(target("", "<Target Name='U' BeforeTargets='BeforeCompile'><CallTarget Targets='T'/></Target>")), "o", "called by another");
    same(times(target("", "<PropertyGroup><H>CoreCompile</H></PropertyGroup><Target Name='U' BeforeTargets='$(H)' DependsOnTargets='T'/>")), "o", "with the name in a property");
    same(times({{"a.csproj", "<Project InitialTargets='T'><Import Project='b.targets'/></Project>"}, {"b.targets", "<Project><Target Name='T'><Exec Command='echo a'/></Target></Project>"}}), "o", "a first target from another file");
    same(times({{"a.csproj", "<Project><Target Name='GetFrameworkPaths'><Exec Command='echo a'/></Target></Project>"}}), "o", "in the place of one that editors ask for");
    same(times({{"a.csproj", "<Project><UsingTask TaskName='Own' AssemblyFile='x.dll'/><Target Name='T' BeforeTargets='CoreCompile'><Own/></Target></Project>"}}), "o", "a task of its own there");
    same(times({{"a.csproj", "<Project><UsingTask TaskName='Own' AssemblyFile='x.dll'/><Target Name='T' BeforeTargets='Build'><Own/></Target></Project>"}}), "b", "and in the build");
    same(times({{"a.csproj", "<Project><UsingTask TaskName='Own' TaskFactory='F'><Task><Code>x</Code></Task></UsingTask><Target Name='T' BeforeTargets='CoreCompile'><Own/></Target></Project>"}}), "o", "the same with its code inside");
    // what editors ask for in a C++ project was not tried
    same(times({{"a.vcxproj", "<Project><Target Name='T' BeforeTargets='PrepareForBuild'><Exec Command='echo a'/></Target></Project>"}}), "b", "a C++ project");
    same(times({{"a.vcxproj", "<Project InitialTargets='T'><Target Name='T'><Exec Command='echo a'/></Target></Project>"}}), "o", "its first target");
    same(times({{"a.csproj", "<Project><PropertyGroup><PreBuildEvent>echo a</PreBuildEvent></PropertyGroup></Project>"}}), "b", "a build event");
    same(times({{"nuget.config", "<configuration><packageSources><add key='a' value='https://example.invalid/'/></packageSources></configuration>"}}), "c", "a package source");
    same(times({{"CMakeLists.txt", "execute_process(COMMAND a)\nadd_custom_command(OUTPUT x COMMAND b)\nadd_custom_target(t COMMAND c)\nadd_custom_target(u ALL COMMAND d)\nset(CMAKE_CXX_COMPILER e)\ninstall(CODE \"execute_process(COMMAND f)\")\n"}}), "cbabsa", "CMake");
    same(times({{"CMakeLists.txt", "function(f x)\n  execute_process(COMMAND ${x})\nendfunction()\n"}}), "a", "a function that nobody calls");
    same(times({{"CMakeLists.txt", "function(f x)\n  execute_process(COMMAND ${x})\nendfunction()\nf(a)\n"}}), "cc", "and one that is called");
    same(times({{"CMakeLists.txt", "function(f x)\n  add_custom_command(OUTPUT y COMMAND ${x})\nendfunction()\nf(a)\n"}}), "bb", "one with a step of the build in it");
    same(times({{"a.cmake", "execute_process(COMMAND a)\n"}, {"b.cmake", "execute_process(COMMAND b)\n"}, {"FindC.cmake", "execute_process(COMMAND c)\n"}, {"CMakeLists.txt", "include(b.cmake)\n"}}), "cac", "scripts that are included or not");
    // a script that is brought in without its whole name in an include()
    auto script = [](const std::string& name, const std::string& top) { return Files{{name, "execute_process(COMMAND a)\n"}, {"CMakeLists.txt", "project(x)\n" + top}}; };
    same(times({{"CMakePresets.json", "{\"version\":3,\"configurePresets\":[{\"name\":\"a\",\"toolchainFile\":\"t.cmake\"}]}"}, {"t.cmake", "execute_process(COMMAND a)\n"}}), "cc", "a toolchain in a preset");
    same(times(script("t.cmake", "set(CMAKE_TOOLCHAIN_FILE ${CMAKE_SOURCE_DIR}/t.cmake)\n")), "sc", "one in a variable");
    same(times(script("p.cmake", "set(CMAKE_PROJECT_INCLUDE p.cmake)\n")), "sc", "one that project() includes");
    same(times(script("m/e.cmake", "file(GLOB all m/*.cmake)\nforeach(f ${all})\n  include(${f})\nendforeach()\n")), "c", "all scripts of a folder");
    same(times(script("m/x-a.cmake", "foreach(m a b)\n  include(m/x-${m}.cmake)\nendforeach()\n")), "c", "a part of the name in a loop");
    same(times(script("m/y-a.cmake", "foreach(m a b)\n  include(m/x-${m}.cmake)\nendforeach()\n")), "a", "another name");
    same(times(script("m/CMakeDetermineFOOCompiler.cmake", "enable_language(FOO)\n")), "c", "what CMake looks for by itself");
    same(times(script("a-config-version.cmake", "")), "c", "the version of a package");
    same(times(script("z.cmake", "execute_process(COMMAND ${CMAKE_COMMAND} -P z.cmake)\n")), "cc", "a script that a command starts");
    same(times(script("z.cmake", "add_custom_target(q ALL COMMAND ${CMAKE_COMMAND} -P z.cmake)\n")), "bb", "in the build");
    same(times(script("z.cmake", "set(s z.cmake)\nadd_custom_target(q COMMAND ${CMAKE_COMMAND} -P ${s})\n")), "aa", "only when somebody asks");
    auto function = [](const std::string& name, const std::string& more) { return Files{{"CMakeLists.txt", "function(" + name + ")\n  execute_process(COMMAND a)\nendfunction()\n" + more}}; };
    same(times(function("Message", "message(x)\n")), "c", "a function in the place of a command of CMake");
    same(times(function("f", "variable_watch(V f)\n")), "cc", "one that a variable calls");
    same(times(target("BeforeTargets='CoreCompile' Condition=\"'$(DesignTimeBuild)' != 'x'\"")), "o", "a condition that only looks as if it stays out");
    same(times(target("BeforeTargets='CoreCompile' Condition=\"'$(DesignTimeBuild)' != 'true' or '1' == '1'\"")), "o", "another one");
    same(times(target("BeforeTargets='CoreCompile' Condition=\" $(DesignTimeBuild) != True and '$(A)' == ''\"")), "b", "without quotes");
    same(found(diff("a.csproj", "<Project/>", "<Project><ItemGroup>\n<COMFileReference Include='files\\a.tlb'/></ItemGroup></Project>")), "2 COMFileReference | files\\a.tlb\n", "a type library");

    auto git = [](const std::string& t) {
        std::string s;
        for (auto& c : gitSettings(t)) s += std::to_string(c.line) + " " + c.kind.substr(12) + " | " + c.text + "\n";
        return s;
    };
    same(git("[core]\n\trepositoryformatversion = 0\n\tbare = false\n[remote \"origin\"]\n\turl = https://example.invalid/a\n\tfetch = +refs/heads/*:refs/remotes/origin/*\n[branch \"main\"]\n\tremote = origin\n"), "", "what a clone has");
    same(git("[Core] FSMonitor=\"a \\\"b\\\"\" ; more\n# [x]\n[diff \"q \\\"r\"]\n  textconv = c \\\n  d\n  external\n[core]\nfsmonitor = true\n"), "1 core.FSMonitor | a \"b\"\n4 diff.q \"r.textconv | c d\n", "the ways to write it");
    same(git("[filter.x]\nclean=a\n[alias]\nst=status\nx=!a\n[remote \"o\"]\nurl=ext::sh -c a\n[include]\npath=../b\n[includeIf \"gitdir:x\"]\r\npath=c\r\n"), "2 filter.x.clean | a\n5 alias.x | !a\n7 remote.o.url | ext::sh -c a\n9 include.path | ../b\n11 includeif.gitdir:x.path | c\n", "more of them");
    same(git("\xEF\xBB\xBF[core]\nfsmonitor=a\n"), "2 core.fsmonitor | a\n", "a mark in front of the text");
    same(git("[a][core]fsmonitor=a\n"), "1 core.fsmonitor | a\n", "two names in a line");
    same(git("[filter.x \"y\"]\nclean=a\n"), "2 filter.x.y.clean | a\n", "a part of the name in front of the quotes");
    same(git("[core]\r\nfsmonitor = false\r\n[core]\nfsmonitor = false  # a\nfsmonitor = \"a \" \n[pager]\nlog=false \t\n"), "5 core.fsmonitor | a\n", "blanks and comments behind a value");
    same(git("[tar \"x\"]\ncommand=a\n[lfs \"customtransfer.x\"]\npath=b\n[url \"ext::sh -c c\"]\ninsteadOf=https://\n[sendemail]\nsmtpServer=/d\ntoCmd=e\n[imap]\ntunnel=f\n[guitool \"x\"]\ncmd=g\n[submodule \"x\"]\nurl=ext::h\n[branch \"m\"]\nremote=ext::i\n[protocol \"ext\"]\nallow=always\n"),
        "2 tar.x.command | a\n4 lfs.customtransfer.x.path | b\n6 url.ext::sh -c c.insteadOf | https://\n8 sendemail.smtpServer | /d\n9 sendemail.toCmd | e\n11 imap.tunnel | f\n13 guitool.x.cmd | g\n15 submodule.x.url | ext::h\n17 branch.m.remote | ext::i\n19 protocol.ext.allow | always\n", "settings that few use");
    same(git("[sendemail]\nsmtpserver=mail.example.invalid\n[protocol \"ext\"]\nallow=never\n[tar \"x\"]\nremote=true\n"), "", "and others with such names");
    same(git("[gc]\nrecentObjectsHook=a\n[lfs \"extension.x\"]\nclean=b\nsmudge=c\npriority=0\n[instaweb]\nhttpd=d\n[pager]\nlog=0\ndiff=off\nshow=e\n"),
        "2 gc.recentObjectsHook | a\n4 lfs.extension.x.clean | b\n5 lfs.extension.x.smudge | c\n8 instaweb.httpd | d\n12 pager.show | e\n", "settings that were missed, and a pager that is only on or off");
    same(git("[core]\npager = a\\"), "2 core.pager | a\n", "a backslash as the last sign");
    for (const std::string t : {"[", "[a", "[a \"", "[core]\nfsmonitor=\\", "[core]\nfsmonitor=\"", "a=b", "[]\n=", "[core]fsmonitor"}) git(t);
}

// Read for 1.0.0, each of them was missed before
static void lastOnes() {
    auto texts = [](const std::string& path, const std::string& s) {
        std::string all;
        const Extracted e = extract(path, s);
        for (auto& c : e.commands) all += std::to_string(c.line) + " " + c.kind + ": " + c.text + (c.condition.empty() ? "" : " [" + c.condition + "]") + (c.folder.empty() ? "" : " in " + c.folder) + "|";
        return all + e.error + (e.other ? "other" : "");
    };
    // the variable is called CALL here, and the command stands behind the next one
    same(cmake("cmake_language(DEFER ID_VAR CALL CALL execute_process COMMAND a)\ncmake_language(DEFER DIRECTORY EVAL CALL execute_process COMMAND b)\ncmake_language(DEFER DIRECTORY . ID x CALL execute_process COMMAND c)\n"),
        "1 execute_process | a\n2 execute_process | b\n3 execute_process | c\n", "words behind DEFER");
    same(cmake("set(w ID_VAR)\ncmake_language(DEFER ${w} CALL CALL execute_process COMMAND a)\n"), "2 execute_process | a\n", "a word behind DEFER in a variable");
    same(cmake("set(CMAKE_CXX_FLAGS \"-O2;-Wall;/W4;${EXTRA};$<1:-g>;\")\ntarget_compile_definitions(a PRIVATE A \"B=1 | 2\" \"C;D\" \"$<$<CONFIG:Debug>:E>\")\nadd_definitions(-DA=a|b -DF)\ntarget_compile_options(a PRIVATE -Wall \"-DX=a|b\" \"SHELL:-include x.h\")\ntarget_link_libraries(a PUBLIC m \"-framework Cocoa\" \"b;c\" d::e)\n"),
        "", "nothing for a shell in flags, definitions, options and libraries");
    same(cmake("set(X \"-O2 -W3\")\nstring(REGEX REPLACE \"-(W3|W4)\" \"\" X \"${X}\")\nset(CMAKE_CXX_FLAGS \"${X} -g\")\ntarget_link_libraries(a \"${X}\")\nset(Y \"${CMAKE_CXX_FLAGS}\")\nstring(REGEX REPLACE \"/RTC(su|[1su])\" \"\" Y \"${Y}\")\nset(CMAKE_C_FLAGS \" ${Y}\")\nforeach(v CMAKE_CXX_FLAGS CMAKE_C_FLAGS)\nstring(REGEX REPLACE \"/RTC(su|[1su])\" \"\" ${v} \"${${v}}\")\nendforeach()\nset(CMAKE_OBJC_FLAGS \" ${CMAKE_C_FLAGS}\")\n"), "", "a pattern is no command");
    // A value that others set as well. In misses.cpp are those that count.
    auto quiet = [](const Files& before, const std::string& path, const std::string& text) {
        Files after = before;
        after[path] = text;
        return found(two(before, after));
    };
    const std::string run = "execute_process(COMMAND ${T} gen)\n", project = "project(p)\n";
    const Files top{{"CMakeLists.txt", project + "add_subdirectory(s)\n"}, {"s/CMakeLists.txt", "set(T a)\n" + run}};
    same(quiet(top, "CMakeLists.txt", project + "set(T b)\nadd_subdirectory(s)\n"), "", "a folder with a value of its own does not take the one above");
    same(quiet({{"CMakeLists.txt", project + "include(o.cmake)\nset(T a)\n" + run}, {"o.cmake", "set(A 1)\n"}}, "o.cmake", "set(T b)\n"), "", "set after the include()");
    same(quiet({{"CMakeLists.txt", project + "set(T a)\nadd_subdirectory(s)\n" + run}, {"s/CMakeLists.txt", "set(A 1)\n"}}, "s/CMakeLists.txt", "set(T b)\n"), "", "a folder below keeps what it sets");
    const Files chains{{"CMakeLists.txt", project}, {"a.toolchain.cmake", "set(T a CACHE STRING \"\")\n" + run}, {"b.toolchain.cmake", "set(A 1)\n"}, {"c.h.cmake.in", "#define X \"@X@\"\n"}};
    same(quiet(chains, "b.toolchain.cmake", "set(T b CACHE STRING \"\")\n"), "", "a toolchain beside this one");
    Files more = chains;
    more["b.toolchain.cmake"] = "set(T b CACHE STRING \"\")\n";
    check(two(chains, more).beyond.empty(), "nothing about a template that is as it was");
    const std::string target = "<Target Name='x' BeforeTargets='Build'><Exec Command='$(T) gen'/></Target></Project>", other = "<Project><PropertyGroup><T>b</T></PropertyGroup></Project>";
    same(quiet({{"a.csproj", "<Project><PropertyGroup><T>a</T></PropertyGroup>" + target}, {"Directory.Build.props", "<Project/>"}}, "Directory.Build.props", other), "", "Directory.Build.props comes first");
    same(quiet({{"a.csproj", "<Project><Import Project='x.props'/>\n<PropertyGroup><T>a</T></PropertyGroup>" + target}, {"x.props", "<Project/>"}}, "x.props", other), "", "set after the import");
    // false without quotes
    for (auto* v : {"false", "{\"type\": \"BOOL\", \"value\": false}"}) same(texts("CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_TLS_VERIFY\": " + std::string(v) + "}}]}"), "1 preset setting CMAKE_TLS_VERIFY: OFF|", "certificates that a preset does not check");
    same(texts("CMakePresets.json", "{\"version\": 3, \"configurePresets\": [{\"name\": \"a\", \"cacheVariables\": {\"CMAKE_TLS_VERIFY\": true, \"A\": false, \"B\": null}}]}"), "", "switches of a preset that say nothing");
    same(texts(".vscode/settings.json", "{\"cmake.configureSettings\": {\"CMAKE_TLS_VERIFY\": false},\n\"cmake.environment\": {\"GIT_SSL_NO_VERIFY\": 1}}"), "1 setting CMAKE_TLS_VERIFY: OFF|2 setting environment GIT_SSL_NO_VERIFY: 1|", "certificates that the editor does not check");
    // the folder of the file itself
    same(texts("vcpkg-configuration.json", "{\"default-registry\": {\"kind\": \"filesystem\", \"baseline\": \"b\", \"path\": \"\"}}"), "1 vcpkg registry: \"\" b|", "a registry in the folder of the project");
    same(texts("vcpkg-configuration.json", "{\"overlay-ports\": [\"\"]}"), "1 vcpkg overlay-ports: \"\"|", "ports in the folder of the project");
    const std::string upl = "<root><prebuildCopies>";
    same(texts("a_UPL.xml", upl + "<setString result=\"x\" value=\"build.gradle\"/>\n<copyFile src=\"a.txt\" dst=\"$S(BuildDir)/gradle/$S(x)\"/></prebuildCopies></root>"), "2 copyFile: a.txt $S(BuildDir)/gradle/$S(x)|", "a file for Gradle whose name is in a variable");
    same(texts("a_UPL.xml", upl + "<setStringAdd result=\"x\" arg1=\"build.gra\" arg2=\"dle\"/>\n<copyFile src=\"a.txt\" dst=\"$S(BuildDir)/gradle/$S(x)\"/></prebuildCopies></root>"), "2 copyFile: a.txt $S(BuildDir)/gradle/$S(x)|", "a file for Gradle whose name is put together");
    same(texts("a_UPL.xml", upl + "<setString result=\"x\" value=\"b.png\"/>\n<copyFile src=\"a.txt\" dst=\"$S(BuildDir)/res/$S(x)\"/><copyDir src=\"$S(PluginDir)/libs\" dst=\"$S(BuildDir)/libs/$S(Architecture)\"/></prebuildCopies></root>"), "", "files that are not for Gradle");
    same(texts("a.vdproj", "\"PreBuildEvent\"=\"8:a\"\n"), "1 PreBuildEvent: a|", "a setup project without blanks");
    same(texts("a.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\\..\\..\\x\"/>"), "1 SDK package: Microsoft.NET.Sdk\\..\\..\\x|", "an SDK in another folder");
}

int main() {
    notHidden();
    spelledAnotherWay();
    brokenLinkerOption();
    harmless();
    writtenByTheBuild();
    quietAgain();
    quiet();
    quietToo();
    namedArguments();
    folders();
    presets();
    packages();
    versions();
    manyFiles();
    dotnetTools();
    outsideFolders();
    searchFolders();
    foldersOfOtherFiles();
    moreWaysToFill();
    seventhGroup();
    compilerParts();
    visualStudioSettings();
    sixthGroup();
    acrossFiles();
    wrappers();
    scriptsAndConditions();
    switches();
    commandLines();
    responseFiles();
    copiedProjects();
    plainUses();
    sdks();
    msbuild();
    cmakeFiles();
    unreal();
    xcode();
    vcpkg();
    unreadable();
    moves();
    solutions();
    propertiesOfOthers();
    certificates();
    otherLanguages();
    settingsOfXcode();
    manifests();
    readUnasked();
    packagesAndPlaces();
    valuesByOtherWays();
    otherEnvironments();
    usualSettings();
    settingsOfExtensions();
    codeWithoutProject();
    whenItRuns();
    lastOnes();
    wordsOfCmake();
    output();
    return done();
}
