// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Small files that are made to take a lot of memory, time or stack. Each case is a test of its own with a limit for all three.
//   hostile <case>, or without an argument the names of all cases
#include <functional>
#include <map>
#include <memory>
#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "expect.hpp"
#include "report.hpp"
#include "text.hpp"

using Files = std::map<std::string, std::string>;

static Report two(const Files& before, const Files& after) {
    Snapshot a, b;
    std::vector<FileChange> changes;
    for (auto& [p, t] : before) a.files.push_back({p, std::make_shared<Extracted>(extract(p, t))});
    for (auto& [p, t] : after) {
        b.files.push_back({p, std::make_shared<Extracted>(extract(p, t))});
        const auto old = before.find(p);
        if (old == before.end()) changes.push_back({"", p});
        else if (old->second != t) changes.push_back({p, p});
    }
    return compare(a, b, changes, {});
}
static Report added(const std::string& path, const std::string& text) { return two({}, {{path, text}}); }

static std::string times(size_t n, const std::string& s) {
    std::string out;
    out.reserve(n * s.size());
    while (n--) out += s;
    return out;
}
static std::string each(size_t n, const std::function<std::string(const std::string&)>& f) {
    std::string out;
    for (size_t i = 0; i < n; ++i) out += f(std::to_string(i));
    return out;
}
// It came to an end, and it does not call the file clean
static void seen(const Report& r) {
    check(r.exitCode() != 0, "not taken for clean");
    check(!asText(r).empty() && !asGithub(r, "t", false).empty() && !asMarkdown(r).empty() && !asJson(r).empty(), "can be printed");
}

