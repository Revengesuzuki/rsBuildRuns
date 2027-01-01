// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "report.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "accept.hpp"
#include "text.hpp"

// Properties and the like are kept as variables with a name of their own
std::string readable(const std::string& name) {
    const size_t s = name.find('/'), e = name.rfind('/');
    if (startsWith(name, "PROPERTY/")) return printable(e == s ? "property " + name.substr(s + 1) : name.substr(e + 1) + " of " + name.substr(s + 1, e - s - 1));
    if (startsWith(name, "GLOBAL/")) return printable("global property " + name.substr(s + 1));
    if (startsWith(name, "SOURCES/")) return printable("sources of " + name.substr(s + 1));
    if (startsWith(name, "WRITTEN/")) return printable("what is written to " + name.substr(s + 1));
    if (startsWith(name, "what-comes-out-of-")) return printable("what target " + name.substr(18) + " gives back");
    if (startsWith(name, "target preset ")) return printable(name.substr(7));
    return printable(name);
}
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
std::string moreFiles(const std::vector<Place>& same) { return same.empty() ? "" : "and the same in " + count(same.size(), "more file", "more files"); }
std::string versionLine(const NewVersion& v) {
    return place(v.file, v.package.line) + "  " + oneLine(v.package.name, 200) + (v.before.empty() ? " is new, " : " " + oneLine(v.before, 200) + "  ->  ") + oneLine(v.package.version, 200) + (v.same.empty() ? "" : ", " + moreFiles(v.same));
}
const char* change(const Finding& f) { return !f.sameFolder ? "runs in another folder" : f.sameText ? "a variable in it changed" : f.was.empty() ? "new" : "changed"; }

void one(std::string& o, const Finding& f, bool whole = false) {
    const Command& c = f.command;
    o += place(c.file, c.line) + "  " + printable(c.kind) + (whole ? "" : std::string(", ") + change(f)) + "\n";
    std::string text = printable(clip(c.text, 2000), true);
    for (size_t p = 0; (p = text.find('\n', p)) != std::string::npos; p += 5) text.replace(p, 1, "\n    ");
    o += "    " + text + "\n";
    if (!f.sameText && !c.folder.empty()) o += "  runs in " + oneLine(c.folder, 300) + "\n";
    if (!f.was.empty()) o += "  before: " + oneLine(f.was, 500) + "\n";
    for (auto& v : f.changes) {
        o += "  " + readable(v.name);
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
            o += "  with " + readable(v.name) + ", " + at(v.file, v.line, c.file) + ": " + oneLine(v.text, 200) + "\n";
        }
        if (shown > 6) o += "  and " + std::to_string(shown - 6) + " more values\n";
    }
    for (size_t i = 0; i < f.also.size() && i < 4; ++i) o += std::string(i ? "" : "  also changes the command at ") + (i ? ", " : "") + at(f.also[i].file, f.also[i].line, c.file);
    if (f.also.size() > 4) o += " and " + std::to_string(f.also.size() - 4) + " more";
    if (!f.also.empty()) o += "\n";
    if (!f.same.empty()) o += std::string("  the same ") + (whole ? "" : "edit ") + "in " + count(f.same.size(), "more file", "more files") + ":\n";
    for (size_t i = 0; i < f.same.size() && i < 50; ++i) o += "    " + place(f.same[i].file, f.same[i].line) + "\n";
    if (f.same.size() > 50) o += "    and " + std::to_string(f.same.size() - 50) + " more\n";
    for (auto& n : c.notes) o += "  " + std::string(c.unknown && &n == &c.notes.front() ? "cannot tell: " : "note: ") + printable(n) + "\n";
}

// The findings of a folder that is new as a whole, one line each
void many(std::string& o, const std::vector<const Finding*>& all, size_t width) {
    std::set<std::string> files;
    size_t down = 0;
    for (auto* f : all) {
        files.insert(f->command.file);
        for (auto& p : f->same) files.insert(p.file);
        down += f->command.cls == Command::Class::download;
    }
    const std::string& folder = all.front()->brought;
    o += printable(folder) + "/  " + std::to_string(all.size()) + " new commands" + (down ? ", " + count(down, "of them a download", "of them downloads") : "") + ", in " +
        count(files.size(), "build file", "build files") + ". This folder had none before.\n";
    std::string last;
    for (auto* f : all) {
        const Command& c = f->command;
        if (c.file != last) o += "  " + printable(last = c.file) + "\n";
        o += "    line " + std::to_string(c.line) + "  " + printable(c.kind) + (c.unknown ? " (cannot tell)" : "") + "  " + oneLine(c.text, width) + (c.folder.empty() ? "" : "  runs in " + oneLine(c.folder, 100)) + (f->same.empty() ? "" : ", " + moreFiles(f->same)) + "\n";
    }
}
std::map<std::string, std::vector<const Finding*>> brought(const Report& r) {
    std::map<std::string, std::vector<const Finding*>> out;
    for (auto& f : r.findings) if (!f.brought.empty()) out[f.brought].push_back(&f);
    return out;
}

