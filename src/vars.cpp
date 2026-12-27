// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "vars.hpp"

#include <algorithm>
#include <cctype>

#include "text.hpp"

std::string Vars::key(std::string_view name) const { return style == Style::msbuild ? lower(name) : std::string(name); }

void Vars::add(std::string_view name, std::string value, int line, Value::Scope scope, bool more, const std::string& target) {
    values[key(name)].push_back({tidy(value), line, std::string(name), {}, scope, target, more, false, false});
}

const std::vector<Value>* Vars::find(std::string_view name) const {
    auto it = values.find(key(name));
    return it == values.end() ? nullptr : &it->second;
}

static bool nameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '/' || c == '+';
}

std::string itemName(std::string_view t) {
    if (t.size() < 4 || (t[0] != '@' && t[0] != '%') || t[1] != '(') return "";
    size_t e = 2;
    while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) ++e;
    // %(FullPath) names no list
    if (e == 2 || e >= t.size() || (t[0] == '%' && t[e] != '.')) return "";
    return "@(" + std::string(t.substr(2, e - 2)) + ")";
}

std::vector<std::string> Vars::names(std::string_view t) const {
    std::vector<std::string> out;
    if (style == Style::xcode) {
        for (size_t p = 0; (p = t.find('$', p)) != std::string_view::npos;) {
            const size_t b = ++p < t.size() && (t[p] == '(' || t[p] == '{') ? p + 1 : p;
            size_t e = b;
            while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) ++e;
            // $(NAME:lower), but not the $(command x) of a shell
            if (e == b || std::isdigit(static_cast<unsigned char>(t[b])) || (b > p && (e >= t.size() || std::string_view("):}[%#/").find(t[e]) == std::string_view::npos))) continue;
            const std::string_view n = t.substr(b, e - b);
            if (n != "inherited" && std::find(out.begin(), out.end(), n) == out.end()) out.emplace_back(n);
        }
        return out;
    }
    if (style == Style::editor) {
        // of VS Code, and two of Visual Studio
        for (std::string_view way : {"${config:", "${env.", "${cmake."}) for (size_t p = 0; (p = t.find(way, p)) != std::string_view::npos; p += way.size())
            if (const size_t e = t.find('}', p); e != std::string_view::npos) out.emplace_back(t.substr(p + 2, e - p - 2));
        return out;
    }
    if (style == Style::iar) {
        for (size_t p = 0, e; (p = t.find('$', p)) != std::string_view::npos && (e = t.find('$', p + 1)) != std::string_view::npos; p = e) {
            const std::string_view n = t.substr(p + 1, e - p - 1);
            if (n.empty() || !std::all_of(n.begin(), n.end(), nameChar)) continue;
            out.emplace_back(n);
            if (++e >= t.size()) break;
        }
        return out;
    }
    // a preset that inherits from this one has another name
    if (style == Style::presets) for (auto* own : {"${presetName}", "${configurePresetName}"}) if (t.find(own) != std::string_view::npos && out.empty()) out.emplace_back("presetName");
    const char open = style == Style::msbuild ? '(' : '{', close = style == Style::msbuild ? ')' : '}';
    for (size_t p = 0; (p = t.find('$', p)) != std::string_view::npos; ++p) {
        // $CACHE{Name} is the same variable, $ENV{Name} is one of its own
        const bool env = style == Style::cmake && t.substr(p + 1, 4) == "ENV{";
        const size_t b = style == Style::presets || env ? p + 4 : style == Style::cmake && t.substr(p + 1, 6) == "CACHE{" ? p + 6 : p + 1;
        if (b >= t.size() || t[b] != open || (style == Style::presets && t.substr(p, 4) != "$env")) continue;
        size_t e = b + 1;
        while (e < t.size() && nameChar(t[e])) ++e;
        // $(Name.Trim()) still reads Name
        std::string_view n = t.substr(b + 1, e - b - 1);
        if (env && e < t.size() && t[e] == close) n = t.substr(p + 1, e - p);
        if (style == Style::msbuild) n = n.substr(0, n.find_first_of("./+"));
        else if (e >= t.size() || t[e] != close) continue;
        if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.emplace_back(n);
    }
    if (style == Style::cmake) for (size_t p = 0; (p = t.find("$<TARGET_PROPERTY:", p)) != std::string_view::npos;) {
        p += 18;
        const size_t e = t.find('>', p), comma = t.find(',', p);
        if (e == std::string_view::npos || comma > e) continue;
        std::string n = "PROPERTY/" + std::string(t.substr(p, comma - p)) + "/" + std::string(t.substr(comma + 1, e - comma - 1));
        std::replace(n.begin(), n.end(), ':', '.');
        if (std::all_of(n.begin(), n.end(), nameChar)) out.push_back(std::move(n));
    }
    // the program of a line can come from an item list
    if (style == Style::msbuild) for (size_t p = 0; p != std::string_view::npos && p < t.size();) {
        while (p < t.size() && t[p] == '"') ++p;
        const std::string item = itemName(t.substr(p));
        if (!item.empty() && std::find(out.begin(), out.end(), item) == out.end()) {
            out.push_back(item);
            if (t[p] == '%') if (const size_t e = t.find(')', p); e != std::string_view::npos) out.emplace_back(t.substr(p, e + 1 - p));
        }
        p = t.find('\n', p);
        if (p != std::string_view::npos) ++p;
    }
    return out;
}

bool Vars::nested(std::string_view t) const {
    if (style != Style::cmake) return false;
    int depth = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '$' && i + 1 < t.size() && t[i + 1] == '{') { if (++depth > 1) return true; ++i; }
        else if (t[i] == '}' && depth) --depth;
    }
    return false;
}
