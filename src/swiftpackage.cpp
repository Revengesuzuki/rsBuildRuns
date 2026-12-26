// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "command.hpp"
#include "text.hpp"

// Package.swift is a program. What is read here are the calls that nearly all of them consist of,
// and the names of what can start another program.
namespace {
struct Token {
    enum Kind { name, string, mark } kind;
    std::string text;
    int line;
};

std::vector<Token> tokens(const std::string& s) {
    std::vector<Token> out;
    int line = 1;
    size_t i = 0;
    auto letter = [&](size_t k) { return k < s.size() && (std::isalnum(static_cast<unsigned char>(s[k])) || s[k] == '_' || static_cast<unsigned char>(s[k]) >= 0x80); };
    while (i < s.size()) {
        if (s[i] == '\n') { ++line; ++i; continue; }
        if (std::isspace(static_cast<unsigned char>(s[i]))) { ++i; continue; }
        if (s.compare(i, 2, "//") == 0) { i = std::min(s.find('\n', i), s.size()); continue; }
        if (s.compare(i, 2, "/*") == 0) {
            // these can be nested
            int depth = 0;
            do {
                if (s.compare(i, 2, "/*") == 0) { ++depth; i += 2; }
                else if (s.compare(i, 2, "*/") == 0) { --depth; i += 2; }
                else line += s[i++] == '\n';
            } while (depth && i < s.size());
            continue;
        }
        if (letter(i) || s[i] == '`') {
            const size_t from = i;
            if (s[i] == '`') i = std::min(s.find('`', i + 1), s.size() - 1) + 1;
            else while (letter(i)) ++i;
            std::string n = s.substr(from, i - from);
            if (n[0] == '`') n = n.substr(1, n.size() > 1 ? n.size() - 2 : 0);
            out.push_back({Token::name, n, line});
            continue;
        }
        size_t hashes = 0;
        while (i + hashes < s.size() && s[i + hashes] == '#') ++hashes;
        if (i + hashes < s.size() && s[i + hashes] == '"') {
            const std::string pounds(hashes, '#');
            i += hashes;
            const bool block = s.compare(i, 3, "\"\"\"") == 0;
            const std::string end = (block ? "\"\"\"" : "\"") + pounds, escape = "\\" + pounds;
            i += block ? 3 : 1;
            Token t{Token::string, "", line};
            while (i < s.size() && s.compare(i, end.size(), end) != 0 && (block || s[i] != '\n')) {
                if (s.compare(i, escape.size(), escape) != 0) { line += s[i] == '\n'; t.text += s[i++]; continue; }
                i += escape.size();
                if (i >= s.size()) break;
                const char c = s[i++];
                if (c == '(') {
                    // a value put into the text
                    t.text += "\\(";
                    for (int depth = 1; depth && i < s.size(); ++i) {
                        depth += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
                        line += s[i] == '\n';
                        t.text += s[i];
                    }
                } else if (c == 'u' && i < s.size() && s[i] == '{') {
                    unsigned long u = 0;
                    for (++i; i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i])); ++i) u = u % 0x1000000 * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(s[i])) ? s[i] - '0' : std::tolower(static_cast<unsigned char>(s[i])) - 'a' + 10);
                    if (i < s.size() && s[i] == '}') ++i;
                    appendUtf8(t.text, u);
                } else if (c == '\n') ++line;
                else t.text += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            }
            i += i < s.size() && s[i] == '\n' && !block ? 0 : end.size();
            out.push_back(std::move(t));
            continue;
        }
        out.push_back({Token::mark, std::string(1, s[i++]), line});
    }
    return out;
}

struct Manifest {
    struct Range {
        size_t from = 0, to = 0;
        bool operator<(const Range& o) const { return from != o.from ? from < o.from : to < o.to; }
    };
    Extracted out;
    std::vector<Token> t;
    std::vector<size_t> close;  // where the bracket that opens here ends
    std::map<std::string, std::vector<Range>> given;  // let x = ..., x = ..., func x() { ... }
    std::set<std::string> wrappers;  // functions and other names behind which something is started
    std::vector<std::string> source;

