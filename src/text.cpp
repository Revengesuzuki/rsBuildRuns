// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "text.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

bool startsWith(std::string_view s, std::string_view head) { return s.substr(0, head.size()) == head; }
bool endsWith(std::string_view s, std::string_view tail) {
    return s.size() >= tail.size() && s.substr(s.size() - tail.size()) == tail;
}

std::string tidy(std::string_view s) {
    std::string out, line;
    bool gap = false;
    auto flush = [&] {
        if (!line.empty()) {
            if (!out.empty()) out += '\n';
            out += line;
        }
        line.clear();
        gap = false;
    };
    for (char c : s) {
        if (c == '\n') { flush(); continue; }
        if (blank(c)) { gap = !line.empty(); continue; }
        if (gap) line += ' ';
        gap = false;
        line += c;
    }
    flush();
    return out;
}

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out(1);
    bool quoted = false;
    for (char c : text) {
        if (c == '"') { quoted = !quoted; continue; }
        if (!quoted && (c == ' ' || c == '\n')) { if (!out.back().empty()) out.emplace_back(); continue; }
        out.back() += c;
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

size_t longestPadding(std::string_view s) {
    size_t best = 0, run = 0;
    bool text = false;
    for (char c : s) {
        if (blank(c) || c == '\n') { ++run; continue; }
        if (text && run > best) best = run;
        text = true;
        run = 0;
    }
    return best;
}

std::string straight(std::string_view path) {
    std::vector<std::string> parts;
    std::string p(path);
    std::replace(p.begin(), p.end(), '\\', '/');
    for (size_t at = 0; at <= p.size();) {
        const size_t e = std::min(p.find('/', at), p.size());
        std::string part = p.substr(at, e - at);
        at = e + 1;
        if (part.empty() || part == ".") continue;
        if (part == ".." && !parts.empty() && parts.back() != ".." && parts.back().find_first_of("$})%@") == std::string::npos) parts.pop_back();
        else parts.push_back(std::move(part));
    }
    std::string out;
    for (auto& part : parts) out += (out.empty() && p[0] != '/' ? "" : "/") + part;
    return out;
}

std::string unescaped(std::string_view s) {
    std::string out;
    auto digit = [&](size_t i) { return i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i])); };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%' || !digit(i + 1) || !digit(i + 2)) { out += s[i]; continue; }
        out += static_cast<char>(std::stoi(std::string(s.substr(i + 1, 2)), nullptr, 16));
        i += 2;
    }
    return out;
}

void appendUtf8(std::string& o, unsigned long c) {
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD;
    if (c < 0x80) o += static_cast<char>(c);
    else if (c < 0x800) { o += static_cast<char>(0xC0 | (c >> 6)); o += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) {
        o += static_cast<char>(0xE0 | (c >> 12));
        o += static_cast<char>(0x80 | ((c >> 6) & 63));
        o += static_cast<char>(0x80 | (c & 63));
    } else {
        o += static_cast<char>(0xF0 | (c >> 18));
        o += static_cast<char>(0x80 | ((c >> 12) & 63));
        o += static_cast<char>(0x80 | ((c >> 6) & 63));
        o += static_cast<char>(0x80 | (c & 63));
    }
}

std::optional<std::string> decode(const std::string& raw) {
    auto at = [&](size_t i) { return static_cast<unsigned char>(raw[i]); };
    if (raw.size() >= 2 && ((at(0) == 0xFF && at(1) == 0xFE) || (at(0) == 0xFE && at(1) == 0xFF))) {
        if (raw.size() % 2) return {};
        const bool little = at(0) == 0xFF;
        auto unit = [&](size_t i) -> unsigned long { return little ? at(i) | at(i + 1) << 8 : at(i) << 8 | at(i + 1); };
        std::string o;
        for (size_t i = 2; i + 1 < raw.size(); i += 2) {
            unsigned long c = unit(i);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < raw.size()) {
                unsigned long d = unit(i + 2);
                if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i += 2; }
            }
            if (c == 0) return {};
            appendUtf8(o, c);
        }
        return o;
    }
    if (raw.find('\0') != std::string::npos) return {};
    if (startsWith(raw, "\xEF\xBB\xBF")) return raw.substr(3);
    return raw;
}

std::string printable(std::string_view s, bool keepNewlines) {
    std::string o;
    char b[16];
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '\n' && keepNewlines) { o += '\n'; continue; }
        if (c < 0x20 || c == 0x7F) { std::snprintf(b, sizeof b, "\\x%02X", c); o += b; continue; }
        if (c < 0x80) { o += s[i]; continue; }
        // decode one UTF-8 character, so a hidden one can be named
        const int more = c >= 0xF8 ? -1 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
        unsigned long u = more == 3 ? c & 7 : more == 2 ? c & 15 : c & 31;
        bool good = more > 0 && i + static_cast<size_t>(more) < s.size();
        for (int k = 1; good && k <= more; ++k) {
            const auto d = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
            if ((d & 0xC0) != 0x80) good = false;
            u = u << 6 | (d & 63);
        }
        // a longer way to write a character than the one it has, half of a pair of UTF-16, and what is no character at all
        good = good && u >= (more == 1 ? 0x80u : more == 2 ? 0x800u : 0x10000u) && u <= 0x10FFFF && (u < 0xD800 || u > 0xDFFF);
        if (!good) { std::snprintf(b, sizeof b, "\\x%02X", c); o += b; continue; }
        const bool hidden = (u >= 0x80 && u < 0xA0) || u == 0xAD || u == 0x61C || u == 0x115F || u == 0x1160 || u == 0x3164 ||
            u == 0xFFA0 || u == 0xFEFF || (u >= 0x2000 && u <= 0x200F) || (u >= 0x2028 && u <= 0x202F) || (u >= 0x205F && u <= 0x206F) ||
            (u >= 0xFE00 && u <= 0xFE0F) || (u >= 0xE0000 && u <= 0xE0FFF) || u == 0xA0 || u == 0x3000 ||
            u == 0x34F || u == 0x1680 || u == 0x17B4 || u == 0x17B5 || (u >= 0x180B && u <= 0x180F) || u == 0x2800 || (u >= 0x1BCA0 && u <= 0x1BCA3) || (u >= 0x1D173 && u <= 0x1D17A) || (u >= 0xFFF9 && u <= 0xFFFB);
        if (hidden) { std::snprintf(b, sizeof b, "\\u%04lX", u); o += b; }
        else o += s.substr(i, static_cast<size_t>(more) + 1);
        i += static_cast<size_t>(more);
    }
    return o;
}

bool replaceIn(std::string& text, std::string_view what, std::string_view by, size_t most, size_t from) {
    if (what.empty()) return true;
    std::string out;
    size_t at = 0;
    for (size_t p = from; (p = text.find(what, p)) != std::string::npos; p = at) {
        out.append(text, at, p - at).append(by);
        at = p + what.size();
        if (out.size() > most) return false;
    }
    if (!at) return true;
    if (out.size() + text.size() - at > most) return false;
    text = out.append(text, at, std::string::npos);
    return true;
}
