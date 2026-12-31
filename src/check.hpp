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
