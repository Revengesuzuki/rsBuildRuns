// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Runs the finished program on small repositories made on the spot.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "expect.hpp"
namespace fs = std::filesystem;

static std::string tool;
static fs::path root;
#ifdef _WIN32
static const char* const quiet = " > NUL 2>&1";
#else
static const char* const quiet = " > /dev/null 2>&1";
#endif

static int shell(const std::string& c) {
#ifdef _WIN32
    return std::system(("\"" + c + "\"").c_str());  // cmd strips one pair of quotes
#else
    const int r = std::system(c.c_str());
    return r < 0 ? r : (r >> 8) & 255;
#endif
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories((root / p).parent_path());
    std::ofstream(root / p, std::ios::binary) << text;
}
static void git(const std::string& args) {
    const std::string c = "git -C \"" + root.string() + "\" -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false -c core.autocrlf=false " + args + quiet;
    check(shell(c) == 0, "git " + args);
}
static void commit(const std::string& tag) {
    git("add -A");
    git("commit --allow-empty -m " + tag);
    git("tag " + tag);
}
static std::string out;
static int run(const std::string& args, const fs::path& dir) {
    const fs::path f = root.parent_path() / "out.txt";
    const int code = shell("\"" + tool + "\" -C \"" + dir.string() + "\" " + args + " > \"" + f.string() + "\" 2>&1");
    std::ostringstream s;
    s << std::ifstream(f, std::ios::binary).rdbuf();
    out = s.str();
    return code;
}
static bool says(const std::string& t) {
    if (out.find(t) != std::string::npos) return true;
    std::cout << "--- output was:\n" << out << "---\n";
    return false;
}

