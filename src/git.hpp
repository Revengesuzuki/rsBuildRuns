// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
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

// One file cannot be read, which says nothing about the others
struct FileError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Where the files of two versions come from
class Source {
public:
    virtual ~Source() = default;
    // Without patterns: every changed file, renames as one deleted and one added file.
    // With patterns: only matching files, and git reads those to pair up renames.
    virtual std::vector<ChangedFile> changed(const std::string& oldTree, const std::string& newTree, const std::vector<std::string>& patterns = {}) = 0;
    struct Entry {
        std::string mode, id, path;
    };
    virtual std::vector<Entry> list(const std::string& tree, const std::string& path = {}) = 0;  // all of them, or one
    virtual std::string blob(const std::string& id) = 0;
};

// Reads objects only. It never checks anything out and never runs a hook, filter or diff driver.
class Git : public Source {
public:
    explicit Git(std::string dir);
    ~Git() override;
    std::string tree(const std::string& rev);  // the id of the tree behind a commit, tag or tree
    std::string mergeBase(const std::string& a, const std::string& b);
    std::vector<ChangedFile> changed(const std::string& oldTree, const std::string& newTree, const std::vector<std::string>& patterns = {}) override;
    std::vector<Entry> list(const std::string& tree, const std::string& path = {}) override;
    std::string blob(const std::string& id) override;
    // The keys and values of a file in the form of git's own settings. Nothing in it is used as a setting.
    std::vector<std::pair<std::string, std::string>> settings(const std::string& id);
    std::string origin();  // the address that this clone came from, empty when it has none

    // From here on git knows nothing about the person who runs it: no settings, no stored password, no way to ask for one.
    // home is an empty folder. The repositories that are open already stay as they are.
    static void forget(const std::string& home);
    struct Said {
        int code = -1;
        std::string text;
    };
    // The one place that lets git use the network, and only with this protocol. It stops when go says so, with all it started.
    static Said online(const std::string& dir, const std::vector<std::string>& args, const std::string& input, const std::string& protocol, const std::function<bool()>& go);
    // For another thread: ends what online() does, and lets it start nothing any more until the lock is gone
    static std::unique_lock<std::mutex> stopOnline();

private:
    struct Child;
    static std::mutex lock;
    static Child* running;
    std::vector<std::string> command(std::vector<std::string> args) const;
    std::string run(std::vector<std::string> args, int& code) const;
    std::string dir;
    std::filesystem::path program;
    std::unique_ptr<Child> cat;
    size_t take(char* to, size_t n);
    std::string answer;  // of cat, read up to at
    size_t at = 0;
};
