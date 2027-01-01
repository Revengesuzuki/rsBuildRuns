// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <memory>
#include <string>
#include <vector>

#include "project.hpp"

struct FileChange {
    std::string before, after;  // paths, empty when the file is not there in that version
};

struct ValueChange {
    std::string name;
    std::string file;
    int line = 0;  // 0 when nothing sets it any more
    std::string before, after;
};
struct Place {
    std::string file;
    int line = 0;
};

struct Finding {
    Command command;
    bool sameText = false;  // the command reads the same, a variable in it changed
    bool sameFolder = true;  // otherwise the folder it runs in did
    bool fewer = false;      // a variable has no new value, but lost one or has them in another order
    std::string was;        // the command it seems to replace
    std::vector<ValueChange> changes;
    std::vector<Place> also;  // other commands changed by the same variable
    std::vector<Place> same = {};  // the same edit in other files
    std::string brought = {};  // a folder that had no build files before and brings many commands at once
    std::string entry = {};  // what accepts it, see accept.hpp. Empty when nothing can.
};
struct Moved {
    Command command;
    std::string fromFile;
};
struct Conditional {
    Command command;
    std::string before, after;
    std::vector<Place> also;  // others in the file whose condition changed in the same way
    std::vector<Place> same = {};  // the same edit in other files
};
// Something decides now that a command runs, or may run, that is the same as before
struct Switched {
    ValueChange change;
    Command command;          // the first of them
    std::vector<Place> also;  // the others
};
struct Script {
    std::string file;  // changed, and named in a command that is not
    Command command;
};
// Changed files of the libraries in a program that the build makes and starts
struct Library {
    Command command;  // the first that starts it
    std::vector<std::string> files;
};
struct NewPackage {
    std::string file;
    Package package;
};
// A package or a tool in a version that no build file named before
struct NewVersion {
    std::string file;
    Package package;     // with the version filled in
    std::string before;  // empty when the tool is new
    std::vector<Place> same = {};
};
struct Unread {
    std::string file;
    int line = 0;
    std::string why;
};
// A dependency that is taken in another version. Addresses and versions as they are written, a submodule has the ids of its commits.
struct Bump {
    std::string name, file;
    int line = 0;
    std::string from, before, to, after;
    std::string why = {};   // set when it cannot be looked into
    std::string said = {};  // what Report::beyond says about it otherwise
};
struct Report;
// What that changes in the build of the dependency itself
struct Dependency {
    Bump bump;
    std::shared_ptr<const Report> report;  // none when bump.why says what was in the way
};

struct Report {
    bool whole = false;  // everything in a folder, not what is new in a change
    int buildFiles = 0;  // changed files of a kind we read
    std::vector<Finding> findings;
    // seen, but not counted
    std::vector<Finding> accepted;       // on the branch that the change goes to
    std::vector<std::string> ahead = {};  // entries that the change adds to the file of accepted commands, when it does nothing else
    std::vector<Script> scripts;
    std::vector<Library> libraries;
    std::vector<Conditional> conditions;
    std::vector<Switched> switched;
    std::vector<Finding> settings;  // only a number, an on/off value or names of source files in the arguments changed
    std::vector<Finding> fileWork;
    std::vector<Moved> moved;
    std::vector<NewPackage> packages;
    std::vector<NewVersion> versions;
    std::vector<NewVersion> tools;    // .NET tools that no build file starts
    std::vector<Unread> unread;       // should have been read, so the result is not complete
    std::vector<std::string> beyond;  // things that can change a build and are not looked into
    std::vector<Bump> bumps = {};               // only when somebody asks for them
    bool lookedInto = false;                    // those were fetched and compared, as far as that worked
    std::vector<Dependency> dependencies = {};  // in the place of bumps then
    bool incomplete() const {
        for (auto& d : dependencies) if (d.report && d.report->incomplete()) return true;
        return !unread.empty();
    }
    bool anything() const {
        for (auto& d : dependencies) if (d.report && d.report->anything()) return true;
        return !findings.empty();
    }
    int exitCode() const { return anything() ? 1 : incomplete() ? 2 : 0; }
};

// When does each of these run, once somebody opens the project, configures it and builds it?
void tellWhen(Project& p, std::vector<Finding>& all);
// changes: the build files that differ. others: every other file that differs, as it is called now.
Report compare(const Snapshot& before, const Snapshot& after, const std::vector<FileChange>& changes, const std::vector<std::string>& others, bool bumps = false);
