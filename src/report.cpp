// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "report.hpp"

#include <algorithm>

#include "text.hpp"

namespace {
std::string clip(const std::string& s, size_t max) {
    if (s.size() <= max) return s;
    size_t cut = max;
    while (cut && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return s.substr(0, cut) + " ... (" + std::to_string(s.size() - cut) + " more characters)";
}
std::string oneLine(const std::string& s, size_t max) {
    std::string o = printable(clip(s, max), true);
    for (size_t p = 0; (p = o.find('\n', p)) != std::string::npos; p += 3) o.replace(p, 1, " / ");
    return o;
}
std::string place(const std::string& file, int line) { return printable(file) + (line ? ":" + std::to_string(line) : ""); }
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string at(const std::string& file, int line, const std::string& here) {
    return file.empty() || file == here ? "line " + std::to_string(line) : place(file, line);
}
std::string packageName(const Package& p) { return oneLine(p.name + (p.version.empty() ? "" : " " + p.version), 200); }
const char* change(const Finding& f) { return !f.sameFolder ? "runs in another folder" : f.sameText ? "a variable in it changed" : f.was.empty() ? "new" : "changed"; }

void one(std::string& o, const Finding& f) {
    const Command& c = f.command;
    o += place(c.file, c.line) + "  " + printable(c.kind) + ", " + change(f) + "\n";
    std::string text = printable(clip(c.text, 2000), true);
    for (size_t p = 0; (p = text.find('\n', p)) != std::string::npos; p += 5) text.replace(p, 1, "\n    ");
    o += "    " + text + "\n";
    if (!f.sameText && !c.folder.empty()) o += "  runs in " + oneLine(c.folder, 300) + "\n";
    if (!f.was.empty()) o += "  before: " + oneLine(f.was, 500) + "\n";
    for (auto& v : f.changes) {
        o += "  " + printable(v.name);
        if (v.line) o += ", " + at(v.file, v.line, c.file);
        if (v.before.empty()) o += ", is now " + oneLine(v.after, 300);
        else if (v.after.empty()) o += ", was " + oneLine(v.before, 300) + ", now nothing here sets it";
        else o += ": " + oneLine(v.before, 300) + "  ->  " + oneLine(v.after, 300);
        o += "\n";
    }
    if (!f.sameText) {
        int shown = 0;
        for (auto& [n, vs] : c.values) for (auto& v : vs) {
            if (v.text.empty() || ++shown > 6) continue;
            o += "  with " + printable(v.name) + ", " + at(v.file, v.line, c.file) + ": " + oneLine(v.text, 200) + "\n";
        }
        if (shown > 6) o += "  and " + std::to_string(shown - 6) + " more values\n";
    }
    for (size_t i = 0; i < f.also.size() && i < 4; ++i) o += std::string(i ? "" : "  also changes the command at ") + (i ? ", " : "") + at(f.also[i].file, f.also[i].line, c.file);
    if (f.also.size() > 4) o += " and " + std::to_string(f.also.size() - 4) + " more";
    if (!f.also.empty()) o += "\n";
    for (auto& n : c.notes) o += "  " + std::string(c.unknown && &n == &c.notes.front() ? "cannot tell: " : "note: ") + printable(n) + "\n";
}

std::string summary(const Report& r) {
    const std::string files = count(static_cast<size_t>(r.buildFiles), "build file", "build files");
    std::string s;
    if (!r.findings.empty()) {
        size_t down = 0;
        for (auto& f : r.findings) down += f.command.cls == Command::Class::download;
        s = count(r.findings.size(), "new or changed command", "new or changed commands");
        if (down) s += ", " + count(down, "of them a download", "of them downloads");
        s += ", in " + files + " that changed.";
    } else if (r.buildFiles == 0) s = "This change touches no build file that rsBuildRuns reads.";
    else if (r.unread.empty()) s = "No new commands in the " + files + " that changed.";
    if (!r.unread.empty()) s += (s.empty() ? "" : " ") + ("Not checked: " + count(r.unread.size(), "file", "files") + " that could not be read.");
    return s;
}

std::string quote(const std::string& s) {
    std::string o = "\"";
    for (char c : printable(s, true)) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n";
        else o += c;
    }
    return o + "\"";
}

std::string escapeData(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '%') o += "%25";
        else if (c == '\r') o += "%0D";
        else if (c == '\n') o += "%0A";
        else o += c;
    }
    return o;
}
std::string escapeProperty(const std::string& s) {
    std::string o;
    for (char c : escapeData(s)) {
        if (c == ':') o += "%3A";
        else if (c == ',') o += "%2C";
        else o += c;
    }
    return o;
}
}  // namespace

