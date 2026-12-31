// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>

#include "command.hpp"
#include "text.hpp"

// "dotnet run a.cs" and "dotnet build a.cs" of .NET 10 make a project from the lines in front of the code that start with "#:"

namespace {
struct Directive {
    std::string name, value;
    int line = 0;
};

// C# has more ends of a line and more blanks than \n and the space bar
std::string plainBlanks(const std::string& text) {
    if (std::none_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80 || c == '\x1A'; })) return text;
    static const std::set<std::string_view> ends{"\xC2\x85", "\xE2\x80\xA8", "\xE2\x80\xA9"}, blanks{"\xC2\xA0", "\xE1\x9A\x80", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80", "\xEF\xBB\xBF"};
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const std::string_view two = std::string_view(text).substr(i, 2), three = std::string_view(text).substr(i, 3);
        // U+2000 to U+200A
        const bool wide = three.size() == 3 && startsWith(three, "\xE2\x80") && static_cast<unsigned char>(three[2]) <= 0x8A;
        if (ends.count(two) || ends.count(three)) out += '\n';
        else if (text[i] == '\x1A' || wide || blanks.count(two) || blanks.count(three)) out += ' ';
        else { out += text[i++]; continue; }
        i += text[i] == '\x1A' ? 1 : text[i] == '\xC2' ? 2 : 3;
    }
    return out;
}

// Comments and lines for the compiler can stand in between, even an #if that does not hold
std::vector<Directive> directives(const std::string& written) {
    const std::string text = plainBlanks(written);
    std::vector<Directive> out;
    int line = 1;
    // the end of a line can be a carriage return alone
    auto end = [&](size_t i) { return text[i] == '\n' || (text[i] == '\r' && text.compare(i, 2, "\r\n") != 0); };
    for (size_t i = 0; i < text.size();) {
        if (std::isspace(static_cast<unsigned char>(text[i]))) { line += end(i++); continue; }
        if (text.compare(i, 2, "/*") == 0) {
            const size_t e = text.find("*/", i + 2);
            for (const size_t to = e == std::string::npos ? text.size() : e + 2; i < to; ++i) line += end(i);
            continue;
        }
        if (text[i] != '#' && text.compare(i, 2, "//") != 0) break;
        const size_t e = std::min(text.find_first_of("\r\n", i), text.size());
        if (text.compare(i, 2, "#:") == 0) {
            const std::string all = tidy(text.substr(i + 2, e - i - 2));
            const size_t name = std::min(all.find_first_of(" \t"), all.size());
            out.push_back({all.substr(0, name), tidy(all.substr(name)), line});
        }
        i = e;
    }
    return out;
}

std::string quoted(const std::string& t) {
    std::string out;
    for (char c : t) out += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : static_cast<unsigned char>(c) < ' ' ? " " : std::string(1, c);
    return out;
}
}  // namespace

bool projectInCode(const std::string& path, const std::string& raw) {
    if (!endsWith(lower(path), ".cs") || raw.find('#') == std::string::npos) return false;
    // UTF-16 is rare in such a file, but the compiler reads it
    if (raw.find("#:") == std::string::npos && raw.find(std::string("#\0:", 3)) == std::string::npos) return false;
    const auto text = decode(raw);
    return text && !directives(*text).empty();
}

// The same as a project file, with each directive on the line it has in the code
Extracted extractCsharp(const std::string& text) {
    std::string xml = "<Project>";
    int line = 1;
    for (auto& d : directives(text)) {
        for (; line < d.line; ++line) xml += '\n';
        // Name@1.0
        const size_t at = std::min(d.value.find('@'), d.value.size()), eq = d.value.find('=');
        const std::string name = quoted(tidy(d.value.substr(0, at))), version = at < d.value.size() ? " Version=\"" + quoted(tidy(d.value.substr(at + 1))) + "\"" : "";
        if (d.name == "property" && eq != std::string::npos) {
            const std::string property = tidy(d.value.substr(0, eq));
            bool plain = !property.empty() && !std::isdigit(static_cast<unsigned char>(property[0]));
            for (char c : property) plain = plain && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.');
            if (plain) xml += "<PropertyGroup><" + property + ">" + quoted(tidy(d.value.substr(eq + 1))) + "</" + property + "></PropertyGroup>";
        } else if (d.name == "sdk") xml += "<Sdk Name=\"" + name + "\"" + version + "/>";
        else if (d.name == "package") xml += "<ItemGroup><PackageReference Include=\"" + name + "\"" + version + "/></ItemGroup>";
        // from SDK 10.0.300 on: more files for the same program, and another program of this kind. The lines in them count as well.
        else if (d.name == "ref" || d.name == "include") {
            const std::string l = lower(d.value);
            const bool data = endsWith(l, ".resx") || endsWith(l, ".json") || endsWith(l, ".razor") || endsWith(l, ".cshtml");
            if (!data) xml += "<Import Project=\"" + quoted(d.value) + "\"/>";
        }
        else if (d.name == "project") xml += "<ItemGroup><ProjectReference Include=\"" + quoted(d.value) + "\"/></ItemGroup>";
    }
    return extractMsbuild(xml + "</Project>");
}