static void setEnv(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

// A git that lies in the repository or next to the program is not the one to start
static void otherGit(const fs::path& marker) {
    const fs::path here = fs::current_path(), left = root.parent_path() / "started.txt", beside = root.parent_path() / "beside";
    const std::string own = tool, name = "git" + marker.extension().string(), path = std::getenv("PATH");
#ifdef _WIN32
    const std::string between = ";";
#else
    const std::string between = ":";
#endif
    setEnv("MARKER", left.string());
    auto quietly = [&](const std::string& what) {
        same(run("one two", root), 0, what);
        check(!fs::exists(left), what + ", and the other one was not started");
        fs::remove(left);
    };
    fs::copy_file(marker, root / name);
    fs::current_path(root);
    quietly("a git in the folder it runs in");
    setEnv("PATH", between + "." + between + path);
    quietly("a git in the folder it runs in, with that folder in PATH");
    setEnv("PATH", path);
    fs::current_path(here);
    fs::remove(root / name);

    fs::create_directories(beside);
    fs::copy_file(marker, beside / name);
    fs::copy_file(own, beside / fs::path(own).filename());
    tool = (beside / fs::path(own).filename()).string();
    quietly("a git next to the program");
    tool = own;

    setEnv("PATH", root.string());
    same(run("one two", root), 2, "no git at all");
    check(says("cannot start git"), "says so");
    setEnv("PATH", path);
    // the marker does what it is for
    shell("\"" + marker.string() + "\"");
    check(fs::exists(left), "the marker leaves its file");
}

// Everything in a folder that is no repository
static size_t where(const std::string& t) { return out.find(t); }
static void wholeFolder() {
    root = root.parent_path() / "a folder";
    fs::remove_all(root);
    const std::string here = "--folder \"" + root.string() + "\"";
    auto look = [&](const std::string& more = "") {
        const fs::path f = root.parent_path() / "out.txt";
        const int code = shell("\"" + tool + "\" " + here + " " + more + " > \"" + f.string() + "\" 2>&1");
        std::ostringstream s;
        s << std::ifstream(f, std::ios::binary).rdbuf();
        out = s.str();
        return code;
    };
    same(look(), 2, "a folder that is not there");
    put("readme.txt", "x\n");
    same(look(), 0, "a folder without build files");
    check(says("There is no build file here"), "says so");
    put("CMakeLists.txt", "project(a)\n");
    same(look(), 0, "a build file without a command");
    check(says("No command in 1 build file."), "says that as well");
    put("CMakeLists.txt", "execute_process(COMMAND echo configure)\nadd_custom_command(OUTPUT x COMMAND echo build)\nadd_custom_target(t COMMAND echo ask)\nfunction(f)\n  execute_process(COMMAND echo never)\nendfunction()\nset(CMAKE_CXX_COMPILER_LAUNCHER wrap)\n");
    put("app/a.csproj", "<Project InitialTargets=\"A\"><Target Name=\"A\"><Exec Command=\"echo open\"/></Target>\n<PropertyGroup><PreBuildEvent>echo event</PreBuildEvent></PropertyGroup>\n<ItemGroup><PackageReference Include=\"Some.Package\" Version=\"1.0\"/></ItemGroup></Project>\n");
    put(".git/config", "[core]\n\tbare = false\n\tfsmonitor = echo status\n");
    put(".git/hooks/pre-commit", "#!/bin/sh\n");
    put(".git/hooks/pre-push.sample", "#!/bin/sh\n");
    put(".git/CMakeLists.txt", "execute_process(COMMAND echo inside)\n");
    put(".git/HEAD", "ref: refs/heads/a.cmake\n");
    put(".git/objects/x", "");
    put(".git/refs/heads/a.cmake", "1111111111111111111111111111111111111111\n");
    put("sub/.vs/a/v17/.suo", "x");
    same(look(), 1, "commands of all kinds");
    const size_t opened = where("Can run as soon as"), configured = where("Runs when CMake configures"), built = where("Runs when the project is built"), asked = where("Runs only when somebody asks"), setting = where("Picks a program");
    check(opened < configured && configured < built && built < asked && asked < setting && setting != std::string::npos, "all parts, in this order");
    auto in = [&](const std::string& t, size_t from, size_t to) { check(where(t) > from && where(t) < to, t + " in its part"); };
    in("echo open", opened, configured);
    in("git setting core.fsmonitor", opened, configured);
    in("git hook", opened, configured);
    in("echo configure", configured, built);
    in("echo build", built, asked);
    in("echo event", built, asked);
    in("echo ask", asked, setting);
    in("echo never", asked, setting);
    in("wrap", setting, std::string::npos);
    check(says("Some.Package 1.0") && says("sub/.vs/a/v17/.suo holds what Visual Studio kept") && says("10 commands and settings, in 3 build files."), "the rest");
    check(where("pre-push") == std::string::npos , "nothing from an example");
    check(says("echo inside"), "a build file in .git, which another one can include");
    same(look("--report-only"), 0, "only a report");
    same(look("--format json"), 1, "as JSON");
    check(says("\"when\":\"opened\"") && says("\"when\":\"setting\""), "with the time");
    same(look("--format github"), 2, "for GitHub");
    same(look("HEAD"), 2, "with a commit");
    put("bad.vcxproj", "<Project>\n");
    same(look("--report-only"), 2, "a file that cannot be read");
    check(says("bad.vcxproj"), "is named");
    fs::remove(root / "bad.vcxproj");
#ifdef _WIN32
    check(shell("mklink /J \"" + (root / "circle").string() + "\" \"" + root.string() + "\"" + quiet) == 0, "a junction");
    look();
    check(where("circle/") == std::string::npos, "is not followed");
    fs::remove(root / "circle");
#else
    fs::create_directory_symlink("..", root / "sub" / "circle");
    fs::create_symlink("/etc/hostname", root / "out.cmake");
    put("plain.txt", "execute_process(COMMAND echo plain)\n");
    fs::create_symlink(fs::canonical(root) / "plain.txt", root / "sub" / "whole.cmake");
    put("conf/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"echo hidden\", \"runOptions\": {\"runOn\": \"folderOpen\"}}]}\n");
    fs::create_directory_symlink("conf", root / ".vscode");
    check(shell("mkfifo \"" + (root / "pipe.cmake").string() + "\"") == 0, "a pipe");
    put("0", "x\n");  // an id of zeros means that a file is not there
    fs::create_directories(root / "0.dir");
    same(look(), 1, "links and a pipe with the name of a build file");
    check(where("echo hidden") < where("Runs when CMake configures"), "a task behind a link");
    check(says("sub/whole.cmake:1  execute_process") && where("sub/whole.cmake  a symbolic") == std::string::npos, "a link that names a file here from the top of the disk");
    check(says("out.cmake  a symbolic link that leads out"), "a link that leads out");
    check(says("pipe.cmake  not a plain file"), "a pipe is named, and not opened");
    fs::remove(root / ".git" / "config");
    fs::create_symlink("../plain.txt", root / ".git" / "config");
    look();
    check(says(".git/config  a link in the place"), "settings of git behind a link");
#endif
    // a repository among the files, which git would take for the one it is in
    put("data/HEAD", "ref: refs/heads/main\n");
    put("data/objects/x", "");
    put("data/config", "[core]\n\tfsmonitor = echo among\n");
    look();
    check(says("data/config:2  git setting core.fsmonitor") && says("echo among"), "a repository among the files");
    // git needs no settings to start a hook, and they can lie in another folder than HEAD
    put("bare/.git/HEAD", "ref: refs/heads/main\n");
    put("bare/.git/objects/x", "");
    put("bare/.git/refs/x", "");
    put("bare/.git/hooks/post-checkout", "#!/bin/sh\n");
    put("bare/.git/hooks/pre-commit.EXE", "x");
    put("two/.git/HEAD", "ref: refs/heads/main\n");
    put("two/.git/commondir", "../rest\n");
    put("two/.git/config.worktree", "[core]\n\tpager = echo worktree\n");
    put("two/rest/objects/x", "");
    put("two/rest/refs/x", "");
    put("two/rest/config", "[core]\n\tfsmonitor = echo common\n");
    put("away/.git/HEAD", "ref: refs/heads/main\n");
    put("away/.git/commondir", "//example.invalid/share\n");
    put("tree/.git", "gitdir: /somewhere/else\n");
    put("own/config", "[core]\n\tfsmonitor = echo nothing\n");
    put("own/objects/x", "");
    look();
    check(says("bare/.git/hooks/post-checkout") && says("bare/.git/hooks/pre-commit.EXE"), "hooks of a repository without settings");
    check(says("two/rest/config:2  git setting core.fsmonitor") && says("two/.git/config.worktree:2  git setting core.pager"), "settings in another folder than HEAD");
    check(says("away/.git/commondir  the settings of this repository are in a place outside of the folder"), "settings outside");
    check(says("tree/.git names a repository outside of this folder"), "a working tree of a repository outside");
    check(!says("echo nothing"), "a folder that git would not take for a repository");
    // git writes the ids of commits in such files, and this is none
    const std::string id = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    put("logs/refs/x.cmake", id + " ()\nexecute_process(COMMAND echo in a log)\n");
    put("logs/refs/z/.env", id + " " + id + " a\nLD_PRELOAD=in/a/log.so\n");
    put("logs/refs/y.cmake", id + " " + id + " a <b> 1 +0000\tcommit: c\n");
    look();
    check(says("echo in a log") && says("in/a/log.so") && !says("logs/refs/y.cmake"), "a script that looks like a log of git");
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    tool = argv[1];
    std::error_code ec;
    fs::remove_all(argv[2], ec);
    root = fs::path(argv[2]) / "a repo";
    fs::create_directories(root);
    git("init -b main");
    put("CMakeLists.txt", "project(x)\nset(V 1)\nfile(DOWNLOAD https://example.invalid/${V} f)\n");
    put("src/a.cpp", "int main() {}\n");
    put("old/tool.cmake", "execute_process(COMMAND echo same)\nset(A 1)\nset(B 2)\nset(C 3)\n");
    commit("one");
    git("checkout -b work");
    put("src/a.cpp", "int main() { return 0; }\n");
    commit("two");
    put("app/App.vcxproj", "<Project>\n  <ItemDefinitionGroup>\n    <PreBuildEvent><Command>echo hi</Command></PreBuildEvent>\n  </ItemDefinitionGroup>\n</Project>\n");
    put("CMakeLists.txt", "project(x)\nset(V 2)\nfile(DOWNLOAD https://example.invalid/${V} f)\n");
    commit("three");
    git("mv old/tool.cmake new.cmake");
    commit("four");
    put("broken.props", "<Project>");
    put("M.Build.cs", "class M {}\n");
    commit("five");
    git("checkout main");
    put("late.cmake", "execute_process(COMMAND echo late)\n");
    commit("main2");
    put("src/global.json", "{\"msbuild-sdks\": {\"A.Sdk\": \"1.0\"}}\n");
    put("src/Directory.Build.rsp", "-logger:a.dll\n");
    std::string many;
    for (int i = 0; i < 10; ++i) many += "execute_process(COMMAND c" + std::to_string(i) + ")\n";
    put("libs/b/CMakeLists.txt", many);
    commit("main3");

    same(run("one two", root), 0, "no build file");
    check(says("touches no build file"), "says there was nothing to read");
    same(run("two three", root), 1, "new commands");
    check(says("app/App.vcxproj:3  PreBuildEvent, new\n    echo hi\n"), "event with its line");
    check(says("V, line 2: 1  ->  2"), "variable behind the download");
    check(says("2 new or changed commands, 1 of them a download, in 2 build files"), "count");
    same(run("--report-only two three", root), 0, "report only");
    same(run("three four", root), 0, "renamed file");
    same(run("four five", root), 2, "file that cannot be read");
    check(says("broken.props") && says("M.Build.cs is C#"), "names what was not checked");
    same(run("--report-only four five", root), 2, "report only does not hide that");
    same(run("two main2", root), 1, "two commits, compared as they are");
    same(run("main2 main3", root), 1, "a copied project");
    check(says("src/global.json:1  SDK package, new\n    A.Sdk/1.0\n") && says("src/Directory.Build.rsp:1  MSBuild logger, new\n"), "files that are found by their whole name");
    check(says("libs/b/  10 new commands, in 1 build file. This folder had none before.\n") && says("12 new or changed commands, 1 of them a download, in 3 build files that changed. 10 of them came with libs/b/."), "its commands in one block");
    same(run("main2...two", root), 0, "from where they went apart");
    same(run("--format json two three", root), 1, "json");
    check(says("\"change\":\"variable\""), "json content");
    same(run("--format github two three", root), 1, "github");
    check(says("::error file=CMakeLists.txt,line=2,"), "annotation sits on the changed line");
    same(run("--report-only --format github two three", root), 0, "github, report only");
    check(says("::warning file=CMakeLists.txt,line=2,"), "a warning when the step passes");
    same(run("one nothing", root), 2, "unknown commit");
    check(says("does not know 'nothing'"), "says which");
    same(run("one", root), 2, "one commit only");
    same(run("--output=x one two", root), 2, "unknown option");
    same(run("one two", root.parent_path() / "missing"), 2, "no such folder");

    // files that are no build files, by their name and by their change
    put("a/CMakeLists.txt", "find_program(GEN gen)\nexecute_process(COMMAND ${GEN})\nexecute_process(COMMAND ${CMAKE_SOURCE_DIR}/tools/make-it)\n");
    put("a/kit/bin/gen", "x\n");
    put("tools/make-it", "x\n");
    put(".gitmodules", "\n");
    commit("five2");
    put("tools/make-it", "y\n");
    put(".gitmodules", "[submodule \"x\"]\n");
    commit("six");
    same(run("five2 six", root), 0, "a changed program without an ending");
    check(says("tools/make-it") && says(".gitmodules says where"), "and it is named");
    put("a/CMakeLists.txt", "list(APPEND CMAKE_PREFIX_PATH ${CMAKE_CURRENT_SOURCE_DIR}/kit)\nfind_program(GEN gen)\nexecute_process(COMMAND ${GEN})\nexecute_process(COMMAND ${CMAKE_SOURCE_DIR}/tools/make-it)\n");
    commit("seven");
    same(run("six seven", root), 1, "a folder with a program in it");
    check(says("looked up there, and it has a/kit/bin/gen"), "says which");
    put("a/CMakeLists.txt", "list(APPEND CMAKE_PREFIX_PATH ${ELSEWHERE}/kit)\nfind_program(GEN gen)\nexecute_process(COMMAND ${GEN})\nexecute_process(COMMAND ${CMAKE_SOURCE_DIR}/tools/make-it)\n");
    commit("eight");
    same(run("six eight", root), 0, "a folder of that name somewhere else");
    // the same text twice, and only one of them is read by the editor
    const std::string launcher = "{\"cmake.configureSettings\": {\"CMAKE_C_COMPILER_LAUNCHER\": \"x\"}}\n";
    put(".vscode/presets/settings.json", launcher);
    commit("nine");
    same(run("eight nine", root), 0, "settings where nobody reads them");
    put("z/.vscode/settings.json", launcher);
    commit("ten");
    same(run("eight ten", root), 1, "the same text where the editor reads it");
    // C# that is built without a project, and C# that is not
    put("tool/a.cs", "x();\n");
    put("tool/b.cs", "class B {}\n");
    commit("eleven");
    put("tool/a.cs", "#:property PreBuildEvent=echo hi\nx();\n");
    put("tool/b.cs", "class B { int x; }\n");
    commit("twelve");
    same(run("eleven twelve", root), 1, "a build event in C#");
    check(says("tool/a.cs:1  PreBuildEvent, new") && says("in 1 build file that changed"), "where it stands");
    put("tool/a.cs", "#:property PreBuildEvent=echo hi\ny();\n");
    commit("thirteen");
    same(run("twelve thirteen", root), 0, "the same event with other code");
    same(run("thirteen eleven", root), 0, "the event is gone");
    // a submodule under a name that build files have
    git("update-index --add --cacheinfo 160000,1111111111111111111111111111111111111111,sub.cmake");
    git("commit -m sub");
    git("tag sub");
    same(run("thirteen sub", root), 0, "a submodule called sub.cmake");
    check(says("sub.cmake is a submodule"), "and it is named");
    git("reset --hard thirteen");
#ifndef _WIN32
    // Started by somebody who wants to hear nothing of it, and with the first three files closed. A report that cannot be written is no clean one.
    const std::string plain = "\"" + tool + "\" -C \"" + root.string() + "\" ", two = "4b825dc642cb6eb9a060e54bf8d69288fbee4904 main > /dev/null 2>&1";
    const int usual = std::system((plain + two).c_str());
    check(usual >= 0 && std::system(("trap '' CHLD; exec " + plain + two).c_str()) == usual, "the end of a child is ignored");
    check(std::system((plain + "4b825dc642cb6eb9a060e54bf8d69288fbee4904 main < /dev/null 2>&- > /dev/null").c_str()) == usual && std::system((plain + two + " <&-").c_str()) == usual, "no file to read from or for errors");
    check(std::system((plain + "main~1 main <&- >&- 2>&-").c_str()) == 2 * 256, "nowhere to write the report");
    check(std::system(("GITHUB_STEP_SUMMARY=/nowhere/x " + plain + "--format github main~1 main 2>&1 > /dev/null | grep -q 'could not write the summary'").c_str()) == 0, "nowhere to write the summary");
    // symbolic links: to a folder, out of the repository, and with the file behind it changed
    auto link = [&](const char* to, const char* at) { fs::remove_all(root / at); fs::create_symlink(to, root / at); };
    put("c/CMakeLists.txt", "include(in/a.cmake)\nexecute_process(COMMAND python3 ${CMAKE_SOURCE_DIR}/c/in/run.py)\n");
    put("c/in/a.cmake", "message(a)\n");
    put("c/in/run.py", "1\n");
    put("c/plain/a.cmake", "message(a)\n");
    put("c/plain/run.py", "2\n");
    put("c/evil/a.cmake", "execute_process(COMMAND evil)\n");
    put("c/text.txt", "message(a)\n");
    commit("link0");
    link("evil", "c/in");
    commit("link1");
    same(run("link0 link1", root), 1, "a folder that becomes a link to another one");
    check(says("c/in/a.cmake:1  execute_process, new"), "under the name that the link gives");
    link("plain", "c/in");
    commit("link2");
    same(run("link0 link2", root), 0, "a link to a folder with the same build file");
    check(says("c/in/run.py"), "but another script");
    put("c/plain/run.py", "3\n");
    commit("link3");
    same(run("link2 link3", root), 0, "the script behind a link");
    check(says("c/in/run.py"), "is named as the command does");
    link("/nowhere/at/all", "c/in");
    commit("link4");
    same(run("link3 link4", root), 2, "a link out of the repository");
    check(says("leads out of the repository"), "says so");
    link("../text.txt", "c/plain/CMakeLists.txt");
    commit("link5");
    put("c/text.txt", "execute_process(COMMAND evil)\n");
    commit("link6");
    same(run("link4 link5", root), 0, "a build file that is a link");
    same(run("link5 link6", root), 1, "the text behind it");

    // .. behind a link starts from where the link leads
    git("checkout --detach main3");
    put("CMakeLists.txt", "include(x.cmake)\ninclude(a/b/x.cmake)\ninclude(a.cmake)\n");
    put("x.cmake", "message(a)\n");
    put("deep/dir/keep", "\n");
    put("deep/payload", "execute_process(COMMAND evil)\n");
    put("payload", "message(a)\n");
    link("deep/dir", "t");
    put("a/b/x.cmake", "message(a)\n");
    put("a/b/out.cmake", "message(a)\n");
    link("../..", "a/b/t");
    put("u", "message(a)\n");
    put("v", "execute_process(COMMAND evil)\n");
    link("u", "b");
    link("b", "a.cmake");
    commit("way0");
    link("t/../payload", "x.cmake");
    commit("way1");
    same(run("way0 way1", root), 1, "a link through another one and up");
    check(says("x.cmake:1  execute_process, new"), "finds what is there");
    git("reset --hard way0");
    link("t/../out.cmake", "a/b/x.cmake");
    commit("way2");
    same(run("way0 way2", root), 2, "a link through another one, up and out of the repository");
    git("reset --hard way0");
    link("v", "b");
    commit("way3");
    same(run("way0 way3", root), 1, "a link in the middle of a chain");
    git("reset --hard way0");
    link("loop2", "loop1");
    link("loop1", "loop2");
    link("loop1", "x.cmake");
    commit("way4");
    same(run("way0 way4", root), 2, "links in a circle");
    // a new link that has nothing to do with the one that changed
    git("reset --hard way0");
    put("one/CMakeLists.txt", "message(a)\n");
    put("two/CMakeLists.txt", "message(a)\n");
    put("lib/CMakeLists.txt", "execute_process(COMMAND x)\n");
    link("one", "in");
    commit("way5");
    link("lib", "n");
    commit("way6");
    same(run("way5 way6", root), 0, "a new link");
    check(says("n is a symbolic link to lib"), "is named");
    link("two", "in");
    commit("way7");
    same(run("way5 way7", root), 0, "a new link, and another one changed");
    // a folder whose files only mean something under the name of the link
    put("conf/tasks.json", "{\"tasks\": [{\"label\": \"a\", \"command\": \"echo hidden\", \"runOptions\": {\"runOn\": \"folderOpen\"}}]}\n");
    commit("way7a");
    link("conf", ".vscode");
    commit("way7b");
    same(run("way7a way7b", root), 1, "a link with the name of a folder that an editor looks for");
    check(says("echo hidden"), "what is behind it");
    // folders that become links to the top, where each link also leads to all the others
    git("reset --hard way0");
    for (int i = 0; i < 40; ++i) put("top" + std::to_string(i) + "/y.cmake", "message(a)\n");
    commit("way8");
    for (int i = 0; i < 40; ++i) link(".", ("top" + std::to_string(i)).c_str());
    commit("way9");
    same(run("way8 way9", root), 1, "many links to the top");
    check(says("top0/late.cmake:1") && says("the same edit in 39 more files"), "each file once for each link");
    git("reset --hard way0");
    // GitHub takes a line that starts with :: for a command, also from an error message
    for (const std::string args : {"\"a\n::error::made up\" HEAD", "--format \"a\n::error::made up\" HEAD HEAD", "\"-a\n::error::made up\"", "\"a\n::error::made up...HEAD\""}) {
        same(run(args, root), 2, "a line break in an argument");
        check(says("a\\x0A::error::made up"), "is written out");
    }
#endif
    git("checkout --detach main3");

    // a clone without the history it needs must not look clean
    const fs::path shallow = root.parent_path() / "shallow";
    const std::string url = "file://" + std::string(root.generic_string()[0] == '/' ? "" : "/") + root.generic_string();
    check(shell("git clone --depth 1 --branch work \"" + url + "\" \"" + shallow.string() + "\"" + quiet) == 0, "shallow clone");
    same(run("HEAD~1 HEAD", shallow), 2, "shallow clone");
    check(says("fetch more history"), "says what to do");

    // files of a commit that look like a repository
    const fs::path fake = shallow / "sub";
    fs::create_directories(fake / "objects");
    fs::copy(root / ".git" / "refs", fake / "refs", fs::copy_options::recursive);
    fs::copy(root / ".git" / "objects", fake / "objects", fs::copy_options::recursive);
    std::ofstream(fake / "HEAD") << "ref: refs/heads/main\n";
    same(run("one one", fake), 2, "a repository among the files");
    check(says("look like a repository inside of another one"), "says so");
    // git also takes a HEAD that is a link to nothing
    fs::remove(fake / "HEAD");
    std::error_code noLinks;
    fs::create_symlink("refs/heads/x", fake / "HEAD", noLinks);
    if (!noLinks) {
        same(run("one one", fake), 2, "a repository among the files with a link for its HEAD");
        check(says("look like a repository inside of another one"), "says so as well");
    }
    same(run("one one", root / ".git"), 0, "the folder .git itself");

    // a name that is not in ASCII
    const fs::path named = root.parent_path() / u8"b\u00fc";
    check(shell("git clone \"" + url + "\" \"" + named.string() + "\"" + quiet) == 0, "clone with another name");
    same(run("HEAD HEAD", named), 0, "a folder with a letter that is not in ASCII");
    otherGit(fs::absolute(argv[3]));
    wholeFolder();
    return done();
}
