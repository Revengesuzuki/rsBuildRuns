// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct Value {
    std::string text;
    int line = 0;
    std::string name = {};  // as the file spells it
};

// Every value a file gives a variable. Which one wins depends on conditions we do not evaluate.
class Vars {
public:
    // MSBuild writes $(Name) and ignores case, CMake writes ${Name} and does not.
    enum class Style { msbuild, cmake };
    explicit Vars(Style s) : style(s) {}

    void add(std::string_view name, std::string value, int line);
    const std::vector<Value>* find(std::string_view name) const;

    // Names used directly in the text. Nested ones like ${a${b}} give only the inner name.
    std::vector<std::string> names(std::string_view text) const;
    // Everything the text depends on, through other variables too.
    std::map<std::string, std::vector<Value>> behind(std::string_view text) const;
    bool usesVars(std::string_view text) const { return !names(text).empty() || nested(text); }
    bool nested(std::string_view text) const;

private:
    std::string key(std::string_view name) const;
    Style style;
    std::map<std::string, std::vector<Value>> all;
};
