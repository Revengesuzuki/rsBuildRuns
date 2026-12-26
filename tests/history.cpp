// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

// Not a test: runs rsBuildRuns over many commits of a real project and prints one line per result.
//   git -C <repo> log --first-parent --min-parents=1 --format=%H | history <repo> > findings.tsv
#include <iostream>

#include "check.hpp"
#include "text.hpp"

static std::string cell(const std::string& s) {
    std::string o = printable(s.substr(0, 300), true);
    for (char& c : o) if (c == '\n' || c == '\t') c = ' ';
    return o;
}
static std::string place(const std::string& file, int line) { return file + ":" + std::to_string(line); }

int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "history <repository>, commits on standard input\n"; return 2; }
    try {
        Git git(argv[1]);
        ReadCache cache;
        size_t commits = 0, build = 0, with = 0, findings = 0, downloads = 0, variable = 0, elsewhere = 0, calls = 0, unknown = 0, scripts = 0, conditions = 0, settings = 0, fileWork = 0, moved = 0, unread = 0, folders = 0, brought = 0, switched = 0, packages = 0, presets = 0, wide = 0, more = 0, libraries = 0, versions = 0, tools = 0;
        for (std::string sha; std::cin >> sha;) {
            const Report r = check(git, git.tree(sha + "^1"), git.tree(sha), cache);
            const std::string id = sha.substr(0, 12) + "\t";
            ++commits;
            build += r.buildFiles > 0;
            with += !r.findings.empty();
            findings += r.findings.size();
            scripts += r.scripts.size();
            libraries += r.libraries.size();
            conditions += r.conditions.size();
            switched += r.switched.size();
            settings += r.settings.size();
            fileWork += r.fileWork.size();
            moved += r.moved.size();
            unread += r.unread.size();
            packages += r.packages.size();
            versions += r.versions.size();
            tools += r.tools.size();
            for (auto& f : r.findings) {
                const Command& c = f.command;
                bool other = false;
                for (auto& v : f.changes) other = other || (!v.file.empty() && v.file != c.file);
                downloads += c.cls == Command::Class::download;
                variable += f.sameText;
                elsewhere += f.sameText && other;
                calls += endsWith(c.kind, "()");
                unknown += c.unknown;
                wide += !f.same.empty();
                more += f.same.size();
                folders += !f.sameFolder;
                brought += !f.brought.empty();
                presets += fileType(c.file) == FileType::presets;
                std::cout << id << (c.cls == Command::Class::download ? "download" : "run") << "\t" << place(c.file, c.line) << "\t" << c.kind << "\t"
                          << (!f.sameFolder ? "folder" : f.sameText ? "variable" : f.was.empty() ? "new" : "changed") << "\t" << 1 + f.same.size() << "\t" << cell(c.text) << "\n";
            }
            for (auto& s : r.scripts) std::cout << id << "script\t" << s.file << "\t" << place(s.command.file, s.command.line) << "\n";
            for (auto& l : r.libraries) std::cout << id << "library\t" << l.files[0] << "\t" << l.files.size() << "\t" << place(l.command.file, l.command.line) << "\n";
            for (auto& c : r.conditions) std::cout << id << "condition\t" << place(c.command.file, c.command.line) << "\t" << cell(c.before) << "\t" << cell(c.after) << "\n";
            for (auto& s : r.switched) std::cout << id << "switch\t" << place(s.command.file, s.command.line) << "\t" << 1 + s.also.size() << "\t" << s.change.name << "\t" << place(s.change.file, s.change.line) << "\t" << cell(s.change.before) << "\t" << cell(s.change.after) << "\t" << cell(s.command.condition) << "\t" << cell(s.command.text) << "\n";
            for (auto& p : r.packages) std::cout << id << "package\t" << place(p.file, p.package.line) << "\t" << cell(p.package.name) << "\n";
            for (auto& v : r.versions) std::cout << id << "version\t" << place(v.file, v.package.line) << "\t" << 1 + v.same.size() << "\t" << cell(v.package.name) << "\t" << cell(v.before) << "\t" << cell(v.package.version) << "\n";
            for (auto& v : r.tools) std::cout << id << "tool\t" << place(v.file, v.package.line) << "\t" << 1 + v.same.size() << "\t" << cell(v.package.name) << "\t" << cell(v.before) << "\t" << cell(v.package.version) << "\n";
            for (auto& u : r.unread) std::cout << id << "unread\t" << place(u.file, u.line) << "\t" << u.why << "\n";
        }
        std::cerr << argv[1] << ": commits " << commits << ", with build files " << build << ", with findings " << with << ", findings " << findings << ", downloads " << downloads << ", by variable " << variable
                  << ", of those from another file " << elsewhere << ", calls " << calls << ", cannot tell " << unknown << ", scripts " << scripts << ", libraries " << libraries << ", conditions " << conditions
                  << ", with a new folder " << brought << ", switched " << switched << ", settings " << settings << ", file work " << fileWork << ", moved " << moved << ", unread " << unread << ", other folder " << folders << ", presets " << presets << ", packages " << packages
                  << ", in more than one file " << wide << ", said once instead of again " << more << ", versions " << versions << ", tools " << tools << "\n";
    } catch (const std::exception& e) {
        std::cerr << argv[1] << ": " << e.what() << "\n";
        return 2;
    }
}
