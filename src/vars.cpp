// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "command.hpp"
#include "vars.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>

#include "text.hpp"

std::string Vars::key(std::string_view name) const { return style == Style::msbuild ? lower(name) : std::string(name); }

void Vars::add(std::string_view name, std::string value, int line, Value::Scope scope, bool more, const std::string& target) {
    values[key(name)].push_back({tidy(value), line, std::string(name), {}, scope, target, more, false, settles && scope == Value::Scope::file, false, runs, INT_MAX, first && marks.empty()});
    if (!marks.empty() && settles && scope == Value::Scope::file) inside.emplace_back(key(name), values[key(name)].size() - 1);
}

void Vars::ends(int line) {
    if (marks.empty()) return;
    // what an inner one ends is gone from the list already
    for (size_t i = marks.back(); i < inside.size(); ++i) values[inside[i].first][inside[i].second].until = line;
    inside.resize(marks.back());
    marks.pop_back();
}

void Vars::insert(const std::string& name, const Value& v) {
    auto& all = values[key(name)];
    all.insert(std::find_if(all.begin(), all.end(), [&](const Value& x) { return x.line > v.line; }), v);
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
        for (std::string_view way : {"${config:", "${input:", "${command:cmake."}) for (size_t p = 0; (p = t.find(way, p)) != std::string_view::npos; p += way.size())
            if (const size_t e = t.find('}', p); e != std::string_view::npos) out.emplace_back(t.substr(p + 2, e - p - 2));
        // ${env.X}, ${cmake.X} and any other namespace that launch.vs.json has
        for (size_t p = 0; (p = t.find("${", p)) != std::string_view::npos; p += 2) {
            const size_t e = t.find('}', p), dot = t.find('.', p);
            if (e != std::string_view::npos && dot < e && t.substr(p, dot - p).find(':') == std::string_view::npos) out.emplace_back(t.substr(p + 2, e - p - 2));
        }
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
    // @X@ in a template for configure_file()
    if (style == Style::cmake) for (size_t p = 0; (p = t.find('@', p)) != std::string_view::npos;) {
        size_t e = ++p;
        while (e < t.size() && nameChar(t[e])) ++e;
        if (e >= t.size() || t[e] != '@' || e == p) continue;
        if (const std::string_view n = t.substr(p, e - p); std::find(out.begin(), out.end(), n) == out.end()) out.emplace_back(n);
        p = e + 1;
    }
    // the program of a line can come from an item list
    if (style == Style::msbuild) for (size_t p = 0; p != std::string_view::npos && p < t.size();) {
        while (p < t.size() && t[p] == '"') ++p;
        const std::string item = itemName(t.substr(p));
        // %(Tool), of whatever list the task goes through
        if (item.empty() && t.substr(p, 2) == "%(") if (const size_t e = t.find(')', p); e != std::string_view::npos && e > p + 2 && std::all_of(t.begin() + static_cast<long>(p) + 2, t.begin() + static_cast<long>(e), nameChar)) out.push_back("%(*." + std::string(t.substr(p + 2, e - p - 2)) + ")");
        // @(X->'%(Tool)')
        if (!item.empty() && t[p] == '@') if (const size_t to = t.find("->", p), end = std::min(t.find('\n', p), t.size()); to < end) for (size_t m = to; (m = t.find("%(", m)) < end; ++m)
            if (const size_t e = t.find(')', m); e < end && e > m + 2 && std::all_of(t.begin() + static_cast<long>(m) + 2, t.begin() + static_cast<long>(e), [](char c) { return nameChar(c) && c != '.'; }))
                out.push_back("%(" + item.substr(2, item.size() - 3) + "." + std::string(t.substr(m + 2, e - m - 2)) + ")");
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

const Value* KnownValues::choose(const std::string& name, const std::string& how) {
    auto [it, fresh] = chosen.emplace(name, nullptr);
    if (!fresh) return it->second;
    auto* all = vars.find(name);
    if (!all) return nullptr;
    // a value that grows is more than its last piece
    if (!turn && std::any_of(all->begin(), all->end(), [](const Value& v) { return v.more; })) return nullptr;
    // the first ones, and behind those the last and the one before it
    const bool back = turn > front;
    size_t left = back ? turn - front : turn ? turn : 1;
    std::set<std::string_view> seen;
    for (size_t i = 0; i < all->size(); ++i) {
        const Value& v = (*all)[back ? all->size() - 1 - i : i];
        if (v.text.empty() || v.text.size() >= 500 || v.text == "\"\"" || v.text == "(unset)" || v.text.find(how) != std::string::npos || startsWith(v.text, "find_") || startsWith(v.text, "the output of ")) continue;
        // of what a loop or another command gives to it, only a word such as CACHE
        if (v.worked && v.text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") != std::string::npos) continue;
        if (!turn && v.text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_{}") != std::string::npos) continue;
        if (turn && !seen.insert(v.text).second) continue;
        // with fewer values than turns it is the last one
        it->second = &v;
        if (!--left) break;
    }
    return it->second;
}

bool KnownValues::fill(std::string& text, bool quotes) {
    bool any = false;
    for (int steps = 0; steps < 8; ++steps) {
        bool done = true;
        for (auto& n : vars.names(text)) {
            const std::string how = open + n + close;
            const size_t at = text.find(how);
            const Value* v = at == std::string::npos ? nullptr : choose(n, how);
            if (!v) continue;
            std::string value = v->text;
            if (!quotes && value[0] == '"') if (const auto w = words(value); w.size() == 1) value = w[0];
            const size_t before = text.size();
            if (over || !replaceIn(text, how, value, std::max(before, size_t{20000}), at)) { over = true; return any; }
            if (text.size() > before && (grown += text.size() - before) > (64u << 20)) over = true;
            done = false;
            any = true;
            break;
        }
        if (done || text.size() > 4000) break;
    }
    return any;
}

void readAgain(Extracted& out, const std::string& open, const std::string& close, const std::function<bool(KnownValues&, Extracted&)>& read, const Vars* with) {
    if (!out.error.empty() || out.other) return;
    size_t most = 1;
    for (auto& [n, vs] : (with ? *with : out.vars).all()) if (n.find_first_of(" /") == std::string::npos && vs.size() > most && (!with || out.asks.count(n))) {
        std::set<std::string_view> texts;
        for (auto& v : vs) texts.insert(v.text);
        most = std::max(most, texts.size());
    }
    std::set<std::string> had;
    auto key = [](const Command& c) { return std::to_string(c.line) + '\x1f' + c.kind + '\x1f' + c.text + '\x1f' + c.folder + (c.need == Command::Need::nothing ? "" : "?"); };
    // these count whatever is in them
    auto settled = [](const Command& c) { return c.need == Command::Need::nothing || c.need == Command::Need::program || c.need == Command::Need::address || c.need == Command::Need::source; };
    std::map<std::pair<int, std::string>, bool> plain;
    for (auto& c : out.commands) {
        had.insert(key(c));
        // one without a variable in it is something else on the same line
        if ((c.text + c.decides + c.folder).find('$') == std::string::npos) continue;
        bool& any = plain[{c.line, c.kind}];
        any = any || (settled(c) && c.cls != Command::Class::files);
    }
    std::set<std::pair<int, std::string>> links, calls, values, packages, cached;
    for (auto& v : out.cache) cached.emplace(v.line, v.name + '\x1f' + v.text);
    std::set<std::string> named;
    for (auto& l : out.links) links.emplace(l.line, l.target);
    for (auto& c : out.calls) calls.emplace(c.line, c.name);
    const std::vector<Call> called = out.calls;
    // put(${zz} x) with a keyword in zz, or the name of a setting. Other arguments stay as they are written.
    auto keyword = [](const std::string& t) { return t.size() > 1 && std::isupper(static_cast<unsigned char>(t[0])) && std::all_of(t.begin(), t.end(), [](char x) { return std::isupper(static_cast<unsigned char>(x)) || std::isdigit(static_cast<unsigned char>(x)) || x == '_'; }); };
    std::map<std::pair<int, std::string>, std::set<std::vector<std::string>>> spelled;
    for (auto& [n, vs] : out.vars.all()) for (auto& v : vs) { values.emplace(v.line, n); values.emplace(v.line, n + '\x1f' + v.text); }
    for (auto& p : out.packages) if (p.name.find('$') == std::string::npos) { packages.emplace(p.line, ""); named.insert(p.name); }
    std::vector<std::pair<std::string, Value>> found;
    const Vars known = with ? *with : out.vars;
    for (size_t turn = 0; turn <= (most > KnownValues::front ? KnownValues::front + 2 : most); ++turn) {
        Extracted more;
        KnownValues in(known, turn, open, close);
        const bool changed = read(in, more);
        if (in.over && out.cut.empty()) out.cut = "with the values of its variables filled in it is too long to follow";
        if (!changed) { if (turn) break; continue; }
        // the same functions, or their numbers would mean others
        const bool same = more.functions.size() == out.functions.size();
        for (auto& c : more.commands) if ((same || c.function < 0) && had.insert(key(c)).second) {
            // an option that is still in a variable was looked for in the plain reading as well
            if (c.need == Command::Need::options || c.need == Command::Need::value || c.need == Command::Need::handed) continue;
            if (const auto it = plain.find({c.line, c.kind}); it != plain.end() && (it->second || c.need == Command::Need::outside)) continue;
            c.again = true;
            out.commands.push_back(std::move(c));
        }
        for (auto& l : more.links) if (links.emplace(l.line, l.target).second) out.links.push_back(std::move(l));
        for (auto& c : more.calls) {
            if (!same && c.function >= 0) continue;
            if (calls.emplace(c.line, c.name).second) { out.calls.push_back(std::move(c)); continue; }
            for (size_t i = 0; i < called.size(); ++i) {
                Call one = called[i];
                if (one.line != c.line || one.name != c.name || one.args.size() != c.args.size()) continue;
                bool any = false;
                for (size_t k = 0; k < one.args.size(); ++k) if (startsWith(one.args[k], open) && one.args[k].find(close) == one.args[k].size() - close.size() && keyword(c.args[k])) { one.args[k] = c.args[k]; any = true; }
                auto& ways = spelled[{c.line, c.name}];
                if (!any || !ways.insert(one.args).second) continue;
                one.again = true;
                out.calls.push_back(std::move(one));
            }
        }
        // what string(${how} X a b) gives to X, and names like "target x" and "SOURCES/x"
        for (auto& [n, vs] : more.vars.all()) if (n.find('$') == std::string::npos) for (auto& v : vs)
            if (!values.count({v.line, v.worked ? n + '\x1f' + v.text : n})) found.emplace_back(n, v);
        for (auto& p : more.packages) if (p.name.find('$') == std::string::npos && !packages.count({p.line, ""}) && named.insert(p.name).second) out.packages.push_back(p);
        for (auto& v : more.cache) if (cached.emplace(v.line, v.name + '\x1f' + v.text).second) out.cache.push_back(v);
        out.sought.insert(more.sought.begin(), more.sought.end());
    }
    std::set<std::string> added;
    for (auto& [n, v] : found) if (added.insert(n + '\x1f' + v.text + '\x1f' + std::to_string(v.line)).second) out.vars.insert(n, v);
}
