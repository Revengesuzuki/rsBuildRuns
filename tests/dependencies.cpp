// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// What a new version of a dependency brings, and the ways to make that do harm. Nothing here uses the network: the
// hosts are repositories in a folder, and the program itself only gets addresses that it has to refuse.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "accept.hpp"
#include "check.hpp"
#include "dependencies.hpp"
#include "expect.hpp"
#include "limits.hpp"
#include "report.hpp"
namespace fs = std::filesystem;

static fs::path top;  // project, hosts and tmp are in it
static std::string tool;

static int shell(const std::string& c) {
#ifdef _WIN32
    return std::system(("\"" + c + "\"").c_str());
#else
    const int r = std::system(c.c_str());
    return r < 0 ? r : (r >> 8) & 255;
#endif
}
static void environment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}
static std::string get(const fs::path& p) {
    std::ostringstream s;
    s << std::ifstream(p, std::ios::binary).rdbuf();
    return s.str();
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string git(const fs::path& in, const std::string& args) {
    const fs::path said = top / "git.txt";
    const std::string c = "git -C \"" + in.string() + "\" -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false -c tag.gpgsign=false -c core.autocrlf=false -c protocol.file.allow=always -c gc.auto=0 -c maintenance.auto=false -c advice.detachedHead=false " + args + " > \"" + said.string() + "\" 2>&1";
    if (const int code = shell(c)) check(false, "git " + args + " gave " + std::to_string(code) + ": " + get(said));
    std::string o = get(said);
    while (!o.empty() && (o.back() == '\n' || o.back() == '\r')) o.pop_back();
    return o;
}
static std::string commit(const fs::path& in) {
    git(in, "add -A");
    git(in, "commit --allow-empty -q -m x");
    return git(in, "rev-parse HEAD");
}
static void fresh(const fs::path& p) {
#ifdef _WIN32
    if (fs::exists(p)) for (auto& e : fs::recursive_directory_iterator(p)) fs::permissions(e.path(), fs::perms::owner_all, fs::perm_options::add);
#endif
    fs::remove_all(p);
    fs::create_directories(p);
}
static void repository(const fs::path& p) {
    fresh(p);
    git(p, "init -q");
    git(p, "checkout -q -b main");
    git(p, "config uploadpack.allowFilter true");
    git(p, "config uploadpack.allowAnySHA1InWant true");
}
// Everything below a folder, with what is in it
static std::map<std::string, std::string> all(const fs::path& p) {
    std::map<std::string, std::string> out;
    for (auto& e : fs::recursive_directory_iterator(p)) out[e.path().string()] = e.is_regular_file() ? get(e.path()) : "";
    return out;
}
// The first thing that differs, for the message
static std::string other(const std::map<std::string, std::string>& was, const fs::path& p) {
    const auto now = all(p);
    for (auto& [n, text] : was) if (!now.count(n)) return " (gone: " + n + ")"; else if (now.at(n) != text) return " (changed: " + n + ")";
    for (auto& [n, text] : now) if (!was.count(n)) return " (new: " + n + ")";
    return "";
}
static bool nothingLeft() { return fs::is_empty(top / "tmp"); }

static Way way() {
    Way w;
    w.protocol = "file";
    w.to = [](const std::string& known) { return "file://" + std::string(top.generic_string()[0] == '/' ? "" : "/") + (top / "hosts").generic_string() + known.substr(known.rfind('/')); };
    return w;
}
// The home folder that the program finds, with settings in it that would run something. The commands of this test get an empty one.
static void home(const char* name) {
    for (auto* n : {"HOME", "USERPROFILE"}) environment(n, (top / name).string());
}
static Report look(const std::string& from, const std::string& to, const Way& w = way(), const std::string& accepted = "") {
    home("home");
    Git g((top / "project").string());
    ReadCache cache;
    const std::string a = g.tree(from), b = g.tree(to);
    Report r = check(g, a, b, cache, accepted, true);
    findModules(g, a, b, r);
    lookInto(r, accepted, w);
    home("empty");
    check(nothingLeft(), "a folder was left behind");
    return r;
}
static std::string why(const Report& r) { return r.dependencies.size() == 1 && !r.dependencies[0].report ? r.dependencies[0].bump.why : "looked into " + std::to_string(r.dependencies.size()) + "\n" + asText(r); }
static bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

static std::string declares(const std::string& version, const std::string& address = "https://github.com/o/lib.git") {
    return "project(a)\nFetchContent_Declare(lib GIT_REPOSITORY " + address + " GIT_TAG " + version + ")\nFetchContent_MakeAvailable(lib)\n";
}
// The report about a project that changes its CMakeLists.txt like this
static Report change(const std::string& before, const std::string& after, const Way& w = way(), const std::string& accepted = "") {
    const fs::path p = top / "project";
    put(p / "CMakeLists.txt", before);
    const std::string a = commit(p);
    put(p / "CMakeLists.txt", after);
    return look(a, commit(p), w, accepted);
}

static void names() {
    for (auto& [given, want] : std::map<std::string, std::string>{
             {"https://github.com/fmtlib/fmt", "https://github.com/fmtlib/fmt"}, {"https://GitHub.com/fmtlib/fmt.git", "https://github.com/fmtlib/fmt"}, {"https://github.com/fmtlib/fmt/", "https://github.com/fmtlib/fmt"},
             {"https://gitlab.com/a/b/c.git", "https://gitlab.com/a/b/c"}, {"https://codeberg.org/a/b", "https://codeberg.org/a/b"}, {"https://bitbucket.org/a/b", "https://bitbucket.org/a/b"}}) same(knownAddress(given), want, given);
    for (std::string bad : {"", "ext::sh -c evil", "file:///etc", "/etc", "../x", "http://github.com/a/b", "git://github.com/a/b", "ssh://github.com/a/b", "git@github.com:a/b", "--upload-pack=evil", "-uevil", "https://10.0.0.1/a/b",
             "https://localhost/a/b", "https://169.254.169.254/latest/meta-data", "https://[::1]/a/b", "https://github.com.evil.example/a/b", "https://evil.example/github.com/a/b", "https://github.com@evil.example/a/b", "https://u:p@github.com/a/b",
             "https://github.com:8443/a/b", "https://github.com/a/b?x=y", "https://github.com/a/b#x", "https://github.com/a/../b", "https://github.com/a", "https://github.com", "https://github.com//a/b", "https://github.com/a/b/c", "https://github.com/a/b c",
             "https://github.com/a/b\n", "https://github.com/a/-b", "https://github.com/-a/b", "https://github.com/a/.git", "https://github.com/a/%2e%2e", "https://github.com/a/b\\c", "https://github.com/a/$(evil)", "https://github.com/a/b;evil", "https:/github.com/a/b",
             "https://github\u0000.com/a/b", "https://g\u0456thub.com/a/b", "https://github.com./a/b", "ext::https://github.com/a/b", "https://gist.github.com/a/b"}) same(knownAddress(bad), std::string(), "not a known address: " + bad);
    same(knownAddress("https://github.com/a/" + std::string(1000, 'b')), std::string(), "a long address");

    for (auto* good : {"v1.0", "1.0", "release-1.2.3", "feature/x", "main", "4.x", "v1.0+build"}) check(plainVersion(good), std::string("a version: ") + good);
    for (std::string bad : {"", "-x", "--upload-pack=evil", "--exec=evil", "a b", "a\nb", "a:b", "+a:b", "a^{}", "a~1", "a..b", "a@{1}", "*", "refs/*", "a?", "a[b", "a\\b", ".a", "a/.b", "a.lock", "/a", "a/", "a//b", "$(evil)", "`evil`", "a;evil", "a|b", "\u0456"})
        check(!plainVersion(bad), "not a version: " + bad);
    check(!plainVersion(std::string(300, 'a')), "a long version");

    using Two = std::pair<std::string, std::string>;
    for (auto& [given, want] : std::map<std::string, Two>{
             {"https://github.com/o/lib/archive/refs/tags/v1.0.tar.gz", {"https://github.com/o/lib", "refs/tags/v1.0"}}, {"https://github.com/o/lib/archive/v1.0.zip", {"https://github.com/o/lib", "v1.0"}},
             {"https://codeload.github.com/o/lib/tar.gz/refs/tags/v1.0", {"https://github.com/o/lib", "refs/tags/v1.0"}}, {"https://gitlab.com/o/g/lib/-/archive/v1.0/lib-v1.0.tar.gz", {"https://gitlab.com/o/g/lib", "v1.0"}},
             {"https://github.com/o/lib/releases/download/v1.0/lib.zip", {}}, {"https://evil.example/o/lib/archive/v1.0.zip", {}}, {"https://github.com/o/lib/archive/../../x/y/archive/v1.zip", {}}})
        check(behindArchive(given) == want, "behind " + given + ": " + behindArchive(given).first + " " + behindArchive(given).second);
}

// Addresses and names from a pull request, given to the finished program
static void refuses() {
    const fs::path p = top / "project", mark = top / "mark";
    const std::string touch = "touch " + mark.generic_string(), one(40, '1'), two(40, '2');
    for (std::string address : {"ext::sh -c \"" + touch + "\"", "--upload-pack=" + touch, "file://" + (top / "hosts/lib").generic_string(), (top / "hosts/lib").generic_string(), std::string("https://127.0.0.1:1/o/lib.git"), std::string("https://u:secret@github.com/o/lib.git"), "https://github.com/o/$(" + touch + ")"}) {
        repository(p);
        std::string quoted;
        for (char c : address) quoted += std::string(c == '"' || c == '\\' || c == '$' ? "\\" : "") + c;
        put(p / "CMakeLists.txt", declares("v1", "\"" + quoted + "\""));
        commit(p);
        put(p / "CMakeLists.txt", declares("v2", "\"" + quoted + "\""));
        commit(p);
        const auto was = all(p);
        home("home");
        const int code = shell("\"" + tool + "\" -C \"" + p.string() + "\" --dependencies HEAD~1 HEAD > \"" + (top / "out.txt").string() + "\" 2>&1");
        home("empty");
        const std::string out = get(top / "out.txt");
        check(code == 1 && has(out, "not looked into"), address + " gave " + std::to_string(code) + "\n" + out);
        check(!fs::exists(mark), address + " ran something");
        check(all(p) == was, address + ": the repository is another one now" + other(was, p));
        check(nothingLeft(), address + ": a folder was left behind");
    }
    // the same for submodules. The commits need not be there, git only keeps their ids.
    for (std::string url : {"ext::sh -c \\\"" + touch + "\\\"", std::string("-u./evil"), std::string("../../../../etc"), std::string("https://127.0.0.1:1/o/lib")}) {
        repository(p);
        put(p / ".gitmodules", "[submodule \"lib\"]\n\tpath = lib\n\turl = \"" + url + "\"\n");
        git(p, "add .gitmodules");
        git(p, "update-index --add --cacheinfo 160000," + one + ",lib");
        git(p, "commit -q -m a");
        git(p, "update-index --cacheinfo 160000," + two + ",lib");
        git(p, "commit -q -m b");
        const auto was = all(p);
        home("home");
        const int code = shell("\"" + tool + "\" -C \"" + p.string() + "\" --dependencies HEAD~1 HEAD > \"" + (top / "out.txt").string() + "\" 2>&1");
        home("empty");
        const std::string out = get(top / "out.txt");
        check(code == 0 && has(out, "1 dependency was not looked into"), url + " gave " + std::to_string(code) + "\n" + out);
        check(!fs::exists(mark) && nothingLeft(), url + " did something");
        check(all(p) == was, url + ": the repository is another one now" + other(was, p));
    }
}

static void stopsInTime(const char* self) {
#ifndef _WIN32
    // a host that never answers
    Way slow = way();
    slow.protocol = "ext";
    slow.to = [](const std::string&) { return std::string("ext::sleep 60"); };
    slow.one = std::chrono::seconds(1);
    check(has(why(change(declares("v1"), declares("v2"), slow)), "takes too long"), "a host that never answers");
    // and a program that is ended meanwhile, by its own limit or from outside
    for (std::string how : {"limit", "TERM", "HUP"}) {
        // a shell starts what it puts in the background without Ctrl+C, so that one is not tried here
        const std::string run = "\"" + std::string(self) + "\" \"" + tool + "\" \"" + top.string() + "\" ";
        const int code = shell(how == "limit" ? run + "limit 2> /dev/null" : run + "wait & sleep 1.5; ls \"" + (top / "tmp").string() + "\" | grep -q rsbuildruns || exit 99; kill -" + how + " $!; wait $!");
        check(code == (how == "limit" ? 2 : how == "TERM" ? 143 : 129), how + " gave " + std::to_string(code));
        check(nothingLeft(), how + ": a folder was left behind");
    }
#else
    (void)self;
#endif
    Way none = way();
    none.one = std::chrono::seconds(0);
    check(has(why(change(declares("v1"), declares("v2"), none)), "takes too long"), "no time at all");
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    tool = argv[1];
    top = argv[2];
#ifndef _WIN32
    if (argc == 4) {
        deleteWhenStopped();
        const std::string how = argv[3];
        if (how == "limit") limit(std::chrono::seconds(2), 4096);
        Way slow = way();
        slow.protocol = "ext";
        slow.to = [](const std::string&) { return std::string("ext::sleep 60"); };
        look("HEAD~1", "HEAD", slow);
        return 0;
    }
#endif
    fresh(top);
    fs::create_directories(top / "tmp");
    fs::create_directories(top / "empty");
    home("empty");
    for (auto* n : {"GIT_CONFIG_GLOBAL", "GIT_CONFIG_COUNT", "XDG_CONFIG_HOME"}) {
#ifdef _WIN32
        _putenv_s(n, "");
#else
        unsetenv(n);
#endif
    }
    for (auto* n : {"TMPDIR", "TMP", "TEMP"}) environment(n, (top / "tmp").string());
    // settings of the user that would run something or send git elsewhere
    const std::string mark = (top / "mark").generic_string();
    put(top / "home/.gitconfig", "[core]\n\tfsmonitor = \"touch " + mark + "\"\n\thooksPath = " + (top / "hooks").generic_string() + "\n\taskPass = \"touch " + mark + "\"\n[credential]\n\thelper = \"!touch " + mark + "\"\n[init]\n\ttemplateDir = " + (top / "template").generic_string() +
        "\n[url \"https://127.0.0.1:1/\"]\n\tinsteadOf = file://\n[safe]\n\tdirectory = *\n");
    for (auto* hook : {"hooks/reference-transaction", "hooks/post-checkout", "template/hooks/reference-transaction"}) {
        put(top / hook, "#!/bin/sh\ntouch " + mark + "\n");
        fs::permissions(top / hook, fs::perms::owner_all);
    }

    repository(top / "project");
    commit(top / "project");
    home("home");
    shell("git -C \"" + (top / "project").string() + "\" -c user.name=t -c user.email=t@example.invalid commit -q --allow-empty -m x > \"" + (top / "git.txt").string() + "\" 2>&1");
    home("empty");
    check(fs::exists(top / "mark"), "git itself runs what that home folder names, or this test says nothing");
    fs::remove(top / "mark");

    names();
    refuses();

    const fs::path lib = top / "hosts/lib", p = top / "project";
    repository(lib);
    put(lib / "CMakeLists.txt", "project(lib)\n");
    put(lib / "gen.sh", "echo\n");
    put(lib / "src/a.cpp", "int a;\n");
    const std::string one = commit(lib);
    git(lib, "tag v1");
    put(lib / "CMakeLists.txt", "project(lib)\nexecute_process(COMMAND sh gen.sh)\n");
    // files that would do something if they were ever checked out or taken for settings
    put(lib / ".gitattributes", "* filter=evil diff=evil\n");
    put(lib / ".github/rsbuildruns-accepted.txt", "accept 0\n");
    const std::string two = commit(lib);
    git(lib, "tag -a -m x v2");
    put(lib / "src/a.cpp", "int b;\n");
    commit(lib);
    git(lib, "tag v3");
    git(lib, "branch stable");
    git(lib, "checkout -q -b both v1");
    git(lib, "tag both v2");
    git(lib, "checkout -q main");
    const auto hosted = all(lib);

    repository(p);
    environment("GIT_SSL_NO_VERIFY", "1");

    Report r = change(declares("v1"), declares("v2"));
    check(r.dependencies.size() == 1 && r.dependencies[0].report && r.dependencies[0].report->findings.size() == 1, "a command that a new tag brings\n" + asText(r));
    check(r.exitCode() == 1 && has(asText(r), "Inside of lib  v1  ->  v2, from https://github.com/o/lib:") && has(asText(r), "sh gen.sh"), "the report\n" + asText(r));
    check(has(asJson(r), "\"command\":\"sh gen.sh\"") && has(asMarkdown(r), "in lib from https://github.com/o/lib") && has(asGithub(r, "x"), "title=A new version%2C and its build runs something new"), "the other formats");
    const std::string entry = asEntries(r);

    // accepted on the target branch, and for that one only
    r = change(declares("v1"), declares("v2"), way(), entry);
    check(r.exitCode() == 0 && r.dependencies[0].report->accepted.size() == 1, "both are accepted\n" + asText(r));
    r = change(declares("v1"), declares("v2", "https://github.com/other/lib.git"), way(), entry);
    check(r.exitCode() == 1, "the same from another place is not accepted");

    r = change(declares("v2"), declares("v3"));
    check(r.dependencies[0].report && !r.dependencies[0].report->anything(), "nothing new inside\n" + asText(r));
    r = change(declares("v1"), declares("origin/stable"));
    check(r.dependencies[0].report && r.dependencies[0].report->anything(), "a branch\n" + asText(r));
    r = change(declares(one), declares(two));
    check(r.dependencies[0].report && r.dependencies[0].report->anything(), "ids of commits\n" + asText(r));
    r = change("project(a)\nset(V 1)\n" + declares("v${V}"), "project(a)\nset(V 2)\n" + declares("v${V}"));
    check(r.dependencies[0].report && r.dependencies[0].report->anything(), "a version in a variable\n" + asText(r));
    r = change("CPMAddPackage(\"gh:o/lib@1\")\n", "CPMAddPackage(\"gh:o/lib@2\")\n");
    check(r.dependencies.size() == 1 && r.dependencies[0].report && r.dependencies[0].report->anything(), "the short form of CPM\n" + asText(r));
    r = change("CPMAddPackage(NAME lib GITHUB_REPOSITORY o/lib VERSION 1)\n", "CPMAddPackage(NAME lib GITHUB_REPOSITORY o/lib VERSION 2)\n");
    check(r.dependencies.size() == 1 && r.dependencies[0].report && r.dependencies[0].report->anything(), "the long form of CPM\n" + asText(r));
    r = change("FetchContent_Declare(lib URL https://github.com/o/lib/archive/refs/tags/v1.zip)\n", "FetchContent_Declare(lib URL https://github.com/o/lib/archive/refs/tags/v2.zip)\n");
    check(r.dependencies.size() == 1 && r.dependencies[0].report && r.dependencies[0].report->anything(), "an archive\n" + asText(r));
    check(change(declares("v1"), declares("v1") + "# x\n").dependencies.empty(), "the same version");
    // CMake takes the one from git, wherever it stands
    const std::string decoy = "FetchContent_Declare(lib URL https://github.com/o/none/archive/v1.zip GITHUB_REPOSITORY o/none GIT_REPOSITORY https://github.com/o/lib GIT_TAG ";
    r = change(decoy + "v1)\n", decoy + "v2)\n");
    check(r.dependencies.size() == 1 && r.dependencies[0].report && r.dependencies[0].report->anything(), "an address in front of the one that counts\n" + asText(r));
    check(has(why(change(declares("v1"), declares("v1 GIT_TAG v2"))), "not the plain name"), "two versions");
    check(has(why(change(declares("v1"), declares("v2 GIT_REPOSITORY https://github.com/o/none"))), "its address is not"), "two addresses");
    check(has(why(change("FetchContent_Declare(lib URL https://github.com/o/lib/archive/v1.zip)\n", "FetchContent_Declare(lib URL https://github.com/o/lib/archive/v2.zip https://github.com/o/none/archive/v2.zip)\n")), "its address is not"), "an archive with a second place to get it from");

    // what cannot be compared says so
    check(has(why(change(declares("v1"), declares("both"))), "a tag and of a branch"), "a name that is two things");
    check(has(why(change(declares("v1"), declares("v9"))), "no tag or branch"), "a version that is not there");
    check(has(why(change(declares("v1"), declares(two.substr(0, 10)))), "only a whole one"), "half an id");
    check(has(why(change(declares("v1"), declares(std::string(40, 'a')))), "could not be fetched"), "a commit that is not there");
    check(has(why(change(declares("v1"), declares("v2", "https://github.com/o/none"))), "did not say"), "a repository that is not there");
    check(has(why(change(declares("v1"), declares("${X}"))), "variable"), "a variable that nothing sets");
    check(has(why(change("project(a)\n", declares("v1"))), "it is new"), "a new dependency");
    for (auto* bad : {"--upload-pack=evil", "-x", "\"v2 v3\"", "v2:refs/heads/x", "+v2", "refs/pull/1/head", "*", "\"v2^{tree}\"", "HEAD~1"}) check(has(why(change(declares("v1"), declares(bad))), "not the plain name"), std::string("a version like ") + bad);

    // a submodule, with an address of its own and with one next to the project
    for (std::string url : {"https://github.com/o/lib.git", "git@github.com:o/lib.git", "../lib.git"}) {
        repository(p);
        git(p, "config remote.origin.url https://x-access-token:secret@github.com/o/project");
        put(p / ".gitmodules", "[submodule \"x\"]\n\tpath = libs/lib\n\turl = " + url + "\n");
        git(p, "add .gitmodules");
        git(p, "update-index --add --cacheinfo 160000," + one + ",libs/lib");
        git(p, "commit -q -m a");
        git(p, "update-index --cacheinfo 160000," + two + ",libs/lib");
        git(p, "commit -q -m b");
        const auto was = all(p);
        r = look("HEAD~1", "HEAD");
        check(r.exitCode() == 1 && r.dependencies.size() == 1 && r.dependencies[0].report && r.beyond.empty(), "a submodule from " + url + "\n" + asText(r));
        check(!has(asText(r) + asJson(r), "secret"), "a token in the report");
        check(all(p) == was, url + ": the repository is another one now" + other(was, p));
    }
    // two addresses for one folder, and nobody can say from here which one git will take
    const std::string head = "[submodule \"x\"]\n\tpath = libs/lib\n\turl = https://github.com/o/lib.git\n";
    for (std::string more : {"\turl = https://github.com/o/none.git\n", "[submodule \"a\"]\n\tpath = libs/lib\n\turl = https://github.com/o/none.git\n", "\tpath = libs/other\n", ""}) for (bool changed : {false, true}) {
        repository(p);
        put(p / ".gitmodules", head + (changed ? "" : more));
        git(p, "add .gitmodules");
        git(p, "update-index --add --cacheinfo 160000," + one + ",libs/lib");
        git(p, "commit -q -m a");
        put(p / ".gitmodules", head + more + "# x\n");
        git(p, "add .gitmodules");
        git(p, "update-index --cacheinfo 160000," + two + ",libs/lib");
        git(p, "commit -q -m b");
        r = look("HEAD~1", "HEAD");
        check(r.dependencies.size() == 1 && (more.empty() ? r.dependencies[0].report != nullptr : has(why(r), "more than one thing")), "a submodule with two addresses" + more + "\n" + asText(r));
        // it was read, so nothing may say that it was not
        check(!more.empty() || r.beyond.empty(), "the file with the addresses was read\n" + asText(r));
    }
    // another submodule that gets an address but no new commit was not looked at
    put(p / ".gitmodules", head + "[submodule \"b\"]\n\tpath = b\n\turl = https://github.com/o/none.git\n");
    git(p, "add .gitmodules");
    git(p, "update-index --cacheinfo 160000," + one + ",libs/lib");
    git(p, "commit -q -m c");
    r = look("HEAD~1", "HEAD");
    check(r.beyond.size() == 1 && has(r.beyond[0], ".gitmodules says where"), "the address of another submodule\n" + asText(r));
    put(p / ".gitmodules", head);
    git(p, "add .gitmodules");
    git(p, "update-index --cacheinfo 160000," + two + ",libs/lib");
    git(p, "commit -q -m d");
    check(look("HEAD~1", "HEAD").beyond.empty(), "one that is gone");
    put(p / ".gitmodules", head + "[oops\n");
    git(p, "add .gitmodules");
    git(p, "update-index --cacheinfo 160000," + one + ",libs/lib");
    git(p, "commit -q -m e");
    r = look("HEAD~1", "HEAD");
    check(r.beyond.size() == 2 && has(asText(r), "does not say where it comes from"), "one that git cannot read\n" + asText(r));

    // one that is too large
    Way small = way();
    small.megabytes = 0;
    check(has(why(change(declares("v1"), declares("v2"), small)), "larger than"), "a large repository");
    stopsInTime(argv[0]);

    check(all(lib) == hosted, "the dependency is another one now");
    check(!fs::exists(top / "mark"), "something ran");
    return done();
}