std::string aboutDependencies(const Report& r);
std::string summary(const Report& r) {
    const std::string files = count(static_cast<size_t>(r.buildFiles), "build file", "build files");
    std::string s;
    if (r.whole) {
        size_t down = 0;
        for (auto& f : r.findings) down += f.command.cls == Command::Class::download;
        if (!r.findings.empty()) s = count(r.findings.size(), "command or setting", "commands and settings") + (down ? ", " + count(down, "of them a download", "of them downloads") : "") + ", in " + files + ".";
        else if (!r.buildFiles) s = "There is no build file here that rsBuildRuns reads.";
        else s = "No command in " + files + ".";
    } else if (!r.findings.empty()) {
        size_t down = 0, wide = 0;
        for (auto& f : r.findings) {
            down += f.command.cls == Command::Class::download;
            wide += !f.same.empty();
        }
        s = count(r.findings.size(), "new or changed command", "new or changed commands");
        if (down) s += ", " + count(down, "of them a download", "of them downloads");
        if (wide) s += ", " + std::to_string(wide) + " of them in more than one file";
        // in none of them when it is the list of accepted commands that asks for the look
        s += r.buildFiles ? ", in " + files + " that changed." : ".";
        for (auto& [folder, all] : brought(r)) s += " " + std::to_string(all.size()) + " of them came with " + printable(folder) + "/.";
    } else if (r.buildFiles == 0) s = "This change touches no build file that rsBuildRuns reads.";
    else if (r.unread.empty()) s = std::string("No ") + (r.accepted.empty() ? "" : "other ") + "new commands in the " + files + " that changed.";
    if (!r.accepted.empty()) s += (s.empty() ? "" : " ") + count(r.accepted.size(), "command is", "commands are") + " accepted on the target branch.";
    if (!r.ahead.empty()) s = "This change accepts " + count(r.ahead.size(), "command", "commands") + " in advance. Whoever merges it says yes to " + (r.ahead.size() == 1 ? "it." : "them.") + (r.unread.empty() ? "" : " " + s);
    if (!r.unread.empty()) s += (s.empty() ? "" : " ") + ("Not checked: " + count(r.unread.size(), "file", "files") + " that could not be read.");
    return s + aboutDependencies(r);
}

