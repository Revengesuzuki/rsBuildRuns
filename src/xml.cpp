// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "xml.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "text.hpp"

const XmlNode::Attr* XmlNode::attr(std::string_view n) const {
    const std::string want = lower(n);
    for (auto& a : attrs)
        if (lower(a.name) == want) return &a;
    return nullptr;
}
bool XmlNode::is(std::string_view n) const { return lower(name) == lower(n); }

namespace {
struct Reader {
    const std::string& s;
    size_t i = 0;
    int line = 1;
    std::string error = {};

    bool space(size_t p) const { return p < s.size() && std::isspace(static_cast<unsigned char>(s[p])); }
    void go(size_t to) {
        to = std::min(to, s.size());
        line += static_cast<int>(std::count(s.begin() + static_cast<long>(i), s.begin() + static_cast<long>(to), '\n'));
        i = to;
    }
    bool fail(const char* why) { if (error.empty()) error = why; return false; }

    bool unescape(std::string_view t, std::string& o, bool attribute) {
        for (size_t p = 0; p < t.size(); ++p) {
            // a raw line break in an attribute is a space, &#10; is a real one
            if (attribute && (t[p] == '\n' || t[p] == '\t' || t[p] == '\r')) { o += ' '; continue; }
            if (t[p] != '&') { o += t[p]; continue; }
            const size_t e = t.find(';', p);
            if (e == std::string_view::npos) return fail("a & without its ;");
            const std::string n(t.substr(p + 1, e - p - 1));
            if (n == "lt") o += '<';
            else if (n == "gt") o += '>';
            else if (n == "amp") o += '&';
            else if (n == "quot") o += '"';
            else if (n == "apos") o += '\'';
            else if (n.size() > 1 && n[0] == '#') {
                const bool hex = n[1] == 'x';
                char* end = nullptr;
                const char* from = n.c_str() + (hex ? 2 : 1);
                const unsigned long c = std::strtoul(from, &end, hex ? 16 : 10);
                if (end == from || *end || c == 0) return fail("a character reference that is not a number");
                appendUtf8(o, c);
            } else return fail("an entity defined in the file itself");
            p = e;
        }
        return true;
    }

    bool tag(XmlNode& n, bool& closed) {
        n.line = line;
        size_t p = i + 1;
        while (p < s.size() && !space(p) && s[p] != '>' && s[p] != '/') n.name += s[p++];
        if (n.name.empty()) return fail("a tag without a name");
        go(p);
        for (;;) {
            while (space(i)) go(i + 1);
            if (i >= s.size()) return fail("a tag that never ends");
            if (s[i] == '>') { go(i + 1); return true; }
            if (s[i] == '/') {
                if (i + 1 >= s.size() || s[i + 1] != '>') return fail("a stray /");
                closed = true;
                go(i + 2);
                return true;
            }
            XmlNode::Attr a;
            p = i;
            while (p < s.size() && !space(p) && s[p] != '=' && s[p] != '>' && s[p] != '/') a.name += s[p++];
            go(p);
            while (space(i)) go(i + 1);
            if (i >= s.size() || s[i] != '=') return fail("an attribute without a value");
            go(i + 1);
            while (space(i)) go(i + 1);
            if (i >= s.size() || (s[i] != '"' && s[i] != '\'')) return fail("an attribute without quotes");
            const size_t e = s.find(s[i], i + 1);
            if (e == std::string::npos) return fail("a quote that is never closed");
            a.line = line;
            if (!unescape(std::string_view(s).substr(i + 1, e - i - 1), a.value, true)) return false;
            go(e + 1);
            n.attrs.push_back(std::move(a));
        }
    }
};
}  // namespace

XmlResult parseXml(const std::string& s) {
    Reader r{s};
    std::vector<XmlNode> open(1);
    auto addText = [&](std::string_view raw, bool cdata) {
        const size_t first = raw.find_first_not_of(" \t\r\n");
        XmlNode& n = open.back();
        if (first != std::string_view::npos && !n.textLine)
            n.textLine = r.line + static_cast<int>(std::count(raw.begin(), raw.begin() + static_cast<long>(first), '\n'));
        if (cdata) { n.text += raw; return true; }
        return r.unescape(raw, n.text, false);
    };
    auto parse = [&]() -> bool {
        while (r.i < s.size()) {
            const size_t i = r.i;
            if (s[i] != '<') {
                const size_t e = std::min(s.find('<', i), s.size());
                if (!addText(std::string_view(s).substr(i, e - i), false)) return false;
                r.go(e);
            } else if (!s.compare(i, 4, "<!--")) {
                const size_t e = s.find("-->", i + 4);
                if (e == std::string::npos) return r.fail("a comment that never ends");
                r.go(e + 3);
            } else if (!s.compare(i, 9, "<![CDATA[")) {
                const size_t e = s.find("]]>", i);
                if (e == std::string::npos) return r.fail("a CDATA block that never ends");
                addText(std::string_view(s).substr(i + 9, e - i - 9), true);
                r.go(e + 3);
            } else if (const size_t e = s.compare(i, 9, "<!DOCTYPE") ? std::string::npos : s.find_first_of("[>", i); e != std::string::npos && s[e] == '>' &&
                (s.substr(i, e - i).find('"') == std::string::npos || s.substr(i, e - i).find("http://www.apple.com/DTDs/") != std::string::npos) && s.substr(i, e - i).find('\'') == std::string::npos) {
                // it only says what kind of file this is
                r.go(e + 1);
            } else if (!s.compare(i, 2, "<!")) {
                return r.fail("a DOCTYPE, which can define its own text");
            } else if (!s.compare(i, 2, "<?")) {
                const size_t e = s.find("?>", i);
                if (e == std::string::npos) return r.fail("a <? that never ends");
                r.go(e + 2);
            } else if (!s.compare(i, 2, "</")) {
                const size_t e = s.find('>', i);
                if (e == std::string::npos) return r.fail("a closing tag that never ends");
                if (open.size() < 2 || tidy(std::string_view(s).substr(i + 2, e - i - 2)) != open.back().name)
                    return r.fail("a closing tag that does not match");
                XmlNode n = std::move(open.back());
                open.pop_back();
                open.back().kids.push_back(std::move(n));
                r.go(e + 1);
            } else {
                XmlNode n;
                bool closed = false;
                if (!r.tag(n, closed)) return false;
                if (open.size() > 200) return r.fail("more than 200 nested tags");
                if (closed) open.back().kids.push_back(std::move(n));
                else open.push_back(std::move(n));
            }
        }
        if (open.size() != 1) { r.line = open.back().line; return r.fail("a tag that is never closed"); }
        if (open[0].kids.empty()) return r.fail("no XML in it");
        return true;
    };
    XmlResult out;
    if (!parse()) { out.error = r.error; out.errorLine = r.line; return out; }
    out.root = std::move(open[0]);
    return out;
}
