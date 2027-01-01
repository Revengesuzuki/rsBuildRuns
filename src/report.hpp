// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <string>

#include "compare.hpp"

// The name of a variable, or of what is kept like one, for people
std::string readable(const std::string& name);
std::string asText(const Report& r);
std::string asJson(const Report& r);
// Workflow commands that put the findings on the lines of the pull request
std::string asGithub(const Report& r, const std::string& stopToken, bool reportOnly = false);
std::string asMarkdown(const Report& r);
// What has to go into the file of accepted commands so that nothing here counts any more
std::string asEntries(const Report& r);
