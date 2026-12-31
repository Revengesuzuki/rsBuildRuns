// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <cctype>

#include "command.hpp"
#include "text.hpp"

// "dotnet run a.cs" and "dotnet build a.cs" of .NET 10 make a project from the lines in front of the code that start with "#:"

namespace {
struct Directive {
    std::string name, value;
    int line = 0;
};

// Comments and lines for the compiler can stand in between, even an #if that does not hold
std::vector<Directive> directives(const std::string& text) {
    std::vector<Directive> out;
    int line = 1;
    bool comment = false;
    for (size_t from = 0; from < text.size();) {
        // the end of a line can be a carriage return alone
        const size_t e = std::min(text.find_first_of("\r\n", from), text.size());
        std::string t = tidy(text.substr(from, e - from));
        from = e + (e + 1 < text.size() && text[e] == '\r' && text[e + 1] == '\n' ? 2 : 1);
        while (!t.empty()) {
            if (comment) {
                const size_t close = t.find("*/");
                comment = close == std::string::npos;
                t = comment ? "" : tidy(t.substr(close + 2));
            } else if (startsWith(t, "/*")) {
                comment = true;
                t.erase(0, 2);
            } else break;
        }
        if (startsWith(t, "#:")) {
            const std::string all = tidy(t.substr(2));
            const size_t end = std::min(all.find_first_of(" \t"), all.size());
            out.push_back({all.substr(0, end), tidy(all.substr(end)), line});
        } else if (!t.empty() && t[0] != '#' && !startsWith(t, "//")) break;
        ++line;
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
