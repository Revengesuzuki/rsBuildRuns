// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

std::string lower(std::string_view s);
bool startsWith(std::string_view s, std::string_view head);
bool endsWith(std::string_view s, std::string_view tail);

// Trims each line and folds blanks inside it. Line breaks stay, a shell sees them.
std::string tidy(std::string_view s);

// Words as a command line has them. Quotes keep blanks together and are dropped.
std::vector<std::string> words(std::string_view text);

// Longest run of blanks with something after it. Padding pushes a command out of view.
size_t longestPadding(std::string_view s);

// UTF-8 text without its byte order mark. UTF-16 is converted. Nothing for binary data.
std::optional<std::string> decode(const std::string& raw);

// Puts one text in the place of another, everywhere from this place on. False, and nothing changed, when the result would be longer than most.
bool replaceIn(std::string& text, std::string_view what, std::string_view by, size_t most, size_t from = 0);

// Control characters, bidi marks and zero-width characters written out as \x1B or \u202E.
std::string printable(std::string_view s, bool keepNewlines = false);

// A path with a/./b, a//b and a/x/../b written the short way, with / in it. A folder that is a variable stays.
std::string straight(std::string_view path);

// %2E is a dot
std::string unescaped(std::string_view s);

void appendUtf8(std::string& out, unsigned long c);
