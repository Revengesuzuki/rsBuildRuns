// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "project.hpp"

#include <algorithm>

#include "text.hpp"

namespace {
std::string lastPart(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
std::string folder(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? "" : p.substr(0, s);
}

// Set by CMake itself, by find_package or by an imported toolchain
bool cmakeOwn(const std::string& n) {
    static const std::set<std::string> ok{"PERL", "PYTHON", "BASH", "WGET"};
    // what a regular expression found or the caller passed, nobody knows from here
    if (startsWith(n, "CMAKE_MATCH_") || startsWith(n, "CMAKE_ARGV")) return false;
    return ok.count(n) || startsWith(n, "CMAKE_") || startsWith(n, "PROJECT_") || endsWith(n, "_EXECUTABLE") || endsWith(n, "_SOURCE_DIR") || endsWith(n, "_BINARY_DIR");
}
// Set by MSBuild or Visual Studio rather than by the project
bool msbuildOwn(const std::string& name) {
    static const std::set<std::string> ok{
        "projectdir", "projectpath", "projectname", "projectfilename", "projectext", "solutiondir", "solutionpath", "solutionname",
        "outdir", "outputpath", "intdir", "intermediateoutputpath", "baseintermediateoutputpath", "targetdir", "targetpath", "targetname",
        "targetext", "targetfilename", "configuration", "configurationname", "platform", "platformname", "platformtarget", "targetframework",
        "devenvdir", "vsinstalldir", "vcinstalldir", "vctoolsinstalldir", "vctoolsversion", "vctargetspath", "vcidinstalldir",
        "windowssdkdir", "windowssdkverbinpath", "windowssdkbinpath", "windowssdk_executablepath_x64", "windowssdk_executablepath_x86",
        "windowstargetplatformversion", "frameworkdir", "frameworkversion", "comspec", "systemroot", "windir", "os", "dotnet_host_path", "dotnethostpath"};
    return ok.count(name) || startsWith(name, "msbuild");
}
bool usesItself(const Vars& v, const std::string& key, const std::vector<Value>& all) {
    for (auto& x : all)
        for (auto& n : v.names(x.text))
            if (v.key(n) == key) return true;
    return false;
}
}  // namespace

bool shellWord(const std::string& t) {
    return t.find_first_of("&|`;\n~") != std::string::npos || t.find("$ENV{") != std::string::npos || t.find("$(") != std::string::npos ||
        startsWith(t, "/") || (t.size() > 2 && t[1] == ':' && (t[2] == '/' || t[2] == '\\'));
}

Project::Project(const Snapshot& s) : files(s.files) {
    const size_t n = files.size();
    includes.resize(n);
    users.resize(n);
    seenCache.resize(n);
    belowCache.resize(n);
    looked.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const int f = static_cast<int>(i);
        byPath[files[i].path] = f;
        byName[lower(lastPart(files[i].path))].push_back(f);
        const FileType type = fileType(files[i].path);
        for (auto& [name, vs] : files[i].read->vars.all()) {
            sets[type][name].push_back(f);
            if (type == FileType::cmake) for (auto& v : vs) if (v.scope == Value::Scope::cache) {
                cache[name].push_back(v);
                cache[name].back().file = files[i].path;
            }
        }
    }
    connect();
}

int Project::find(const std::string& path) const {
    auto it = byPath.find(path);
    return it == byPath.end() ? -1 : it->second;
}

// include(cmake/deps.cmake), include(Deps) and Import with half of the path in a variable
std::vector<int> Project::target(int from, const std::string& raw) const {
    std::string t = raw;
    std::replace(t.begin(), t.end(), '\\', '/');
    // what follows the last variable is the part we can compare
    if (const size_t v = t.find_last_of("})"); v != std::string::npos) t = t.substr(v + 1);
    while (startsWith(t, "/") || startsWith(t, "./") || startsWith(t, "../")) t = t.substr(t.find('/') + 1);
    if (t.empty() || t.find('*') != std::string::npos) return {};
    const bool cm = fileType(files[static_cast<size_t>(from)].path) == FileType::cmake;
    if (cm && lastPart(t).find('.') == std::string::npos) t += ".cmake";
    auto it = byName.find(lower(lastPart(t)));
    if (it == byName.end()) return {};
    std::vector<int> hits;
    for (int f : it->second) {
        const std::string p = "/" + lower(files[static_cast<size_t>(f)].path);
        if (f != from && endsWith(p, "/" + lower(t))) hits.push_back(f);
    }
    if (hits.size() < 2) return hits;
    // several files with that name: the ones that share the longest way from the top
    const std::string me = files[static_cast<size_t>(from)].path;
    auto shared = [&](int f) {
        const std::string& p = files[static_cast<size_t>(f)].path;
        size_t k = 0, slash = 0;
        while (k < p.size() && k < me.size() && p[k] == me[k]) if (p[k++] == '/') slash = k;
        return slash;
    };
    size_t best = 0;
    for (int f : hits) best = std::max(best, shared(f));
    hits.erase(std::remove_if(hits.begin(), hits.end(), [&](int f) { return shared(f) < best; }), hits.end());
    return hits;
}

