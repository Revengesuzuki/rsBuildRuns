// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <climits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct Value {
    std::string text;
    int line = 0;
    std::string name = {};  // as the file spells it
    std::string file = {};
    enum class Scope {
        file,   // this file and the ones that can see it
        cache,  // a CMake cache entry, seen by every file
        local   // inside a function or loop, nobody else sees it
    };
    Scope scope = Scope::file;
    std::string target = {};  // the only target it is for, in a project of Xcode
    bool more = false;  // put behind what was there, as list(APPEND) does
    bool glued = false;  // with nothing in between, as string(APPEND) does
    bool settled = false;  // nothing here is a condition for it, so a value from before that line is gone
    bool up = false;  // set(... PARENT_SCOPE) outside of a function, for the folder above
    bool late = false;  // set when a function, a macro or a target runs, so its line says nothing about the order
    int until = INT_MAX;  // settled only up to here, where the loop around it ends
    bool first = false;  // set in a function, whatever happens in it, so nothing from before that line is left
    int of = -1;  // the function in the same file that a call gave it to
    bool worked = false;  // " with REPLACE" and the like in the text stand for what a command did, the file does not say it that way
};
using Values = std::map<std::string, std::vector<Value>>;

// The item list a text starts with, @(Name) for @(Name->'x') and %(Name.x), or nothing
std::string itemName(std::string_view text);

// Every value one file gives a variable. Which one wins depends on conditions we do not evaluate.
class Vars {
public:
    // MSBuild writes $(Name) and ignores case, CMake writes ${Name} and does not. A preset reads its environment with $env{Name}.
    // Xcode has $(Name) and ${Name}, and its scripts $Name. A task of VS Code asks for a setting with ${config:name}, and IAR writes $Name$.
    enum class Style { msbuild, cmake, presets, xcode, editor, iar };
    Vars() = default;
    explicit Vars(Style s) : style(s) {}

    void add(std::string_view name, std::string value, int line, Value::Scope scope = Value::Scope::file, bool more = false, const std::string& target = {});
    void add(const std::string& name, const Value& v) { values[key(name)].push_back(v); }
    void insert(const std::string& name, const Value& v);  // in the order of the lines
    // The last value of this one belongs right behind the one before it
    void glue(std::string_view name) { if (auto it = values.find(key(name)); it != values.end()) it->second.back().glued = true; }
    // The last value of this one is what a command made of something, with the way behind " with "
    void work(std::string_view name) { if (auto it = values.find(key(name)); it != values.end()) it->second.back().worked = true; }
    const std::vector<Value>* find(std::string_view name) const;
    const Values& all() const { return values; }
    // Says that the values from here on are, or are not, behind a condition
    void sure(bool is) { settles = is; }
    // Says that the values from here on are, or are not, set at a time that their line does not tell
    void running(bool is) { runs = is; }
    // The same for a value in a function
    void always(bool is) { first = is; }
    // Around a loop or a block: what is settled in it holds no longer than to its end
    void opens() { marks.push_back(inside.size()); }
    void ends(int line);
    // The last value of this one is for the folder above
    void raise(std::string_view name) { if (auto it = values.find(key(name)); it != values.end()) { it->second.back().up = true; it->second.back().settled = false; } }
    size_t count() const { size_t n = 0; for (auto& [k, vs] : values) n += vs.size(); return n; }
    std::string key(std::string_view name) const;

    // Names used directly in the text. Nested ones like ${a${b}} give only the inner name.
    std::vector<std::string> names(std::string_view text) const;
    bool nested(std::string_view text) const;

private:
    Style style = Style::cmake;
    bool settles = false, runs = false, first = false;
    std::vector<size_t> marks = {};
    std::vector<std::pair<std::string, size_t>> inside = {};  // what was settled since then
    Values values;
};
