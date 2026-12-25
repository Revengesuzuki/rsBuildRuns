// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "check.hpp"
#include "report.hpp"
#include "text.hpp"

// Every command in here is harmless, and none of them is ever run.

static Report diff(const std::string& path, const std::string& before, const std::string& after) {
    FileChange c;
    if (!before.empty()) c.before = {path, before};
    if (!after.empty()) c.after = {path, after};
    return compare({c});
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
    same(cmake("add_custom_target(t DEPENDS y)\n"), "", "target that runs nothing");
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
    check(r.findings.size() == 1 && r.findings[0].alsoLines == std::vector<int>{3}, "one variable, one finding");
    // seen on a real project: only the help text of a cache entry changed
    same(cmake("set(W ON CACHE BOOL \"New words\")\nadd_custom_target(t COMMAND run -D${W})\n", "set(W ON CACHE BOOL \"Old words\")\nadd_custom_target(t COMMAND run -D${W})\n"), "", "help text of a cache entry");
    same(cmake("option(W \"New words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n", "option(W \"Old words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n"), "", "help text of an option");
    same(cmake("option(W \"Words\" ON)\nadd_custom_target(t COMMAND run -D${W})\n", "option(W \"Words\" OFF)\nadd_custom_target(t COMMAND run -D${W})\n"), "2 add_custom_target | run -D${W} | variable\n", "the option itself");
    same(cmake("set(T a)\nexecute_process(COMMAND ${T})\n", "set(T a)\nset(T b)\nexecute_process(COMMAND ${T})\n"), "", "one of two values removed");
    same(cmake("execute_process(COMMAND ${T})\n", "set(T b)\nexecute_process(COMMAND ${T})\n"), "1 execute_process | ${T} | variable | unknown\n", "the only value removed");
    same(cmake("find_program(T NAMES a b DOC \"x\")\nexecute_process(COMMAND ${T} 1)\n"), "2 execute_process | ${T} 1\n", "find_program");

    // cmake -E
    r = diff("CMakeLists.txt", "", "add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b)\n");
    check(r.findings.empty() && r.fileWork.size() == 1 && r.exitCode() == 0, "copy is plain file work");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E env A=1 run)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E env A=1 run\n", "env starts a program");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b && run)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E copy a b && run\n", "a second command behind a copy");
    same(cmake("set(X \"b && run\")\nadd_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a ${X})\n"), "2 add_custom_command | ${CMAKE_COMMAND} -E copy a ${X}\n", "the same, through a variable");
    same(cmake("add_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a $ENV{HOME}/b)\n"), "1 add_custom_command | ${CMAKE_COMMAND} -E copy a $ENV{HOME}/b\n", "a copy to outside the project");
    same(cmake("set(CMAKE_COMMAND other)\nadd_custom_command(OUTPUT x COMMAND ${CMAKE_COMMAND} -E copy a b)\n"), "2 add_custom_command | ${CMAKE_COMMAND} -E copy a b\n", "CMAKE_COMMAND replaced");
}

static void unreal() {
    same(found(diff("P.uplugin", "{}", "{ \"FileVersion\": 3,\n \"PreBuildSteps\": {\n  \"Win64\": [ \"echo \\\"a\\\"\", \"echo \\u0062\" ] } }")), "3 PreBuildSteps Win64 | echo \"a\"\n3 PreBuildSteps Win64 | echo b\n", "plugin steps");
    same(found(diff("G.uproject", "{}", "{\"PostBuildSteps\":{\"Linux\":[\"echo a\"]}, \"Description\":\"PreBuildSteps\"}")), "1 PostBuildSteps Linux | echo a\n", "project steps");
}