void Project::connect() {
    auto link = [&](int user, int used) {
        includes[static_cast<size_t>(user)].push_back(used);
        users[static_cast<size_t>(used)].push_back(user);
    };
    for (size_t i = 0; i < files.size(); ++i) {
        const int f = static_cast<int>(i);
        for (auto& l : files[i].read->links)
            for (int t : target(f, l.target)) link(f, t);
        const std::string name = lower(lastPart(files[i].path));
        const FileType type = fileType(files[i].path);
        auto nearest = [&](const std::string& wanted, bool self) {
            auto it = byName.find(wanted);
            if (it == byName.end()) return -1;
            std::string dir = folder(files[i].path);
            if (!self) { if (dir.empty()) return -1; dir = folder(dir); }
            for (;;) {
                for (int c : it->second) if (folder(files[static_cast<size_t>(c)].path) == dir) return c;
                if (dir.empty()) return -1;
                dir = folder(dir);
            }
        };
        if (type == FileType::cmake && name == "cmakelists.txt") {
            if (const int up = nearest("cmakelists.txt", false); up >= 0) users[i].push_back(up);
        } else if (type == FileType::msbuild && !endsWith(name, ".props") && !endsWith(name, ".targets")) {
            for (auto* auto_ : {"directory.build.props", "directory.build.targets", "directory.packages.props"})
                if (const int up = nearest(auto_, true); up >= 0) link(f, up);
        }
    }
}

const std::set<int>& Project::below(int file) {
    auto& c = belowCache[static_cast<size_t>(file)];
    if (!c) {
        c = std::make_unique<std::set<int>>();
        std::vector<int> todo{file};
        while (!todo.empty()) {
            const int f = todo.back();
            todo.pop_back();
            for (int n : includes[static_cast<size_t>(f)]) if (c->insert(n).second) todo.push_back(n);
        }
    }
    return *c;
}

const std::set<int>& Project::seen(int file) {
    auto& c = seenCache[static_cast<size_t>(file)];
    if (!c) {
        std::set<int> up;
        std::vector<int> todo{file};
        while (!todo.empty()) {
            const int f = todo.back();
            todo.pop_back();
            for (int n : users[static_cast<size_t>(f)]) if (n != file && up.insert(n).second) todo.push_back(n);
        }
        std::set<int> all = below(file);
        for (int u : up) {
            all.insert(u);
            const auto& b = below(u);
            all.insert(b.begin(), b.end());
        }
        all.erase(file);
        c = std::make_unique<std::set<int>>(std::move(all));
    }
    return *c;
}

std::vector<Value> Project::lookup(int file, const std::string& key) {
    auto& memo = looked[static_cast<size_t>(file)];
    if (auto it = memo.find(key); it != memo.end()) return it->second;
    const Extracted& e = read(file);
    std::vector<Value> out;
    bool outside = true;
    if (auto* own = e.vars.find(key)) {
        out = *own;
        for (auto& v : out) v.file = path(file);
        // set(FLAGS ${FLAGS} more) still depends on what was there
        outside = usesItself(e.vars, key, *own);
    }
    if (outside) {
        const FileType type = fileType(path(file));
        auto& same = sets[type];
        if (auto it = same.find(key); it != same.end()) {
            const auto& visible = seen(file);
            for (int f : it->second) {
                if (!visible.count(f)) continue;
                for (Value v : *read(f).vars.find(key)) {
                    if (v.scope == Value::Scope::local) continue;
                    v.file = path(f);
                    out.push_back(std::move(v));
                }
            }
        }
        if (out.empty() && type == FileType::cmake)
            if (auto it = cache.find(key); it != cache.end()) out = it->second;
    }
    memo[key] = out;
    return out;
}

