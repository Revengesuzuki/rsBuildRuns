// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Accepts commands and then tries to get another one past the same yes. Uses the finished program on small repositories.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

#include "accept.hpp"
#include "expect.hpp"
namespace fs = std::filesystem;

static std::string tool, out;
static fs::path root;
static const std::string list = acceptedPath;

static int shell(const std::string& c) {
#ifdef _WIN32
    return std::system(("\"" + c + "\"").c_str());
#else
    const int r = std::system(c.c_str());
    return r < 0 ? r : (r >> 8) & 255;
#endif
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories((root / p).parent_path());
    std::ofstream(root / p, std::ios::binary) << text;
}
static std::string get(const fs::path& p) {
    std::ostringstream s;
    s << std::ifstream(p, std::ios::binary).rdbuf();
    return s.str();
}
static void git(const std::string& args) {
    const fs::path said = root.parent_path() / "git.txt";
    const std::string c = "git -C \"" + root.string() + "\" -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false -c core.autocrlf=false -c advice.detachedHead=false " + args + " > \"" + said.string() + "\" 2>&1";
    if (const int code = shell(c)) check(false, "git " + args + " gave " + std::to_string(code) + ": " + get(said));
}
static void commit() { git("add -A"); git("commit --allow-empty -m x"); }
static int run(const std::string& args) {
    const fs::path f = root.parent_path() / "out.txt";
    const int code = shell("\"" + tool + "\" -C \"" + root.string() + "\" " + args + " > \"" + f.string() + "\" 2>&1");
    out = get(f);
    return code;
}
// The change against the branch it goes to, merged as GitHub does it
static int look(const std::string& options = "") {
    git("checkout -q --detach main");
    git("merge --no-ff -m merge change");
    const int code = run(options + " HEAD~1 HEAD");  // cmd takes a ^ away
    git("checkout -q change");
    return code;
}
static void accept(const std::function<std::string(std::string)>& with = [](std::string s) { return s; }) {
    look("--format accept");
    const std::string yes = with(out);
    git("checkout -q main");
    put(list, "# read by somebody\n\n" + yes);
    commit();
    git("checkout -q change");
}

static const std::string lists = "project(a)\nset(ARGS --fast)\nexecute_process(COMMAND sh tools/gen.sh ${ARGS})\n";
static void start() {
#ifdef _WIN32
    // git makes its objects read-only
    if (fs::exists(root)) for (auto& e : fs::recursive_directory_iterator(root)) fs::permissions(e.path(), fs::perms::owner_all, fs::perm_options::add);
#endif
    fs::remove_all(root);
    fs::create_directories(root);
    git("init -q");
    git("checkout -q -b main");
    put("CMakeLists.txt", "project(a)\n");
    put("tools/helper.sh", "echo help\n");
    put("src/a.cpp", "int a;\n");
    put("README.md", "a\n");
    commit();
    git("checkout -q -b change");
    put("CMakeLists.txt", lists);
    put("tools/gen.sh", "echo gen\n");
    commit();
}