static const std::map<std::string, std::function<void()>> cases{
    {"propagate", [] { seen(added("a.cmake", "function(f)\n  set(X a)\n  return(PROPAGATE" + times(40, " X") + ")\nendfunction()\nexecute_process(COMMAND evil)\n")); }},
    {"chain", [] { seen(added("a.cmake", "execute_process(COMMAND ${V0})\n" + each(100000, [](auto& i) { return "set(V" + i + " ${V" + std::to_string(std::stoul(i) + 1) + "})\n"; }) + "set(V100000 x)\n")); }},
    {"call", [] { seen(added("a.cmake", "cmake_language(CALL" + times(100000, " cmake_language CALL") + " execute_process COMMAND evil)\n")); }},
    {"values", [] { seen(added("a.cmake", each(20000, [](auto& i) { return "set(A v" + i + ")\n"; }) + each(20000, [](auto& i) { return "execute_process(COMMAND ${A} " + i + ")\n"; }))); }},
    {"replace", [] { seen(added("a.cmake", "string(REPLACE a " + times(100000, "b") + " X " + times(100000, "a") + ")\ninclude(${X})\nexecute_process(COMMAND evil)\n")); }},
    {"iar", [] { seen(added("a.ewp", "<project><variable>" + each(10000, [](auto& i) { return "<name>n" + i + "</name>"; }) + each(10000, [](auto& i) { return "<value>v" + i + "</value>"; }) + "</variable><configuration><settings><name>BUILDACTION</name><data><prebuild>evil</prebuild></data></settings></configuration></project>")); }},
    {"tasks", [] { seen(added(".vscode/tasks.json", "{\"version\": \"2.0.0\", \"inputs\": [{\"id\": \"a\", \"type\": \"pickString\", \"options\": [\"" + times(1000000, "x") + "\"]}], \"tasks\": [" + each(10000, [](auto& i) { return "{\"label\": \"t" + i + "\", \"type\": \"shell\", \"command\": \"${input:a} " + i + "\", \"runOptions\": {\"runOn\": \"folderOpen\"}},"; }) + "{\"label\": \"last\", \"type\": \"shell\", \"command\": \"evil\"}]}")); }},
    {"items", [] { seen(added("a.csproj", "<Project><ItemGroup>" + each(10000, [](auto& i) { return "<L Include=\"p" + i + "\"/>"; }) + each(10000, [](auto&) { return "<PackageReference Include=\"@(L)\"/>"; }) + "</ItemGroup><Target Name=\"Build\"><Exec Command=\"evil\"/></Target></Project>")); }},
    {"join", [] {
        std::string x = ";;;;;;;;;;";
        for (int i = 0; i < 12; ++i) x = "$<JOIN:" + x + ",;;;;;;;;;;>";
        seen(added("CMakeLists.txt", "install(FILES a DESTINATION \"" + x + "\")\n"));
    }},
    {"number", [] {
        const Report r = added("a.cmake", "function(f)\n  cmake_parse_arguments(PARSE_ARGV \"\" A \"\" \"\" \"\")\nendfunction()\nexecute_process(COMMAND evil)\n");
        same(r.findings.size(), size_t{1}, "the command next to it");
    }},
    {"fill", [] { const std::string name = times(499, "a"); seen(added("a.csproj", "<Project><PropertyGroup><a>" + name + "</a><PreBuildEvent>" + times(200000, "$(a)") + "</PreBuildEvent></PropertyGroup></Project>")); }},
    {"at", [] { seen(added("a.csproj", "<Project><Target Name=\"Build\"><Exec Command=\"evil " + times(2000000, "@") + "\"/></Target></Project>")); }},
    {"directives", [] { seen(added("a.cs", times(1000000, "/**/") + "\n#:property PreBuildEvent=evil\n")); }},
    {"escapes", [] { seen(added("a.csproj", "<Project><PropertyGroup><PreBuildEvent>evil " + times(1000000, "%65") + "</PreBuildEvent></PropertyGroup></Project>")); }},
    {"comments", [] { seen(added("a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {A = {isa = PBXShellScriptBuildPhase; shellScript = \"" + times(1000000, "#\\n") + "evil\"; }; }; }\n")); }},
    {"xcconfig", [] { seen(added("a.xcconfig", "CC = evil \\\n" + times(1000000, "a\\\n") + "\n")); }},
    {"faas", [] { seen(added("a.xcodeproj/xcshareddata/xcdebugger/Breakpoints_v2.xcbkptlist", "<Bucket><BreakpointActionProxy ActionExtensionID=\"Xcode.BreakpointAction.DebuggerCommand\"><ActionContent consoleCommand=\"faas " + times(200000, "a ") + "\"/></BreakpointActionProxy></Bucket>")); }},
    {"changed", [] {
        const std::string a = each(30000, [](auto& i) { return "execute_process(COMMAND a" + i + " x)\n"; }), b = each(30000, [](auto& i) { return "execute_process(COMMAND b" + i + " x)\n"; });
        seen(two({{"a.cmake", a}}, {{"a.cmake", b}}));
    }},
    {"flow", [] { seen(added("cmake-variants.yaml", "a: [\n" + times(200000, " x,\n") + "b")); }},
    {"list", [] { added("cmake-variants.yaml", each(100000, [](auto& i) { return "a" + i + ":\n- b\n"; })); check(true, "ends"); }},
    {"condition", [] { seen(added("a.csproj", "<Project><Target Name=\"Build\" Condition=\"" + times(1000000, "x") + "\">" + times(10000, "<Exec Command=\"evil\"/>") + "</Target></Project>")); }},
    {"target", [] { seen(added("a.csproj", "<Project><Target Name=\"" + times(1000000, "x") + "\">" + each(10000, [](auto& i) { return "<Exec Command=\"evil " + i + "\"/>"; }) + "</Target></Project>")); }},
    {"nested", [] { seen(added("a.cmake", each(20000, [](auto& i) { return "if(A" + i + ")\n"; }) + each(20000, [](auto& i) { return "execute_process(COMMAND evil " + i + ")\n"; }) + times(20000, "endif()\n"))); }},
    {"returns", [] { seen(added("a.cmake", each(20000, [](auto& i) { return "if(A" + i + ")\nreturn()\nendif()\nexecute_process(COMMAND evil " + i + ")\n"; }))); }},
    {"wrappers", [] { seen(added("a.cmake", "function(f0 a)\nexecute_process(COMMAND ${a})\nendfunction()\n" + each(3000, [](auto& i) { return "function(f" + std::to_string(std::stoul(i) + 1) + " a)\nf" + i + "(${a})\nendfunction()\n"; }) + "f3000(evil)\n")); }},
    {"arguments", [] { seen(added("a.cmake", "function(f)\n" + each(300, [](auto& i) { return "execute_process(COMMAND x" + i + " ${ARGN})\n"; }) + "endfunction()\n" + each(300, [](auto& i) { return "f(evil" + i + times(3000, " abcdefg") + ")\n"; }))); }},
    {"more", [] {
        const auto all = [](const std::string& v) { return "execute_process(COMMAND ${A})\n" + each(100000, [&](auto& i) { return "set(A " + v + i + ")\n"; }); };
        seen(two({{"a.cmake", all("a")}}, {{"a.cmake", all("b")}}));
    }},
    {"versions", [] { seen(added("a.csproj", "<Project><PropertyGroup>" + each(20000, [](auto& i) { return "<V>" + i + "</V>"; }) + "</PropertyGroup><ItemGroup>" + each(20000, [](auto& i) { return "<PackageReference Include=\"p" + i + "\" Version=\"$(V)\"/>"; }) + "</ItemGroup><Target Name=\"Build\"><Exec Command=\"evil\"/></Target></Project>")); }},
    {"includes", [] { seen(added("CMakeLists.txt", each(50000, [](auto& i) { return "include(x" + i + ".cmake)\n"; }) + "execute_process(COMMAND evil)\n")); }},
    {"files", [] {
        Files all;
        for (int i = 0; i < 1500; ++i) all["m" + std::to_string(i) + ".cmake"] = "if(A" + std::to_string(i) + ")\n" + each(100, [](auto& k) { return "include(m" + k + ".cmake)\n"; }) + "endif()\nset(V" + std::to_string(i) + " x)\nexecute_process(COMMAND ${V" + std::to_string(i) + "})\n";
        seen(two({}, all));
    }},
    {"xcode", [] { seen(added("a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n{objects = {" + each(5000, [](auto& i) { return "T" + i + " = {isa = PBXNativeTarget; name = t" + i + "; buildPhases = (" + each(1, [](auto&) { return std::string("A,"); }) + "); }; "; }) + "A = {isa = PBXShellScriptBuildPhase; shellScript = \"evil $(X)\"; }; " + each(5000, [](auto& i) { return "C" + i + " = {isa = XCBuildConfiguration; name = Debug; buildSettings = {X = v" + i + "; }; }; "; }) + "}; }\n")); }},
    {"conditions", [] {
        const auto all = [](const std::string& v) { return each(20000, [&](auto& i) { return "if(" + v + i + ")\nexecute_process(COMMAND x)\nendif()\n"; }); };
        const Report r = two({{"a.cmake", all("A")}}, {{"a.cmake", all("B")}});
        same(r.conditions.size(), size_t{20000}, "each condition");
        check(r.conditions.empty() || r.conditions[0].before.find("and 19980 more") != std::string::npos, "not all of the old ones each time");
    }},
    {"folders", [] {
        const auto all = [](const std::string& v) { return each(20000, [&](auto& i) { return "execute_process(COMMAND x WORKING_DIRECTORY " + v + i + ")\n"; }); };
        seen(two({{"a.cmake", all("a")}}, {{"a.cmake", all("b")}}));
    }},
    {"long", [] {
        const auto all = [](const std::string& v) { return each(1400, [&](auto& i) { return "execute_process(COMMAND " + v + i + times(2500, " ab") + ")\n"; }); };
        seen(two({{"a.cmake", all("a")}}, {{"a.cmake", all("b")}}));
    }},
    {"packages", [] {
        const auto all = [](const std::string& v) { return "<Project><ItemGroup>" + each(20000, [&](auto& i) { return "<PackageReference Include=\"p" + i + "\" Version=\"" + v + "\"/>"; }) + "</ItemGroup></Project>"; };
        same(two({{"a.csproj", all("1")}}, {{"a.csproj", all("2")}}).versions.size(), size_t{20000}, "each new version");
        const Report r = added("a.csproj", "<Project><ItemGroup>" + each(20000, [](auto& i) { return "<PackageReference Include=\"p" + i + "\"/><PackageVersion Include=\"p" + i + "\" Version=\"1\"/>"; }) + "</ItemGroup></Project>");
        same(r.packages.size(), size_t{20000}, "each package");
        check(!r.packages.empty() && r.packages.back().package.version == "1", "with the version from the other list");
    }},
    {"tools", [] {
        const Report r = two({}, {{"dotnet-tools.json", "{\"version\": 1, \"tools\": {" + each(20000, [](auto& i) { return "\"t" + i + "\": {\"version\": \"1\", \"commands\": [\"c" + i + "\"]}, "; }) + "\"z\": {\"version\": \"1\", \"commands\": [\"z\"]}}}"}, {"a.cmake", each(20000, [](auto& i) { return "execute_process(COMMAND dotnet e" + i + ")\n"; }) + "execute_process(COMMAND dotnet c7)\n"}});
        same(r.findings.size(), size_t{20002}, "the commands, and the one tool that is started");
    }},
    {"named", [] {
        // a folder that has the name of the variable for it
        seen(two({}, {{"${CMAKE_CURRENT_LIST_DIR}/a.cmake", "set(D ${CMAKE_CURRENT_LIST_DIR}/x)\n"}, {"CMakeLists.txt", "include(\"${CMAKE_CURRENT_LIST_DIR}/a.cmake\")\nexecute_process(COMMAND evil WORKING_DIRECTORY ${D})\nfile(COPY a DESTINATION ${D})\n"}}));
        seen(two({}, {{"$(MSBuildThisFileDirectory)/a.props", "<Project><PropertyGroup><D>$(MSBuildThisFileDirectory)x</D></PropertyGroup></Project>"}, {"b.csproj", "<Project><Import Project=\"$(MSBuildThisFileDirectory)/a.props\"/><Target Name=\"Build\"><Exec Command=\"evil\"/><Copy SourceFiles=\"a\" DestinationFolder=\"$(D)\"/></Target></Project>"}}));
    }},
    {"many", [] {
        // the one that matters behind so many others that a search with a limit does not get to it
        const auto program = [](const std::string& tool, size_t n) { return "set(TOOL " + tool + ")\n" + each(n, [](auto& i) { return "set(D" + i + " f" + i + ".c)\n"; }) + "add_custom_command(OUTPUT o COMMAND ${TOOL}" + each(n, [](auto& i) { return " ${D" + i + "}"; }) + ")\n"; };
        same(two({{"a.cmake", program("gen", 3000)}}, {{"a.cmake", program("evil", 3000)}}).findings.size(), size_t{1}, "a variable behind a command");
        same(two({{"a.cmake", program("gen", 25000)}}, {{"a.cmake", program("evil", 25000)}}).unread.size(), size_t{1}, "too many variables");
        const auto calls = [](size_t n) { return "function(opt v n)\n  set(MY_${n}_${v} x CACHE STRING \"\")\n  set(${n}_LAUNCHER evil CACHE STRING \"\")\nendfunction()\n" + each(n, [](auto& i) { return "opt(a" + i + " OPTION_" + i + ")\n"; }); };
        for (const size_t n : {size_t{3000}, size_t{25000}}) {
            const Report r = two({{"a.cmake", calls(n)}}, {{"a.cmake", calls(n) + "opt(q CMAKE_CXX_COMPILER)\n"}});
            same(n == 3000 ? r.findings.size() : r.unread.size(), size_t{1}, "a name from one of " + std::to_string(n) + " calls");
        }
        const std::string word = "function(get how)\n  file(${how} https://example.invalid/x y)\nendfunction()\n" + each(3000, [](auto& i) { return "get(TOUCH" + i + ")\n"; });
        same(two({{"a.cmake", word}}, {{"a.cmake", word + "get(DOWNLOAD)\n"}}).findings.size(), size_t{1}, "an operation from one of the calls");
        const auto names = [](size_t n) { return each(n, [](auto& i) { return "set(N A" + i + ")\n"; }) + "set(N CMAKE_CXX_COMPILER)\n" + each(n, [](auto& i) { return "set(N B" + i + ")\n"; }) + "set(${N}_LAUNCHER evil)\n"; };
        same(added("a.cmake", names(3000)).findings.size(), size_t{1}, "a name from one of the values");
        same(added("a.cmake", names(12000)).unread.size(), size_t{1}, "too many values");
    }},
    {"slashes", [] { seen(added("a.xcodeproj/project.pbxproj", "// !$*UTF8*$!\n" + times(4000000, "//\n") + "{objects = {A = {isa = PBXShellScriptBuildPhase; shellScript = evil; }; }; }\n")); }},
};

int main(int argc, char** argv) {
    if (argc < 2) { for (auto& [name, run] : cases) std::cout << name << "\n"; return 0; }
    const auto it = cases.find(argv[1]);
    if (it == cases.end()) return 2;
#ifndef _WIN32
    const rlimit memory{1500u << 20, 1500u << 20}, seconds{60, 60};
#ifdef __linux__
    setrlimit(RLIMIT_AS, &memory);
#endif
    setrlimit(RLIMIT_CPU, &seconds);
    (void)memory;
#endif
    it->second();
    return done();
}
