// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "git.hpp"
#include "report.hpp"
#include "text.hpp"

static const char* const usage =
    "rsbuildruns [options] <old> <new>\n"
    "rsbuildruns [options] <old>...<new>\n"
    "\n"
    "Lists the commands and downloads that <new> adds to the build files of <old>.\n"
    "The form with three dots starts from the commit where the two went apart, as a\n"
    "pull request does.\n"
    "\n"
    "  -C <folder>       the repository, instead of the current folder\n"
    "  --format <kind>   text, json or github (default: text)\n"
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

static Report check(Git& git, const std::string& from, const std::string& to) {
    std::vector<FileChange> files;
    std::vector<Unread> links;
    std::vector<std::string> beyond;
    bool any = false;
    for (auto& c : git.changed(from, to)) {
        any = any || fileType(c.newPath) != FileType::none;
        if (c.deleted()) continue;
        if (c.newMode == "160000") beyond.push_back(c.newPath + " is a submodule and now points at " + c.newId.substr(0, 12) + ", its files were not read");
        const std::string l = lower(c.newPath);
        if (endsWith(l, ".build.cs") || endsWith(l, ".target.cs")) beyond.push_back(c.newPath + " is C# that Unreal compiles and runs, it was not analysed");
    }
    if (any) for (auto& c : git.changed(from, to, buildFilePatterns())) {
        const bool oldKind = !c.added() && fileType(c.oldPath) != FileType::none && startsWith(c.oldMode, "100");
        const bool newKind = !c.deleted() && fileType(c.newPath) != FileType::none;
        if (newKind && c.newMode == "120000") { links.push_back({c.newPath, 0, "a symbolic link, the file it points at was not followed"}); continue; }
        if (!oldKind && !newKind) continue;
        FileChange f;
        if (oldKind) f.before = {c.oldPath, git.blob(c.oldId)};
        if (newKind) f.after = {c.newPath, git.blob(c.newId)};
        files.push_back(std::move(f));
    }
    Report r = compare(files);
    r.buildFiles += static_cast<int>(links.size());
    r.unread.insert(r.unread.end(), links.begin(), links.end());
    r.beyond.insert(r.beyond.end(), beyond.begin(), beyond.end());
    return r;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::string dir = ".", format = "text";
    bool reportOnly = false;
    std::vector<std::string> revs;
    auto wrong = [](const std::string& why) {
        std::cerr << "rsbuildruns: " << why << "\n\n" << usage;
        return 2;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") { std::cout << usage; return 0; }
        if (a == "--version") { std::cout << "rsbuildruns " RSBUILDRUNS_VERSION "\n"; return 0; }
        if (a == "-C" || a == "--format") {
            if (++i >= argc) return wrong(a + " needs a value");
            (a == "-C" ? dir : format) = argv[i];
        } else if (a == "--report-only") reportOnly = true;
        else if (startsWith(a, "-") || a.empty()) return wrong("unknown option '" + a + "'");
        else revs.push_back(a);
    }
    if (format != "text" && format != "json" && format != "github") return wrong("unknown format '" + format + "'");
    bool fork = false;
    if (revs.size() == 1)
        if (const size_t dots = revs[0].find("..."); dots != std::string::npos && dots && dots + 3 < revs[0].size()) {
            revs = {revs[0].substr(0, dots), revs[0].substr(dots + 3)};
            fork = true;
        }
    if (revs.size() != 2) return wrong("give two commits");

    try {
        Git git(dir);
        const std::string to = git.tree(revs[1]);
        const std::string from = git.tree(fork ? git.mergeBase(revs[0], revs[1]) : revs[0]);
        const Report r = check(git, from, to);
        std::cout << (format == "json" ? asJson(r) : format == "github" ? asGithub(r, token(), reportOnly) : asText(r)) << std::flush;
        if (format == "github")
            if (const char* f = std::getenv("GITHUB_STEP_SUMMARY"); f && *f) std::ofstream(f, std::ios::app | std::ios::binary) << asMarkdown(r);
        if (!std::cout) { std::cerr << "rsbuildruns: could not write the report\n"; return 2; }
        const int code = r.exitCode();
        if (code == 1 && reportOnly) return r.unread.empty() ? 0 : 2;
        return code;
    } catch (const std::exception& e) {
        std::cerr << "rsbuildruns: " << e.what() << "\n";
        return 2;
    }
}