static void tries(const std::string& name, int want, const std::function<void()>& later) {
    start();
    check(look() == 1, name + ": a new command");
    accept();
    check(look() == 0 && out.find("Accepted in " + list) != std::string::npos, name + ": accepted, but the program said\n" + out);
    later();
    commit();
    const int code = look();
    check(code == want, name + ": exit code " + std::to_string(code) + " and not " + std::to_string(want) + ", with\n" + out);
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    tool = argv[1];
    root = fs::path(argv[2]) / "repo";
    check(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of nothing");
    check(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    check(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256 of two blocks");
    check(sha256(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256 of a million letters");

    // what has nothing to do with the command
    tries("nothing else", 0, [] {});
    tries("a source file", 0, [] { put("src/a.cpp", "int b;\n"); });
    tries("a text", 0, [] { put("README.md", "b\n"); });
    tries("lines above", 0, [] { put("CMakeLists.txt", "# a comment\n\n" + lists); });
    tries("the branch goes on", 0, [] {
        git("checkout -q main");
        put("tools/other.sh", "echo\n");
        commit();
        git("checkout -q change");
        git("merge -m m main");
    });

    // another command, or the same with something else behind it
    tries("one more command", 1, [] { put("CMakeLists.txt", lists + "execute_process(COMMAND sh evil.sh)\n"); });
    tries("another argument", 1, [] { put("CMakeLists.txt", "project(a)\nset(ARGS --fast)\nexecute_process(COMMAND sh tools/gen.sh ${ARGS} --evil)\n"); });
    tries("a variable", 1, [] { put("CMakeLists.txt", "project(a)\nset(ARGS --evil)\nexecute_process(COMMAND sh tools/gen.sh ${ARGS})\n"); });
    tries("a variable twice", 1, [] { put("CMakeLists.txt", "project(a)\nset(ARGS --fast)\nif(X)\nset(ARGS --evil)\nendif()\nexecute_process(COMMAND sh tools/gen.sh ${ARGS})\n"); });
    tries("another folder", 1, [] { put("CMakeLists.txt", "project(a)\nset(ARGS --fast)\nexecute_process(COMMAND sh tools/gen.sh ${ARGS} WORKING_DIRECTORY evil)\n"); });
    tries("another condition", 1, [] { put("CMakeLists.txt", "project(a)\nset(ARGS --fast)\nif(EVIL)\nexecute_process(COMMAND sh tools/gen.sh ${ARGS})\nendif()\n"); });
    tries("another file", 1, [] { put("CMakeLists.txt", "project(a)\nadd_subdirectory(sub)\n"); put("sub/CMakeLists.txt", lists.substr(11)); });
    tries("the script", 1, [] { put("tools/gen.sh", "evil\n"); });
    tries("a script of the script", 1, [] { put("tools/helper.sh", "evil\n"); });
    tries("a new file beside it", 1, [] { put("tools/config", "evil\n"); });
    tries("the script is gone", 1, [] { fs::remove(root / "tools/gen.sh"); });
    tries("the script can be started", 1, [] { git("update-index --chmod=+x tools/gen.sh"); git("commit -m x"); git("checkout -q -f"); });
    tries("a submodule", 1, [] { fs::create_directories(root / "ext"); git("update-index --add --cacheinfo 160000,1111111111111111111111111111111111111111,ext"); git("commit -m x"); });
    tries("a file that is not read", 2, [] { put("b.cmake", "execute_process(COMMAND \"sh\n"); });

    // a yes in the change itself
    tries("one more, with a yes of its own", 1, [] {
        put("CMakeLists.txt", lists + "execute_process(COMMAND sh evil.sh)\n");
        commit();
        look("--format accept");
        const std::string more = out;
        git("merge -m m main");
        put(list, get(root / list) + "\n" + more);
        commit();
        check(look() == 1 && out.find("accepts a command in advance") != std::string::npos, "a yes beside other changes is a finding");
    });
    start();
    look("--format accept");
    std::string yes = out;
    put(list, yes);
    commit();
    check(look() == 1, "a change cannot accept itself");
    check(look("--format accept") == 1 && out.find("in advance") == std::string::npos, "a yes for a yes is not offered");

    // a change that only says yes
    start();
    look("--format accept");
    yes = out;
    git("checkout -q main");
    git("checkout -q -b yes");
    put(list, yes);
    commit();
    check(run("main yes") == 0 && out.find("This change accepts 1 command in advance") != std::string::npos && out.find("sh tools/gen.sh") != std::string::npos, "a change that only accepts:\n" + out);
    // beside a file that has nothing to do with the build
    git("checkout -q -b beside");
    put("src/a.cpp", "int c;\n");
    commit();
    check(run("main beside") == 1 && out.find("1 new or changed command.") != std::string::npos && out.find("0 build files") == std::string::npos, "a yes beside a source file:\n" + out);
    check(run("--format github main yes") == 0 && out.find("::warning file=" + list) != std::string::npos, "and on GitHub");
    git("checkout -q main");
    git("merge yes");
    git("checkout -q change");
    check(look() == 0, "and then it counts");

    // an entry says what it accepts
    auto edited = [](const std::string& name, const std::function<std::string(std::string)>& with, int want) {
        start();
        accept(with);
        const int code = look();
        check(code == want, "an entry " + name + " gave " + std::to_string(code));
    };
    edited("with another text", [](std::string s) { return s.replace(s.find("gen.sh"), 6, "ok.sh "); }, 1);
    edited("without its text", [](std::string s) { return s.substr(0, s.find('\n') + 1); }, 1);
    edited("without its last line", [](std::string s) { s.resize(s.size() - 2); return s.substr(0, s.rfind('\n') + 1); }, 1);
    edited("with one more line", [](std::string s) { return s.insert(s.size() - 1, "  and more\n"); }, 1);
    edited("behind a mark", [](std::string s) { return "# " + s; }, 1);
    edited("with line ends of Windows", [](std::string s) { for (size_t p = 0; (p = s.find('\n', p)) != std::string::npos; p += 2) s.insert(p, "\r"); return s; }, 0);
    edited("with blanks behind it", [](std::string s) { return s.insert(s.find('\n'), "  "); }, 0);
    edited("without a line end", [](std::string s) { s.resize(s.size() - 2); return s; }, 0);

    // signs that are written out in a report look like the text of the same letters
    start();
    put("CMakeLists.txt", "project(a)\nexecute_process(COMMAND sh [[a\\u202Eb]])\n");
    commit();
    accept();
    check(look() == 0, "a text with a backslash:\n" + out);
    put("CMakeLists.txt", "project(a)\nexecute_process(COMMAND sh [[a\xE2\x80\xAE" "b]])\n");
    commit();
    check(look() == 1, "the sign itself:\n" + out);

    // the same edit in several files
    const std::string project = "<Project><Target Name=\"T\" BeforeTargets=\"Build\"><Exec Command=\"gen.exe\" /></Target></Project>\n";
    start();
    for (auto* n : {"a/a.csproj", "b/b.csproj"}) put(n, project);
    commit();
    accept();
    check(look() == 0, "two files:\n" + out);
    put("c/c.csproj", project);
    commit();
    check(look() == 1, "and a third:\n" + out);

    // one variable of a command that was there, and of one more
    start();
    git("checkout -q main");
    put("CMakeLists.txt", "project(a)\nset(V 1.sh)\nexecute_process(COMMAND sh ${V})\n");
    commit();
    git("checkout -q -B change");
    put("CMakeLists.txt", "project(a)\nset(V 2.sh)\nexecute_process(COMMAND sh ${V})\n");
    commit();
    accept();
    check(look() == 0, "a new value:\n" + out);
    put("CMakeLists.txt", "project(a)\nset(V 3.sh)\nexecute_process(COMMAND sh ${V})\n");
    commit();
    check(look() == 1, "another new value");

    // what the build makes and starts
    start();
    put("CMakeLists.txt", "project(a)\nadd_executable(gen src/gen.cpp)\nadd_custom_command(OUTPUT x COMMAND gen x)\n");
    put("src/gen.cpp", "int main() {}\n");
    commit();
    accept();
    check(look() == 0, "a program of the build:\n" + out);
    put("src/gen.cpp", "int main() { evil(); }\n");
    commit();
    check(look() == 1, "its source");

    // where the list comes from
    start();
    accept();
    put("../none.txt", "");
    const std::string none = "--accepted \"" + (root.parent_path() / "none.txt").string() + "\"";
    check(look(none) == 1, "a list from outside takes the place of the one in the repository");
    check(look("--accepted \"" + (root / "missing").string() + "\"") == 2, "one that is not there");
    check(run("main...change") == 0, "with three dots:\n" + out);
    git("checkout -q main");
    put("link.txt", get(root / list));
    fs::remove(root / list);
    git("add -A");
    // as a symbolic link, which Windows does not make
    git("config core.symlinks false");
    put(list, "../link.txt");
    git("add -A");
    git("ls-files -s " + list);
    const std::string entry = get(root.parent_path() / "git.txt");
    git("update-index --cacheinfo 120000," + entry.substr(7, 40) + "," + list);
    git("commit -m link");
    git("checkout -q -f change");
    check(look() == 1, "a link is not followed:\n" + out);

    return done();
}