std::string asText(const Report& r) {
    std::string o;
    for (auto& f : r.findings) { one(o, f); o += "\n"; }
    if (!r.unread.empty()) {
        o += "Could not be read, so nothing in it was checked:\n";
        for (auto& u : r.unread) o += "  " + place(u.file, u.line) + "  " + printable(u.why) + "\n";
        o += "\n";
    }
    if (!r.scripts.empty()) {
        o += "Changed files that a build command names, the command is the same as before:\n";
        for (auto& s : r.scripts) o += "  " + printable(s.file) + "  in " + place(s.command.file, s.command.line) + "  " + oneLine(s.command.text, 120) + "\n";
        o += "\n";
    }
    if (!r.conditions.empty()) {
        o += "The same command under another condition, not counted:\n";
        for (auto& x : r.conditions)
            o += "  " + place(x.command.file, x.command.line) + "  " + oneLine(x.command.text, 120) + "\n    when " + oneLine(x.after, 200) + "\n    before " + oneLine(x.before, 200) + "\n";
        o += "\n";
    }
    if (!r.settings.empty()) {
        o += "Only a number, an on/off value or names of source files in the arguments changed, not counted:\n";
        for (auto& f : r.settings) {
            o += "  " + place(f.command.file, f.command.line) + "  " + oneLine(f.command.text, 120) + "\n";
            if (!f.was.empty()) o += "    before: " + oneLine(f.was, 120) + "\n";
            for (auto& v : f.changes) o += "    " + printable(v.name) + ": " + oneLine(v.before, 80) + "  ->  " + oneLine(v.after, 80) + "\n";
        }
        o += "\n";
    }
    if (!r.fileWork.empty()) {
        o += "Plain file work by cmake -E, not counted:\n";
        for (auto& f : r.fileWork) o += "  " + place(f.command.file, f.command.line) + "  " + oneLine(f.command.text, 160) + "\n";
        o += "\n";
    }
    if (!r.moved.empty()) {
        o += "Moved without a change, not counted:\n";
        for (auto& m : r.moved) {
            o += "  " + place(m.command.file, m.command.line) + "  " + oneLine(m.command.text, 160);
            if (m.fromFile != m.command.file) o += "  (from " + printable(m.fromFile) + ")";
            o += "\n";
        }
        o += "\n";
    }
    if (!r.packages.empty()) {
        o += "New NuGet packages, which can bring build commands of their own, not counted:\n";
        for (auto& p : r.packages) o += "  " + place(p.file, p.package.line) + "  " + packageName(p.package) + "\n";
        o += "\n";
    }
    if (!r.beyond.empty()) {
        o += "Not looked into:\n";
        for (auto& b : r.beyond) o += "  " + printable(b) + "\n";
        o += "\n";
    }
    return o + summary(r) + "\n";
}

