// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "compare.hpp"
#include "git.hpp"

// The files of a folder as they lie there, which needs no git. As changes, all of them are new.
// It opens plain files to read them and nothing else. Links are not followed, only read.
class Folder : public Source {
public:
    explicit Folder(const std::string& path);
    std::vector<ChangedFile> changed(const std::string& oldTree, const std::string& newTree, const std::vector<std::string>& patterns = {}) override;
    std::vector<Entry> list(const std::string& tree, const std::string& path = {}) override;
    std::string blob(const std::string& id) override;  // the id is the path with a colon in front, since one of nothing but zeros stands for no file

    // What git itself would start in this folder: settings and hooks of a repository, wherever one lies in it
    std::vector<Command> ofGit;
    std::vector<Unread> unread;  // folders that cannot be listed
    std::vector<std::string> beyond;

private:
    void gitFile(const std::filesystem::path& at, const std::string& name);
    void repository(const std::filesystem::path& at, const std::string& name);
    std::filesystem::path top;
    std::vector<Entry> files;  // in the order of their names
    std::unordered_map<std::string, std::string> links;  // where they lead
};

// The settings of a repository that start a program
std::vector<Command> gitSettings(const std::string& text);

// Everything that the build files in a folder run or download
Report checkFolder(const std::string& path);
