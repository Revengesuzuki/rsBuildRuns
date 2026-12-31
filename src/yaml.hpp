// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <algorithm>
#include <cctype>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "text.hpp"

// The YAML that people write by hand: names, lists, texts and the short form in brackets. What it does not know is an
// error, so that nothing in such a file goes unseen.
struct Yaml {
    const std::string& s;
    std::function<void(const std::vector<std::string>&, const std::string&, int)> onString;
    int line = 1;
    std::string error = {};
    std::vector<std::string> path = {};

    bool file() {
        int no = 0;
        for (size_t from = 0; from < s.size();) {
            const size_t end = std::min(s.find_first_of("\r\n", from), s.size());
            raw.push_back(s.substr(from, end - from));
            from = end + (s.compare(end, 2, "\r\n") == 0 ? 2 : 1);
            ++no;
            const std::string& l = raw.back();
            const size_t indent = l.find_first_not_of(' ');
            if (indent == std::string::npos || (l[0] == '%' && rows.empty())) continue;
            const std::string t = bare(l.substr(indent));
            if (t.empty()) continue;
            if (!indent && t == "...") break;
            if (!indent && startsWith(t, "---")) {
                if (!rows.empty()) { line = no; return fail("more than one document"); }
                if (t.size() == 3) continue;
                line = no;
                return fail("text behind the start of the document");
            }
            rows.push_back({indent, t, no});
        }
        size_t i = 0;
        if (rows.empty()) return true;
        last = rows.size();
        if (!block(i, rows[0].indent)) return false;
        if (i < rows.size()) { line = rows[i].line; return fail("a line that is not where it should be"); }
        return true;
    }

    // from here on it is only for itself
    struct Row {
        size_t indent;
        std::string text;
        int line;
    };
    std::vector<Row> rows = {};
    std::vector<std::string> raw = {};
    size_t last = 0;  // the rows that are looked at end here

