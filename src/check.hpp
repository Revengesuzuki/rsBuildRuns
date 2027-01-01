// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <memory>
#include <string>
#include <unordered_map>

#include "compare.hpp"
#include "git.hpp"

// Files read once, by git id and name. Two versions of a project share most of them.
using ReadCache = std::unordered_map<std::string, std::shared_ptr<const Extracted>>;

// Compares two trees of a repository. With everything that a folder holds as new, it lists all there is.
Report check(Source& git, const std::string& from, const std::string& to, ReadCache& cache);

// The same for a change that goes to a branch. What is accepted there, in the file of accept.hpp, does not count.
// The text of that file has to come from the branch and never from the change.
// dependencies: also say which ones are taken in another version, see dependencies.hpp.
Report check(Source& git, const std::string& from, const std::string& to, ReadCache& cache, const std::string& accepted, bool dependencies = false);
// The same inside of a dependency with this name and address. An entry for one of its commands has them in it.
Report checkWithin(Source& git, const std::string& from, const std::string& to, ReadCache& cache, const std::string& accepted, const std::string& dependency);
// What a report says about such a file as long as nobody has read it
std::string modulesUnread(const std::string& path);
// The file as it is in this tree, empty when there is none
std::string acceptedIn(Source& git, const std::string& tree);