    bool is(size_t i, const char* mark) const { return i < t.size() && t[i].kind == Token::mark && t[i].text == mark; }
    bool named(size_t i, const char* name) const { return i < t.size() && t[i].kind == Token::name && t[i].text == name; }
    bool assigns(size_t i) const { return is(i, "=") && !is(i + 1, "=") && !(i && (is(i - 1, "=") || is(i - 1, "!") || is(i - 1, "<") || is(i - 1, ">"))); }
    // "name:" in front of an argument
    bool label(size_t i) const { return is(i + 1, ":") && i && (is(i - 1, "(") || is(i - 1, ",")); }

    struct Arg {
        std::string label;
        size_t from = 0, to = 0;
    };
    std::vector<Arg> arguments(size_t open) const {
        std::vector<Arg> all;
        const size_t end = close[open];
        for (size_t i = open + 1; i < end;) {
            Arg a;
            if (t[i].kind == Token::name && is(i + 1, ":")) { a.label = t[i].text; i += 2; }
            a.from = i;
            while (i < end && !is(i, ",")) i = close[i] > i ? close[i] + 1 : i + 1;
            a.to = std::min(i, end);
            all.push_back(a);
            ++i;
        }
        return all;
    }
    // The end of the expression that starts here. It goes on in the next line when an operator stands between.
    size_t expression(size_t from) const {
        size_t i = from;
        while (i < t.size()) {
            if (is(i, ",") || is(i, ";") || is(i, ")") || is(i, "]") || is(i, "}")) break;
            if (i > from && t[i].line > t[i - 1].line) {
                auto goesOn = [&](size_t k) { for (auto* m : {".", "+", "?", ":", "&", "|", "="}) if (is(k, m)) return true; return false; };
                // a text over several lines starts further up than it ends
                if (!goesOn(i) && !goesOn(i - 1)) break;
            }
            i = std::max(close[i], i) + 1;
        }
        return std::min(i, t.size());
    }

    // Its words, without brackets and dots. A name that this file gives something to is replaced by that.
    std::string words(Range r) const {
        std::set<std::string> inside;
        size_t left = 20000;
        return words(r, inside, left);
    }
    std::string words(const Arg& a) const { return words(Range{a.from, a.to}); }
    std::string words(Range r, std::set<std::string>& inside, size_t& left) const {
        std::string s;
        for (size_t i = r.from; i < r.to && left; ++i) {
            if (t[i].kind == Token::mark) continue;
            std::string w = t[i].text;
            if (t[i].kind == Token::name) { if (!(i && is(i - 1, ".")) && !label(i)) w = filled(w, inside, left); }
            else for (size_t p = 0; (p = w.find("\\(", p)) != std::string::npos;) {
                const size_t e = w.find(')', p);
                if (e == std::string::npos) break;
                const std::string name = w.substr(p + 2, e - p - 2), value = filled(name, inside, left);
                if (value == name) { p = e; continue; }
                w.replace(p, e + 1 - p, value);
                p += value.size();
            }
            left -= std::min(left, w.size() + 1);
            s += (s.empty() ? "" : " ") + w;
        }
        return s;
    }
    std::string filled(const std::string& name, std::set<std::string>& inside, size_t& left) const {
        const auto it = given.find(name);
        if (it == given.end() || inside.size() > 50 || !inside.insert(name).second) return name;
        std::vector<std::string> all;
        for (auto& r : it->second) if (const std::string w = words(r, inside, left); !w.empty() && std::find(all.begin(), all.end(), w) == all.end()) all.push_back(w);
        inside.erase(name);
        std::string s;
        for (auto& w : all) s += (s.empty() ? "" : " | ") + w;
        return s.empty() ? name : s;
    }