static void unreadable() {
    for (auto& [name, text] : std::vector<std::pair<std::string, std::string>>{
             {"a.vcxproj", "<Project><Target></Project>"}, {"a.props", "<!DOCTYPE p [<!ENTITY e 'echo a'>]><Project/>"}, {"a.targets", "<Project a='&e;'/>"},
             {"a.vcxproj", "hello"}, {"CMakeLists.txt", "execute_process(COMMAND a"}, {"x.cmake", "\"never closed"}, {"P.uplugin", "{\"PreBuildSteps\": {,}"},
             {"P.uplugin", "{} {}"}, {"CMakeLists.txt", std::string("a\0b", 3)}}) {
        const Report r = diff(name, "", text);
        check(r.findings.empty() && r.unread.size() == 1 && r.exitCode() == 2, "not called clean: " + name + " " + printable(text));
        check(asText(r).find("No new commands") == std::string::npos, "report does not say so either: " + name);
    }
    const Report t = diff("config.h.cmake", "", "#define A 1\n#cmakedefine B\nint x;\n");
    check(t.unread.empty() && t.beyond.size() == 1 && t.exitCode() == 0, "a header template is not a script");
    check(diff("a.pc.cmake.in", "", "prefix=@P@\n").unread.empty(), "a template of a template");
    check(diff("a.b.cmake", "", "prefix=1\n").unread.size() == 1, "a dot in the name is no excuse");
    same(found(diff("a.cmake.in", "", "@PACKAGE_INIT@\nexecute_process(COMMAND a)\n")), "2 execute_process | a\n", "template of a script");
    std::string wide = "\xFF\xFE";
    for (char c : std::string("<Project><Target><Exec Command='echo a'/></Target></Project>")) { wide += c; wide += '\0'; }
    same(found(diff("a.vcxproj", "", wide)), "1 Exec | echo a\n", "UTF-16");
    same(found(diff("CMakeLists.txt", "", "\xEF\xBB\xBF" "execute_process(COMMAND a)\r\n")), "1 execute_process | a\n", "byte order mark and CRLF");
}

static void moves() {
    const std::string c = "execute_process(COMMAND a)\n";
    Report r = compare({{{"a/CMakeLists.txt", c}, {"a/CMakeLists.txt", "x()\n"}}, {{}, {"b.cmake", "\n" + c}}});
    check(r.findings.empty() && r.moved.size() == 1 && r.moved[0].fromFile == "a/CMakeLists.txt" && r.moved[0].command.line == 2, "moved to another file");
    r = compare({{{"a.cmake", c}, {"b.cmake", c}}});
    check(r.findings.empty() && r.moved.empty() && r.exitCode() == 0, "file renamed");
    r = compare({{{"notes.txt", ""}, {"a.cmake", c}}});
    check(r.findings.size() == 1, "file renamed into a build file");
    r = compare({{{"a.cmake", c}, {}}});
    check(r.findings.empty() && r.exitCode() == 0, "file deleted");
    r = diff("a.cmake", "execute_process(COMMAND python gen.py --fast)\n", "execute_process(COMMAND python gen.py --slow)\n");
    check(r.findings.size() == 1 && r.findings[0].was == "python gen.py --fast", "says what it was before");
}

static void output() {
    const Report r = diff("a.cmake", "", "execute_process(COMMAND a \"x\n::set-env name=A::b\" \"\x1B[2J\xE2\x80\xAE\")\n");
    const std::string t = asText(r), g = asGithub(r, "T0K");
    check(t.find('\x1B') == std::string::npos && t.find("\\x1B[2J\\u202E") != std::string::npos, "control and bidi characters are spelled out");
    check(g.find("::stop-commands::T0K\n") == 0 && g.find("\n::T0K::\n") != std::string::npos, "report cannot give the runner commands");
    const std::string after = g.substr(g.find("::T0K::\n") + 8);
    check(after.find("::error file=a.cmake,line=1,") == 0 && after.find("\n::set-env") == std::string::npos, "annotation stays on one line");
    check(asJson(r).find("\\\\x1B") != std::string::npos, "json");
    check(asMarkdown(diff("a.cmake", "", "execute_process(COMMAND a \"````\")\n")).find("`````text") != std::string::npos, "fence is longer than the text's own");
    const Report none = compare({});
    check(asText(none).find("touches no build file") != std::string::npos && none.exitCode() == 0, "nothing to look at");
}

int main() {
    msbuild();
    cmakeFiles();
    unreal();
    unreadable();
    moves();
    output();
    return done();
}