    bool fail(const char* e) { if (error.empty()) error = e; return false; }
    // without the comment and the blanks at the end
    static std::string bare(const std::string& t) {
        char quote = 0;
        size_t e = 0;
        for (; e < t.size(); ++e) {
            if (quote) { if (t[e] == '\\' && quote == '"') ++e; else if (t[e] == quote) quote = 0; continue; }
            const bool start = !e || std::string(" \t[{,:-").find(t[e - 1]) != std::string::npos;
            if ((t[e] == '"' || t[e] == '\'') && start) quote = t[e];
            else if (t[e] == '#' && (!e || t[e - 1] == ' ' || t[e - 1] == '\t')) break;
        }
        std::string out = t.substr(0, e);
        while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
        return out;
    }
    // a text in quotes that starts at i, which stands behind it then
    bool quoted(const std::string& t, size_t& i, std::string& o) {
        const char q = t[i++];
        for (; i < t.size(); ++i) {
            if (t[i] == q) {
                if (q == '\'' && i + 1 < t.size() && t[i + 1] == q) { o += q; ++i; continue; }
                ++i;
                return true;
            }
            if (q == '\'' || t[i] != '\\') { o += t[i]; continue; }
            if (++i >= t.size()) break;
            const size_t digits = t[i] == 'x' ? 2 : t[i] == 'u' ? 4 : t[i] == 'U' ? 8 : 0;
            if (digits) {
                unsigned long u = 0;
                for (size_t k = 0; k < digits; ++k) {
                    if (++i >= t.size() || !std::isxdigit(static_cast<unsigned char>(t[i]))) return fail("a bad character in a text");
                    u = u * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(t[i])) ? t[i] - '0' : std::tolower(static_cast<unsigned char>(t[i])) - 'a' + 10);
                }
                appendUtf8(o, u);
            } else o += t[i] == 'n' ? '\n' : t[i] == 't' ? '\t' : t[i] == 'r' ? '\r' : t[i];
        }
        return fail("a text in quotes that goes on in the next line");
    }
    bool strange(const std::string& t) { return !t.empty() && (std::string("&*!@`%").find(t[0]) != std::string::npos || startsWith(t, "? ") || t == "?" || startsWith(t, "<<")); }
    // The name in front of a colon, and where its value starts. False when there is none.
    bool name(const std::string& t, std::string& k, size_t& value) {
        size_t i = 0;
        if (t[0] == '"' || t[0] == '\'') {
            if (!quoted(t, i, k)) return false;
            i = t.find_first_not_of(" \t", i);
            if (i == std::string::npos || t[i] != ':') return false;
        } else {
            if (t[0] == '{' || t[0] == '[') return false;
            while ((i = t.find(':', i)) != std::string::npos && i + 1 < t.size() && t[i + 1] != ' ' && t[i + 1] != '\t') ++i;
            if (i == std::string::npos) return false;
            k = t.substr(0, i);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        }
        value = t.find_first_not_of(" \t", i + 1);
        return true;
    }
    static bool item(const std::string& t) { return t == "-" || startsWith(t, "- ") || startsWith(t, "-\t"); }
    // Everything from row i on that is at least this far to the right
    bool block(size_t& i, size_t indent) {
        if (path.size() > 100) return fail("more than 100 nested levels");
        while (i < last && rows[i].indent == indent) {
            const std::string t = rows[i].text;
            line = rows[i].line;
            if (t[0] == '\t') return fail("a tab in front of a line");
            if (strange(t)) return fail("an anchor, an alias, a tag or a name of another kind");
            if (item(t)) {
                path.emplace_back();
                const size_t at = t.find_first_not_of(" \t", 1);
                if (at == std::string::npos) {
                    ++i;
                    if (i < last && rows[i].indent > indent && !block(i, rows[i].indent)) return false;
                } else {
                    // what follows is a block of its own, a few letters further to the right
                    std::string k;
                    size_t v = 0;
                    const std::string rest = t.substr(at);
                    if (item(rest) || (!strange(rest) && name(rest, k, v))) {
                        rows[i].indent += at;
                        rows[i].text = rest;
                        if (!block(i, rows[i].indent)) return false;
                    } else if (!error.empty() || !scalar(i, rest, indent)) return false;
                }
                path.pop_back();
            } else {
                std::string k;
                size_t at = 0;
                if (!name(t, k, at)) return fail("a line without a name or a dash");
                path.push_back(k);
                if (at == std::string::npos) {
                    ++i;
                    // a list may start right below the name
                    if (i < last && (rows[i].indent > indent || (rows[i].indent == indent && item(rows[i].text)))) {
                        const size_t to = rows[i].indent;
                        if (to > indent ? !block(i, to) : !list(i, to)) return false;
                    }
                } else if (!scalar(i, t.substr(at), indent)) return false;
                path.pop_back();
            }
        }
        return i >= last || rows[i].indent < indent || fail("a line that is not where it should be");
    }
    // A list that is no further to the right than its name ends where the next name comes
    bool list(size_t& i, size_t indent) {
        size_t end = i;
        while (end < last && (rows[end].indent > indent || (rows[end].indent == indent && item(rows[end].text)))) ++end;
        const size_t before = std::exchange(last, end);
        const bool good = block(i, indent);
        last = before;
        return good;
    }
    // The value behind a name or a dash, in row i
    bool scalar(size_t& i, std::string t, size_t indent) {
        const int at = line;
        if (strange(t)) return fail("an anchor, an alias or a tag");
        if (t[0] == '|' || t[0] == '>') {
            const char join = t[0] == '|' ? '\n' : ' ';
            std::string all;
            size_t r = static_cast<size_t>(rows[i].line);
            for (; r < raw.size(); ++r) {
                const size_t in = raw[r].find_first_not_of(' ');
                if (in != std::string::npos && in <= indent) break;
                all += (all.empty() ? "" : std::string(1, join)) + (in == std::string::npos ? "" : raw[r].substr(in));
            }
            while (i < last && static_cast<size_t>(rows[i].line) <= r) ++i;
            onString(path, all, at + 1);
            return true;
        }
        if (t[0] == '{' || t[0] == '[') {
            // it goes on until its bracket is closed
            size_t e = 0;
            ++i;
            Brackets open;
            while (!open.closed(t)) {
                if (i >= last) return fail("a bracket that is never closed");
                t += " " + rows[i++].text;
            }
            if (!flow(t, e, at)) return false;
            return t.find_first_not_of(" \t", e) == std::string::npos || fail("text behind a bracket");
        }
        if (t[0] == '"' || t[0] == '\'') {
            size_t e = 0;
            std::string o;
            if (!quoted(t, e, o)) return false;
            if (t.find_first_not_of(" \t", e) != std::string::npos) return fail("text behind a text in quotes");
            ++i;
            onString(path, o, at);
            return true;
        }
        for (++i; i < last && rows[i].indent > indent; ++i) t += " " + rows[i].text;
        onString(path, t, at);
        return true;
    }
    // Are all brackets closed? Asked again when the text has grown, it goes on where it stopped.
    struct Brackets {
        int depth = 0;
        char quote = 0;
        size_t i = 0;
        bool closed(const std::string& t) {
            for (; i < t.size(); ++i) {
                if (quote) { if (t[i] == '\\' && quote == '"') ++i; else if (t[i] == quote) quote = 0; }
                else if (t[i] == '"' || t[i] == '\'') quote = t[i];
                else depth += t[i] == '{' || t[i] == '[' ? 1 : t[i] == '}' || t[i] == ']' ? -1 : 0;
            }
            return depth <= 0;
        }
    };
    bool flow(const std::string& t, size_t& i, int at) {
        auto blanks = [&] { while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i; };
        if (path.size() > 100) return fail("more than 100 nested levels");
        blanks();
        if (i >= t.size()) return fail("a bracket that is never closed");
        if (strange(t.substr(i, 3))) return fail("an anchor, an alias or a tag");
        if (t[i] == '{' || t[i] == '[') {
            const bool names = t[i] == '{';
            const char close = names ? '}' : ']';
            for (++i, blanks(); i < t.size() && t[i] != close; blanks()) {
                std::string k;
                if (names) {
                    if (t[i] == '"' || t[i] == '\'') { if (!quoted(t, i, k)) return false; }
                    else while (i < t.size() && std::string(":,}").find(t[i]) == std::string::npos) k += t[i++];
                    k = tidy(k);
                    if (strange(k)) return fail("an anchor, an alias or a tag");
                    blanks();
                    if (i < t.size() && t[i] == ':') ++i;
                    blanks();
                }
                path.push_back(k);
                if (i < t.size() && t[i] != ',' && t[i] != close && !flow(t, i, at)) return false;
                path.pop_back();
                blanks();
                if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i >= t.size() || t[i] != close) return fail("a missing comma or bracket");
            }
            if (i >= t.size()) return fail("a bracket that is never closed");
            ++i;
            return true;
        }
        std::string o;
        if (t[i] == '"' || t[i] == '\'') { if (!quoted(t, i, o)) return false; }
        else while (i < t.size() && std::string(",]}").find(t[i]) == std::string::npos) o += t[i++];
        onString(path, tidy(o), at);
        return true;
    }
};
