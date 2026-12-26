// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <cctype>
#include <functional>
#include <string>
#include <vector>

#include "text.hpp"

// Enough JSON to visit every string of a file and keep line numbers
struct Json {
    const std::string& s;
    std::function<void(const std::vector<std::string>&, const std::string&, int)> onString;
    std::function<void(const std::vector<std::string>&, const std::string&, int)> onOther = {};  // numbers, true and the like
    size_t i = 0;
    int line = 1;
    std::string error = {};
    std::vector<std::string> path = {};
    std::vector<int> nth = {};  // beside each part of the path: which entry of a list it is
    bool comments = false;  // allowed in global.json

    bool fail(const char* e) { if (error.empty()) error = e; return false; }
    void ws() {
        for (;;) {
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) line += s[i++] == '\n';
            if (!comments || i + 1 >= s.size() || s[i] != '/' || (s[i + 1] != '/' && s[i + 1] != '*')) return;
            const bool block = s[i + 1] == '*';
            // a carriage return ends such a comment as well, for .NET and for VS Code
            const size_t e = block ? s.find("*/", i + 2) : s.find_first_of("\r\n", i + 2);
            // one that never ends is left standing and fails as JSON
            if (block && e == std::string::npos) return;
            for (const size_t to = e == std::string::npos ? s.size() : block ? e + 2 : e; i < to;) line += s[i++] == '\n';
        }
    }
    int hex4() {
        if (i + 4 > s.size()) return -1;
        int v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            if (!std::isxdigit(static_cast<unsigned char>(c))) return -1;
            v = v * 16 + (std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
        return v;
    }
    bool string(std::string& o) {
        for (++i; i < s.size() && s[i] != '"';) {
            if (s[i] == '\n') return fail("a string that runs over the end of its line");
            if (s[i] != '\\') { o += s[i++]; continue; }
            if (++i >= s.size()) break;
            const char c = s[i++];
            switch (c) {
                case 'n': o += '\n'; break;
                case 't': o += '\t'; break;
                case 'r': o += '\r'; break;
                case 'b': o += '\b'; break;
                case 'f': o += '\f'; break;
                case '"': case '\\': case '/': o += c; break;
                case 'u': {
                    int v = hex4();
                    if (v < 0) return fail("a bad \\u in a string");
                    unsigned long u = static_cast<unsigned long>(v);
                    if (u >= 0xD800 && u < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        i += 2;
                        v = hex4();
                        if (v < 0xDC00 || v > 0xDFFF) return fail("a bad \\u in a string");
                        u = 0x10000 + ((u - 0xD800) << 10) + (static_cast<unsigned long>(v) - 0xDC00);
                    }
                    appendUtf8(o, u);
                    break;
                }
                default: return fail("a backslash that JSON does not allow");
            }
        }
        if (i >= s.size()) return fail("a string that never ends");
        ++i;
        return true;
    }
    bool value() {
        ws();
        if (i >= s.size()) return fail("the file ends too early");
        if (path.size() > 100) return fail("more than 100 nested levels");
        if (s[i] == '{') {
            ++i;
            for (ws(); i < s.size() && s[i] != '}'; ws()) {
                std::string k;
                if (s[i] != '"') return fail("a name without quotes");
                if (!string(k)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return fail("a name without a value");
                ++i;
                path.push_back(k);
                nth.push_back(-1);
                if (!value()) return false;
                path.pop_back();
                nth.pop_back();
                if (!next('}')) return false;
            }
        } else if (s[i] == '[') {
            ++i;
            int n = 0;
            for (ws(); i < s.size() && s[i] != ']'; ws()) {
                path.emplace_back();
                nth.push_back(n++);
                if (!value()) return false;
                path.pop_back();
                nth.pop_back();
                if (!next(']')) return false;
            }
        } else if (s[i] == '"') {
            const int at = line;
            std::string v;
            if (!string(v)) return false;
            onString(path, v, at);
            return true;
        } else {
            const size_t from = i;
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '+' || s[i] == '.')) ++i;
            if (i > from && onOther) onOther(path, s.substr(from, i - from), line);
            return i > from || fail("something that is not JSON");
        }
        if (i >= s.size()) return fail("a bracket that is never closed");
        ++i;
        return true;
    }
    bool file() {
        if (!value()) return false;
        ws();
        return i >= s.size() || fail("text after the end of the JSON");
    }
    bool next(char close) {
        ws();
        if (i < s.size() && s[i] == ',') { ++i; return true; }
        return (i < s.size() && s[i] == close) || fail("a missing comma or bracket");
    }
};
