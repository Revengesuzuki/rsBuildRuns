// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "command.hpp"

// All build files of one version
struct Snapshot {
    struct File {
        std::string path;
        std::shared_ptr<const Extracted> read;
    };
    std::vector<File> files;
};

// A CMake function that hands its arguments to a command
struct Wrapper {
    std::string where;         // file:line of the command inside it
    std::string kind;          // execute_process, file(DOWNLOAD), ...
    Command::Class cls = Command::Class::run;
    bool all = false;          // any argument can end up there
    std::set<size_t> params;   // otherwise these
    size_t rest = SIZE_MAX;    // and everything from here on
};
using Wrappers = std::map<std::string, std::vector<Wrapper>>;

// Looks things up across files: a variable set in a parent folder, a property from Directory.Build.props
class Project {
public:
    explicit Project(const Snapshot& s);

    int find(const std::string& path) const;
    size_t size() const { return files.size(); }
    const std::string& path(int f) const { return files[static_cast<size_t>(f)].path; }
    const Extracted& read(int f) const { return *files[static_cast<size_t>(f)].read; }

    // Files whose variables this one can see, itself not included
    const std::set<int>& seen(int file);
    // Everything the text depends on
    Values behind(int file, const std::string& text);
    Wrappers wrappers();
    // The commands of one file with their values, and the calls of these wrappers
    std::vector<Command> commands(int file, const Wrappers& w);

private:
    void connect();
    const std::set<int>& below(int file);
    std::vector<int> target(int from, const std::string& name) const;
    std::vector<Value> lookup(int file, const std::string& name);
    std::string unresolved(int file, const std::string& text, std::set<std::string>& done, const Function* fn);
    bool wraps(int file, const Function& fn, const std::string& decides, Wrapper& w);
    void judge(int file, Command& c, const Wrappers& w);

    std::vector<Snapshot::File> files;
    std::unordered_map<std::string, int> byPath;
    std::unordered_map<std::string, std::vector<int>> byName;  // last part of the path, lower case
    std::vector<std::vector<int>> includes, users;             // users: who includes it, or its parent folder
    std::vector<std::unique_ptr<std::set<int>>> seenCache, belowCache;
    std::map<FileType, std::unordered_map<std::string, std::vector<int>>> sets;  // variable to the files that set it
    std::unordered_map<std::string, std::vector<Value>> cache;
    std::vector<std::unordered_map<std::string, std::vector<Value>>> looked;
};
