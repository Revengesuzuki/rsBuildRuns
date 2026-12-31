// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

struct GitError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ChangedFile {
    std::string oldMode, newMode, oldId, newId;
    char status = 'M';
    std::string oldPath, newPath;
    bool added() const { return oldId.find_first_not_of('0') == std::string::npos; }
    bool deleted() const { return newId.find_first_not_of('0') == std::string::npos; }
};

// Reads objects only. It never checks anything out and never runs a hook, filter or diff driver.
class Git {
public:
    explicit Git(std::string dir);
    ~Git();
    std::string tree(const std::string& rev);  // the id of the tree behind a commit, tag or tree
    std::string mergeBase(const std::string& a, const std::string& b);
    // Without patterns: every changed file, renames as one deleted and one added file.
    // With patterns: only matching files, and git reads those to pair up renames.
    std::vector<ChangedFile> changed(const std::string& oldTree, const std::string& newTree, const std::vector<std::string>& patterns = {});
    struct Entry {
        std::string mode, id, path;
    };
    std::vector<Entry> list(const std::string& tree, const std::string& path = {});  // all of them, or one
    std::string blob(const std::string& id);

private:
    struct Child;
    std::vector<std::string> command(std::vector<std::string> args) const;
    std::string run(std::vector<std::string> args, int& code) const;
    std::string dir;
    std::filesystem::path program;
    std::unique_ptr<Child> cat;
    size_t take(char* to, size_t n);
    std::string answer;  // of cat, read up to at
    size_t at = 0;
};
