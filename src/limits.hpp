// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <chrono>
#include <cstddef>

// From here on this program ends with exit code 2, and says so, once it runs longer or takes more memory than this.
// A small change can be made so that comparing it takes all there is of both, and it must not count as clean then.
void limit(std::chrono::seconds time, size_t megabytes);
// What has to be put away before that, from the thread that looks at the limits
void beforeTheEnd(void (*what)());
// The work is done and only the report is left to write
void unlimited();