Values Project::behind(int file, const std::string& text) {
    Values out;
    const Vars& v = read(file).vars;
    std::vector<std::string> todo = v.names(text);
    std::set<std::string> done;
    while (!todo.empty() && done.size() < 400) {
        const std::string k = v.key(todo.back());
        todo.pop_back();
        if (!done.insert(k).second) continue;
        auto found = lookup(file, k);
        if (found.empty()) continue;
        for (auto& x : found)
            for (auto& n : v.names(x.text)) todo.push_back(n);
        out[k] = std::move(found);
    }
    return out;
}

// The variable that leaves it open, or nothing
std::string Project::unresolved(int file, const std::string& text, std::set<std::string>& done, const Function* fn) {
    const Vars& v = read(file).vars;
    const bool cm = fileType(path(file)) == FileType::cmake;
    if (v.nested(text)) return text;
    for (auto& n : v.names(text)) {
        const std::string k = v.key(n);
        if (!done.insert(k).second) continue;
        const auto vs = lookup(file, k);
        if (vs.empty()) {
            if (cm ? cmakeOwn(k) : msbuildOwn(k)) continue;
            if (fn) {
                if (k == "ARGN" || k == "ARGV" || std::find(fn->params.begin(), fn->params.end(), k) != fn->params.end()) continue;
                if (std::any_of(fn->prefixes.begin(), fn->prefixes.end(), [&](const std::string& p) { return startsWith(k, p + "_"); })) continue;
            }
            return cm ? "${" + n + "}" : "$(" + n + ")";
        }
        for (auto& x : vs)
            if (auto w = unresolved(file, x.text, done, fn); !w.empty()) return w;
    }
    return "";
}

// Do the function's own arguments decide what this command runs?
bool Project::wraps(int file, const Function& fn, const std::string& decides, Wrapper& w) {
    const Vars& v = read(file).vars;
    std::vector<std::string> todo = v.names(decides);
    std::set<std::string> done;
    bool any = false;
    while (!todo.empty()) {
        const std::string n = todo.back();
        todo.pop_back();
        if (!done.insert(n).second) continue;
        if (auto p = std::find(fn.params.begin(), fn.params.end(), n); p != fn.params.end()) {
            w.params.insert(static_cast<size_t>(p - fn.params.begin()));
            any = true;
        } else if (n == "ARGN") {
            w.rest = std::min(w.rest, fn.params.size());
            any = true;
        } else if (n == "ARGV" || std::any_of(fn.prefixes.begin(), fn.prefixes.end(), [&](const std::string& p) { return startsWith(n, p + "_"); })) {
            w.all = any = true;
        } else if (n.size() > 4 && startsWith(n, "ARGV") && n.find_first_not_of("0123456789", 4) == std::string::npos) {
            w.params.insert(static_cast<size_t>(std::stoul(n.substr(4, 3))));
            any = true;
        } else if (auto* own = v.find(n)) {
            for (auto& x : *own)
                for (auto& m : v.names(x.text)) todo.push_back(m);
        }
    }
    return any;
}

static std::string relevant(const Call& c, const Wrapper& w) {
    std::string s;
    for (size_t i = 0; i < c.args.size(); ++i)
        if (w.all || i >= w.rest || w.params.count(i)) s += (s.empty() ? "" : " ") + c.args[i];
    return s;
}

