// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <cctype>
#include <functional>

#include "command.hpp"
#include "text.hpp"

namespace {
// Enough JSON to walk a .uproject or .uplugin and keep line numbers
struct Json {
    const std::string& s;
    std::function<void(const std::vector<std::string>&, const std::string&, int)> onString;
    size_t i = 0;
    int line = 1;
    std::string error = {};
    std::vector<std::string> path = {};

    bool fail(const char* e) { if (error.empty()) error = e; return false; }
    void ws() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) line += s[i++] == '\n';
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
                if (!value()) return false;
                path.pop_back();
                if (!next('}')) return false;
            }
        } else if (s[i] == '[') {
            ++i;
            for (ws(); i < s.size() && s[i] != ']'; ws()) {
                path.emplace_back();
                if (!value()) return false;
                path.pop_back();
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
            return i > from || fail("something that is not JSON");
        }
        if (i >= s.size()) return fail("a bracket that is never closed");
        ++i;
        return true;
    }
    bool next(char close) {
        ws();
        if (i < s.size() && s[i] == ',') { ++i; return true; }
        return (i < s.size() && s[i] == close) || fail("a missing comma or bracket");
    }
};
}  // namespace

Extracted extractUnreal(const std::string& path, const std::string& text) {
    Extracted out;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        for (size_t k = 0; k < at.size(); ++k) {
            const std::string n = lower(at[k]);
            if (n != "prebuildsteps" && n != "postbuildsteps") continue;
            Command c;
            c.file = path;
            c.kind = at[k] + (k + 1 < at.size() && !at[k + 1].empty() ? " " + at[k + 1] : "");
            c.text = tidy(v);
            c.line = line;
            if (const size_t pad = longestPadding(v); pad >= 40)
                c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
            if (!c.text.empty()) out.commands.push_back(std::move(c));
            return;
        }
    }};
    bool ok = j.value();
    j.ws();
    if (ok && j.i < text.size()) ok = j.fail("text after the end of the JSON");
    if (!ok) {
        out.commands.clear();
        out.error = j.error;
        out.errorLine = j.line;
    }
    return out;
}
