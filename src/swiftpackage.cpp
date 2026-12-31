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
    // "a\(b)c": where the b stands in the text, and what it consists of
    struct Inside {
        size_t at, size;
        std::vector<Token> code;
    };
    std::vector<Inside> inside = {};
};

struct Lexer {
    const std::string& s;
    size_t i = 0;
    int line = 1;

    bool letter(size_t k) const { return k < s.size() && (std::isalnum(static_cast<unsigned char>(s[k])) || s[k] == '_' || static_cast<unsigned char>(s[k]) >= 0x80); }
    bool at(const char* what) const { return s.compare(i, std::string_view(what).size(), what) == 0; }
    // A / where an operator cannot be starts an expression such as /a"b/
    bool pattern(const std::vector<Token>& before) const {
        if (s[i] != '/' || i + 1 >= s.size() || std::isspace(static_cast<unsigned char>(s[i + 1]))) return false;
        // a!/b and a?/b
        if (i && (s[i - 1] == '!' || s[i - 1] == '?')) return false;
        static const std::set<std::string> ahead{"return", "in", "try", "await", "if", "guard", "while", "case", "switch", "throw", "where", "else", "repeat"};
        if (!before.empty() && (before.back().kind == Token::string || (before.back().kind == Token::name && !ahead.count(before.back().text)) || std::string(")]}").find(before.back().text) != std::string::npos)) return false;
        for (size_t k = i + 1; k < s.size() && s[k] != '\n'; ++k) {
            if (s[k] == '\\') ++k;
            else if (s[k] == '/') return true;
        }
        return false;
    }
    void skipTo(const std::string& end) {
        while (i < s.size() && s.compare(i, end.size(), end) != 0) {
            if (s[i] == '\\' && i + 1 < s.size()) line += s[i++] == '\n';
            line += s[i++] == '\n';
        }
        i = std::min(i + end.size(), s.size());
    }
    Token string(size_t hashes) {
        const std::string pounds(hashes, '#');
        i += hashes;
        const bool block = at("\"\"\"");
        const std::string end = (block ? "\"\"\"" : "\"") + pounds, escape = "\\" + pounds;
        i += block ? 3 : 1;
        Token t{Token::string, "", line};
        while (i < s.size() && s.compare(i, end.size(), end) != 0 && (block || s[i] != '\n')) {
            if (s.compare(i, escape.size(), escape) != 0) { line += s[i] == '\n'; t.text += s[i++]; continue; }
            i += escape.size();
            if (i >= s.size()) break;
            const char c = s[i++];
            if (c == '(') {
                // a value put into the text. It can have texts of its own.
                const size_t from = i;
                auto code = tokens(true);
                const size_t place = t.text.size();
                t.text += "\\(" + s.substr(from, i - from);
                t.inside.push_back({place, t.text.size() - place, std::move(code)});
            } else if (c == 'u' && i < s.size() && s[i] == '{') {
                unsigned long u = 0;
                for (++i; i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i])); ++i) u = u % 0x1000000 * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(s[i])) ? s[i] - '0' : std::tolower(static_cast<unsigned char>(s[i])) - 'a' + 10);
                if (i < s.size() && s[i] == '}') ++i;
                appendUtf8(t.text, u);
            } else if (c == '\n') ++line;
            else t.text += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        }
        i += i < s.size() && s[i] == '\n' && !block ? 0 : end.size();
        i = std::min(i, s.size());
        return t;
    }
    // Up to the end, or to the bracket that closes the value in a text
    std::vector<Token> tokens(bool value = false) {
        std::vector<Token> out;
        if (++depth > 100) { deep = true; i = s.size(); return out; }
        int open = 1;
        while (i < s.size()) {
            if (s[i] == '\n') { ++line; ++i; continue; }
            if (std::isspace(static_cast<unsigned char>(s[i]))) { ++i; continue; }
            if (at("//")) { i = std::min(s.find_first_of("\r\n", i), s.size()); continue; }
            if (at("/*")) {
                // these can be nested
                int nested = 0;
                do {
                    if (at("/*")) { ++nested; i += 2; }
                    else if (at("*/")) { --nested; i += 2; }
                    else line += s[i++] == '\n';
                } while (nested && i < s.size());
                continue;
            }
            // $0 is a name as well
            if (letter(i) || s[i] == '`' || (s[i] == '$' && letter(i + 1))) {
                const size_t from = i;
                if (s[i] == '`') i = std::min(s.find('`', i + 1), s.size() - 1) + 1;
                else for (++i; letter(i);) ++i;
                std::string n = s.substr(from, i - from);
                if (n[0] == '`') n = n.substr(1, n.size() > 1 ? n.size() - 2 : 0);
                out.push_back({Token::name, n, line});
                continue;
            }
            size_t hashes = 0;
            while (i + hashes < s.size() && s[i + hashes] == '#') ++hashes;
            if (i + hashes < s.size() && s[i + hashes] == '"') { out.push_back(string(hashes)); continue; }
            if ((hashes && i + hashes < s.size() && s[i + hashes] == '/') || (!hashes && pattern(out))) {
                out.push_back({Token::mark, "/", line});
                i += hashes + 1;
                skipTo("/" + std::string(hashes, '#'));
                continue;
            }
            if (value && s[i] == '(') ++open;
            if (value && s[i] == ')' && --open == 0) { ++i; break; }
            out.push_back({Token::mark, std::string(1, s[i++]), line});
        }
        --depth;
        return out;
    }
    int depth = 0;
    bool deep = false;  // more than anybody writes, and what follows was not read
};