// What is accepted or not in this report and in those of the dependencies
std::vector<const Finding*> every(const Report& r) {
    std::vector<const Finding*> out;
    for (auto& f : r.findings) out.push_back(&f);
    for (auto& d : r.dependencies) if (d.report) for (auto& f : d.report->findings) out.push_back(&f);
    return out;
}
// A commit by the start of its id, anything else as it is written
std::string version(const std::string& v) {
    return v.size() >= 40 && v.find_first_not_of("0123456789abcdef") == std::string::npos ? v.substr(0, 12) : v.empty() ? "no version" : oneLine(v, 100);
}
std::string bumped(const Bump& b) {
    return printable(b.name) + "  " + (b.before.empty() && b.from.empty() ? "" : version(b.before) + "  ->  ") + version(b.after);
}
// One block for each dependency, with the report about it moved to the right
std::string inDependencies(const Report& r) {
    std::string o;
    for (auto& d : r.dependencies) if (d.report) {
        o += "Inside of " + bumped(d.bump) + ", from " + printable(d.bump.to) + (d.bump.from == d.bump.to ? "" : " and before from " + printable(d.bump.from)) + ":\n";
        const std::string text = asText(*d.report);
        for (size_t i = 0; i < text.size();) {
            const size_t e = std::min(text.find('\n', i), text.size());
            o += (e > i ? "  " : "") + text.substr(i, e - i) + "\n";
            i = e + 1;
        }
        o += "\n";
    }
    bool any = false;
    for (auto& d : r.dependencies) if (!d.report) {
        if (!any) o += "Dependencies in another version that were not looked into:\n";
        any = true;
        o += "  " + place(d.bump.file, d.bump.line) + "  " + bumped(d.bump) + "\n    " + printable(d.bump.why) + "\n";
    }
    return o + (any ? "\n" : "");
}
std::string aboutDependencies(const Report& r) {
    if (!r.lookedInto) return "";
    if (r.dependencies.empty()) return " No dependency has another version.";
    size_t in = 0, found = 0, accepted = 0, unread = 0;
    for (auto& d : r.dependencies) if (d.report) {
        ++in;
        found += d.report->findings.size();
        accepted += d.report->accepted.size();
        unread += d.report->unread.size();
    }
    std::string s;
    if (in) s += " " + (found ? count(found, "new or changed command", "new or changed commands") : accepted ? "No other new command" : "No new command") + " inside of " + count(in, "dependency", "dependencies") + " in another version.";
    if (accepted) s += " " + count(accepted, "command there is", "commands there are") + " accepted.";
    if (unread) s += " Not checked: " + count(unread, "file", "files") + " there that could not be read.";
    if (const size_t out = r.dependencies.size() - in) s += " " + count(out, "dependency was", "dependencies were") + " not looked into.";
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
static std::string from(const Package& p) { return p.from.empty() ? "" : ",\"from\":" + quote(p.from); }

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
// How much of two long conditions is the same, up to the last " and " they share
size_t sameStart(const std::string& a, const std::string& b) {
    size_t n = 0;
    while (n < a.size() && n < b.size() && a[n] == b[n]) ++n;
    const size_t cut = n < 60 ? std::string::npos : a.rfind(" and ", n - 4);
    return cut == std::string::npos || cut + 5 > n ? 0 : cut + 1;
}
std::string what(const Switched& s) {
    const ValueChange& v = s.change;
    const std::string name = readable(v.name), was = oneLine(v.before, 200), now = oneLine(v.after, 200);
    if (v.name == "file") return "brings in " + printable(s.command.file) + ", when: " + now + (was.empty() ? ". Nothing did before" : "\n    before when: " + was);
    if (v.name.find(' ') != std::string::npos) return name + " was not used before, now by " + now;
    return name + (!v.line ? " was " + was + ", now nothing here sets it" : was.empty() ? " is now " + now : ": " + was + "  ->  " + now);
}
std::string inLibraries(const Library& l) {
    return printable(l.files[0]) + (l.files.size() < 2 ? "" : " and " + count(l.files.size() - 1, "more file", "more files"));
}
}  // namespace

// All there is in a folder, by the time it runs
static std::string wholeText(const Report& r) {
    static constexpr std::pair<Command::When, const char*> parts[] = {
        {Command::When::opened, "Can run as soon as an editor opens the project, or git looks at it, before any build:"},
        {Command::When::configured, "Runs when CMake configures the project or its packages are fetched. Many editors do that by themselves once it is open:"},
        {Command::When::built, "Runs when the project is built:"},
        {Command::When::asked, "Runs only when somebody asks for it, such as a target, a function or a script that nothing else here names, a task, or an installation:"},
        {Command::When::setting, "Picks a program, options or a folder for one of the above:"}};
    std::string o;
    for (auto& [when, title] : parts) {
        bool first = true;
        for (auto& f : r.findings) if (f.command.when == when) {
            if (first) o += std::string(title) + "\n\n";
            first = false;
            one(o, f, true);
            o += "\n";
        }
    }
    if (!r.unread.empty()) {
        o += "Could not be read, so nothing in it was checked:\n";
        for (auto& u : r.unread) o += "  " + place(u.file, u.line) + "  " + printable(u.why) + "\n";
        o += "\n";
    }
    for (auto* from : {"", "Swift", "vcpkg"}) {
        // the names are enough, there can be hundreds
        std::set<std::string> all;
        for (auto& p : r.packages) if (p.package.from == from) all.insert(packageName(p.package));
        if (all.empty()) continue;
        o += std::string("Packages from ") + (*from ? from : "NuGet") + ", which can bring build commands of their own that are not listed here:\n ";
        size_t width = 1;
        for (auto& n : all) {
            if (width + n.size() > 100) { o += "\n "; width = 1; }
            o += " " + n + (n == *all.rbegin() ? "" : ",");
            width += n.size() + 2;
        }
        o += "\n\n";
    }
    if (!r.tools.empty()) {
        o += ".NET tools that no build file starts:\n";
        for (auto& v : r.tools) o += "  " + place(v.file, v.package.line) + "  " + oneLine(v.package.name + " " + v.package.version, 200) + "\n";
        o += "\n";
    }
    if (!r.beyond.empty()) {
        o += "Not looked into:\n";
        for (auto& b : r.beyond) o += "  " + printable(b) + "\n";
        o += "\n";
    }
    if (!r.fileWork.empty()) o += count(r.fileWork.size(), "command that only copies, makes or deletes files is", "commands that only copy, make or delete files are") + " left out here. --format json has them.\n\n";
    return o + summary(r) + "\n";
}

