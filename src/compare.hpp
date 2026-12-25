// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <string>
#include <vector>

#include "command.hpp"

struct FileVersion {
    std::string path;
    std::string content;
};
struct FileChange {
    // no path means the file is not there in that version
    FileVersion before, after;
};

struct ValueChange {
    std::string name;
    int line = 0;  // 0 when the file no longer sets it
    std::string before, after;
};

struct Finding {
    Command command;
    bool sameText = false;  // the command reads the same, a variable in it changed
    std::string was;        // the command it seems to replace
    std::vector<ValueChange> changes;
    std::vector<int> alsoLines;  // other commands changed by the same variable
};
struct Moved {
    Command command;
    std::string fromFile;
};
struct Unread {
    std::string file;
    int line = 0;
    std::string why;
};

struct Report {
    int buildFiles = 0;  // changed files of a kind we read
    std::vector<Finding> findings;
    std::vector<Finding> fileWork;
    std::vector<Moved> moved;
    std::vector<Unread> unread;       // should have been read, so the result is not complete
    std::vector<std::string> beyond;  // things that can change a build and are not looked into
    int exitCode() const { return !findings.empty() ? 1 : !unread.empty() ? 2 : 0; }
};

Report compare(const std::vector<FileChange>& changes);
