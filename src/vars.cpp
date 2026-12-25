// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "vars.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "text.hpp"

std::string Vars::key(std::string_view name) const { return style == Style::msbuild ? lower(name) : std::string(name); }

void Vars::add(std::string_view name, std::string value, int line) { all[key(name)].push_back({tidy(value), line, std::string(name)}); }

const std::vector<Value>* Vars::find(std::string_view name) const {
    auto it = all.find(key(name));
    return it == all.end() ? nullptr : &it->second;
}

static bool nameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '/' || c == '+';
}

std::vector<std::string> Vars::names(std::string_view t) const {
    std::vector<std::string> out;
    const char open = style == Style::msbuild ? '(' : '{', close = style == Style::msbuild ? ')' : '}';
    for (size_t p = 0; (p = t.find('$', p)) != std::string_view::npos; ++p) {
        if (p + 1 >= t.size() || t[p + 1] != open) continue;
        size_t e = p + 2;
        while (e < t.size() && nameChar(t[e])) ++e;
        // $(Name.Trim()) still reads Name
        std::string_view n = t.substr(p + 2, e - p - 2);
        if (style == Style::msbuild) n = n.substr(0, n.find_first_of("./+"));
        else if (e >= t.size() || t[e] != close) continue;
        if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.emplace_back(n);
    }
    return out;
}

bool Vars::nested(std::string_view t) const {
    if (style == Style::msbuild) return false;
    int depth = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '$' && i + 1 < t.size() && t[i + 1] == '{') { if (++depth > 1) return true; ++i; }
        else if (t[i] == '}' && depth) --depth;
    }
    return false;
}

std::map<std::string, std::vector<Value>> Vars::behind(std::string_view text) const {
    std::map<std::string, std::vector<Value>> out;
    std::set<std::string> seen;
    std::vector<std::string> todo = names(text);
    while (!todo.empty()) {
        std::string n = key(todo.back());
        todo.pop_back();
        if (!seen.insert(n).second) continue;
        const auto* v = find(n);
        if (!v) continue;
        out[n] = *v;
        for (auto& x : *v)
            for (auto& m : names(x.text)) todo.push_back(m);
    }
    return out;
}