std::string asText(const Report& r) {
    if (r.whole) return wholeText(r);
    std::string o;
    if (!r.ahead.empty()) o += "Once this is merged, a change that brings one of these is no longer stopped:\n\n";
    for (auto& e : r.ahead) o += e + "\n";
    for (auto& f : r.findings) if (f.brought.empty()) { one(o, f); o += "\n"; }
    for (auto& [folder, all] : brought(r)) { many(o, all, 300); o += "\n"; }
    if (!r.unread.empty()) {
        o += "Could not be read, so nothing in it was checked:\n";
        for (auto& u : r.unread) o += "  " + place(u.file, u.line) + "  " + printable(u.why) + "\n";
        o += "\n";
    }
    if (!r.accepted.empty()) {
        o += "Accepted in " + std::string(acceptedPath) + " of the target branch, not counted:\n";
        for (auto& f : r.accepted) o += "  " + place(f.command.file, f.command.line) + "  " + oneLine(f.command.text, 160) + (f.same.empty() ? "" : ", " + moreFiles(f.same)) + "\n";
        o += "\n";
    }
    if (!r.scripts.empty()) {
        o += "Changed files that a build command names, the command is the same as before:\n";
        for (auto& s : r.scripts) o += "  " + printable(s.file) + "  in " + place(s.command.file, s.command.line) + "  " + oneLine(s.command.text, 120) + "\n";
        o += "\n";
    }
    if (!r.libraries.empty()) {
        o += "Changed sources of what the build makes and then runs itself, not counted:\n";
        for (auto& l : r.libraries) o += "  " + inLibraries(l) + "  in " + place(l.command.file, l.command.line) + "  " + oneLine(l.command.text, 120) + "\n";
        o += "\n";
    }
    if (!r.conditions.empty()) {
        o += "The same command under another condition, not counted:\n";
        for (auto& x : r.conditions) {
            const size_t skip = sameStart(x.after, x.before);
            const std::string dots = skip ? "... " : "";
            o += "  " + place(x.command.file, x.command.line) + "  " + oneLine(x.command.text, 120) + "\n    when " + dots + oneLine(x.after.substr(skip), 200) + "\n    before " + dots + oneLine(x.before.substr(skip), 200) + "\n";
            if (!x.also.empty()) o += "    and the same for " + count(x.also.size(), "more command", "more commands") + " in this file\n";
            if (!x.same.empty()) o += "    " + moreFiles(x.same) + "\n";
        }
        o += "\n";
    }
    if (!r.switched.empty()) {
        o += "Commands that are the same, but what decides whether they run changed, not counted:\n";
        for (auto& s : r.switched) {
            const ValueChange& v = s.change;
            o += "  " + (v.line ? place(v.file, v.line) + "  " : std::string()) + what(s);
            o += "\n    for " + place(s.command.file, s.command.line) + "  " + oneLine(s.command.text, 120) + "\n";
            if (!s.also.empty()) o += "    and " + count(s.also.size(), "more command", "more commands") + "\n";
        }
        o += "\n";
    }
    for (const bool fewer : {false, true}) {
        if (std::none_of(r.settings.begin(), r.settings.end(), [&](const Finding& f) { return f.fewer == fewer; })) continue;
        o += fewer ? "A variable has fewer values or the same in another order, so that another one can decide, not counted:\n" : "Only a number, an on/off value or names of source files in the arguments changed, not counted:\n";
        for (auto& f : r.settings) {
            if (f.fewer != fewer) continue;
            o += "  " + place(f.command.file, f.command.line) + "  " + oneLine(f.command.text, 120) + "\n";
            if (!f.was.empty()) o += "    before: " + oneLine(f.was, 120) + "\n";
            for (auto& v : f.changes) o += "    " + readable(v.name) + ": " + oneLine(v.before, 80) + "  ->  " + oneLine(v.after, 80) + "\n";
            if (!f.same.empty()) o += "    " + moreFiles(f.same) + "\n";
        }
        o += "\n";
    }
    if (!r.fileWork.empty()) {
        o += "Plain file work, not counted:\n";
        for (auto& f : r.fileWork) o += "  " + place(f.command.file, f.command.line) + "  " + oneLine(f.command.text, 160) + (f.same.empty() ? "" : ", " + moreFiles(f.same)) + "\n";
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
    for (auto* from : {"", "Swift", "vcpkg"}) {
        const std::string what = *from ? from : "NuGet";
        bool any = false;
        for (auto& p : r.packages) if (p.package.from == from) {
            if (!any) o += "New " + what + " packages, which can bring build commands of their own, not counted:\n";
            any = true;
            o += "  " + place(p.file, p.package.line) + "  " + packageName(p.package) + "\n";
        }
        if (any) o += "\n";
        any = false;
        for (auto& v : r.versions) if (v.package.from == from) {
            if (!any) o += what + " packages in a version that is new here, not counted:\n";
            any = true;
            o += "  " + versionLine(v) + "\n";
        }
        if (any) o += "\n";
    }
    if (!r.tools.empty()) {
        o += ".NET tools in a version that is new here, no build file starts them, not counted:\n";
        for (auto& v : r.tools) o += "  " + versionLine(v) + "\n";
        o += "\n";
    }
    if (!r.beyond.empty()) {
        o += "Not looked into:\n";
        for (auto& b : r.beyond) o += "  " + printable(b) + "\n";
        o += "\n";
    }
    return o + inDependencies(r) + summary(r) + "\n";
}

std::string asJson(const Report& r) {
    auto finding = [&](const Finding& f) {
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
        o += "],\"same\":[";
        for (size_t i = 0; i < f.same.size(); ++i) o += std::string(i ? "," : "") + "{\"file\":" + quote(f.same[i].file) + ",\"line\":" + std::to_string(f.same[i].line) + "}";
        o += "],\"notes\":[";
        for (size_t i = 0; i < c.notes.size(); ++i) o += (i ? "," : "") + quote(c.notes[i]);
        o += "]";
        if (r.whole) {
            static constexpr const char* times[] = {"opened", "configured", "built", "asked", "setting"};
            o += std::string(",\"when\":\"") + times[static_cast<int>(c.when)] + "\"";
        }
        if (!f.brought.empty()) o += ",\"newFolder\":" + quote(f.brought);
        if (!f.entry.empty()) o += ",\"entry\":" + quote(f.entry);
        return o + "}";
    };
    auto list = [](const auto& v, auto each) {
        std::string o = "[";
        for (size_t i = 0; i < v.size(); ++i) o += (i ? ",\n  " : "\n  ") + each(v[i]);
        return o + (v.empty() ? "]" : "\n ]");
    };
    auto places = [](const std::vector<Place>& all) {
        std::string o = "[";
        for (auto& p : all) o += std::string(o.size() > 1 ? "," : "") + "{\"file\":" + quote(p.file) + ",\"line\":" + std::to_string(p.line) + "}";
        return o + "]";
    };
    std::string o = "{\"buildFiles\":" + std::to_string(r.buildFiles);
    o += ",\n \"findings\":" + list(r.findings, finding);
    if (!r.whole) o += ",\n \"accepted\":" + list(r.accepted, finding) + ",\n \"acceptsInAdvance\":" + list(r.ahead, [](const std::string& s) { return quote(s); });
    o += ",\n \"scripts\":" + list(r.scripts, [](const Script& s) {
        return "{\"script\":" + quote(s.file) + ",\"file\":" + quote(s.command.file) + ",\"line\":" + std::to_string(s.command.line) + ",\"command\":" + quote(s.command.text) + "}";
    });
    o += ",\n \"libraries\":" + list(r.libraries, [&](const Library& l) {
        return "{\"file\":" + quote(l.command.file) + ",\"line\":" + std::to_string(l.command.line) + ",\"command\":" + quote(l.command.text) + ",\"files\":" + list(l.files, [](const std::string& s) { return quote(s); }) + "}";
    });
    o += ",\n \"conditions\":" + list(r.conditions, [&](const Conditional& c) {
        return "{\"file\":" + quote(c.command.file) + ",\"line\":" + std::to_string(c.command.line) + ",\"command\":" + quote(c.command.text) + ",\"before\":" + quote(c.before) + ",\"after\":" + quote(c.after) + ",\"also\":" + places(c.also) + ",\"same\":" + places(c.same) + "}";
    });
    o += ",\n \"switched\":" + list(r.switched, [](const Switched& s) {
        auto& v = s.change;
        std::string t = "{\"name\":" + quote(v.name) + ",\"file\":" + quote(v.file) + ",\"line\":" + std::to_string(v.line) + ",\"before\":" + quote(v.before) + ",\"after\":" + quote(v.after) +
            ",\"command\":" + quote(s.command.text) + ",\"commands\":[{\"file\":" + quote(s.command.file) + ",\"line\":" + std::to_string(s.command.line) + "}";
        for (auto& p : s.also) t += ",{\"file\":" + quote(p.file) + ",\"line\":" + std::to_string(p.line) + "}";
        return t + "]}";
    });
    o += ",\n \"settings\":" + list(r.settings, finding);
    o += ",\n \"fileWork\":" + list(r.fileWork, finding);
    o += ",\n \"moved\":" + list(r.moved, [](const Moved& m) {
        return "{\"file\":" + quote(m.command.file) + ",\"line\":" + std::to_string(m.command.line) + ",\"from\":" + quote(m.fromFile) + ",\"command\":" + quote(m.command.text) + "}";
    });
    o += ",\n \"packages\":" + list(r.packages, [](const NewPackage& p) {
        return "{\"file\":" + quote(p.file) + ",\"line\":" + std::to_string(p.package.line) + ",\"name\":" + quote(p.package.name) + ",\"version\":" + quote(p.package.version) + from(p.package) + "}";
    });
    auto version = [&](const NewVersion& v) {
        return "{\"file\":" + quote(v.file) + ",\"line\":" + std::to_string(v.package.line) + ",\"name\":" + quote(v.package.name) + ",\"before\":" + quote(v.before) + ",\"after\":" + quote(v.package.version) + ",\"same\":" + places(v.same) + from(v.package) + "}";
    };
    o += ",\n \"versions\":" + list(r.versions, version);
    o += ",\n \"tools\":" + list(r.tools, version);
    o += ",\n \"unread\":" + list(r.unread, [](const Unread& u) {
        return "{\"file\":" + quote(u.file) + ",\"line\":" + std::to_string(u.line) + ",\"why\":" + quote(u.why) + "}";
    });
    o += ",\n \"notLookedInto\":" + list(r.beyond, [](const std::string& s) { return quote(s); });
    if (r.lookedInto) o += ",\n \"dependencies\":" + list(r.dependencies, [](const Dependency& d) {
        const Bump& b = d.bump;
        return "{\"name\":" + quote(b.name) + ",\"file\":" + quote(b.file) + ",\"line\":" + std::to_string(b.line) + ",\"from\":" + quote(b.from) + ",\"before\":" + quote(b.before) + ",\"to\":" + quote(b.to) + ",\"after\":" + quote(b.after) +
            (d.report ? ",\"report\":" + asJson(*d.report) : ",\"notLookedInto\":" + quote(b.why)) + "}";
    });
    return o + ",\n \"summary\":" + quote(summary(r)) + "}\n";
}

std::string asGithub(const Report& r, const std::string& token, bool reportOnly) {
    // the report holds text from the pull request, so the runner must not act on it
    std::string o = "::stop-commands::" + token + "\n" + asText(r) + "::" + token + "::\n";
    for (auto& f : r.findings) {
        if (!f.brought.empty()) continue;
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
    for (auto& [folder, all] : brought(r)) {
        std::string msg;
        many(msg, all, 100);
        const Command& c = all.front()->command;
        o += std::string(reportOnly ? "::warning" : "::error") + " file=" + escapeProperty(printable(c.file)) + ",line=" + std::to_string(c.line) + ",title=" +
            escapeProperty("Many new commands in " + printable(folder)) + "::" + escapeData(clip(msg, 1500)) + "\n";
    }
    if (!r.ahead.empty()) o += "::warning file=" + std::string(acceptedPath) + ",line=1,title=Accepts commands in advance::" + escapeData(summary(r)) + "\n";
    for (auto& s : r.scripts)
        o += "::notice file=" + escapeProperty(printable(s.file)) + ",line=1,title=Part of the build::" + escapeData("Named by the command at " + place(s.command.file, s.command.line) + "\n" + oneLine(s.command.text, 300)) + "\n";
    for (auto& l : r.libraries)
        o += "::notice file=" + escapeProperty(printable(l.files[0])) + ",line=1,title=Part of the build::" + escapeData(inLibraries(l) + " goes into what the build makes and then runs itself, at " + place(l.command.file, l.command.line) + "\n" + oneLine(l.command.text, 300)) + "\n";
    for (auto& s : r.switched) if (s.change.line)
        o += "::notice file=" + escapeProperty(printable(s.change.file)) + ",line=" + std::to_string(s.change.line) + ",title=Decides whether a command runs::" + escapeData(what(s) + "\nfor " + place(s.command.file, s.command.line) + "  " + oneLine(s.command.text, 300)) + "\n";
    for (auto& p : r.packages)
        o += "::notice file=" + escapeProperty(printable(p.file)) + ",line=" + std::to_string(p.package.line) + ",title=New " + (p.package.from.empty() ? "NuGet" : p.package.from) + " package::" + escapeData(packageName(p.package) + " can bring build commands of its own") + "\n";
    for (auto& d : r.dependencies) {
        const bool found = d.report && d.report->anything();
        if (d.report && !found && !d.report->incomplete()) continue;
        o += std::string(!d.report || (reportOnly && found) ? "::warning" : "::error") + " file=" + escapeProperty(printable(d.bump.file)) + ",line=" + std::to_string(d.bump.line) + ",title=" +
            escapeProperty(!d.report ? "A new version, not looked into" : found ? "A new version, and its build runs something new" : "A new version, not all of it could be read") + "::" +
            escapeData(bumped(d.bump) + "\n" + (d.report ? clip(asText(*d.report), 1500) : printable(d.bump.why))) + "\n";
    }
    for (auto& u : r.unread)
        o += "::error file=" + escapeProperty(printable(u.file)) + (u.line ? ",line=" + std::to_string(u.line) : "") + ",title=Not checked::" + escapeData(printable(u.why)) + "\n";
    return o;
}

std::string asEntries(const Report& r) {
    std::string o;
    for (auto* f : every(r)) if (!f->entry.empty()) o += f->entry + "\n";
    return o;
}

// As it stands, whatever is in it
static std::string fenced(const std::string& t) {
    size_t run = 0, most = 2;
    for (char c : t) { run = c == '`' ? run + 1 : 0; most = std::max(most, run); }
    const std::string fence(most + 1, '`');
    return fence + "text\n" + t + "\n" + fence + "\n";
}

// What to do when the commands are fine. An entry is never cut, because half of one accepts nothing.
static std::string accepting(const Report& r) {
    std::string all;
    size_t in = 0, out = 0;
    for (auto* f : every(r)) if (!f->entry.empty()) {
        if (out || all.size() + f->entry.size() > 200000) { ++out; continue; }
        all += f->entry + "\n";
        ++in;
    }
    if (!in && !out) return "";
    return "\n<details><summary>These commands are fine, and the check should pass</summary>\n\nRead them first. Then add this to `" + std::string(acceptedPath) +
        "` on the branch that the pull request goes to, and not in the pull request itself. Then run the failed job again. In a private repository, close the pull request and open it again instead. When one of the commands changes after that, or a script in the pull request, the check fails again.\n\n" +
        (in ? fenced(all.substr(0, all.size() - 2)) : "") + (out ? "\n" + count(out, "entry is", "entries are") + " too long to be shown here. `rsbuildruns --format accept` prints all of them.\n" : "") + "\n</details>\n";
}

std::string asMarkdown(const Report& r) {
    // the name of a folder is in it, and that can look like a link or a picture
    std::string said;
    for (char c : summary(r)) said += std::string(std::string_view("\\`*_[]<>#|~!&@").find(c) != std::string_view::npos ? "\\" : "") + c;
    return "### rsBuildRuns\n\n" + said + "\n\n" + fenced(clip(asText(r), 60000)) + accepting(r);
}