Wrappers Project::wrappers() {
    Wrappers out;
    std::set<std::string> fresh;
    auto note = [&](const std::string& name, Wrapper w) {
        auto& v = out[name];
        for (auto& x : v)
            if (x.all == w.all && x.params == w.params && x.rest == w.rest && x.cls == w.cls) return;
        v.push_back(std::move(w));
        fresh.insert(name);
    };
    std::vector<int> withFunctions;
    for (size_t i = 0; i < files.size(); ++i) {
        const int f = static_cast<int>(i);
        const Extracted& e = *files[i].read;
        if (e.functions.empty()) continue;
        withFunctions.push_back(f);
        for (auto& c : e.commands) {
            if (c.function < 0 || c.need == Command::Need::nothing) continue;
            Wrapper w{path(f) + ":" + std::to_string(c.line), c.kind, c.cls, false, {}, SIZE_MAX};
            const Function& fn = e.functions[static_cast<size_t>(c.function)];
            // for a download the whole address counts, github.com/${who} is anybody
            if (wraps(f, fn, c.cls == Command::Class::download ? c.text : c.decides, w)) note(fn.name, std::move(w));
        }
    }
    // a function that hands its arguments to such a function
    for (int round = 0; round < 6 && !fresh.empty(); ++round) {
        const std::set<std::string> now = std::move(fresh);
        fresh.clear();
        for (int f : withFunctions) {
            const Extracted& e = read(f);
            for (auto& c : e.calls) {
                if (c.function < 0 || !now.count(c.name)) continue;
                const Function& fn = e.functions[static_cast<size_t>(c.function)];
                if (fn.name == c.name) continue;
                const auto inner = out[c.name];
                for (auto& x : inner) {
                    Wrapper w{x.where, x.kind, x.cls, false, {}, SIZE_MAX};
                    if (wraps(f, fn, relevant(c, x), w)) note(fn.name, std::move(w));
                }
            }
        }
    }
    return out;
}

void Project::judge(int file, Command& c, const Wrappers& w) {
    const Extracted& e = read(file);
    const Function* fn = c.function >= 0 ? &e.functions[static_cast<size_t>(c.function)] : nullptr;
    c.file = path(file);
    c.values = behind(file, c.text);
    if (c.cls == Command::Class::files) {
        bool plain = !e.vars.find("CMAKE_COMMAND");
        for (auto& [n, vs] : c.values)
            for (auto& v : vs) plain = plain && !shellWord(v.text) && v.text.find("$ENV{") == std::string::npos;
        if (!plain) c.cls = Command::Class::run;
    }
    if (!c.folder.empty())
        for (auto& [n, vs] : behind(file, c.folder)) c.values.emplace(n, vs);
    auto open = [&](const std::string& why) {
        c.unknown = true;
        c.notes.insert(c.notes.begin(), why);
    };
    if (c.need == Command::Need::source) {
        for (auto& [n, vs] : c.values)
            for (auto& v : vs) if (v.text.find("://") != std::string::npos) return;
        if (!fn || !w.count(fn->name)) open("where it comes from is in a variable that nothing here sets");
    } else if (c.need != Command::Need::nothing && !c.unknown) {
        if (c.need == Command::Need::address && fileType(c.file) == FileType::msbuild && c.decides.find("://") != std::string::npos) return;
        std::set<std::string> done;
        const std::string which = unresolved(file, c.decides, done, fn);
        const char* what = c.need == Command::Need::address ? "the address comes from " : "the program comes from ";
        if (!which.empty()) open(what + which + ", which nothing here sets");
    }
}

std::vector<Command> Project::commands(int file, const Wrappers& w) {
    const Extracted& e = read(file);
    std::vector<Command> out = e.commands;
    for (auto& c : e.calls) {
        auto it = w.find(c.name);
        if (it == w.end()) continue;
        // the first one that says something is enough, the text is the same for all
        const Wrapper* best = nullptr;
        for (auto& x : it->second) if (!relevant(c, x).empty() && (!best || x.all || relevant(c, x).size() > relevant(c, *best).size())) best = &x;
        if (!best) continue;
        if (best->cls == Command::Class::download && best->all) {
            // named arguments, but none of them looks like an address
            std::string t = relevant(c, *best);
            for (auto& [n, vs] : behind(file, t)) for (auto& v : vs) t += " " + v.text;
            if (t.find_first_of("/:") == std::string::npos) continue;
        }
        Command k;
        k.kind = c.name + "()";
        for (auto& a : c.args) k.text += (k.text.empty() ? "" : " ") + a;
        k.line = c.line;
        k.cls = best->cls == Command::Class::files ? Command::Class::files : best->cls;
        k.need = Command::Need::nothing;
        k.function = c.function;
        k.condition = c.condition;
        k.matters = relevant(c, *best);
        k.notes.push_back("a function of this project, its arguments end up in " + best->kind + " at " + best->where);
        out.push_back(std::move(k));
    }
    for (auto& c : out) judge(file, c, w);
    std::stable_sort(out.begin(), out.end(), [](const Command& a, const Command& b) { return a.line < b.line; });
    return out;
}
