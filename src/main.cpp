// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "accept.hpp"
#include "check.hpp"
#include "dependencies.hpp"
#include "folder.hpp"
#include "limits.hpp"
#include "report.hpp"
#include "text.hpp"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

static const char* const usage =
    "rsbuildruns [options] <old> <new>\n"
    "rsbuildruns [options] <old>...<new>\n"
    "rsbuildruns [options] --folder <folder>\n"
    "\n"
    "Lists the commands and downloads that <new> adds to the build files of <old>.\n"
    "The form with three dots starts from the commit where the two went apart, as a\n"
    "pull request does.\n"
    "With --folder it lists all that the build files in a folder run or download, for\n"
    "a project that you want to build for the first time. That needs no git.\n"
    "\n"
    "  -C <folder>       the repository, instead of the current folder\n"
    "  --format <kind>   text, json, github or accept (default: text). accept prints\n"
    "                    what to add to .github/rsbuildruns-accepted.txt on the\n"
    "                    branch of <old> when the commands are fine\n"
    "  --accepted <file> what is accepted, instead of that file in <old>\n"
    "  --dependencies    fetch the old and the new version of a submodule or a project\n"
    "                    that CMake fetches, when <new> takes another one, and list what\n"
    "                    its build runs now and did not before. Only from github.com,\n"
    "                    gitlab.com, bitbucket.org and codeberg.org\n"
    "  --report-only     exit with 0 when there are new commands\n"
    "  --version, --help\n"
    "\n"
    "Exit code: 0 nothing new, 1 new or changed commands, 2 something could not be checked.\n";

static std::string token() {
    std::random_device rd;
    std::string s = "rsbuildruns-";
    for (int i = 0; i < 8; ++i) {
        char b[16];
        std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(rd()));
        s += b;
    }
    return s;
}

// In UTF-8. What main() gets on Windows is in the code page of the system, and a folder can have a name that is not in it.
static std::vector<std::string> arguments(int argc, char** argv) {
#ifdef _WIN32
    int n = 0;
    if (LPWSTR* const all = CommandLineToArgvW(GetCommandLineW(), &n)) {
        std::vector<std::string> out;
        for (int i = 1; i < n; ++i) {
            std::string one(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, all[i], -1, nullptr, 0, nullptr, nullptr)), '\0');
            WideCharToMultiByte(CP_UTF8, 0, all[i], -1, one.data(), static_cast<int>(one.size()), nullptr, nullptr);
            if (!one.empty()) one.pop_back();  // the 0 at the end
            out.push_back(std::move(one));
        }
        LocalFree(all);
        return out;
    }
#endif
    return {argv + std::min(argc, 1), argv + argc};
}

// What is accepted comes from the side that a change goes to: a file that was taken from there, or the first of the two commits
static Report compared(const std::string& dir, const std::vector<std::string>& revs, bool fork, const std::string& accepted, bool dependencies) {
    Git git(dir);
    std::string yes;
    if (accepted.empty()) yes = acceptedIn(git, git.tree(revs[0]));
    else {
        std::ifstream in(std::filesystem::path(std::u8string(accepted.begin(), accepted.end())), std::ios::binary);
        std::ostringstream all;
        if (in) all << in.rdbuf();
        if (!in) throw std::runtime_error("cannot read " + accepted);
        yes = all.str();
    }
    const std::string to = git.tree(revs[1]);
    const std::string from = git.tree(fork ? git.mergeBase(revs[0], revs[1]) : revs[0]);
    ReadCache cache;
    Report r = check(git, from, to, cache, yes, dependencies);
    if (dependencies) {
        findModules(git, from, to, r);
        lookInto(r, yes);
    }
    return r;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#else
    // One of these three can be closed, and then the next pipe to git would get its number. Writing to this stand-in fails, so a lost report is noticed.
    for (int fd = open("/dev/null", O_RDONLY); fd >= 0; fd = open("/dev/null", O_RDONLY)) if (fd > 2) { close(fd); break; }
#endif
    const std::vector<std::string> given = arguments(argc, argv);
    std::string dir = ".", format = "text", folder, accepted;
    bool reportOnly = false, dependencies = false;
    std::vector<std::string> revs;
    auto wrong = [](const std::string& why) {
        std::cerr << "rsbuildruns: " << printable(why) << "\n\n" << usage;
        return 2;
    };
    for (size_t i = 0; i < given.size(); ++i) {
        const std::string& a = given[i];
        if (a == "--help" || a == "-h") { std::cout << usage; return 0; }
        if (a == "--version") { std::cout << "rsbuildruns " RSBUILDRUNS_VERSION "\n"; return 0; }
        if (a == "-C" || a == "--format" || a == "--folder" || a == "--accepted") {
            if (++i >= given.size() || given[i].empty()) return wrong(a + " needs a value");
            (a == "-C" ? dir : a == "--format" ? format : a == "--folder" ? folder : accepted) = given[i];
        } else if (a == "--report-only") reportOnly = true;
        else if (a == "--dependencies") dependencies = true;
        else if (startsWith(a, "-") || a.empty()) return wrong("unknown option '" + a + "'");
        else revs.push_back(a);
    }
    if (format != "text" && format != "json" && format != "github" && format != "accept") return wrong("unknown format '" + format + "'");
    if (!folder.empty() && !revs.empty()) return wrong("--folder looks at the files as they lie there, so it takes no commits");
    if (!folder.empty() && (format == "github" || format == "accept")) return wrong("--folder has the formats text and json");
    if (!folder.empty() && !accepted.empty()) return wrong("--accepted is for two commits");
    if (!folder.empty() && dependencies) return wrong("--dependencies is for two commits");
    bool fork = false;
    if (revs.size() == 1)
        if (const size_t dots = revs[0].find("..."); dots != std::string::npos && dots && dots + 3 < revs[0].size()) {
            revs = {revs[0].substr(0, dots), revs[0].substr(dots + 3)};
            fork = true;
        }
    if (revs.size() != 2 && folder.empty()) return wrong("give two commits");

    try {
        // before there is another thread
        if (dependencies) deleteWhenStopped();
        // the largest projects that were measured take seconds
        limit(std::chrono::minutes(10), 4096);
        const Report r = folder.empty() ? compared(dir, revs, fork, accepted, dependencies) : checkFolder(folder);
        const std::string said = format == "json" ? asJson(r) : format == "github" ? asGithub(r, token(), reportOnly) : format == "accept" ? asEntries(r) : asText(r);
        const std::string page = format == "github" ? asMarkdown(r) : "";
        unlimited();
        std::cout << said << std::flush;
        if (format == "github")
            if (const char* f = std::getenv("GITHUB_STEP_SUMMARY"); f && *f) {
                std::ofstream summary(f, std::ios::app | std::ios::binary);
                summary << page << std::flush;
                if (!summary) std::cerr << "rsbuildruns: could not write the summary of the step, the log has all of it\n";
            }
        if (!std::cout) { std::cerr << "rsbuildruns: could not write the report\n"; return 2; }
        const int code = r.exitCode();
        if (code == 1 && reportOnly) return r.incomplete() ? 2 : 0;
        return code;
    } catch (const std::exception& e) {
        std::cerr << "rsbuildruns: " << printable(e.what()) << "\n";
        return 2;
    }
}