struct Manifest {
    struct Range {
        size_t from = 0, to = 0;
        bool operator<(const Range& o) const { return from != o.from ? from < o.from : to < o.to; }
    };
    Extracted out;
    std::vector<Token> t;
    std::vector<size_t> close;  // where the bracket that opens here ends
    std::map<size_t, std::vector<Range>> inside;  // the tokens of the values in a text
    std::map<std::string, std::vector<Range>> given;  // let x = ..., x = ..., func x() { ... }
    struct Parameter {
        std::string label, name;
    };
    std::map<std::string, std::vector<Parameter>> functions;  // those of this file
    std::set<std::string> members;  // names that belong to a type of this file, for E.name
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
            if (t[i].kind == Token::name) { if (!(i && is(i - 1, ".") && !members.count(w)) && !label(i)) w = filled(w, inside, left); }
            else if (const auto in = this->inside.find(i); in != this->inside.end()) {
                w.clear();
                size_t from = 0;
                for (size_t k = 0; k < in->second.size(); ++k) {
                    const auto& piece = t[i].inside[k];
                    const Range& code = in->second[k];
                    w += t[i].text.substr(from, piece.at - from);
                    const std::string raw = t[i].text.substr(piece.at, piece.size), value = left ? words(code, inside, left) : "";
                    // a name nobody gives anything to stays as it is written
                    w += value.empty() || "\\(" + value + ")" == raw ? raw : value;
                    from = piece.at + piece.size;
                }
                w += t[i].text.substr(from);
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
    void plugins(size_t from, size_t to) {
        std::set<std::string> seen;
        plugins(from, to, seen, 0);
    }
    // seen: each name is followed once, since two that name each other would never come to an end
    void plugins(size_t from, size_t to, std::set<std::string>& seen, int depth) {
        if (depth > 50) return;
        for (size_t i = from; i < to; ++i) {
            if (is(i, "[")) { plugins(i + 1, std::min(close[i], t.size()), seen, depth + 1); i = close[i]; }
            else if (close[i] > i) i = close[i];
            else if (t[i].kind == Token::string) push("Swift package plug-in", t[i].text, t[i].line, "the build runs it");
            else if (const auto it = given.find(t[i].text); t[i].kind == Token::name && it != given.end() && !(i && is(i - 1, ".")) && seen.insert(t[i].text).second) for (auto& r : it->second) plugins(r.from, r.to, seen, depth + 1);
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
                // ~ is the home folder here, and what stands in the environment nobody knows
                bool elsewhere = false;
                for (auto* w : {"environment", "getenv", "NSHomeDirectory", "homeDirectoryForCurrentUser"}) elsewhere = elsewhere || folder.find(w) != std::string::npos;
                // the name as it is written, because what gives it a value can hold much more than the folder
                std::string written;
                for (auto& a : all) if (a.label == "path") for (size_t i = a.from; i < a.to; ++i) if (t[i].kind != Token::mark) written += (written.empty() ? "" : " ") + t[i].text;
                Command& c = push("Swift package in a folder", elsewhere ? written : folder, line("path"));
                if (elsewhere) c.notes.push_back("which folder that is depends on the computer");
                else if (startsWith(folder, "~")) c.notes.push_back("it is not in this repository");
                else {
                    c.need = Command::Need::outside;
                    c.decides = "\"" + folder + "\"";
                }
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
            const std::string text = words(all[0]);
            const auto found = swiftOptions(text);
            for (auto& o : found) push("compiler option", o, t[at].line);
            // put together by a call, or taken from somewhere else
            std::set<std::string> seen;
            if (found.empty() && madeUp({all[0].from, all[0].to}, seen)) {
                Command& c = push("compiler option", text, t[at].line, "the options are worked out while the manifest runs");
                c.unknown = true;
            }
        }
        for (auto& a : all) if (a.label == "plugins") plugins(a.from, a.to);
    }

    // Is there a call in it whose result cannot be read in the text?
    bool madeUp(Range r, std::set<std::string>& seen) const {
        static const std::set<std::string> calls{"joined", "reversed", "replacingOccurrences", "environment", "contentsOfFile", "contentsOf", "base64Encoded", "format", "decoding", "getenv"};
        for (size_t i = r.from; i < std::min(r.to, t.size()); ++i) {
            if (t[i].kind != Token::name) continue;
            if (calls.count(t[i].text)) return true;
            if (const auto it = given.find(t[i].text); it != given.end() && seen.size() < 50 && seen.insert(t[i].text).second) for (auto& more : it->second) if (madeUp(more, seen)) return true;
        }
        return false;
    }

    // Does the manifest give this name something with that word in it?
    bool filledWith(const std::string& name, const char* word) const {
        const auto it = given.find(name);
        return it != given.end() && std::any_of(it->second.begin(), it->second.end(), [&](const Range& r) { for (size_t k = r.from; k < r.to; ++k) if (named(k, word)) return true; return false; });
    }

    // Is this one of the names that start another program, load a library or write a file?
    bool starts(size_t i) const {
        static const std::set<std::string> types{"Process", "NSTask", "NSAppleScript", "NSUserUnixTask", "NSUserScriptTask", "NSUserAppleScriptTask", "NSWorkspace", "OSAScript", "URLSession", "NSURLSession", "URLConnection", "NSURLConnection", "NSXPCConnection", "SMAppService", "NWConnection"},
            calls{"system", "popen", "posix_spawn", "posix_spawnp", "fork", "vfork", "execv", "execve", "execvp", "execvpe", "fexecve", "execl", "execlp", "execle", "dlopen", "dlsym", "syscall", "wordexp",
                "WinExec", "CreateProcessW", "CreateProcessA", "CreateProcessAsUserW", "CreateProcessWithLogonW", "CreateProcessWithTokenW", "ShellExecuteW", "ShellExecuteA", "ShellExecuteExW", "ShellExecuteExA", "LoadLibraryW", "LoadLibraryA", "LoadLibraryExW", "LoadLibraryExA", "_wsystem", "_popen", "_wpopen", "getStreamsToHost", "CFStreamCreatePairWithSocketToHost", "CFReadStreamCreateForHTTPRequest", "CFSocketCreate",
                "_spawnl", "_spawnlp", "_spawnv", "_spawnvp", "_wspawnl", "_wspawnlp", "_wspawnv", "_wspawnvp", "_execl", "_execlp", "_execv", "_execvp", "_wexecv", "_wexecvp",
                "NSCreateObjectFileImageFromFile", "CFBundleLoadExecutable", "CFBundleLoadExecutableAndReturnError", "CFBundleGetFunctionPointerForName", "LSOpenCFURLRef", "LSOpenFromURLSpec", "SMJobBless", "SMLoginItemSetEnabled", "getaddrinfo", "socket",
                // a class or a function by its name, and memory that is run as code
                "objc_getClass", "objc_lookUpClass", "objc_getRequiredClass", "objc_msgSend", "NSSelectorFromString", "sel_registerName", "_typeByName", "_getTypeByName", "mmap", "mprotect", "VirtualAlloc", "VirtualProtect"},
            files{"createFile", "copyItem", "moveItem", "linkItem", "replaceItem", "replaceItemAt", "createSymbolicLink", "fopen", "freopen", "symlink", "OutputStream", "archiveRootObject", "removeItem", "trashItem", "unlink", "unlinkat", "rmdir"},
            plain{"open", "creat", "rename"}, libraries{"Glibc", "Musl", "Android", "Darwin", "Foundation", "FoundationEssentials", "ucrt", "CRT", "WinSDK"};
        if (t[i].kind != Token::name || label(i)) return false;
        const std::string& n = t[i].text;
        const bool called = is(i + 1, "("), dot = i && is(i - 1, "."), module = dot && i > 1 && libraries.count(t[i - 2].text), member = dot && !module;
        if (i) for (auto* w : {"func", "let", "var", "case", "class", "struct", "enum", "typealias"}) if (named(i - 1, w) || (module && i > 2 && named(i - 3, w))) return false;
        if (types.count(n) || (n == "OutputStream" && !called)) return true;
        // Bundle(path: "x")!.load(), and FileDescriptor.open("x", .writeOnly)
        if (dot && called && (n == "load" || n == "loadAndReturnError") && i > 2) {
            const Range of = receiver(i - 1);
            for (size_t k = of.from; k < of.to; ++k) if (t[k].kind == Token::name && (t[k].text == "Bundle" || t[k].text == "NSBundle" || filledWith(t[k].text, "Bundle"))) return true;
        }
        if (n == "principalClass" && dot) return true;
        if (n == "open" && dot && i > 1 && named(i - 2, "FileDescriptor") && called) for (size_t k = i + 1; k < close[i + 1]; ++k) if (named(k, "writeOnly") || named(k, "readWrite")) return true;
        // import Subprocess, for its run()
        if (n == "Subprocess" && i && named(i - 1, "import")) return true;
        // a function can be handed on without a call: let run = system
        if (calls.count(n)) return called || (!member && !is(i + 1, ":") && !given.count(n) && (!i || t[i - 1].kind == Token::mark || named(i - 1, "return") || named(i - 1, "in") || named(i - 1, "else")));
        if (!called) return false;
        // @_silgen_name("system") func x(...)
        if (files.count(n) || n == "NSClassFromString" || n == "_silgen_name" || n == "_extern" || n == "extern" || (plain.count(n) && !member)) return true;
        // String(contentsOf: URL(string: "https://...")!)
        if (!member || n == "init") for (auto& a : arguments(i + 1)) if (a.label == "contentsOf") if (const std::string from = words(a); (from.find("://") != std::string::npos && from.find("file://") == std::string::npos) || from.find("URLComponents") != std::string::npos) return true;
        if (n == "write") for (auto& a : arguments(i + 1)) if (a.label == "to" || a.label == "toFile") return true;
        return n == "FileHandle" && i + 2 < t.size() && (startsWith(t[i + 2].text, "forWriting") || startsWith(t[i + 2].text, "forUpdating"));
    }

    // Over "<...>", or the place itself when there is none
    size_t overTypes(size_t i) const {
        if (!is(i, "<")) return i;
        int depth = 0;
        for (size_t k = i; k < t.size() && k < i + 200; ++k) {
            if (is(k, "<")) ++depth;
            else if (is(k, ">") && !is(k - 1, "-") && --depth == 0) return k + 1;
        }
        return i;
    }
    // (label name: Type = value, ...)
    std::vector<Parameter> parameters(size_t open) {
        std::vector<Parameter> all;
        const size_t end = std::min(close[open], t.size());
        for (size_t i = open + 1; i < end;) {
            size_t e = i, colon = 0, value = 0;
            for (; e < end && !is(e, ","); e = std::max(close[e], e) + 1) {
                if (!colon && is(e, ":")) colon = e;
                if (!value && assigns(e)) value = e;
            }
            const size_t last = colon ? colon - 1 : e - 1;
            if (last >= i && last < t.size() && t[last].kind == Token::name) {
                all.push_back({t[i].text, t[last].text});
                if (value) given[t[last].text].push_back({value + 1, std::min(e, end)});
            }
            i = e + 1;
        }
        return all;
    }
    // { a, b in ... } and { (a: String) -> Target in ... }, otherwise $0, $1 and so on
    std::vector<Parameter> closure(size_t open) {
        const size_t end = std::min(close[open], t.size());
        size_t in = open + 1;
        while (in < end && !named(in, "in") && !is(in, "{") && t[in].line <= t[open].line + 1) in = std::max(close[in], in) + 1;
        std::vector<Parameter> all;
        if (in < end && named(in, "in")) {
            if (is(open + 1, "(")) all = parameters(open + 1);
            else for (size_t i = open + 1; i < in && (is(i, ",") || t[i].kind == Token::name); ++i) if (t[i].kind == Token::name) all.push_back({"_", t[i].text});
        } else for (int k = 0; k < 10; ++k) all.push_back({"_", "$" + std::to_string(k)});
        for (auto& p : all) p.label = "_";
        return all;
    }
    // What stands in front of this dot
    Range receiver(size_t dot) const {
        size_t from = dot;
        while (from) {
            size_t k = from - 1;
            if (is(k, "!") || is(k, "?")) { from = k; continue; }
            if (is(k, ")") || is(k, "]") || is(k, "}")) {
                size_t open = k;
                while (open && !(close[open] == k && open != k)) --open;
                if (close[open] != k || open == k) break;
                k = open;
                // the name of what is called there
                if (!is(k, "[") && k && t[k - 1].kind == Token::name) --k;
            } else if (t[k].kind != Token::name && t[k].kind != Token::string) break;
            from = k;
            if (!from || !is(from - 1, ".")) break;
            --from;
        }
        return {from, dot};
    }

    void definitions() {
        for (size_t i = 0; i + 2 < t.size(); ++i) {
            if (!named(i, "enum") && !named(i, "struct") && !named(i, "class") && !named(i, "extension") && !named(i, "actor")) continue;
            size_t b = i + 1;
            while (b < t.size() && !is(b, "{") && !is(b, "}") && !is(b, ";") && !is(b, "=")) ++b;
            if (is(b, "{")) for (size_t k = b + 1; k < std::min(close[b], t.size()); ++k)
                if (t[k].kind == Token::name && (named(k - 1, "let") || named(k - 1, "var") || named(k - 1, "case") || named(k - 1, "func") || (is(k - 1, ",") && assigns(k + 1)))) members.insert(t[k].text);
        }
        for (size_t i = 0; i + 2 < t.size(); ++i) {
            if (t[i].kind != Token::name) continue;
            const std::string& n = t[i].text;
            if (n == "func") {
                const size_t open = overTypes(i + 2);
                if (!is(open, "(") || t[i + 1].kind != Token::name) continue;
                functions[t[i + 1].text] = parameters(open);
                // one of a library has no code of its own
                bool elsewhere = false;
                for (size_t k = i; k-- && k + 12 > i && !is(k, "{") && !is(k, "}") && !is(k, ";");) elsewhere = elsewhere || (is(k, "@") && (named(k + 1, "_silgen_name") || named(k + 1, "_extern") || named(k + 1, "extern")));
                if (elsewhere) { wrappers.insert(t[i + 1].text); continue; }
                size_t b = close[open];
                while (b < t.size() && !is(b, "{") && !(named(b, "func") && b > i) && !is(b, "}")) ++b;
                if (is(b, "{")) given[t[i + 1].text].push_back({b + 1, std::min(close[b], t.size())});
            } else if (n == "for") {
                // for (a, b) in list {
                size_t in = i + 1;
                while (in < t.size() && !named(in, "in") && !is(in, "{") && t[in].line == t[i].line) ++in;
                if (!named(in, "in")) continue;
                size_t e = in + 1;
                while (e < t.size() && !is(e, "{")) e = is(e, "(") || is(e, "[") ? close[e] + 1 : e + 1;
                for (size_t k = i + 1; k < in; ++k) if (t[k].kind == Token::name) given[t[k].text].push_back({in + 1, std::min(e, t.size())});
            } else if ((n == "let" || n == "var") && is(i + 1, "(")) {
                // let (a, b) = (1, 2)
                const size_t eq = close[i + 1] + 1;
                if (!assigns(eq)) continue;
                const Range all{eq + 1, expression(eq + 1)};
                std::vector<size_t> names;
                for (size_t k = i + 2; k < eq; ++k) if (t[k].kind == Token::name) names.push_back(k);
                const auto values = is(eq + 1, "(") && close[eq + 1] + 1 == all.to ? arguments(eq + 1) : std::vector<Arg>();
                for (size_t k = 0; k < names.size(); ++k) given[t[names[k]].text].push_back(values.size() == names.size() ? Range{values[k].from, values[k].to} : all);
            } else if (n == "let" || n == "var" || n == "typealias") {
                // over the type, which can take more than one line in its brackets
                size_t v = i + 2, last = i + 1;
                while (v < t.size() && t[v].line == t[last].line && !is(v, "=") && !is(v, "{") && !is(v, ";") && !is(v, ",")) {
                    last = std::min(close[v], t.size() - 1);
                    v = last + 1;
                }
                if (assigns(v)) {
                    given[t[i + 1].text].push_back({v + 1, expression(v + 1)});
                    if (is(v + 1, "{") && close[v + 1] < t.size() && !is(close[v + 1] + 1, "(")) functions[t[i + 1].text] = closure(v + 1);
                } else if (is(v, "{")) given[t[i + 1].text].push_back({v + 1, std::min(close[v], t.size())});
                // let a: String = "x", b: String = "y"
                for (size_t k = assigns(v) ? expression(v + 1) : v; is(k, ",") && k + 2 < t.size() && t[k + 1].kind == Token::name && is(k + 2, ":");) {
                    size_t w = k + 3;
                    while (w < t.size() && !is(w, "=") && !is(w, ",") && !is(w, ")") && !is(w, "}") && t[w].line == t[k + 1].line) w = std::max(close[w], w) + 1;
                    if (assigns(w)) given[t[k + 1].text].push_back({w + 1, expression(w + 1)});
                    k = assigns(w) ? expression(w + 1) : w;
                }
            } else if (!(i && (is(i - 1, ".") || named(i - 1, "let") || named(i - 1, "var") || named(i - 1, "typealias")))) {
                // x = y and x += y
                if (assigns(i + 1)) given[n].push_back({i + 2, expression(i + 2)});
                else if (is(i + 1, "+") && is(i + 2, "=")) given[n].push_back({i + 3, expression(i + 3)});
                else if (is(i + 1, ".") && (named(i + 2, "append") || named(i + 2, "insert")) && is(i + 3, "(")) given[n].push_back({i + 4, std::min(close[i + 3], t.size())});
            }
        }
        // what a call hands to a function, and what a list hands to the code behind it
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (is(i, "{") && i > 2 && t[i - 1].kind == Token::name && is(i - 2, ".")) {
                const Range from = receiver(i - 2);
                if (from.from < from.to) for (auto& p : closure(i)) given[p.name].push_back(from);
            }
            // .reduce([]) { ... }
            if (i > 3 && is(i, "{") && is(i - 1, ")")) {
                size_t open = i - 2;
                while (open && close[open] != i - 1) --open;
                if (open > 2 && t[open - 1].kind == Token::name && is(open - 2, ".")) if (const Range from = receiver(open - 2); from.from < from.to)
                    for (auto& p : closure(i)) given[p.name].push_back(from);
            }
            // .map({ ... }), and .map(f) with a function of this file
            if (i > 3 && is(i - 1, "(") && t[i - 2].kind == Token::name && is(i - 3, ".")) {
                const auto by = t[i].kind == Token::name && is(i + 1, ")") ? functions.find(t[i].text) : functions.end();
                const Range from = is(i, "{") || by != functions.end() ? receiver(i - 3) : Range{};
                if (from.from < from.to) for (auto& p : is(i, "{") ? closure(i) : by->second) given[p.name].push_back(from);
            }
            const auto f = functions.find(t[i].text);
            if (t[i].kind != Token::name || !is(i + 1, "(") || f == functions.end() || (i && named(i - 1, "func"))) continue;
            size_t next = 0;
            for (auto& a : arguments(i + 1)) {
                size_t k = next;
                if (!a.label.empty()) for (k = 0; k < f->second.size() && f->second[k].label != a.label;) ++k;
                if (k >= f->second.size()) continue;
                next = k + 1;
                if (a.from < a.to) given[f->second[k].name].push_back({a.from, a.to});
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
                    for (size_t i = r.from; i < r.to && !any && function; ++i) if (const auto in = inside.find(i); in != inside.end())
                        for (auto& code : in->second) for (size_t k = code.from; k < code.to; ++k) any = any || starts(k);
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
        Lexer lexer{text};
        t = lexer.tokens();
        if (lexer.deep) { out.error = "more than 100 nested levels"; out.errorLine = lexer.line; return; }
        // what stands inside a text comes after everything else
        std::vector<size_t> parts{0};
        for (size_t i = 0; i < t.size(); ++i) for (size_t k = 0; k < t[i].inside.size(); ++k) {
            t.push_back({Token::mark, ";", t[i].line});
            parts.push_back(t.size());
            const auto code = std::move(t[i].inside[k].code);
            t.insert(t.end(), code.begin(), code.end());
            inside[i].push_back({parts.back(), t.size()});
        }
        close.resize(t.size());
        for (size_t part = 0; part < parts.size(); ++part) {
            const size_t end = part + 1 < parts.size() ? parts[part + 1] - 1 : t.size();
            std::vector<size_t> open;
            for (size_t i = parts[part]; i < end; ++i) {
                close[i] = i;
                if (is(i, "(") || is(i, "[") || is(i, "{")) open.push_back(i);
                else if ((is(i, ")") || is(i, "]") || is(i, "}")) && !open.empty()) { close[open.back()] = i; open.pop_back(); }
            }
            for (const size_t o : open) close[o] = end;
            if (end < t.size()) close[end] = end;
        }
        for (size_t from = 0; from <= text.size();) {
            const size_t e = std::min(text.find('\n', from), text.size());
            source.push_back(text.substr(from, e - from));
            from = e + 1;
        }
        definitions();
        std::set<int> told;  // lines that are part of a finding
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (t[i].kind != Token::name) continue;
            const bool wrapper = wrappers.count(t[i].text) && (is(i + 1, "(") || is(i + 1, ".")) && !(i && (named(i - 1, "func") || (is(i - 1, ".") && !functions.count(t[i].text)))) && !label(i);
            const bool program = starts(i) || wrapper;
            if (program) places[t[i].line].push_back(i);
        }
        for (auto& [line, at] : places) if (!told.count(line)) code(at.front(), told);
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            if (t[i].kind != Token::name) continue;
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
    std::map<int, std::vector<size_t>> places;  // where something is started, by line
    // The line with seven more after it, the others that say something about the same program, and where their names come from
    void code(size_t at, std::set<int>& told) {
        std::set<int> lines, seen;
        const int from = t[at].line, last = static_cast<int>(source.size());
        // another start in these lines brings its own
        for (std::vector<int> todo{from}; !todo.empty();) {
            const int l = todo.back();
            todo.pop_back();
            if (!seen.insert(l).second) continue;
            for (int k = l; k < l + 8 && k <= last; ++k) {
                lines.insert(k);
                if (places.count(k)) todo.push_back(k);
            }
            // let p = Process()
            std::set<std::string> names;
            for (const size_t i : places[l]) if (i > 1 && (is(i - 1, "=") || is(i - 1, ":")) && t[i - 2].kind == Token::name) names.insert(t[i - 2].text);
            if (!names.empty()) for (size_t i = 0; i < t.size(); ++i) if (t[i].kind == Token::name && names.count(t[i].text)) for (int k = t[i].line; k <= t[expression(i) - 1].line; ++k) lines.insert(k);
        }
        told.insert(lines.begin(), lines.end());
        std::vector<int> todo(lines.begin(), lines.end());
        std::map<int, std::vector<size_t>> on;
        for (size_t i = 0; i < t.size(); ++i) on[t[i].line].push_back(i);
        while (!todo.empty() && lines.size() < 5000) {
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
