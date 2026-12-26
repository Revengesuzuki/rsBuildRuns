// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "check.hpp"

#include <algorithm>
#include <set>

#include "text.hpp"

static std::shared_ptr<const Extracted> readFile(Git& git, const std::string& id, const std::string& path, ReadCache& cache) {
    // what a scheme says depends on how deep it lies
    auto& e = cache[id + "/" + (fileType(path) == FileType::scheme ? path : path.substr(path.find_last_of('/') + 1))];
    if (!e) e = std::make_shared<const Extracted>(extract(path, git.blob(id)));
    return e;
}

static Snapshot snapshot(Git& git, const std::string& tree, ReadCache& cache, const std::set<std::string>* only) {
    Snapshot s;
    std::vector<std::string> others;
    for (auto& f : git.list(tree)) {
        if (startsWith(f.mode, "100") && fileType(f.path) == FileType::none) others.push_back(f.path);
        if (!startsWith(f.mode, "100") || fileType(f.path) == FileType::none || (only && !only->count(f.path))) continue;
        s.files.push_back({f.path, readFile(git, f.id, f.path, cache)});
    }
    std::sort(others.begin(), others.end());
    s.others = std::make_shared<const std::vector<std::string>>(std::move(others));
    return s;
}

Report check(Git& git, const std::string& from, const std::string& to, ReadCache& cache) {
    std::vector<FileChange> changes;
    std::vector<Unread> links;
    std::vector<std::string> beyond, others;
    std::set<std::string> before, after;
    bool any = false;
    for (auto& c : git.changed(from, to)) {
        if (fileType(c.newPath) != FileType::none) { any = true; continue; }
        if (c.deleted()) continue;
        if (c.newMode == "160000") {
            beyond.push_back(c.newPath + " is a submodule and now points at " + c.newId.substr(0, 12) + ", its files were not read");
            continue;
        }
        const std::string l = lower(c.newPath);
        if (endsWith(l, ".build.cs") || endsWith(l, ".target.cs")) beyond.push_back(c.newPath + " is C# that Unreal compiles and runs, it was not analysed");
        else if (l == ".gitmodules" || endsWith(l, "/.gitmodules")) beyond.push_back(c.newPath + " says where submodules come from, and it was not read");
        else if (!c.added()) others.push_back(c.newPath);
    }
    if (any) for (auto& c : git.changed(from, to, buildFilePatterns())) {
        const bool oldKind = !c.added() && fileType(c.oldPath) != FileType::none && startsWith(c.oldMode, "100");
        const bool newKind = !c.deleted() && fileType(c.newPath) != FileType::none && startsWith(c.newMode, "100");
        if (!c.deleted() && c.newMode == "120000") { links.push_back({c.newPath, 0, "a symbolic link, the file it points at was not followed"}); continue; }
        if (!oldKind && !newKind) continue;
        FileChange f;
        if (oldKind) before.insert(f.before = c.oldPath);
        if (newKind) after.insert(f.after = c.newPath);
        changes.push_back(std::move(f));
    }

    Snapshot was, now;
    if (!changes.empty() || !others.empty()) {
        try {
            now = snapshot(git, to, cache, nullptr);
            was = snapshot(git, from, cache, nullptr);
        } catch (const GitError&) {
            // a partial clone can still show what the changed files say by themselves
            now = snapshot(git, to, cache, &after);
            was = snapshot(git, from, cache, &before);
            beyond.push_back("the build files that did not change, this partial clone does not have all of them. Variables set there were not followed");
        }
    }
    Report r = compare(was, now, changes, others);
    r.buildFiles += static_cast<int>(links.size());
    r.unread.insert(r.unread.end(), links.begin(), links.end());
    r.beyond.insert(r.beyond.end(), beyond.begin(), beyond.end());
    return r;
}
