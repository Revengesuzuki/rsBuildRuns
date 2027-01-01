// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "compare.hpp"
#include "git.hpp"

// Commands that somebody has read and said yes to. They stand in this file of the branch that a pull request goes to,
// so whoever can change that branch can accept, and nobody else. What the pull request makes of the file never counts.
inline constexpr const char* acceptedPath = ".github/rsbuildruns-accepted.txt";

struct Entry {
    std::string text;  // all of it, as entry() writes it
    int line = 0;
};
// The entries in such a file. Everything else in it is ignored.
std::vector<Entry> entries(std::string_view file);

// The files that a change touches, ready for entry()
class Touched {
public:
    explicit Touched(const std::vector<ChangedFile>& changed);

private:
    struct All {
        std::string digest;
        std::vector<const ChangedFile*> first;
        size_t count = 0;
    };
    static bool uses(bool made, const ChangedFile& c);
    std::vector<ChangedFile> changed;
    std::vector<std::string> names;  // without the folder, in lower case
    std::set<std::string> paths;
    All all[2];                      // for a command that starts what the build makes, and for one that does not
    friend std::string entry(const Finding& f, const Touched& t, const std::string& dependency);
};

// What has to stand in the file so that this finding counts as accepted. It has all that decides what runs, for people to
// read, and a digest of it. When any of that or one of the files changes that the command may use, the text is another one.
// dependency: the one whose build has this command, by its name and address
std::string entry(const Finding& f, const Touched& t, const std::string& dependency = {});

std::string sha256(std::string_view s);
