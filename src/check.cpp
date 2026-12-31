// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "check.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <type_traits>

#include "text.hpp"

static std::shared_ptr<const Extracted> readFile(Git& git, const std::string& id, const std::string& path, ReadCache& cache) {
    // the same text can mean something else in another folder: settings.json in .vscode, or a scheme that lies deeper
    auto& e = cache[id + "/" + path];
    if (!e) e = std::make_shared<const Extracted>(extract(path, git.blob(id)));
    return e;
}

// C# that is built without a project, by its path. Only what changed is known, all others would have to be opened to tell.
using InCode = std::map<std::string, std::shared_ptr<const Extracted>>;

// The files of a version, those for a build apart from the names of all others. Both are in the order git has them in, which is the one of their bytes.
struct Listing {
    std::vector<Git::Entry> build, links;
    std::shared_ptr<const std::vector<std::string>> others;
};

static Listing listing(std::vector<Git::Entry> files) {
    Listing l;
    std::vector<std::string> others;
    for (auto& f : files) {
        if (f.mode == "120000") { l.links.push_back(std::move(f)); continue; }
        if (!startsWith(f.mode, "100")) continue;
        if (buildFile(f.path)) l.build.push_back(std::move(f));
        else others.push_back(std::move(f.path));
    }
    l.others = std::make_shared<const std::vector<std::string>>(std::move(others));
    return l;
}

// The one before, from that and what differs between the two. So git has to list the files only once.
static Listing earlier(const Listing& now, const std::vector<ChangedFile>& changes) {
    std::set<std::string_view> gone;
    std::vector<Git::Entry> files;
    for (auto& c : changes) {
        if (!c.deleted()) gone.insert(c.newPath);
        if (!c.added()) files.push_back({c.oldMode, c.oldId, c.oldPath});
    }
    std::sort(files.begin(), files.end(), [](const Git::Entry& a, const Git::Entry& b) { return a.path < b.path; });
    const Listing had = listing(std::move(files));
    auto put = [&](const auto& all, const auto& back, auto path) {
        std::decay_t<decltype(all)> out;
        out.reserve(all.size() + back.size());
        auto next = back.begin();
        for (auto& e : all) {
            if (gone.count(path(e))) continue;
            for (; next != back.end() && path(*next) < path(e); ++next) out.push_back(*next);
            out.push_back(e);
        }
        out.insert(out.end(), next, back.end());
        return out;
    };
    Listing l;
    auto pathOf = [](const Git::Entry& e) -> const std::string& { return e.path; };
    l.build = put(now.build, had.build, pathOf);
    l.links = put(now.links, had.links, pathOf);
    // the same names in most cases
    const auto kept = std::count_if(gone.begin(), gone.end(), [&](std::string_view p) { return std::binary_search(now.others->begin(), now.others->end(), p); });
    if (static_cast<size_t>(kept) == had.others->size() && std::all_of(had.others->begin(), had.others->end(), [&](const std::string& p) { return gone.count(p) && std::binary_search(now.others->begin(), now.others->end(), p); })) l.others = now.others;
    else l.others = std::make_shared<const std::vector<std::string>>(put(*now.others, *had.others, [](const std::string& p) -> const std::string& { return p; }));
    return l;
}

// Where a symbolic link leads, from the top of the repository, also through other links. Nothing when that is somewhere else or in a circle.
static std::optional<std::string> leads(Git& git, const std::vector<Git::Entry>& links, const Git::Entry& link) {
    // step by step as the system does it: .. behind a link goes up from where that link leads
    std::vector<std::string> todo, at;  // todo: the next one last
    auto put = [&](const std::string& path) {
        size_t end = path.size();
        for (size_t i = path.size() + 1; i--;) if (!i || path[i - 1] == '/' || path[i - 1] == '\\') {
            if (end > i) todo.push_back(path.substr(i, end - i));
            end = i ? i - 1 : 0;
        }
    };
    auto enter = [&](const Git::Entry& l) {
        const std::string to = git.blob(l.id);
        if (to.empty() || to[0] == '/' || to[0] == '\\' || (to.size() > 1 && to[1] == ':')) return false;
        put(to);
        return true;
    };
    auto path = [&] {
        std::string all;
        for (auto& x : at) all += (all.empty() ? "" : "/") + x;
        return all;
    };
    if (!enter(link)) return {};
    for (size_t from = 0, slash; (slash = link.path.find('/', from)) != std::string::npos; from = slash + 1) at.push_back(link.path.substr(from, slash - from));
    for (int steps = 0; !todo.empty();) {
        const std::string one = todo.back();
        todo.pop_back();
        if (one == ".") continue;
        if (one == "..") {
            if (at.empty()) return {};
            at.pop_back();
            continue;
        }
        at.push_back(one);
        const std::string here = path();
        const auto l = std::lower_bound(links.begin(), links.end(), here, [](const Git::Entry& e, const std::string& p) { return e.path < p; });
        if (l == links.end() || l->path != here) continue;
        if (++steps > 40 || !enter(*l)) return {};
        at.pop_back();
    }
    return path();
}