    Command& push(const std::string& kind, const std::string& text, int line, const char* note = nullptr) {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(text);
        c.line = line;
        if (note) c.notes.push_back(note);
        out.commands.push_back(std::move(c));
        return out.commands.back();
    }

    // Plug-ins that are named by their text alone
    void plugins(size_t from, size_t to, int depth = 0) {
        if (depth > 50) return;
        for (size_t i = from; i < to; ++i) {
            if (is(i, "[")) { plugins(i + 1, std::min(close[i], t.size()), depth + 1); i = close[i]; }
            else if (close[i] > i) i = close[i];
            else if (t[i].kind == Token::string) push("Swift package plug-in", t[i].text, t[i].line, "the build runs it");
            else if (const auto it = given.find(t[i].text); t[i].kind == Token::name && it != given.end() && !(i && is(i - 1, "."))) for (auto& r : it->second) plugins(r.from, r.to, depth + 1);
        }
    }
    bool declares(const std::string& plugin) const {
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (!named(i, "plugin") || !is(i + 1, "(")) continue;
            bool same = false, kind = false;
            for (auto& a : arguments(i + 1)) { same = same || (a.label == "name" && words(a) == plugin); kind = kind || a.label == "capability"; }
            if (same && kind) return true;
        }
        return false;
    }

    void call(size_t at) {
        const std::string& f = t[at].text;
        const auto all = arguments(at + 1);
        auto has = [&](const char* label) { return std::any_of(all.begin(), all.end(), [&](const Arg& a) { return a.label == label; }); };
        auto value = [&](const char* label) { for (auto& a : all) if (a.label == label) return words(a); return std::string(); };
        auto line = [&](const char* label) { for (auto& a : all) if (a.label == label && a.from < a.to) return t[a.from].line; return t[at].line; };
        if (f == "package" && at && is(at - 1, ".")) {
            Package p{repository(value("url")), "", line("url")};
            if (p.name.empty()) { p.name = value("id"); p.line = line("id"); }
            if (const std::string folder = value("path"); !folder.empty()) {
                Command& c = push("Swift package in a folder", folder, line("path"));
                c.need = Command::Need::outside;
                c.decides = "\"" + folder + "\"";
            }
            // the rest says which version
            for (auto& a : all) if (a.label != "url" && a.label != "id" && a.label != "path" && a.label != "name" && a.label != "traits")
                p.version += (p.version.empty() ? "" : " ") + a.label + (a.label.empty() ? "" : " ") + words(a);
            p.from = "Swift";
            if (!p.name.empty()) out.packages.push_back(std::move(p));
        } else if (f == "binaryTarget" && !value("url").empty()) {
            push(f, value("name") + " " + value("url") + " " + value("checksum"), line("url"), "a finished library or program, not built from source").cls = Command::Class::download;
        } else if (f == "plugin" && !value("capability").empty()) {
            // one for a command only runs when somebody asks for it
            if (value("capability").find("buildTool") != std::string::npos) push("Swift build plug-in", value("name") + (value("path").empty() ? "" : " " + value("path")), t[at].line, "the build runs it for every target that uses it");
        } else if (f == "macro" && !value("name").empty()) {
            push("Swift macro", value("name") + (value("path").empty() ? "" : " " + value("path")), t[at].line, "the compiler starts it");
        } else if (f == "plugin" && !value("name").empty() && !has("targets") && (has("package") || !declares(value("name")))) {
            push("Swift package plug-in", value("name") + (value("package").empty() ? "" : " " + value("package")), t[at].line, "the build runs it");
        } else if (f == "unsafeFlags" && !all.empty()) {
            for (auto& o : swiftOptions(words(all[0]))) push("compiler option", o, t[at].line);
        }
        for (auto& a : all) if (a.label == "plugins") plugins(a.from, a.to);
    }

    // Is this one of the names that start another program, load a library or write a file?
    bool starts(size_t i) const {
        static const std::set<std::string> types{"Process", "NSTask", "NSAppleScript"},
            functions{"system", "popen", "posix_spawn", "posix_spawnp", "fork", "vfork", "execv", "execve", "execvp", "execl", "execlp", "dlopen", "dlsym", "syscall", "WinExec", "CreateProcessW"},
            files{"createFile", "copyItem", "moveItem", "linkItem", "createSymbolicLink", "fopen", "freopen", "symlink", "OutputStream"};
        if (t[i].kind != Token::name || label(i)) return false;
        const std::string& n = t[i].text;
        const bool called = is(i + 1, "("), member = i && is(i - 1, ".");
        if (i) for (auto* w : {"func", "let", "var", "case", "class", "struct", "enum", "typealias"}) if (named(i - 1, w)) return false;
        if (types.count(n)) return true;
        if (functions.count(n)) return called || (!member && i && (is(i - 1, "=") || is(i - 1, "(") || is(i - 1, ",")) && !given.count(n));
        if (!called) return false;
        if (files.count(n)) return true;
        if (n == "write") for (auto& a : arguments(i + 1)) if (a.label == "to" || a.label == "toFile") return true;
        return n == "FileHandle" && i + 2 < t.size() && (startsWith(t[i + 2].text, "forWriting") || startsWith(t[i + 2].text, "forUpdating"));
    }

    void definitions() {
        for (size_t i = 0; i + 2 < t.size(); ++i) {
            if (t[i].kind != Token::name) continue;
            const std::string& n = t[i].text;
            if (n == "func" && is(i + 2, "(")) {
                size_t b = close[i + 2];
                while (b < t.size() && !is(b, "{") && !named(b, "func") && !is(b, "}")) ++b;
                if (is(b, "{")) given[t[i + 1].text].push_back({b + 1, std::min(close[b], t.size())});
            } else if (n == "let" || n == "var" || n == "typealias") {
                // over the type, which can take more than one line in its brackets
                size_t v = i + 2, last = i + 1;
                while (v < t.size() && t[v].line == t[last].line && !is(v, "=") && !is(v, "{") && !is(v, ";") && !is(v, ",")) {
                    last = std::min(close[v], t.size() - 1);
                    v = last + 1;
                }
                if (assigns(v)) given[t[i + 1].text].push_back({v + 1, expression(v + 1)});
                else if (is(v, "{")) given[t[i + 1].text].push_back({v + 1, std::min(close[v], t.size())});
            } else if (!(i && (is(i - 1, ".") || named(i - 1, "let") || named(i - 1, "var") || named(i - 1, "typealias")))) {
                // x = y and x += y
                if (assigns(i + 1)) given[n].push_back({i + 2, expression(i + 2)});
                else if (is(i + 1, "+") && is(i + 2, "=")) given[n].push_back({i + 3, expression(i + 3)});
                else if (is(i + 1, ".") && (named(i + 2, "append") || named(i + 2, "insert")) && is(i + 3, "(")) given[n].push_back({i + 4, std::min(close[i + 3], t.size())});
            }
        }
        // let run = system, typealias P = Process, func sh() { Process() }
        bool more = true;
        for (int round = 0; more && round < 20; ++round) {
            more = false;
            for (auto& [n, ranges] : given) {
                if (wrappers.count(n)) continue;
                for (auto& r : ranges) {
                    const bool function = r.from && is(r.from - 1, "{"), closure = is(r.from, "{") && close[r.from] + 1 >= r.to;
                    bool any = false;
                    for (size_t i = r.from; i < r.to && !any; ++i) {
                        if (!starts(i) && !(t[i].kind == Token::name && wrappers.count(t[i].text) && !label(i))) continue;
                        // what a call gives back starts nothing, apart from the address of a function
                        const bool used = is(i + 1, "(") || (is(i + 1, ".") && !named(i + 2, "self"));
                        any = function || closure || !used || t[i].text == "dlsym";
                    }
                    if (any) { wrappers.insert(n); more = true; break; }
                }
            }
        }
    }

    void read(const std::string& text) {
        t = tokens(text);
        close.resize(t.size());
        std::vector<size_t> open;
        for (size_t i = 0; i < t.size(); ++i) {
            close[i] = i;
            if (is(i, "(") || is(i, "[") || is(i, "{")) open.push_back(i);
            else if ((is(i, ")") || is(i, "]") || is(i, "}")) && !open.empty()) { close[open.back()] = i; open.pop_back(); }
        }
        for (const size_t o : open) close[o] = t.size();
        for (size_t from = 0; from <= text.size();) {
            const size_t e = std::min(text.find('\n', from), text.size());
            source.push_back(text.substr(from, e - from));
            from = e + 1;
        }
        definitions();
        std::set<int> told;  // lines that are part of a finding
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (t[i].kind != Token::name) continue;
            const bool wrapper = wrappers.count(t[i].text) && (is(i + 1, "(") || is(i + 1, ".")) && !(i && (named(i - 1, "func") || is(i - 1, "."))) && !label(i);
            if ((starts(i) || wrapper) && !told.count(t[i].line)) code(i, told);
            if (is(i + 1, "(")) call(i);
            if (t[i].text == "url" && i && is(i - 1, ".") && assigns(i + 1)) push("binaryTarget url", words(Range{i + 2, expression(i + 2)}), t[i].line, "a finished library or program, not built from source").cls = Command::Class::download;
            // target.plugins = ["x"], target.plugins?.append("x")
            if (t[i].text == "plugins" && i && is(i - 1, ".")) {
                size_t k = i + 1;
                if (is(k, "?") || is(k, "!")) ++k;
                if (is(k, "+")) ++k;
                if (assigns(k)) plugins(k + 1, expression(k + 1));
                else if (is(k, ".") && is(k + 2, "(")) plugins(k + 3, std::min(close[k + 2], t.size()));
            }
        }
    }
    // The line with seven more after it, the others that say something about the same program, and where their names come from
    void code(size_t at, std::set<int>& told) {
        std::set<int> lines;
        const int from = t[at].line, last = static_cast<int>(source.size());
        for (int l = from; l < from + 8 && l <= last; ++l) lines.insert(l);
        // let p = Process()
        std::set<std::string> names;
        if (at > 2 && is(at - 1, "=") && t[at - 2].kind == Token::name) names.insert(t[at - 2].text);
        for (size_t i = 0; i < t.size(); ++i) if (t[i].kind == Token::name && names.count(t[i].text)) for (int l = t[i].line; l <= t[expression(i) - 1].line; ++l) lines.insert(l);
        told.insert(lines.begin(), lines.end());
        std::vector<int> todo(lines.begin(), lines.end());
        std::map<int, std::vector<size_t>> on;
        for (size_t i = 0; i < t.size(); ++i) on[t[i].line].push_back(i);
        while (!todo.empty() && lines.size() < 200) {
            const int l = todo.back();
            todo.pop_back();
            for (const size_t i : on[l]) {
                if (t[i].kind != Token::name || label(i) || (i && is(i - 1, "."))) continue;
                const auto it = given.find(t[i].text);
                if (it == given.end()) continue;
                for (auto& r : it->second) if (r.from < r.to) for (int k = t[r.from ? r.from - 1 : 0].line; k <= t[r.to - 1].line; ++k) if (lines.insert(k).second) todo.push_back(k);
            }
        }
        std::string text;
        for (const int l : lines) text += source[static_cast<size_t>(l) - 1] + "\n";
        push("code in Package.swift", text, from, "it runs as soon as the package is looked at").decides = t[at].text;
    }
};
}  // namespace

Extracted extractSwiftPackage(const std::string& text) {
    Manifest m;
    m.out.vars = Vars(Vars::Style::xcode);
    m.read(text);
    return m.out;
}
