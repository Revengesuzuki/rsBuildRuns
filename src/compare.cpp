// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "compare.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "text.hpp"

static const struct {
    const char* tail;
    FileType type;
} known[] = {{".vcxproj", FileType::msbuild}, {".csproj", FileType::msbuild}, {".vbproj", FileType::msbuild}, {".fsproj", FileType::msbuild},
    {".props", FileType::msbuild}, {".targets", FileType::msbuild}, {".proj", FileType::msbuild}, {".vcxitems", FileType::msbuild},
    {".projitems", FileType::msbuild}, {".shproj", FileType::msbuild}, {"cmakelists.txt", FileType::cmake}, {"cmakelists.txt.in", FileType::cmake},
    {".cmake", FileType::cmake}, {".cmake.in", FileType::cmake}, {".uproject", FileType::unreal}, {".uplugin", FileType::unreal}};

FileType fileType(const std::string& path) {
    const std::string p = lower(path);
    for (auto& k : known)
        if (endsWith(p, k.tail)) return k.type;
    return FileType::none;
}

std::vector<std::string> buildFilePatterns() {
    std::vector<std::string> out;
    for (auto& k : known) out.push_back(std::string("*") + k.tail);
    return out;
}

Extracted extract(const std::string& path, const std::string& raw) {
    Extracted out;
    if (raw.size() > 16u * 1024 * 1024) { out.error = "larger than 16 MB"; return out; }
    auto text = decode(raw);
    if (!text) { out.error = "not a text file"; return out; }
    if (tidy(*text).empty()) return out;
    switch (fileType(path)) {
        case FileType::msbuild: return extractMsbuild(path, *text);
        case FileType::cmake: return extractCmake(path, *text);
        case FileType::unreal: return extractUnreal(path, *text);
        case FileType::none: break;
    }
    return out;
}

namespace {
std::set<std::string> texts(const std::vector<Value>* v) {
    std::set<std::string> s;
    if (v) for (auto& x : *v) s.insert(x.text);
    return s;
}
const std::vector<Value>* valuesOf(const Command& c, const std::string& name) {
    auto it = c.values.find(name);
    return it == c.values.end() ? nullptr : &it->second;
}

// Two commands are the same when their text and every value behind it are
std::string key(const Command& c) {
    std::string k = c.kind + '\x1f' + c.text;
    for (auto& [name, v] : c.values)
        for (auto& t : texts(&v)) k += '\x1f' + name + '=' + t;
    return k;
}

std::vector<ValueChange> valueChanges(const Command& was, const Command& now) {
    std::vector<ValueChange> out;
    std::set<std::string> names;
    for (auto& [n, v] : was.values) names.insert(n);
    for (auto& [n, v] : now.values) names.insert(n);
    for (auto& n : names) {
        auto *a = valuesOf(was, n), *b = valuesOf(now, n);
        const auto ta = texts(a), tb = texts(b);
        if (ta == tb) continue;
        ValueChange c{b ? b->front().name : a->front().name, 0, "", ""};
        for (auto& t : ta) if (!tb.count(t)) c.before += (c.before.empty() ? "" : " | ") + t;
        if (b) for (auto& x : *b) if (!ta.count(x.text)) {
            if (!c.line) c.line = x.line;
            if ((" | " + c.after + " | ").find(" | " + x.text + " | ") == std::string::npos) c.after += (c.after.empty() ? "" : " | ") + x.text;
        }
        // one of several values went away, nothing new can run
        if (!c.line && !tb.empty()) continue;
        out.push_back(std::move(c));
    }
    return out;
}

double likeness(const std::string& a, const std::string& b) {
    auto words = [](const std::string& s) {
        std::multiset<std::string> w;
        std::istringstream is(s);
        for (std::string x; is >> x;) w.insert(x);
        return w;
    };
    const auto x = words(a), y = words(b);
    std::vector<std::string> both;
    std::set_intersection(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(both));
    return x.empty() && y.empty() ? 1 : 2.0 * static_cast<double>(both.size()) / static_cast<double>(x.size() + y.size());
}

std::string nameList(const std::vector<ValueChange>& v) {
    std::string s;
    for (auto& c : v) s += c.name + '\x1f';
    return s;
}

// One changed variable can touch thirty commands. Say it once.
void group(std::vector<Finding>& all) {
    std::map<std::string, size_t> first;
    std::vector<Finding> out;
    for (auto& f : all) {
        if (f.sameText) {
            const std::string k = f.command.file + '\x1f' + (f.command.cls == Command::Class::download ? "d" : "r") + '\x1f' + nameList(f.changes);
            auto [it, fresh] = first.emplace(k, out.size());
            if (!fresh) { out[it->second].alsoLines.push_back(f.command.line); continue; }
        }
        out.push_back(std::move(f));
    }
    all = std::move(out);
}
}  // namespace

