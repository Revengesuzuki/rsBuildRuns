// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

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
    Extracted out;
    std::vector<Token> t;
    std::vector<size_t> close;  // where the bracket that opens here ends
    std::map<std::string, std::string> constants;  // let x = "..."

    bool is(size_t i, const char* mark) const { return i < t.size() && t[i].kind == Token::mark && t[i].text == mark; }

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
    // Its words, without brackets and dots. A name that only stands for a text is that text.
    std::string words(const Arg& a) const {
        std::string s;
        for (size_t i = a.from; i < a.to; ++i) {
            if (t[i].kind == Token::mark) continue;
            auto c = t[i].kind == Token::name ? constants.find(t[i].text) : constants.end();
            s += (s.empty() ? "" : " ") + (c == constants.end() ? t[i].text : c->second);
        }
        return s;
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

    void call(size_t at) {
        const std::string& f = t[at].text;
        const auto all = arguments(at + 1);
        auto given = [&](const char* label) { for (auto& a : all) if (a.label == label) return words(a); return std::string(); };
        auto line = [&](const char* label) { for (auto& a : all) if (a.label == label && a.from < a.to) return t[a.from].line; return t[at].line; };
        if (f == "package" && at && is(at - 1, ".")) {
            Package p{repository(given("url")), "", line("url")};
            if (p.name.empty()) { p.name = given("id"); p.line = line("id"); }
            if (const std::string folder = given("path"); !folder.empty()) {
                Command& c = push("Swift package in a folder", folder, line("path"));
                c.need = Command::Need::outside;
                c.decides = "\"" + folder + "\"";
            }
            // the rest says which version
            for (auto& a : all) if (a.label != "url" && a.label != "id" && a.label != "path" && a.label != "name" && a.label != "traits")
                p.version += (p.version.empty() ? "" : " ") + a.label + (a.label.empty() ? "" : " ") + words(a);
            p.from = "Swift";
            if (!p.name.empty()) out.packages.push_back(std::move(p));
        } else if (f == "binaryTarget" && !given("url").empty()) {
            push(f, given("name") + " " + given("url") + " " + given("checksum"), line("url"), "a finished library or program, not built from source").cls = Command::Class::download;
        } else if (f == "plugin" && !given("capability").empty()) {
            // one for a command only runs when somebody asks for it
            if (given("capability").find("buildTool") != std::string::npos) push("Swift build plug-in", given("name") + (given("path").empty() ? "" : " " + given("path")), t[at].line, "the build runs it for every target that uses it");
        } else if (f == "macro" && !given("name").empty()) {
            push("Swift macro", given("name") + (given("path").empty() ? "" : " " + given("path")), t[at].line, "the compiler starts it");
        } else if (f == "plugin" && !given("package").empty()) {
            push("Swift package plug-in", given("name") + " " + given("package"), t[at].line, "the build runs it");
        } else if (f == "unsafeFlags" && !all.empty()) {
            for (auto& o : swiftOptions(words(all[0]))) push("compiler option", o, t[at].line);
        }
        // a plug-in can also be named by its text alone
        for (auto& a : all) if (a.label == "plugins")
            for (size_t i = a.from + 1; i + 1 < a.to; i = close[i] > i ? close[i] + 1 : i + 1)
                if (t[i].kind == Token::string) push("Swift package plug-in", t[i].text, t[i].line, "the build runs it");
    }

    void read(const std::string& text) {
        t = tokens(text);
        close.resize(t.size());
        std::vector<size_t> open;
        for (size_t i = 0; i < t.size(); ++i) {
            close[i] = i;
            if (is(i, "(") || is(i, "[") || is(i, "{")) open.push_back(i);
            else if ((is(i, ")") || is(i, "]") || is(i, "}")) && !open.empty()) { close[open.back()] = i; open.pop_back(); }
            if (t[i].kind == Token::name && (t[i].text == "let" || t[i].text == "var") && i + 3 < t.size()) {
                size_t v = i + 2;
                if (is(v, ":") && v + 2 < t.size()) v += 2;
                if (is(v, "=") && v + 1 < t.size() && t[v + 1].kind == Token::string) constants[t[i + 1].text] = t[v + 1].text;
            }
        }
        for (const size_t o : open) close[o] = t.size();
        static const std::set<std::string> starts{"Process", "NSTask", "system", "popen", "posix_spawn", "posix_spawnp", "fork", "vfork", "execv", "execve", "execvp", "execl", "execlp", "dlopen", "NSAppleScript", "WinExec", "CreateProcessW"};
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (t[i].kind != Token::name || !is(i + 1, "(")) continue;
            if (starts.count(t[i].text) && !(i && t[i - 1].text == "func")) code(text, i);
            call(i);
        }
    }
    // With some lines after it, since the program is often set there
    void code(const std::string& text, size_t at) {
        if (!out.commands.empty() && out.commands.back().kind == "code in Package.swift") return;
        size_t from = 0;
        for (int l = 1; l < t[at].line; ++l) from = text.find('\n', from) + 1;
        size_t to = from;
        for (int l = 0; l < 8 && to < text.size(); ++l) to = std::min(text.find('\n', to), text.size() - 1) + 1;
        push("code in Package.swift", text.substr(from, to - from), t[at].line, "it runs as soon as the package is looked at").decides = t[at].text;
    }
};
}  // namespace

Extracted extractSwiftPackage(const std::string& text) {
    Manifest m;
    m.out.vars = Vars(Vars::Style::xcode);
    m.read(text);
    return m.out;
}
