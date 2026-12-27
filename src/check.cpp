// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "check.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "text.hpp"

static std::shared_ptr<const Extracted> readFile(Git& git, const std::string& id, const std::string& path, ReadCache& cache) {
    // the same text can mean something else in another folder: settings.json in .vscode, or a scheme that lies deeper
    auto& e = cache[id + "/" + path];
    if (!e) e = std::make_shared<const Extracted>(extract(path, git.blob(id)));
    return e;
}

// C# that is built without a project, by its path. Only what changed is known, all others would have to be opened to tell.
using InCode = std::map<std::string, std::shared_ptr<const Extracted>>;

static Snapshot snapshot(Git& git, const std::string& tree, ReadCache& cache, const std::set<std::string>* only, const InCode& code) {
    Snapshot s;
    std::vector<std::string> others;
    for (auto& f : git.list(tree)) {
        if (startsWith(f.mode, "100") && !buildFile(f.path)) others.push_back(f.path);
        if (!startsWith(f.mode, "100") || !buildFile(f.path) || (only && !only->count(f.path))) continue;
        s.files.push_back({f.path, readFile(git, f.id, f.path, cache)});
    }
    for (auto& [path, read] : code) s.files.push_back({path, read});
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
    InCode inCode[2];
    bool allCode = true;
    for (auto& c : git.changed(from, to)) {
        if (endsWith(lower(c.newPath), ".cs") || endsWith(lower(c.oldPath), ".cs")) {
            bool has = false;
            try {
                std::string text[2];
                if (!c.added() && startsWith(c.oldMode, "100")) text[0] = git.blob(c.oldId);
                if (!c.deleted() && startsWith(c.newMode, "100")) text[1] = git.blob(c.newId);
                for (int side : {0, 1}) if (const std::string& path = side ? c.newPath : c.oldPath; projectInCode(path, text[side])) {
                    inCode[side][path] = std::make_shared<const Extracted>(extract(path, text[side]));
                    has = true;
                }
            } catch (const GitError&) { allCode = false; }
            if (has) changes.push_back({inCode[0].count(c.oldPath) ? c.oldPath : "", inCode[1].count(c.newPath) ? c.newPath : ""});
        }
        if (buildFile(c.newPath)) { any = true; continue; }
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
        const bool oldKind = !c.added() && buildFile(c.oldPath) && startsWith(c.oldMode, "100");
        const bool newKind = !c.deleted() && buildFile(c.newPath) && startsWith(c.newMode, "100");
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
            now = snapshot(git, to, cache, nullptr, inCode[1]);
            was = snapshot(git, from, cache, nullptr, inCode[0]);
        } catch (const GitError&) {
            // a partial clone can still show what the changed files say by themselves
            now = snapshot(git, to, cache, &after, inCode[1]);
            was = snapshot(git, from, cache, &before, inCode[0]);
            beyond.push_back("the build files that did not change, this partial clone does not have all of them. Variables set there were not followed");
        }
    }
    if (!allCode) beyond.push_back("changed C# files, this partial clone does not have all of them. One that is built without a project was not looked for");
    Report r = compare(was, now, changes, others);
    r.buildFiles += static_cast<int>(links.size());
    r.unread.insert(r.unread.end(), links.begin(), links.end());
    r.beyond.insert(r.beyond.end(), beyond.begin(), beyond.end());
    return r;
}