Report compare(const std::vector<FileChange>& changes) {
    Report rep;
    struct Pair {
        std::vector<Command> was, now;
        std::string oldPath;
    };
    std::vector<Pair> pairs;
    for (auto& ch : changes) {
        const bool oldKind = !ch.before.path.empty() && fileType(ch.before.path) != FileType::none;
        const bool newKind = !ch.after.path.empty() && fileType(ch.after.path) != FileType::none;
        if (!oldKind && !newKind) continue;
        ++rep.buildFiles;
        Pair p;
        p.oldPath = ch.before.path;
        if (newKind) {
            Extracted e = extract(ch.after.path, ch.after.content);
            if (e.notScript) {
                rep.beyond.push_back(ch.after.path + " is a template for another kind of file, not a CMake script");
                continue;
            }
            if (!e.error.empty()) { rep.unread.push_back({ch.after.path, e.errorLine, e.error}); continue; }
            p.now = std::move(e.commands);
        }
        if (oldKind) {
            Extracted e = extract(ch.before.path, ch.before.content);
            if (!e.error.empty() && newKind) rep.beyond.push_back("the old version of " + ch.after.path + " could not be read, so every command in it counts as new");
            p.was = std::move(e.commands);
        }
        pairs.push_back(std::move(p));
    }

    // what disappeared anywhere in the change, to recognise a move
    std::map<std::string, std::vector<std::string>> gone;
    for (auto& p : pairs) {
        std::set<std::string> now;
        for (auto& c : p.now) now.insert(key(c));
        for (auto& c : p.was) if (!now.count(key(c))) gone[key(c)].push_back(c.file);
    }

    for (auto& p : pairs) {
        std::set<std::string> was, now, said;
        for (auto& c : p.was) was.insert(key(c));
        for (auto& c : p.now) now.insert(key(c));
        for (auto& c : p.now) {
            const std::string k = key(c);
            if (was.count(k) || !said.insert(k).second) continue;
            if (auto g = gone.find(k); g != gone.end() && !g->second.empty()) {
                rep.moved.push_back({c, g->second.back()});
                g->second.pop_back();
                continue;
            }
            Finding f;
            const Command* old = nullptr;
            for (auto& o : p.was) if (o.kind == c.kind && o.text == c.text) old = &o;
            if (old) {
                f.sameText = true;
                f.changes = valueChanges(*old, c);
                if (f.changes.empty()) continue;
            } else {
                double best = 0.5;
                for (auto& o : p.was) {
                    if (o.kind != c.kind || now.count(key(o))) continue;
                    if (const double l = likeness(o.text, c.text); l >= best) { best = l; f.was = o.text; }
                }
            }
            f.command = c;
            (c.cls == Command::Class::files ? rep.fileWork : rep.findings).push_back(std::move(f));
        }
    }
    auto order = [](const Finding& a, const Finding& b) {
        return a.command.file != b.command.file ? a.command.file < b.command.file : a.command.line < b.command.line;
    };
    for (auto* v : {&rep.findings, &rep.fileWork}) {
        std::stable_sort(v->begin(), v->end(), order);
        group(*v);
    }
    return rep;
}