std::string asJson(const Report& r) {
    auto finding = [](const Finding& f) {
        const Command& c = f.command;
        std::string o = "{\"file\":" + quote(c.file) + ",\"line\":" + std::to_string(c.line) + ",\"where\":" + quote(c.kind) +
            ",\"change\":\"" + (!f.sameFolder ? "folder" : f.sameText ? "variable" : f.was.empty() ? "new" : "changed") + "\",\"download\":" +
            (c.cls == Command::Class::download ? "true" : "false") + ",\"unknown\":" + (c.unknown ? "true" : "false") + ",\"command\":" + quote(c.text);
        if (!c.folder.empty()) o += ",\"folder\":" + quote(c.folder);
        if (!f.was.empty()) o += ",\"before\":" + quote(f.was);
        o += ",\"variables\":[";
        for (size_t i = 0; i < f.changes.size(); ++i) {
            auto& v = f.changes[i];
            o += std::string(i ? "," : "") + "{\"name\":" + quote(v.name) + ",\"file\":" + quote(v.file) + ",\"line\":" + std::to_string(v.line) + ",\"before\":" + quote(v.before) + ",\"after\":" + quote(v.after) + "}";
        }
        o += "],\"also\":[";
        for (size_t i = 0; i < f.also.size(); ++i) o += std::string(i ? "," : "") + "{\"file\":" + quote(f.also[i].file) + ",\"line\":" + std::to_string(f.also[i].line) + "}";
        o += "],\"notes\":[";
        for (size_t i = 0; i < c.notes.size(); ++i) o += (i ? "," : "") + quote(c.notes[i]);
        return o + "]}";
    };
    auto list = [](const auto& v, auto each) {
        std::string o = "[";
        for (size_t i = 0; i < v.size(); ++i) o += (i ? ",\n  " : "\n  ") + each(v[i]);
        return o + (v.empty() ? "]" : "\n ]");
    };
    std::string o = "{\"buildFiles\":" + std::to_string(r.buildFiles);
    o += ",\n \"findings\":" + list(r.findings, finding);
    o += ",\n \"scripts\":" + list(r.scripts, [](const Script& s) {
        return "{\"script\":" + quote(s.file) + ",\"file\":" + quote(s.command.file) + ",\"line\":" + std::to_string(s.command.line) + ",\"command\":" + quote(s.command.text) + "}";
    });
    o += ",\n \"conditions\":" + list(r.conditions, [](const Conditional& c) {
        return "{\"file\":" + quote(c.command.file) + ",\"line\":" + std::to_string(c.command.line) + ",\"command\":" + quote(c.command.text) + ",\"before\":" + quote(c.before) + ",\"after\":" + quote(c.after) + "}";
    });
    o += ",\n \"settings\":" + list(r.settings, finding);
    o += ",\n \"fileWork\":" + list(r.fileWork, finding);
    o += ",\n \"moved\":" + list(r.moved, [](const Moved& m) {
        return "{\"file\":" + quote(m.command.file) + ",\"line\":" + std::to_string(m.command.line) + ",\"from\":" + quote(m.fromFile) + ",\"command\":" + quote(m.command.text) + "}";
    });
    o += ",\n \"packages\":" + list(r.packages, [](const NewPackage& p) {
        return "{\"file\":" + quote(p.file) + ",\"line\":" + std::to_string(p.package.line) + ",\"name\":" + quote(p.package.name) + ",\"version\":" + quote(p.package.version) + "}";
    });
    o += ",\n \"unread\":" + list(r.unread, [](const Unread& u) {
        return "{\"file\":" + quote(u.file) + ",\"line\":" + std::to_string(u.line) + ",\"why\":" + quote(u.why) + "}";
    });
    o += ",\n \"notLookedInto\":" + list(r.beyond, [](const std::string& s) { return quote(s); });
    return o + ",\n \"summary\":" + quote(summary(r)) + "}\n";
}

std::string asGithub(const Report& r, const std::string& token, bool reportOnly) {
    // the report holds text from the pull request, so the runner must not act on it
    std::string o = "::stop-commands::" + token + "\n" + asText(r) + "::" + token + "::\n";
    for (auto& f : r.findings) {
        const Command& c = f.command;
        int line = c.line;
        std::string file = c.file;
        // the command's own line is not in the diff then, the variable's is
        if (f.sameText) for (auto& v : f.changes) if (v.line) { line = v.line; file = v.file; break; }
        std::string msg;
        one(msg, f);
        if (file == c.file) msg = msg.substr(msg.find('\n') + 1);
        o += std::string(reportOnly ? "::warning" : "::error") + " file=" + escapeProperty(printable(file)) + ",line=" + std::to_string(line) + ",title=" +
            escapeProperty(printable(c.kind) + ", " + change(f)) + "::" + escapeData(clip(msg, 1500)) + "\n";
    }
    for (auto& s : r.scripts)
        o += "::notice file=" + escapeProperty(printable(s.file)) + ",line=1,title=Part of the build::" + escapeData("Named by the command at " + place(s.command.file, s.command.line) + "\n" + oneLine(s.command.text, 300)) + "\n";
    for (auto& p : r.packages)
        o += "::notice file=" + escapeProperty(printable(p.file)) + ",line=" + std::to_string(p.package.line) + ",title=New NuGet package::" + escapeData(packageName(p.package) + " can bring build commands of its own") + "\n";
    for (auto& u : r.unread)
        o += "::error file=" + escapeProperty(printable(u.file)) + (u.line ? ",line=" + std::to_string(u.line) : "") + ",title=Not checked::" + escapeData(printable(u.why)) + "\n";
    return o;
}

std::string asMarkdown(const Report& r) {
    const std::string t = clip(asText(r), 60000);
    size_t run = 0, most = 2;
    for (char c : t) { run = c == '`' ? run + 1 : 0; most = std::max(most, run); }
    const std::string fence(most + 1, '`');
    return "### rsBuildRuns\n\n" + summary(r) + "\n\n" + fence + "text\n" + t + "\n" + fence + "\n";
}