// What lies behind a link that changed, under the names it gives to the files. False when there is nothing.
static bool behind(Git& git, const std::string& tree, Listing& all, const std::string& link, const std::string& to, std::set<std::string>& names) {
    auto named = [&](const std::string& p) { return p == to ? link : to.empty() ? link + "/" + p : startsWith(p, to + "/") ? link + p.substr(to.size()) : ""; };
    bool any = false;
    std::vector<Git::Entry> build;
    for (auto& e : all.build) if (std::string n = named(e.path); !n.empty()) {
        any = true;
        names.insert(n);
        // a makefile is one by its name, and the link has another
        if (buildFile(n)) build.push_back({e.mode, e.id, std::move(n)});
    }
    std::vector<std::string> others;
    for (auto& p : *all.others) if (std::string n = named(p); !n.empty()) {
        any = true;
        names.insert(n);
        if (!buildFile(n)) others.push_back(std::move(n));
        else for (auto& e : git.list(tree, p)) build.push_back({e.mode, e.id, n});
    }
    for (auto& e : build) all.build.insert(std::upper_bound(all.build.begin(), all.build.end(), e, [](const Git::Entry& a, const Git::Entry& b) { return a.path < b.path; }), std::move(e));
    if (!others.empty()) {
        others.insert(others.end(), all.others->begin(), all.others->end());
        std::sort(others.begin(), others.end());
        all.others = std::make_shared<const std::vector<std::string>>(std::move(others));
    }
    return any;
}

static Snapshot snapshot(Git& git, const Listing& files, ReadCache& cache, const std::set<std::string>* only, const InCode& code) {
    Snapshot s;
    s.files.reserve(files.build.size() + code.size());
    for (auto& f : files.build) if (!only || only->count(f.path)) s.files.push_back({f.path, readFile(git, f.id, f.path, cache)});
    for (auto& [path, read] : code) s.files.push_back({path, read});
    s.others = files.others;
    return s;
}

// Symbolic links. What lies behind a changed one is read under the names it gives to the files, when there was something else at that place before.
static void follow(Git& git, const std::string& from, const std::string& to, const std::vector<ChangedFile>& changed, Listing& now, Listing& had, std::vector<const ChangedFile*> linked, std::vector<FileChange>& changes, std::vector<std::string>& others, std::vector<Unread>& unread, std::vector<std::string>& beyond) {
    auto below = [](const Listing& all, const std::string& p) {
        auto in = [&](const std::string& f) { return f == p || startsWith(f, p + "/"); };
        return std::any_of(all.build.begin(), all.build.end(), [&](const Git::Entry& e) { return in(e.path); }) || std::any_of(all.others->begin(), all.others->end(), in);
    };
    // one that did not change can lead somewhere else, when it goes through one that did
    std::set<std::string_view> done;
    std::vector<ChangedFile> through;
    if (!linked.empty()) {
        for (auto* c : linked) done.insert(c->newPath);
        for (auto& l : now.links) if (!done.count(l.path)) try {
            if (leads(git, now.links, l) != leads(git, had.links, l)) through.push_back({l.mode, l.mode, l.id, l.id, 'M', l.path, l.path});
        } catch (const GitError&) {}  // said below
        for (auto& c : through) linked.push_back(&c);
    }
    std::set<std::string> was, is;
    std::vector<std::pair<const ChangedFile*, std::string>> leading;
    for (auto* c : linked) {
        done.insert(c->newPath);
        if (c->oldMode == "120000") {
            try {
                if (const auto at = leads(git, had.links, {c->oldMode, c->oldId, c->oldPath})) behind(git, from, had, c->oldPath, *at, was);
            } catch (const GitError&) {}  // then everything behind the new one is new
        }
        if (c->newMode != "120000") continue;
        try {
            if (const auto at = leads(git, now.links, {c->newMode, c->newId, c->newPath})) leading.emplace_back(c, *at);
            else unread.push_back({c->newPath, 0, "a symbolic link that leads out of the repository, or in a circle"});
        } catch (const GitError&) { unread.push_back({c->newPath, 0, "a symbolic link that this partial clone does not have"}); }
    }
    for (auto& [c, at] : leading) {
        std::set<std::string> names;
        Listing with = now;
        const bool any = behind(git, to, with, c->newPath, at, names), builds = std::any_of(names.begin(), names.end(), buildFile);
        if (!any) {
            if (buildFile(c->newPath)) unread.push_back({c->newPath, 0, "a symbolic link to something that is not in the repository"});
            else beyond.push_back(c->newPath + " is a symbolic link to " + at + ", which is not in the repository");
        } else if (names.count(c->newPath) || c->oldMode == "120000" || std::any_of(names.begin(), names.end(), [&](const std::string& n) { return was.count(n) > 0; }) || below(had, c->newPath)) {
            now = std::move(with);
            is.insert(names.begin(), names.end());
        } else if (builds) beyond.push_back(c->newPath + " is a new symbolic link to " + (at.empty() ? "the top folder" : at) + ". The build files there were read under their own names only");
    }
    auto has = [](const Listing& all, const std::string& p) {
        const auto e = std::lower_bound(all.build.begin(), all.build.end(), p, [](const Git::Entry& a, const std::string& b) { return a.path < b; });
        return e != all.build.end() && e->path == p;
    };
    for (auto& n : is) {
        if (buildFile(n)) changes.push_back({has(had, n) ? n : "", n});
        else if (std::binary_search(had.others->begin(), had.others->end(), n)) others.push_back(n);
    }
    // a link that a real file takes the place of
    for (auto& c : changes) if (c.before.empty() && was.count(c.after)) c.before = c.after;
    // the script behind a link that is as it was
    bool all = true;
    for (auto& l : now.links) if (!done.count(l.path)) {
        try {
            const auto at = leads(git, now.links, l);
            if (at) for (auto& c : changed) {
                if (c.newPath != *at && !at->empty() && !startsWith(c.newPath, *at + "/")) continue;
                const std::string n = at->empty() ? l.path + "/" + c.newPath : l.path + c.newPath.substr(at->size());
                if (!buildFile(n)) { if (!buildFile(c.newPath) && !c.added() && !c.deleted()) others.push_back(n); }
                // a build file under a name that only the link has
                else if (!buildFile(c.newPath)) {
                    std::set<std::string> names;
                    if (!c.added()) behind(git, from, had, n, c.newPath, names);
                    if (!c.deleted()) behind(git, to, now, n, c.newPath, names);
                    changes.push_back({c.added() ? "" : n, c.deleted() ? "" : n});
                }
            }
        } catch (const GitError&) { all = false; }
    }
    if (!all) beyond.push_back("symbolic links, this partial clone does not have all of them. A changed file behind one was not looked for");
}

