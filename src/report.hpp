// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <string>

#include "compare.hpp"

std::string asText(const Report& r);
std::string asJson(const Report& r);
// Workflow commands that put the findings on the lines of the pull request
std::string asGithub(const Report& r, const std::string& stopToken, bool reportOnly = false);
std::string asMarkdown(const Report& r);