Report check(Git& git, const std::string& from, const std::string& to, ReadCache& cache) {
    std::vector<FileChange> changes;
    std::vector<Unread> links;
    std::vector<const ChangedFile*> linked;
    std::vector<std::string> beyond, others;
    std::set<std::string> before, after;
    bool any = false;
    InCode inCode[2];
    bool allCode = true;
    const std::vector<ChangedFile> changed = git.changed(from, to);
    for (auto& c : changed) {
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
        if (c.newMode == "120000" || c.oldMode == "120000") linked.push_back(&c);
        if (c.newMode == "160000") {
            beyond.push_back(c.newPath + " is a submodule and now points at " + c.newId.substr(0, 12) + ", its files were not read");
            continue;
        }
        if (buildFile(c.newPath)) { any = true; continue; }
        if (c.deleted() || c.newMode == "120000") continue;
        const std::string l = lower(c.newPath);
        if (endsWith(l, ".build.cs") || endsWith(l, ".target.cs")) beyond.push_back(c.newPath + " is C# that Unreal compiles and runs, it was not analysed");
        else if (l == ".gitmodules" || endsWith(l, "/.gitmodules")) beyond.push_back(c.newPath + " says where submodules come from, and it was not read");
        else if (!c.added()) others.push_back(c.newPath);
    }
    if (any) for (auto& c : git.changed(from, to, buildFilePatterns())) {
        const bool oldKind = !c.added() && buildFile(c.oldPath) && startsWith(c.oldMode, "100");
        const bool newKind = !c.deleted() && buildFile(c.newPath) && startsWith(c.newMode, "100");
        if (!oldKind && !newKind) continue;
        FileChange f;
        if (oldKind) before.insert(f.before = c.oldPath);
        if (newKind) after.insert(f.after = c.newPath);
        changes.push_back(std::move(f));
    }

    Snapshot was, now;
    if (!changes.empty() || !others.empty() || !linked.empty()) {
        Listing files = listing(git.list(to)), had = earlier(files, changed);
        follow(git, from, to, changed, files, had, linked, changes, others, links, beyond);
        for (auto& c : changes) { if (!c.before.empty()) before.insert(c.before); if (!c.after.empty()) after.insert(c.after); }
        try {
            now = snapshot(git, files, cache, nullptr, inCode[1]);
            was = snapshot(git, had, cache, nullptr, inCode[0]);
        } catch (const GitError&) {
            // a partial clone can still show what the changed files say by themselves
            now = snapshot(git, files, cache, &after, inCode[1]);
            was = snapshot(git, had, cache, &before, inCode[0]);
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
