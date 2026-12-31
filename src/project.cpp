// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "project.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <functional>
#include <string_view>
#include <tuple>

#include "text.hpp"

namespace {
std::string lastPart(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
std::string folder(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? "" : p.substr(0, s);
}

// Set by CMake itself, by find_package or by an imported toolchain
bool cmakeOwn(const std::string& n) {
    // the last ones are what a preset can write
    static const std::set<std::string> ok{"PERL", "PYTHON", "BASH", "WGET", "sourceDir", "sourceParentDir", "sourceDirName", "presetName", "generator", "hostSystemName", "fileDir", "dollar", "pathListSep"};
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

// Variables behind a command, and values that the calls of a function hand to one of its parameters. More than that is listed as not read.
static constexpr size_t mostNames = 20000;

bool shellWord(const std::string& t) {
    // a shell only looks at a ~ in front of a word
    for (size_t p = 0; (p = t.find('~', p)) != std::string::npos; ++p) if (!p || std::string_view(" \t\"'=:").find(t[p - 1]) != std::string_view::npos) return true;
    return t.find_first_of("&|`;\n") != std::string::npos || t.find("$ENV{") != std::string::npos || t.find("$(") != std::string::npos ||
        startsWith(t, "/") || (t.size() > 2 && t[1] == ':' && (t[2] == '/' || t[2] == '\\'));
}

// The words that decide, of a text that may hold several commands
static std::string programs(const std::string& text) {
    std::string out, line = text;
    std::replace(line.begin(), line.end(), ';', ' ');
    for (auto& w : deciding(words(line))) out += (out.empty() ? "" : "\n") + w;
    return out;
}

Project::Project(const Snapshot& s) : files(s.files), others(s.others) {
    index();
    // once more, now with what those files say when the words of others are in them
    if (readWithOthers()) index();
}

// file(${how} x y), with DOWNLOAD for how in another file
bool Project::readWithOthers() {
    std::set<std::string> cmake, msbuild;
    for (size_t i = 0; i < files.size(); ++i) if (types[i] == FileType::cmake || types[i] == FileType::msbuild) for (auto& [n, vs] : files[i].read->vars.all())
        for (auto& v : vs) if (v.scope != Value::Scope::local && (types[i] == FileType::cmake ? wordOfCmake(v.text) : wordOfMsbuild(v.text))) { (types[i] == FileType::cmake ? cmake : msbuild).insert(n); break; }
    for (auto& [n, vs] : given) for (auto& v : vs) if (wordOfCmake(v.text)) { cmake.insert(n); break; }
    bool any = false, values = false;
    for (size_t i = 0; i < files.size(); ++i) if (files[i].read->raw) {
        const Extracted& e = *files[i].read;
        const bool ms = types[i] == FileType::msbuild;
        Vars with = e.vars;
        std::string key;
        for (auto& n : e.asks) if ((ms ? msbuild : cmake).count(n)) {
            std::set<std::string> texts;
            for (auto& v : lookup(static_cast<int>(i), n)) if ((ms ? wordOfMsbuild(v.text) && v.text.find('$') == std::string::npos : wordOfCmake(v.text)) && texts.size() < 20 && texts.insert(v.text).second) {
                with.add(n, v.text, 0);
                key += n + '\x1f' + v.text + '\x1e';
            }
        }
        if (key.empty()) continue;
        auto [it, fresh] = e.with.try_emplace(key);
        if (fresh) {
            Extracted more = e;
            more.with.clear();
            if (ms) msbuildAgain(more, with); else cmakeAgain(more, files[i].path, with);
            const bool same = more.commands.size() == e.commands.size() && more.links.size() == e.links.size() && more.vars.count() == e.vars.count() && more.calls.size() == e.calls.size() && more.packages.size() == e.packages.size() && more.sought == e.sought;
            // nothing stands for nothing new
            if (!same) it->second = std::make_shared<const Extracted>(std::move(more));
        }
        if (!it->second) continue;
        const auto next = it->second;
        // more commands of its own change nothing for other files
        any = any || next->links.size() != e.links.size();
        sought.insert(next->sought.begin(), next->sought.end());
        for (size_t k = e.calls.size(); k < next->calls.size(); ++k) if (auto& c = next->calls[k]; std::find(c.args.begin(), c.args.end(), "COMMAND") != c.args.end()) getsCommand.insert(c.name);
        for (size_t k = e.commands.size(); k < next->commands.size(); ++k) if (auto& c = next->commands[k]; c.function >= 0) {
            values = true;
            wait(*next, static_cast<int>(i), c);
        }
        if (!any) for (auto& [name, vs] : next->vars.all()) {
            const auto* before = e.vars.find(name);
            if (before && before->size() == vs.size()) continue;
            values = true;
            if (!before) sets[types[i]][name].push_back(static_cast<int>(i));
            for (auto& v : vs) if (startsWith(v.text, "find_program ")) for (auto& w : words(v.text)) asksFor.insert(lower(w));
            if (!ms) for (auto& v : vs) if (v.scope == Value::Scope::cache && (!before || std::none_of(before->begin(), before->end(), [&](const Value& x) { return x.line == v.line && x.text == v.text; }))) {
                cache[name].push_back(v);
                cache[name].back().file = files[i].path;
            }
        }
        files[i].read = next;
    }
    if (!any && values) {
        for (auto& l : looked) l.clear();
        usedAt.assign(files.size(), {});
        startedAt.assign(files.size(), {});
        calledBy.clear();
        countedNames = false;
        for (auto& r : returned) r.clear();
        known.clear();
        meant.clear();
        notAll.clear();
        giveBack();
        passOn();
    }
    return any;
}

// What has to be known of a command in a function before the calls of it are looked at
void Project::wait(const Extracted& e, int file, const Command& c) {
    const Function& fn = e.functions[static_cast<size_t>(c.function)];
    if (c.need == Command::Need::place) putsFiles[fn.name].push_back({&fn, file, c.decides});
    if (c.need == Command::Need::list || (c.unknown && !c.notes.empty() && c.notes[0] == "the command itself is in a variable")) takesList.insert(fn.name);
}

void Project::index() {
    const size_t n = files.size();
    for (auto* m : {&includes, &users}) m->clear();
    entries.clear();
    seenCache.clear();
    looked.clear();
    returned.clear();
    types.clear();
    for (auto* m : {&byPath}) m->clear();
    for (auto* m : {&byName, &byPlace, &byTwo}) m->clear();
    for (auto* m : {&cache, &given}) m->clear();
    for (auto* m : {&asksFor, &getsCommand, &takesList, &sought}) m->clear();
    sets.clear();
    raised.clear();
    askedAbove.clear();
    inConfigure.clear();
    isReached.clear();
    brings.assign(n, {});
    broughtBy.assign(n, {});
    usedAt.assign(n, {});
    startedAt.assign(n, {});
    handing.assign(n, {});
    handsTo.assign(n, {});
    handsAny.clear();
    handedFiles.clear();
    calledBy.clear();
    countedNames = false;
    putsFiles.clear();
    lookedAt.clear();
    known.clear();
    meant.clear();
    notAll.clear();
    includes.resize(n);
    users.resize(n);
    entries.resize(n);
    seenCache.resize(n);
    looked.resize(n);
    returned.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const int f = static_cast<int>(i);
        byPath[files[i].path] = f;
        byName[lower(lastPart(files[i].path))].push_back(f);
        byPlace[folder(files[i].path) + "/" + lower(lastPart(files[i].path))].push_back(f);
        if (const std::string dir = folder(files[i].path); !dir.empty()) byTwo[lower(files[i].path.substr(dir.find_last_of('/') + 1))].push_back(f);
        types.push_back(fileType(files[i].path));
        const FileType type = types[i];
        for (auto& v : files[i].read->cache) given[v.name].push_back(v);
        for (auto& c : files[i].read->commands) if (c.function >= 0) wait(*files[i].read, f, c);
        for (auto& c : files[i].read->calls) if (std::find(c.args.begin(), c.args.end(), "COMMAND") != c.args.end()) getsCommand.insert(c.name);
        sought.insert(files[i].read->sought.begin(), files[i].read->sought.end());
        for (auto& [name, vs] : files[i].read->vars.all()) {
            if (type == FileType::cmake) for (auto& v : vs) if (startsWith(v.text, "find_program ")) for (auto& w : words(v.text)) asksFor.insert(lower(w));
            sets[type][name].push_back(f);
            if (type == FileType::cmake) for (auto& v : vs) if (startsWith(v.text, "${DIRECTORY/")) askedAbove.insert(v.text.substr(v.text.rfind('/') + 1, v.text.size() - v.text.rfind('/') - 2));
            if (type == FileType::cmake) for (auto& v : vs) if (v.scope == Value::Scope::cache) {
                cache[name].push_back(v);
                cache[name].back().file = files[i].path;
            }
            if (type == FileType::cmake && std::any_of(vs.begin(), vs.end(), [](const Value& v) { return v.up; })) raised[name].push_back(f);
        }
    }
    if (others) for (auto& o : *others) if (o.find("bin/") != std::string::npos || endsWith(o, ".pc")) lookedAt.push_back(o);
    connect();
    giveBack();
    // what comes in that way can say more about the next one
    for (int turn = 0; turn < 3 && connectMore(); ++turn) giveBack();
    passOn();
}

// Files whose path ends like this, where * and ** stand for anything
std::vector<int> Project::matching(int from, const std::string& raw) const {
    std::string t = raw;
    std::replace(t.begin(), t.end(), '\\', '/');
    if (const size_t v = t.find_last_of("})"); v != std::string::npos) t = t.substr(v + 1);
    t = lower(straight(t));
    while (startsWith(t, "/") || startsWith(t, "../")) t = t.substr(t.find('/') + 1);
    std::vector<int> out;
    // "*.cmake" on its own is everything in this folder
    const std::string dir = lower(folder(path(from)));
    const bool here = t.find('/') == std::string::npos;
    if (t.empty() || t == "*" || t == "**") return out;
    auto fits = [&](const std::string& p) {
        // the usual way with one place to come back to
        size_t i = 0, k = 0, star = std::string::npos, back = 0;
        while (i < p.size()) {
            if (k < t.size() && t[k] == '*') { while (k < t.size() && t[k] == '*') ++k; star = k; back = i; }
            else if (k < t.size() && (t[k] == p[i] || t[k] == '?')) { ++i; ++k; }
            else if (star != std::string::npos) { k = star; i = ++back; }
            else return false;
        }
        while (k < t.size() && t[k] == '*') ++k;
        return k == t.size();
    };
    for (size_t i = 0; i < files.size() && out.size() < 1000; ++i) {
        if (types[i] != types[static_cast<size_t>(from)] || static_cast<int>(i) == from) continue;
        const std::string p = lower(files[i].path);
        if (here) { if (lower(folder(files[i].path)) == dir && fits(p.substr(dir.empty() ? 0 : dir.size() + 1))) out.push_back(static_cast<int>(i)); continue; }
        // from each folder on
        for (size_t at = 0; at != std::string::npos; at = p.find('/', at), at += at != std::string::npos) if (fits(p.substr(at))) { out.push_back(static_cast<int>(i)); break; }
    }
    return out;
}

// The text with what the calls of its function put into it, over a few steps
std::set<std::string> Project::fromCallers(int file, const Function& fn, const std::string& text) {
    countNames();
    std::set<std::string> out;
    struct Step {
        std::string text;
        const Function* fn;
        int deep;
    };
    std::vector<Step> todo{{text, &fn, 0}};
    for (size_t i = 0; i < todo.size() && todo.size() < 2000; ++i) {
        const Step s = todo[i];
        const auto it = calledBy.find(s.fn->name);
        if (it == calledBy.end()) continue;
        const auto names = read(file).vars.names(s.text);
        for (auto& [from, c] : it->second) {
            std::string t = s.text;
            bool any = false;
            for (auto& n : names) if (auto by = argument(*s.fn, n, *c)) {
                if (by->size() > 1 && by->front() == '"') *by = by->substr(1, by->size() - 2);
                any = replaceIn(t, "${" + n + "}", *by, 2000) || any;
            }
            if (!any || out.size() > 2000) continue;
            for (auto& one : filled(from, t)) out.insert(one);
            if (c->function >= 0 && s.deep < 4 && t.find("${") != std::string::npos) todo.push_back({t, &read(from).functions[static_cast<size_t>(c->function)], s.deep + 1});
        }
    }
    return out;
}

bool Project::connectMore() {
    std::vector<std::pair<int, std::pair<const Link*, int>>> more;
    size_t tried = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        if (types[i] != FileType::cmake && types[i] != FileType::msbuild) continue;
        const int f = static_cast<int>(i);
        std::set<int> had(includes[i].begin(), includes[i].end());
        // a folder has no line in that list
        auto isNew = [&](int to) { const auto& all = entries[static_cast<size_t>(to)]; return std::none_of(all.begin(), all.end(), [&](const Entry& e) { return e.from == f; }) && had.insert(to).second; };
        for (auto& l : read(f).links) {
            if (l.apart || l.above || l.hands || l.seen || (l.below && types[i] != FileType::cmake) || l.target.find_first_of("$*?@") == std::string::npos || (l.below ? below(f, l.target) >= 0 : !target(f, l.target).empty())) continue;
            const int in = types[i] == FileType::cmake ? functionAt(f, l.line) : -1;
            std::set<std::string> ways = filled(f, l.target);
            // foreach(d a b) add_subdirectory(${d}) has a text with all of them
            if (in >= 0) for (auto& w : fromCallers(f, read(f).functions[static_cast<size_t>(in)], l.target)) ways.insert(w);
            for (auto& t : ways) for (auto& one : words(t)) {
                if (++tried > 20000) break;
                if (l.below) {
                    if (const int to = one == l.target || one.find('$') == 0 ? -1 : below(f, one); to >= 0 && to != f && isNew(to)) more.push_back({f, {&l, to}});
                    continue;
                }
                for (int to : one.find_first_of("*?") != std::string::npos ? matching(f, one) : one == l.target ? std::vector<int>{} : target(f, one)) if (had.insert(to).second) more.push_back({f, {&l, to}});
            }
        }
    }
    if (types.empty()) return false;
    // what a preset names
    for (auto* name : {"CMAKE_TOOLCHAIN_FILE", "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE", "CMAKE_USER_MAKE_RULES_OVERRIDE", "VCPKG_CHAINLOAD_TOOLCHAIN_FILE"})
        if (const auto it = given.find(name); it != given.end()) for (auto& v : it->second) if (const int by = find(v.file); by >= 0) {
            std::string t = v.text;
            if (const size_t e = t.find_last_of("})"); e != std::string::npos) t = t.substr(e + 1);
            if (const auto same = byName.find(lower(lastPart(t))); same != byName.end()) for (int to : same->second) if (types[static_cast<size_t>(to)] == FileType::cmake && endsWith("/" + path(to), "/" + straight(startsWith(t, "/") ? t.substr(1) : t))) handedFiles.insert(to);
        }
    for (auto& [f, link] : more) {
        const auto& [l, to] = link;
        entries[static_cast<size_t>(to)].push_back({f, l->line, l->condition});
        if (l->below) continue;
        brings[static_cast<size_t>(f)].emplace_back(l->late ? INT_MAX : l->line, to);
        includes[static_cast<size_t>(f)].push_back(to);
        users[static_cast<size_t>(to)].push_back(f);
    }
    if (more.empty()) return false;
    for (auto& s : seenCache) s.clear();
    for (auto& l : looked) l.clear();
    for (auto& r : returned) r.clear();
    broughtBy.assign(files.size(), {});
    usedAt.assign(files.size(), {});
    startedAt.assign(files.size(), {});
    handing.assign(files.size(), {});
    inConfigure.clear();
    isReached.clear();
    known.clear();
    meant.clear();
    notAll.clear();
    notAll.clear();
    return true;
}

// function(f out) set(${out} x PARENT_SCOPE) endfunction() and then f(TOOL)
void Project::giveBack() {
    struct Out {
        size_t argument;
        std::vector<Value> values;
        const Function* function;
    };
    std::map<std::string, std::vector<Out>> by;
    for (size_t i = 0; i < files.size(); ++i)
        for (auto& fn : files[i].read->functions) for (size_t p = 0; p < fn.params.size(); ++p) {
            auto* own = files[i].read->vars.find("${" + fn.params[p] + "}");
            if (!own) continue;
            Out o{p, {}, &fn};
            for (Value v : *own) {
                if (v.line < fn.line || v.line > fn.end) continue;
                v.file = files[i].path;
                v.scope = Value::Scope::file;
                // a variable of the function itself means nothing to the caller
                const auto names = files[i].read->vars.names(v.text);
                const bool whole = names.size() == 1 && v.text == "${" + names[0] + "}";
                const auto inner = whole ? inside(static_cast<int>(i), fn, names[0]) : std::vector<Value>{};
                if (inner.empty()) o.values.push_back(v);
                for (auto& x : inner) { v.text = x.text; v.line = x.line; o.values.push_back(v); }
            }
            if (!o.values.empty()) by[fn.name].push_back(std::move(o));
        }
    if (by.empty()) return;
    for (size_t i = 0; i < files.size(); ++i)
        for (auto& c : files[i].read->calls)
            if (auto it = by.find(c.name); it != by.end())
                for (auto& o : it->second) if (o.argument < c.args.size() && c.args[o.argument].find('$') == std::string::npos) {
                    auto& to = returned[i][c.args[o.argument]];
                    for (auto& v : o.values) {
                        to.push_back(v);
                        to.back().name = c.args[o.argument];
                        // set(${o} ${X} PARENT_SCOPE), and this call says what X is
                        if (v.text.find("${") != std::string::npos) for (auto& n : files[i].read->vars.names(v.text)) if (const auto by = Project::argument(*o.function, n, c)) replaceIn(to.back().text, "${" + n + "}", *by, 5000);
                    }
                }
}

std::set<std::string> Project::landings(int file, const Call& c) {
    std::set<std::string> out;
    const auto puts = putsFiles.find(c.name);
    if (puts == putsFiles.end()) return out;
    std::vector<std::string> args = c.args;
    for (auto& a : args) if (a.size() > 1 && a[0] == '"') a = a.substr(1, a.size() - 2);
    const size_t most = 40;
    for (auto& put : puts->second) {
        const Function& fn = *put.function;
        if (put.starts.empty()) {
            // set(t ${d}/hooks) in the function comes first
            put.starts = filled(put.file, put.to);
            put.starts.insert(put.to);
            for (auto& s : put.starts) for (size_t p = 0; (p = s.find("${", p)) != std::string::npos; p += 2) if (const size_t e = s.find('}', p); e != std::string::npos) put.names.insert(s.substr(p + 2, e - p - 2));
        }
        // what the names in the function stand for in this call. A call can have thousands of arguments, so only those that are asked for.
        std::map<std::string, std::vector<std::string>> by;
        const bool all = put.names.count("ARGV") > 0;
        for (size_t i = 0; i < args.size(); ++i) {
            if (i >= fn.params.size()) break;
            if (put.names.count(fn.params[i])) by[fn.params[i]] = {args[i]};
        }
        if (put.names.count("ARGN") && args.size() > fn.params.size()) by["ARGN"].assign(args.begin() + static_cast<long>(fn.params.size()), args.end());
        if (all && !args.empty()) by["ARGV"] = args;
        for (auto& n : put.names) if (n.size() > 4 && n.size() < 9 && startsWith(n, "ARGV") && n.find_first_not_of("0123456789", 4) == std::string::npos)
            if (const size_t i = std::stoul(n.substr(4)); i < args.size() && n == "ARGV" + std::to_string(i)) by[n] = {args[i]};
        const std::string prefix = fn.parses.empty() ? "" : fn.parses[0].prefix + "_";
        const bool parsed = !fn.parses.empty() && std::any_of(put.names.begin(), put.names.end(), [&](const std::string& n) { return startsWith(n, prefix); });
        if (Keywords k; parsed && keywords(put.file, fn, k)) {
            std::string key;
            bool single = false;
            for (size_t i = k.from; i < args.size(); ++i) {
                const bool one = k.one.count(args[i]) > 0;
                if (one || k.options.count(args[i]) || k.multi.count(args[i])) { key = k.options.count(args[i]) ? "" : args[i]; single = one; continue; }
                by[fn.parses[0].prefix + "_" + (key.empty() ? "UNPARSED_ARGUMENTS" : key)].push_back(args[i]);
                if (single) { key.clear(); single = false; }
            }
        }
        if (!by.empty()) for (auto& start : put.starts) {
            // from left to right, so that a name in a value means the one of the caller
            auto named = [&](size_t at, size_t& end) {
                end = start.find('}', at);
                return end == std::string::npos ? by.end() : by.find(start.substr(at + 2, end - at - 2));
            };
            size_t e = 0;
            bool any = false;
            for (size_t p = 0; !any && (p = start.find("${", p)) != std::string::npos; ++p) any = named(p, e) != by.end();
            if (!any) continue;
            std::vector<std::string> now{""};
            for (size_t i = 0; i < start.size();) {
                const auto it = start.compare(i, 2, "${") == 0 ? named(i, e) : by.end();
                if (it == by.end()) {
                    const size_t next = std::min(start.find("${", i + 1), start.size());
                    for (auto& t : now) t.append(start, i, next - i);
                    i = next;
                    continue;
                }
                std::vector<std::string> next;
                for (auto& t : now) for (auto& v : it->second) if (next.size() < most) next.push_back(t + v);
                now = std::move(next);
                i = e + 1;
            }
            for (auto& t : now) if (out.size() < most) for (auto& one : filled(file, t)) if (out.size() < most) out.insert(one);
        }
    }
    return out;
}

// A function that calls such a function with a part of its own arguments is one as well
void Project::passOn() {
    if (putsFiles.empty()) return;
    std::set<std::string> now;
    for (auto& [n, puts] : putsFiles) now.insert(n);
    std::vector<std::pair<int, const Call*>> inner;
    for (size_t i = 0; i < files.size(); ++i) for (auto& c : files[i].read->calls) if (c.function >= 0) inner.emplace_back(static_cast<int>(i), &c);
    for (int round = 0; round < 4 && !now.empty(); ++round) {
        std::set<std::string> next;
        for (auto& [f, call] : inner) {
            const Call& c = *call;
            if (!now.count(c.name)) continue;
            const Function& fn = read(f).functions[static_cast<size_t>(c.function)];
            if (fn.name == c.name) continue;
            for (auto& to : landings(f, c)) {
                auto& all = putsFiles[fn.name];
                if (to.find('$') == std::string::npos || all.size() >= 20 || std::any_of(all.begin(), all.end(), [&](const Put& p) { return p.to == to; })) continue;
                all.push_back({&fn, f, to});
                next.insert(fn.name);
            }
        }
        now = std::move(next);
    }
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
    t = straight(t);
    while (startsWith(t, "/") || startsWith(t, "../")) t = t.substr(t.find('/') + 1);
    if (t.empty() || t.find('*') != std::string::npos) return {};
    const bool cm = typeOf(from) == FileType::cmake;
    if (cm && lastPart(t).find('.') == std::string::npos) t += ".cmake";
    const std::string wanted = lower(t);
    // thousands of files can be called CMakeLists.txt, so its folder is looked up as well
    const size_t last = wanted.rfind('/'), two = last == std::string::npos || !last ? last : wanted.rfind('/', last - 1);
    const auto& index = last == std::string::npos ? byName : byTwo;
    auto it = index.find(last == std::string::npos ? wanted : wanted.substr(two == std::string::npos ? 0 : two + 1));
    if (it == index.end()) return {};
    std::vector<int> hits;
    for (int f : it->second) if (f != from && endsWith("/" + lower(files[static_cast<size_t>(f)].path), "/" + wanted)) hits.push_back(f);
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

// The CMakeLists.txt that add_subdirectory(${CMAKE_SOURCE_DIR}/docs) names, or -1
int Project::below(int from, const std::string& raw) const {
    std::string t = raw;
    std::replace(t.begin(), t.end(), '\\', '/');
    while (endsWith(t, "/")) t.pop_back();
    for (auto* here : {"${CMAKE_CURRENT_SOURCE_DIR}/", "${CMAKE_CURRENT_LIST_DIR}/"}) if (startsWith(t, here)) t = t.substr(t.find('/') + 1);
    if (const size_t v = t.rfind('}'); v != std::string::npos) {
        // a folder that is only a variable can be any
        if (t.size() < v + 3 || t[v + 1] != '/') return -1;
        // most are written from the top, so the one next to it
        const auto hits = target(from, t + "/CMakeLists.txt");
        const auto best = std::min_element(hits.begin(), hits.end(), [&](int a, int b) { return path(a).size() < path(b).size(); });
        return best == hits.end() ? -1 : *best;
    }
    std::string dir = folder(files[static_cast<size_t>(from)].path);
    t = straight(t);
    while (startsWith(t, "../") && !dir.empty()) { t = t.substr(3); dir = folder(dir); }
    const int to = find((dir.empty() ? "" : dir + "/") + t + "/CMakeLists.txt");
    if (to >= 0 || lower(lastPart(path(from))) == "cmakelists.txt" || t.empty() || t.find('$') != std::string::npos) return to;
    // a function in a .cmake file goes on from the folder that calls it
    const auto hits = target(from, t + "/CMakeLists.txt");
    const auto best = std::min_element(hits.begin(), hits.end(), [&](int a, int b) { return path(a).size() < path(b).size(); });
    return best == hits.end() ? -1 : *best;
}

void Project::connect() {
    // line: where in the file. What Directory.Build.targets says comes last, and what Directory.Build.props says first.
    auto link = [&](int user, int used, int line = 0) {
        brings[static_cast<size_t>(user)].emplace_back(line, used);
        includes[static_cast<size_t>(user)].push_back(used);
        users[static_cast<size_t>(used)].push_back(user);
    };
    for (size_t i = 0; i < files.size(); ++i) {
        const int f = static_cast<int>(i);
        auto nearest = [&](const std::string& wanted, bool self) {
            if (!byName.count(wanted)) return -1;
            std::string dir = folder(files[i].path);
            if (!self) { if (dir.empty()) return -1; dir = folder(dir); }
            for (;;) {
                if (auto it = byPlace.find(dir + "/" + wanted); it != byPlace.end()) for (int c : it->second) if (c != f) return c;
                if (dir.empty()) return -1;
                dir = folder(dir);
            }
        };
        for (auto& l : files[i].read->links) {
            if (l.apart || l.hands) {
                std::string t = l.target, dir = folder(files[i].path);
                std::replace(t.begin(), t.end(), '\\', '/');
                for (auto* here : {"$(msbuildthisfiledirectory)", "$(msbuildprojectdirectory)"}) if (startsWith(lower(t), here)) t = t.substr(t.find(')') + 1);
                t = straight(t);
                while (startsWith(t, "/")) t = t.substr(1);
                while (startsWith(t, "../") && !dir.empty()) { t = t.substr(3); dir = folder(dir); }
                if (l.hands) {
                    if (const int to = find((dir.empty() ? "" : dir + "/") + t); to >= 0) handsTo[static_cast<size_t>(to)].push_back(f);
                    else if (t.find_first_of("$@%*") != std::string::npos) handsAny.push_back(f);
                    continue;
                }
                if (const int to = find((dir.empty() ? "" : dir + "/") + t); to >= 0 && to != f) entries[static_cast<size_t>(to)].push_back({f, l.line, l.condition, l.targets});
                continue;
            }
            if (l.seen) {
                for (int t : target(f, l.target)) link(f, t, l.line);
                continue;
            }
            if (l.above) {
                const bool next = startsWith(l.target, "../");
                if (const int up = nearest(lower(lastPart(l.target)), !next); up >= 0) {
                    link(f, up, l.line);
                    entries[static_cast<size_t>(up)].push_back({f, l.line, l.condition});
                }
                continue;
            }
            if (l.below && types[i] == FileType::unreal) {
                // every plug-in in this folder
                std::string dir = folder(files[i].path), t = straight(l.target);
                while (startsWith(t, "../") && !dir.empty()) { t = t.substr(3); dir = folder(dir); }
                const std::string in = (dir.empty() ? "" : dir + "/") + (t.empty() || t == "." ? "" : t + "/");
                for (size_t k = 0; k < files.size(); ++k) if (endsWith(lower(files[k].path), ".uplugin") && startsWith(files[k].path, in)) entries[k].push_back({f, l.line, l.condition});
                continue;
            }
            if (l.below) {
                if (const int t = below(f, l.target); t >= 0) entries[static_cast<size_t>(t)].push_back({f, l.line, l.condition});
                continue;
            }
            for (int t : target(f, l.target)) {
                link(f, t, l.late ? INT_MAX : l.line);
                entries[static_cast<size_t>(t)].push_back({f, l.line, l.condition});
            }
        }
        const std::string name = lower(lastPart(files[i].path));
        const FileType type = types[i];
        // MSBuild reads a.csproj.user along with a.csproj
        if (endsWith(name, "proj.user")) if (const int of = find(files[i].path.substr(0, files[i].path.size() - 5)); of >= 0) {
            link(of, f, INT_MAX);
            entries[i].push_back({of, 1, ""});
        }
        if (type == FileType::cmake && name == "cmakelists.txt") {
            if (const int up = nearest("cmakelists.txt", false); up >= 0) users[i].push_back(up);
        } else if (type == FileType::msbuild && !endsWith(name, ".props") && !endsWith(name, ".targets") && !endsWith(name, ".user")) {
            for (auto* auto_ : {"directory.build.props", "directory.build.targets", "directory.packages.props", "directory.build.rsp", "msbuild.rsp"})
                if (const int up = nearest(auto_, true); up >= 0) link(f, up, endsWith(auto_, ".props") ? 0 : INT_MAX);
        }
        // a task of VS Code, the settings it asks for and the debugger that starts it
        if (endsWith(name, "tasks.json") || name == "launch.json" || endsWith(name, ".code-workspace")) for (auto* beside : {"settings.json", "launch.json"})
            if (const int to = find(folder(files[i].path) + (folder(files[i].path).empty() ? "" : "/") + beside); to >= 0 && to != f) link(f, to);
        // the variables of a workspace of IAR
        if (endsWith(name, ".ewp")) for (size_t k = 0; k < files.size(); ++k) if (endsWith(lower(files[k].path), ".custom_argvars")) link(f, static_cast<int>(k));
        // the file of a triplet runs when its name is the one that vcpkg is given
        const Vars& own = files[i].read->vars;
        std::function<void(const std::string&, int, int)> triplet = [&](const std::string& name, int line, int steps) {
            const auto in = own.names(name);
            const std::string how = in.empty() ? "" : (type == FileType::msbuild ? "$(" : "${") + in[0] + (type == FileType::msbuild ? ")" : "}");
            if (const size_t at = name.find(how); !how.empty() && steps && at != std::string::npos) {
                if (auto* all = own.find(in[0])) for (auto& v : *all) if (v.text.size() < 100) triplet(name.substr(0, at) + v.text + name.substr(at + how.size()), line, steps - 1);
                return;
            }
            if (name.empty() || name.find_first_of("$/ ") != std::string::npos) return;
            if (const auto it = byName.find(lower(name) + ".cmake"); it != byName.end()) for (int to : it->second)
                if (to != f && files[static_cast<size_t>(to)].path.find("triplet") != std::string::npos) entries[static_cast<size_t>(to)].push_back({f, line, ""});
        };
        for (auto& v : files[i].read->cache) if (startsWith(v.name, "VCPKG_") && endsWith(v.name, "_TRIPLET")) triplet(v.text, v.line, 0);
        if (type != FileType::xcode && type != FileType::vcpkg) for (auto* name : {"VCPKG_TARGET_TRIPLET", "VCPKG_HOST_TRIPLET", "VCPKG_DEFAULT_TRIPLET", "ENV{VCPKG_DEFAULT_TRIPLET}", "ENV{VCPKG_DEFAULT_HOST_TRIPLET}", "VcpkgTriplet", "VcpkgHostTriplet"})
            if (auto* all = files[i].read->vars.find(name)) for (auto& v : *all) triplet(tidy(v.text), v.line, 3);
    }
}

// Everything these lead to, over any number of steps. A file that only leads to itself in a circle is in it as well.
void Project::spread(const std::vector<std::vector<int>>& to, std::vector<bool>& found, std::vector<int> todo) const {
    while (!todo.empty()) {
        const int f = todo.back();
        todo.pop_back();
        for (int n : to[static_cast<size_t>(f)]) if (!found[static_cast<size_t>(n)]) {
            found[static_cast<size_t>(n)] = true;
            todo.push_back(n);
        }
    }
}

// Whoever includes this file, whoever includes those, and all that they include
const std::vector<bool>& Project::seen(int file) {
    auto& c = seenCache[static_cast<size_t>(file)];
    if (c.empty()) {
        c.resize(files.size());
        std::vector<bool> up(files.size());
        spread(users, up, {file});
        up[static_cast<size_t>(file)] = false;
        std::vector<int> all{file};
        for (size_t i = 0; i < up.size(); ++i) if (up[i]) { all.push_back(static_cast<int>(i)); c[i] = true; }
        spread(includes, c, all);
        c[static_cast<size_t>(file)] = false;
    }
    return c;
}

std::vector<bool> Project::seeing(const std::set<int>& these) const {
    auto asks = [&](size_t i) {
        const auto& all = files[i].read->vars.all();
        return types[i] == FileType::cmake && std::any_of(all.begin(), all.end(), [](auto& x) { return std::any_of(x.second.begin(), x.second.end(), [](const Value& v) { return startsWith(v.text, "${DIRECTORY/"); }); });
    };
    // the same from the other end, which is one search and not one for each file
    std::vector<bool> out(files.size());
    std::vector<int> todo;
    for (int f : these) if (f >= 0) { out[static_cast<size_t>(f)] = true; todo.push_back(f); }
    // what is set for the folder above can be seen there, and by whoever sees that one
    for (size_t i = 0; i < todo.size(); ++i) {
        const auto& all = read(todo[i]).vars.all();
        const bool asked = std::any_of(askedAbove.begin(), askedAbove.end(), [&](auto& n) { return all.count(n) > 0; });
        if (typeOf(todo[i]) != FileType::cmake || (!asked && std::none_of(all.begin(), all.end(), [](auto& x) { return std::any_of(x.second.begin(), x.second.end(), [](const Value& v) { return v.up; }); }))) continue;
        // any folder can ask for it
        if (asked) for (size_t k = 0; k < files.size(); ++k) if (!out[k] && asks(k)) { out[k] = true; todo.push_back(static_cast<int>(k)); }
        for (auto& e : entries[static_cast<size_t>(todo[i])]) if (!out[static_cast<size_t>(e.from)]) { out[static_cast<size_t>(e.from)] = true; todo.push_back(e.from); }
    }
    std::vector<std::vector<int>> back(files.size());
    for (size_t i = 0; i < files.size(); ++i) for (int f : includes[i]) back[static_cast<size_t>(f)].push_back(static_cast<int>(i));
    spread(back, out, todo);
    todo.clear();
    for (size_t i = 0; i < files.size(); ++i) {
        if (out[i]) todo.push_back(static_cast<int>(i));
        back[i].clear();
    }
    for (size_t i = 0; i < files.size(); ++i) for (int f : users[i]) back[static_cast<size_t>(f)].push_back(static_cast<int>(i));
    spread(back, out, todo);
    // and what that folder makes of something that is set further down
    if (!askedAbove.empty()) for (size_t i = 0; i < files.size(); ++i) if (asks(i)) out[i] = true;
    return out;
}

const std::unordered_map<int, int>& Project::brought(int file) {
    auto& c = broughtBy[static_cast<size_t>(file)];
    if (c) return *c;
    c.emplace();
    auto all = brings[static_cast<size_t>(file)];
    // a macro of a file that comes in early can bring in another one at any time
    if (types[static_cast<size_t>(file)] == FileType::cmake) {
        std::set<int> reached{file};
        for (std::vector<int> todo{file}; !todo.empty();) {
            const int f = todo.back();
            todo.pop_back();
            for (auto& [line, next] : brings[static_cast<size_t>(f)]) {
                if (line == INT_MAX && f != file) all.emplace_back(line, next);
                if (reached.insert(next).second) todo.push_back(next);
            }
        }
    }
    std::sort(all.rbegin(), all.rend());
    for (auto& [line, first] : all) {
        std::vector<int> todo{first};
        while (!todo.empty()) {
            const int f = todo.back();
            todo.pop_back();
            if (f != file && c->emplace(f, line).second) for (int n : includes[static_cast<size_t>(f)]) todo.push_back(n);
        }
    }
    return *c;
}

bool Project::mentions(int file, const std::set<std::string>& words) const {
    auto has = [&](const std::string& t) {
        for (size_t at = 0; at < t.size();) {
            const size_t e = std::min(t.find_first_of(" \t\n;\"'<>(){},:/\\$=", at), t.size());
            if (e > at && words.count(lower(std::string_view(t).substr(at, e - at)))) return true;
            at = e + 1;
        }
        return false;
    };
    const Extracted& e = read(file);
    for (auto& c : e.commands) if (has(c.text) || has(c.decides)) return true;
    for (auto& c : e.calls) for (auto& a : c.args) if (has(a)) return true;
    for (auto& [n, vs] : e.vars.all()) for (auto& v : vs) if (has(v.text)) return true;
    return false;
}

std::string Project::top(int file) const {
    std::string up = folder(path(file)), best = up;
    for (;;) {
        if (find((up.empty() ? "" : up + "/") + "CMakeLists.txt") >= 0) best = up;
        if (up.empty()) return best;
        up = folder(up);
    }
}

// What belongs to a target, to a script that is written or to the whole project. Every file sees it, wherever it is set.
static bool shared(const std::string& key) {
    if (startsWith(key, "PROPERTY/")) return key.find('/', 9) != std::string::npos;
    return startsWith(key, "SOURCES/") || startsWith(key, "LIBRARY/") || startsWith(key, "WRITTEN/") || startsWith(key, "GLOBAL/");
}

bool Project::configured(int file) {
    if (inConfigure.empty()) {
        inConfigure.resize(files.size());
        std::vector<int> todo;
        for (size_t i = 0; i < files.size(); ++i) if (types[i] == FileType::cmake && lower(lastPart(files[i].path)) == "cmakelists.txt") { inConfigure[i] = true; todo.push_back(static_cast<int>(i)); }
        spread(includes, inConfigure, std::move(todo));
    }
    return file >= 0 && inConfigure[static_cast<size_t>(file)];
}

// The function around this line. They are kept in the order of the file, and there is none inside of another.
int Project::functionAt(int file, int line) const {
    const auto& all = read(file).functions;
    const auto it = std::upper_bound(all.begin(), all.end(), line, [](int l, const Function& f) { return l < f.line; });
    if (it == all.begin() || line > std::prev(it)->end) return -1;
    return static_cast<int>(std::prev(it) - all.begin());
}

void Project::countNames() {
    if (countedNames) return;
    countedNames = true;
    for (auto& f : files) for (auto& fn : f.read->functions) calledBy[fn.name];
    for (size_t i = 0; i < files.size(); ++i) for (auto& c : files[i].read->calls) if (auto it = calledBy.find(c.name); it != calledBy.end()) it->second.emplace_back(static_cast<int>(i), &c);
}

const Project::Sites& Project::sites(int file) {
    auto& memo = startedAt[static_cast<size_t>(file)];
    if (memo) return *memo;
    memo.emplace();
    countNames();
    std::set<std::pair<int, int>> done;
    std::vector<Site> todo;
    auto into = [&](int f) { for (auto& e : entries[static_cast<size_t>(f)]) if (types[static_cast<size_t>(e.from)] == FileType::cmake) todo.push_back({e.from, functionAt(e.from, e.line), e.line}); };
    auto calls = [&](const std::string& name, int but) { if (const auto it = calledBy.find(name); it != calledBy.end()) for (auto& [f, c] : it->second) if (f != but) todo.push_back({f, c->function, c->line}); };
    into(file);
    // what this file says itself is known anyway
    for (auto& fn : read(file).functions) calls(fn.name, file);
    for (size_t i = 0; i < todo.size() && done.size() < 2000; ++i) {
        const Site s = todo[i];
        memo->in[s.file].push_back(s);
        if (!done.insert({s.file, s.function}).second) continue;
        if (s.function < 0) { into(s.file); continue; }
        const Function& fn = read(s.file).functions[static_cast<size_t>(s.function)];
        for (auto& p : fn.params) memo->given[p].push_back(s);
        calls(fn.name, -1);
    }
    return *memo;
}

std::optional<std::string> Project::argument(const Function& fn, const std::string& name, const Call& c) {
    std::string v;
    if (const auto at = std::find(fn.params.begin(), fn.params.end(), name); at != fn.params.end()) {
        const auto i = static_cast<size_t>(at - fn.params.begin());
        if (i >= c.args.size()) return {};
        v = c.args[i];
    } else if (name == "ARGN" || name == "ARGV") {
        for (size_t i = name == "ARGN" ? fn.params.size() : 0; i < c.args.size() && v.size() < 2000; ++i) v += (v.empty() ? "" : " ") + c.args[i];
    } else if (startsWith(name, "ARGV") && name.size() > 4 && name.size() < 7 && name.find_first_not_of("0123456789", 4) == std::string::npos) {
        const size_t i = std::stoul(name.substr(4));
        if (i >= c.args.size()) return {};
        v = c.args[i];
    } else for (auto& p : fn.parses) if (startsWith(name, p.prefix + "_")) {
        const std::string key = name.substr(p.prefix.size() + 1);
        auto listed = [](std::string list, const std::string& word) {
            std::replace(list.begin(), list.end(), ';', ' ');
            const auto all = words(list);
            return std::find(all.begin(), all.end(), word) != all.end();
        };
        const bool rest = key == "UNPARSED_ARGUMENTS", open = (p.options + p.one + p.multi).find('$') != std::string::npos;
        if (listed(p.options, key)) { if (std::find(c.args.begin(), c.args.end(), key) != c.args.end()) return "TRUE"; continue; }
        // the last one counts, and a list takes what stands behind each of them
        std::string now;
        size_t left = rest ? SIZE_MAX : 0;
        for (size_t i = std::min(p.from, c.args.size()); i < c.args.size() && v.size() < 2000; ++i) {
            const std::string& a = c.args[i];
            // a word that looks like one of these, when nobody can tell which there are
            const bool one = listed(p.one, a), many = listed(p.multi, a), shaped = open && a.size() > 2 && a.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") == std::string::npos;
            if (one || many || shaped || listed(p.options, a) || a == key) {
                now = a;
                const bool list = many || (!one && (shaped || a == key));
                if (rest) left = one || list ? 0 : SIZE_MAX;
                else { left = a != key ? 0 : list ? SIZE_MAX : 1; if (left == 1) v.clear(); }
                continue;
            }
            // what follows the one value of a keyword belongs to none
            if (rest && !left) { if (listed(p.one, now)) left = SIZE_MAX; continue; }
            if (!left) continue;
            v += (v.empty() ? "" : " ") + a;
            if (left != SIZE_MAX) --left;
        }
    }
    if (v.empty()) return {};
    return v;
}

void Project::fromCalls(int file, std::vector<Value>& values) {
    countNames();
    std::vector<Value> more;
    std::set<std::tuple<std::string, int, std::string>> had;
    // "arg" and the like, which many functions have for themselves, say nothing about each other
    std::map<std::string, std::set<int>> places;
    for (auto& v : values) if (v.late && v.scope == Value::Scope::local) if (const int f = find(v.file); f >= 0) places[v.file].insert(functionAt(f, v.line));
    for (auto& v : values) {
        if (v.scope == Value::Scope::local && places[v.file].size() > 1) continue;
        if (!v.late || v.text.find("${") == std::string::npos || v.text.size() > 2000) continue;
        const int f = find(v.file);
        const int at = f < 0 ? -1 : functionAt(f, v.line);
        if (at < 0) continue;
        const Function& fn = read(f).functions[static_cast<size_t>(at)];
        // what a function with a command in it is given is judged where it is called
        if (v.scope == Value::Scope::local && std::any_of(read(f).commands.begin(), read(f).commands.end(), [&](const Command& c) { return c.function == at; })) continue;
        // a function can hand on what it is given itself
        struct Step {
            std::string text;
            const Function* fn;
            int deep;
        };
        std::vector<Step> todo{{v.text, &fn, 0}};
        for (size_t i = 0; i < todo.size(); ++i) {
            const Step s = todo[i];
            const auto it = calledBy.find(s.fn->name);
            if (it == calledBy.end()) continue;
            const auto names = read(f).vars.names(s.text);
            for (auto& [from, c] : it->second) {
                std::string text = s.text;
                bool any = false;
                for (auto& n : names) if (const auto by = argument(*s.fn, n, *c)) any = replaceIn(text, "${" + n + "}", *by, 5000) || any;
                if (!any || text == s.text || !had.emplace(path(from), c->line, text).second) continue;
                if (more.size() >= mostNames) { over.insert(f); break; }
                more.push_back(v);
                more.back().text = text;
                more.back().file = path(from);
                more.back().line = c->line;
                more.back().of = f == file ? at : -1;
                if (c->function >= 0 && s.deep < 8 && text.find("${") != std::string::npos) todo.push_back({text, &read(from).functions[static_cast<size_t>(c->function)], s.deep + 1});
            }
        }
    }
    values.insert(values.end(), more.begin(), more.end());
}

// Where each variable is used. In a function that is where the function is called, and at any time when another file can call it.
const Project::Uses& Project::uses(int file) {
    auto& memo = usedAt[static_cast<size_t>(file)];
    if (memo) return *memo;
    memo.emplace();
    Uses& u = *memo;
    const Extracted& e = read(file);
    const bool cm = typeOf(file) == FileType::cmake;
    using Span = std::pair<int, int>;
    constexpr Span always{INT_MIN, INT_MAX}, never{INT_MAX, INT_MIN};
    if (cm) countNames();
    // the time in which each function runs, from its first call to its last
    std::vector<Span> when(e.functions.size(), never);
    std::vector<std::vector<size_t>> starts(e.functions.size());  // the functions of this file that it calls
    std::vector<size_t> todo;
    if (cm) for (size_t i = 0; i < e.functions.size(); ++i) {
        const auto it = calledBy.find(e.functions[i].name);
        // it can have the name of a command, or be called through a variable
        if (it == calledBy.end() || it->second.empty()) when[i] = always;
        else for (auto& [f, c] : it->second) {
            if (f != file) when[i] = always;
            else if (c->function < 0) when[i] = {std::min(when[i].first, c->line), std::max(when[i].second, c->line)};
            else if (static_cast<size_t>(c->function) < starts.size()) starts[static_cast<size_t>(c->function)].push_back(i);
        }
        todo.push_back(i);
    }
    // they only get longer. After many turns the rest counts as always.
    for (size_t turns = 0; !todo.empty(); ++turns) {
        const size_t at = todo.back();
        todo.pop_back();
        for (size_t n : starts[at]) {
            const Span now = turns > 8 * when.size() + 1000 ? always : Span{std::min(when[n].first, when[at].first), std::max(when[n].second, when[at].second)};
            if (now != when[n]) { when[n] = now; todo.push_back(n); }
        }
    }

    auto note = [&](const std::string& text, int line, int function) {
        if (text.find_first_of("$@%") == std::string::npos) return;
        Span at{line, line};
        if (function >= 0 && static_cast<size_t>(function) < when.size()) at = when[static_cast<size_t>(function)];
        if (at.first > at.second) at = always;
        auto add = [&](Span& to) { to = {std::min(to.first, at.first), std::max(to.second, at.second)}; };
        for (auto& n : e.vars.names(text)) add(u.at.try_emplace(e.vars.key(n), never).first->second);
        if (e.vars.nested(text)) add(u.nested);
    };
    auto functionAt = [&](int line) { return cm ? this->functionAt(file, line) : -1; };
    for (auto& c : e.commands) {
        // what a target runs comes after all that stands outside of the targets
        const int line = !cm && !c.within.empty() ? INT_MAX : c.line;
        for (auto* t : {&c.text, &c.folder, &c.decides, &c.matters, &c.from}) note(*t, line, c.function);
    }
    for (auto& [n, vs] : e.vars.all()) for (auto& v : vs) note(v.text, !cm && v.late ? INT_MAX : v.line, functionAt(v.line));
    for (auto& l : e.links) note(l.target, l.line, functionAt(l.line));
    for (auto& c : e.calls) for (auto& a : c.args) note(a, c.line, c.function);
    for (auto& o : e.open) for (auto& a : o.args) note(a.text, o.line, o.function);
    return u;
}

const std::vector<int>& Project::handers(int file) {
    auto& memo = handing[static_cast<size_t>(file)];
    if (memo) return *memo;
    std::vector<bool> up(files.size());
    spread(users, up, {file});
    up[static_cast<size_t>(file)] = true;
    std::set<int> from(handsAny.begin(), handsAny.end());
    for (size_t i = 0; i < files.size(); ++i) if (up[i]) from.insert(handsTo[i].begin(), handsTo[i].end());
    memo.emplace(from.begin(), from.end());
    return *memo;
}

// A variable, and not something like "target x" or "SOURCES/x" that is kept as one
static bool plainName(const std::string& n) { return n.find_first_of(" /") == std::string::npos; }

const std::vector<Value>& Project::lookup(int file, const std::string& key) {
    auto& memo = looked[static_cast<size_t>(file)];
    if (auto it = memo.find(key); it != memo.end()) return it->second;
    const Extracted& e = read(file);
    const FileType type = typeOf(file);
    std::vector<Value> out;
    if (type == FileType::cmake && startsWith(key, "DIRECTORY/")) {
        const size_t last = key.rfind('/');
        const std::string in = key.substr(0, last + 1), dir = key.substr(10, last - 10);
        for (int f : target(file, "/" + dir + "/CMakeLists.txt")) for (Value v : std::vector<Value>(lookup(f, key.substr(last + 1)))) {
            // what stands in it means the variables of that folder
            for (auto& n : read(f).vars.names(v.text)) if (n.find_first_of("/{") == std::string::npos) replaceIn(v.text, "${" + n + "}", "${" + in + n + "}", 5000);
            out.push_back(std::move(v));
        }
        return memo.emplace(key, std::move(out)).first->second;
    }
    bool outside = true;
    int first = INT_MAX;  // the line from which on the file has a value of its own, whatever others say
    if (auto* own = e.vars.find(key)) {
        out = *own;
        for (auto& v : out) v.file = path(file);
        if ((type == FileType::cmake || type == FileType::msbuild) && plainName(key)) {
            const Uses& u = uses(file);
            std::pair<int, int> at = u.nested;
            if (const auto it = u.at.find(key); it != u.at.end()) at = {std::min(at.first, it->second.first), std::max(at.second, it->second.second)};
            // a use in front of it, or behind the loop around it, gets what others say
            for (auto& v : out) if (v.settled && v.line <= at.first && v.until >= at.second) first = std::min(first, v.line);
            // so does one behind unset()
            int gone = 0;
            for (auto& v : out) if (v.text == "(unset)" && v.line < at.second) gone = std::max(gone, v.line);
            if (gone && std::none_of(out.begin(), out.end(), [&](const Value& v) { return v.settled && v.text != "(unset)" && v.line > gone; })) first = INT_MAX;
        } else for (auto& v : out) if (v.settled) first = std::min(first, v.line);
        // set(FLAGS ${FLAGS} more) still depends on what was there, and so does one that is only set behind a condition
        const bool open = (type == FileType::cmake || type == FileType::msbuild) && plainName(key) && first == INT_MAX;
        outside = open || usesItself(e.vars, key, *own) || std::all_of(own->begin(), own->end(), [](const Value& v) { return v.text == "(unset)"; });
    }
    if (auto it = returned[static_cast<size_t>(file)].find(key); it != returned[static_cast<size_t>(file)].end()) {
        outside = outside && !out.empty();
        out.insert(out.end(), it->second.begin(), it->second.end());
    }
    auto take = [&](int f, bool up, bool late = false) {
        for (Value v : *read(f).vars.find(key)) {
            if (late && !v.late) continue;
            if (v.scope == Value::Scope::local || v.up != up) continue;
            v.file = path(f);
            out.push_back(std::move(v));
        }
    };
    auto& same = sets[type];
    const auto setting = same.find(key);
    if (outside && setting != same.end()) {
        const auto& visible = seen(file);
        for (int f : setting->second) if (visible[static_cast<size_t>(f)]) take(f, false);
    } else if (first != INT_MAX && setting != same.end() && setting->second.size() > 1) {
        // include() behind the line that sets it, which can set it again. On the same line nobody knows.
        const auto& after = brought(file);
        const auto& visible = seen(file);
        for (int f : setting->second) {
            if (const auto it = after.find(f); it != after.end() && it->second >= first) take(f, false);
            // a macro or a target of any file that is there
            else if (f != file && visible[static_cast<size_t>(f)]) take(f, false, true);
        }
    }
    // a toolchain that a preset names, when nothing else says it
    if (type == FileType::cmake && out.empty() && plainName(key) && setting != same.end()) for (int f : handedFiles) if (f != file && read(f).vars.find(key)) take(f, false);
    // set() in a function or a loop that calls a function of this file, or brings this file in
    if (type == FileType::cmake && outside && plainName(key) && !startsWith(key, "ARG")) {
        const auto& own = e.functions;
        if (std::none_of(own.begin(), own.end(), [&](const Function& fn) { return std::find(fn.params.begin(), fn.params.end(), key) != fn.params.end(); })) {
            const Sites& all = sites(file);
            if (setting != same.end()) for (int f : setting->second) if (const auto in = all.in.find(f); f != file && in != all.in.end()) for (Value v : *read(f).vars.find(key)) {
                if (v.scope != Value::Scope::local) continue;
                const int at = functionAt(f, v.line);
                if (std::none_of(in->second.begin(), in->second.end(), [&](const Site& s) { return s.function == at && v.line <= s.line; })) continue;
                v.file = path(f);
                out.push_back(std::move(v));
            }
            if (const auto it = all.given.find(key); it != all.given.end()) for (auto& s : it->second) {
                const Function& fn = read(s.file).functions[static_cast<size_t>(s.function)];
                for (auto& [f, c] : calledBy[fn.name]) if (const auto by = argument(fn, key, *c)) out.push_back({*by, c->line, key, path(f)});
            }
        }
    }
    if (type == FileType::cmake) fromCalls(file, out);
    // <MSBuild Properties="X=y">, which nothing in that project changes
    if (type == FileType::msbuild) if (const auto it = same.find("handed/" + key); it != same.end()) for (int f : handers(file)) if (const auto* all = read(f).vars.find("handed/" + key)) for (Value v : *all) {
        v.file = path(f);
        v.name = v.name.substr(7);
        out.push_back(std::move(v));
    }
    if (type == FileType::cmake) if (const auto up = raised.find(key); up != raised.end()) {
        // set(X y PARENT_SCOPE) in a folder below one that counts here
        std::set<int> done;
        for (bool more = true; more;) {
            more = false;
            for (int f : up->second) if (f != file && !done.count(f)) for (auto& by : entries[static_cast<size_t>(f)]) {
                if (by.from == file ? !outside && by.line < first : !(done.count(by.from) || (outside && seen(file)[static_cast<size_t>(by.from)]))) continue;
                take(f, true);
                done.insert(f);
                more = true;
                break;
            }
        }
    }
    if (type == FileType::cmake && (out.empty() || (outside && plainName(key)) || shared(key))) if (auto it = cache.find(key); it != cache.end()) {
        std::set<std::string> had;
        for (auto& v : out) had.insert(v.file);
        // a toolchain that nothing here includes is one of many, and says nothing about the others
        const bool any = out.empty();
        const std::string mine = shared(key) ? top(file) : "";
        for (auto& v : it->second) if (!had.count(v.file) && (any || (shared(key) ? top(find(v.file)) == mine : configured(find(v.file))))) out.push_back(v);
    }
    // ${config:my.tool} in a task of VS Code, ${cmake.X} in one of Visual Studio
    if (typeOf(file) == FileType::tasks) if (auto it = given.find(startsWith(key, "cmake.") ? key.substr(6) : key); it != given.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    // a preset sets the cache, so it does not win over a plain set()
    if (type == FileType::cmake && ((outside && plainName(key)) || std::all_of(out.begin(), out.end(), [](const Value& v) { return v.scope == Value::Scope::cache; })))
        if (auto it = given.find(key); it != given.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    return memo[key] = std::move(out);
}

// The variables a text names, and for ${tool_${arch}} the ones it can mean
std::vector<std::string> Project::namesIn(int file, const std::string& text) {
    const Vars& v = read(file).vars;
    std::vector<std::string> out = v.names(text);
    // $(TOOL_$(CONFIGURATION)) can be any setting that starts with TOOL_
    if (typeOf(file) == FileType::xcode) for (size_t p = 0; (p = text.find('$', p)) != std::string::npos; ++p) {
        if (p + 1 >= text.size() || (text[p + 1] != '(' && text[p + 1] != '{')) continue;
        const size_t e = text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_", p + 2);
        if (e == std::string::npos || e < p + 4 || text[e] != '$') continue;
        const std::string head = text.substr(p + 2, e - p - 2);
        for (auto& [n, f] : sets[FileType::xcode]) if (startsWith(n, head)) out.push_back(n);
    }
    if (!v.nested(text)) return out;
    for (size_t p = 0; (p = text.find("${", p)) != std::string::npos; ++p) {
        size_t e = p + 2;
        int depth = 1;
        for (; e < text.size() && depth; ++e) depth += text[e] == '{' ? 1 : text[e] == '}' ? -1 : 0;
        const std::string name = text.substr(p + 2, e - p - 3);
        if (depth || name.find("${") == std::string::npos || v.nested(name)) continue;
        const auto [it, fresh] = meant.try_emplace(std::to_string(file) + (deep ? "\x1e" + std::to_string(deep) : "") + '\x1f' + name);
        // filled() can come back here and make the table larger, but what is in it stays where it is
        auto& all = it->second;
        if (fresh) for (auto& t : filled(file, name)) if (t.find_first_of("$ ") == std::string::npos) all.push_back(t);
        out.insert(out.end(), all.begin(), all.end());
    }
    return out;
}

Values Project::behind(int file, const std::string& text, bool program, int in, int line) {
    Values out;
    const Vars& v = read(file).vars;
    const Function* fn = in < 0 || typeOf(file) != FileType::cmake || static_cast<size_t>(in) >= read(file).functions.size() ? nullptr : &read(file).functions[static_cast<size_t>(in)];
    // with a mark in front when it is a parameter of that function
    auto mark = [&](std::string n, bool inside) { return inside && fn && std::find(fn->params.begin(), fn->params.end(), n) != fn->params.end() ? '\x1f' + n : n; };
    std::vector<std::string> todo;
    for (auto& n : namesIn(file, text)) todo.push_back(mark(n, true));
    std::set<std::string> done;
    std::vector<bool> called;  // the functions of this file that it leads to
    while (!todo.empty()) {
        if (done.size() >= mostNames) { over.insert(file); break; }
        const std::string named = todo.back(), k = v.key(named.substr(named[0] == '\x1f'));
        todo.pop_back();
        if (!done.insert(named).second) continue;
        auto within = [&](const Value& x) { return fn && x.line >= fn->line && x.line <= fn->end && x.file == path(file); };
        std::vector<Value> found = lookup(file, k);
        if (named[0] == '\x1f') found.erase(std::remove_if(found.begin(), found.end(), [&](const Value& x) { return !within(x); }), found.end());
        // one that this function sets itself has nothing to do with what others in the file set for themselves, unless it calls them
        if (fn && std::any_of(found.begin(), found.end(), [&](const Value& x) { return x.first && x.of < 0 && x.line < line && within(x); })) {
            if (called.empty()) {
                called.assign(read(file).functions.size(), false);
                called[static_cast<size_t>(in)] = true;
                for (bool more = true; more;) {
                    more = false;
                    for (auto& c : read(file).calls) if (c.function >= 0 && called[static_cast<size_t>(c.function)]) for (size_t i = 0; i < called.size(); ++i) if (!called[i] && read(file).functions[i].name == c.name) called[i] = more = true;
                }
            }
            found.erase(std::remove_if(found.begin(), found.end(), [&](const Value& x) {
                const int of = x.of >= 0 ? x.of : x.file == path(file) ? functionAt(file, x.line) : -1;
                return of >= 0 && static_cast<size_t>(of) < called.size() && !called[static_cast<size_t>(of)];
            }), found.end());
        }
        if (found.empty()) continue;
        for (auto& x : found)
            for (auto& n : namesIn(file, program && !startsWith(x.text, "find_") && x.text.find(" with ") == std::string::npos ? programs(x.text) : x.text)) todo.push_back(mark(n, within(x)));
        auto& all = out[k];
        if (all.empty()) all = std::move(found);
        else for (auto& x : found) if (std::none_of(all.begin(), all.end(), [&](const Value& y) { return y.line == x.line && y.file == x.file && y.text == x.text; })) all.push_back(x);
    }
    return out;
}

// What is behind a command without a variable: the file of an imported program, the sources of one the build makes,
// and the text of a script that the build writes
void Project::behindNames(int file, Command& c) {
    const FileType type = typeOf(file);
    if ((type != FileType::cmake && type != FileType::msbuild) || c.need == Command::Need::outside || c.cls == Command::Class::download) return;
    std::vector<std::string> names;
    if (type == FileType::cmake) for (std::string w : words(c.decides)) {
        if (startsWith(w, "$<TARGET_FILE:") && endsWith(w, ">")) w = w.substr(14, w.size() - 15);
        std::replace(w.begin(), w.end(), ':', '.');
        if (w.find_first_of("$ ") == std::string::npos) for (auto& n : {"PROPERTY/" + w + "/IMPORTED_LOCATION", "SOURCES/" + w}) names.push_back(n);
    }
    std::vector<std::string> all = words(c.text);
    for (auto& [n, vs] : c.values) for (auto& v : vs) if (v.text.size() < 2000) for (auto& w : words(v.text)) all.push_back(w);
    for (auto& w : all) if (const std::string l = lower(w.substr(w.find_last_of("/\\})") + 1)); scriptName(l)) names.push_back("WRITTEN/" + l);
    for (auto& n : names) {
        const auto& found = lookup(file, read(file).vars.key(n));
        if (found.empty()) continue;
        if (type == FileType::msbuild) for (auto& v : found) for (auto& [m, vs] : behind(file, v.text)) c.values.emplace(m, vs);
        else if (!startsWith(n, "SOURCES/")) for (auto& [m, vs] : behind(file, "${" + n + "}")) c.values.emplace(m, vs);
        c.values.emplace(n, found);
    }
}

std::set<std::string> Project::libraryFiles(int file, const Command& c) {
    std::set<std::string> out, done;
    std::vector<std::string> todo;
    // b, p::b, $<BUILD_INTERFACE:b> and $<$<CONFIG:Debug>:b>
    auto target = [](std::string w) {
        if (startsWith(w, "$<") && endsWith(w, ">")) {
            const size_t condition = w.rfind(">:"), colon = condition == std::string::npos ? w.find(':') : condition + 1;
            if (colon == std::string::npos) return std::string();
            w = w.substr(colon + 1, w.find('>', colon) - colon - 1);
        }
        if (w.find_first_of("$/ ") != std::string::npos) return std::string();
        std::replace(w.begin(), w.end(), ':', '.');
        return w;
    };
    for (auto& [n, vs] : c.values) if (startsWith(n, "SOURCES/")) {
        todo.push_back(n.substr(8));
        for (auto& v : vs) for (auto& w : words(v.text)) if (startsWith(w, "$<TARGET_OBJECTS:")) todo.push_back(target(w));
        // link_libraries() is for all of them
        for (auto& [m, all] : behind(file, "${LINKS/.}")) for (auto& v : all) for (auto& w : words(v.text)) todo.push_back(target(w));
    }
    while (!todo.empty()) {
        const std::string name = todo.back();
        todo.pop_back();
        if (name.empty() || !done.insert(name).second) continue;
        for (auto& [n, vs] : behind(file, "${LINKS/" + name + "} ${PROPERTY/" + name + "/LINK_LIBRARIES} ${PROPERTY/" + name + "/INTERFACE_LINK_LIBRARIES}")) for (auto& v : vs) for (auto& w : words(v.text)) todo.push_back(target(w));
        std::vector<Value> sources;
        for (auto& [n, vs] : behind(file, "${LIBRARY/" + name + "} ${PROPERTY/" + name + "/SOURCES}")) for (auto& v : vs) {
            sources.push_back(v);
            // a list of files is a variable of the folder that has the library
            if (const int in = find(v.file); in >= 0 && in != file) for (auto& [m, more] : behind(in, v.text)) sources.insert(sources.end(), more.begin(), more.end());
        }
        for (auto& v : sources) for (auto w : words(v.text)) {
            if (startsWith(w, "$<TARGET_OBJECTS:")) todo.push_back(target(w));
            for (auto* here : {"${CMAKE_CURRENT_SOURCE_DIR}/", "${CMAKE_CURRENT_LIST_DIR}/", "./"}) if (startsWith(w, here)) w = w.substr(w.find('/') + 1);
            std::string dir = folder(v.file);
            for (auto* top : {"${CMAKE_SOURCE_DIR}/", "${PROJECT_SOURCE_DIR}/"}) if (startsWith(w, top)) { w = w.substr(w.find('/') + 1); dir.clear(); }
            w = straight(w);
            while (startsWith(w, "../") && !dir.empty()) { w = w.substr(3); dir = folder(dir); }
            if (w.find('$') == std::string::npos) out.insert((dir.empty() ? "" : dir + "/") + w);
        }
    }
    return out;
}

// The variables of a condition the way behind() reads them. if(A AND B) writes them without ${}.
std::string Project::asked(int file, const std::string& condition) const {
    if (typeOf(file) != FileType::cmake) return condition;
    static const std::set<std::string> notVariables{"TARGET", "COMMAND", "POLICY", "TEST", "DEFINED"};
    std::string t = condition, out;
    for (char& c : t) if (c == '(' || c == ')' || c == ';') c = ' ';
    for (auto& w : words(t)) {
        const bool name = !w.empty() && std::all_of(w.begin(), w.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'; });
        if (name && !notVariables.count(w)) out += "${" + w + "} ";
        else if (w.find('$') != std::string::npos) out += w + " ";
    }
    return out;
}

std::vector<Gate> Project::gates(int file, const Command& c) const {
    std::vector<Gate> out;
    if (!c.condition.empty()) out.push_back({path(file), c.condition});
    std::vector<int> todo{file};
    std::set<int> done{file};
    for (size_t i = 0; i < todo.size(); ++i)
        for (auto& e : entries[static_cast<size_t>(todo[i])]) {
            if (!e.targets.empty()) continue;
            if (!e.condition.empty()) out.push_back({path(e.from), e.condition});
            if (done.insert(e.from).second) todo.push_back(e.from);
        }
    return out;
}

Values Project::behind(const std::vector<Gate>& gates) {
    Values out;
    for (auto& g : gates)
        if (const int f = find(g.file); f >= 0)
            for (auto& [n, vs] : behind(f, asked(f, g.condition))) out.emplace(n, vs);
    return out;
}

Values Project::callers(int file, const Command& c) {
    Values out;
    auto add = [&](const std::string& what) {
        for (Value v : lookup(file, read(file).vars.key(what))) {
            v.name = what;
            out[what].push_back(std::move(v));
        }
    };
    if (!c.target.empty()) add("target " + c.target);
    // <MSBuild Projects="b.proj" Targets="T"/> in another project
    if (!c.target.empty()) for (auto& e : entries[static_cast<size_t>(file)]) if ([&] {
        for (auto& t : e.targets.empty() ? std::set<std::string>{} : filled(e.from, e.targets)) if ((";" + lower(t) + ";").find(";" + lower(c.target) + ";") != std::string::npos) return true;
        return false;
    }())
        out["target " + c.target].push_back({"asked for by another project", e.line, "target " + c.target, path(e.from)});
    if (c.function >= 0) add("function " + read(file).functions[static_cast<size_t>(c.function)].name);
    // MSBuild takes these by their name
    if (!startsWith(lower(lastPart(path(file))), "directory."))
        for (auto& e : entries[static_cast<size_t>(file)]) if (e.targets.empty()) out["file"].push_back({e.condition.empty() ? "always" : e.condition, e.line, "file", path(e.from)});
    // include() in a file that was there, and that something only brings in now
    if (const auto& all = entries[static_cast<size_t>(file)]; out.count("file") && reached(file)) out["reached"].push_back({"always, now that something brings in " + path(all[0].from), all[0].line, "reached", path(all[0].from)});
    return out;
}

bool Project::reached(int file) {
    if (isReached.empty()) {
        isReached.resize(files.size());
        std::vector<int> todo;
        for (size_t i = 0; i < files.size(); ++i) {
            const std::string p = lower(files[i].path), name = lastPart(p);
            const bool part = types[i] == FileType::cmake ? name != "cmakelists.txt" || top(static_cast<int>(i)) != folder(files[i].path) : types[i] == FileType::msbuild && (endsWith(p, ".props") || endsWith(p, ".targets")) && !startsWith(name, "directory.");
            if (!part || handedFiles.count(static_cast<int>(i))) { isReached[i] = true; todo.push_back(static_cast<int>(i)); }
        }
        std::vector<std::vector<int>> down(files.size());
        for (size_t i = 0; i < files.size(); ++i) for (auto& e : entries[i]) down[static_cast<size_t>(e.from)].push_back(static_cast<int>(i));
        spread(down, isReached, std::move(todo));
    }
    return isReached[static_cast<size_t>(file)];
}

// The variable that leaves it open, or nothing
std::string Project::unresolved(int file, const std::string& text, std::set<std::string>& done, const Function* fn) {
    const Vars& v = read(file).vars;
    const bool cm = typeOf(file) == FileType::cmake;
    // one for each variable that is looked into, since a chain of them can be longer than the stack
    struct Level {
        std::vector<std::string> names;
        size_t name = 0;                            // the next one
        const std::vector<Value>* values = nullptr;  // of the one before it
        size_t value = 0;
    };
    std::vector<Level> levels;
    std::string found;
    auto enter = [&](const std::string& t) {
        auto names = namesIn(file, t);
        if (v.nested(t) && names.size() == v.names(t).size()) found = t;
        else levels.push_back({std::move(names)});
    };
    enter(text);
    while (found.empty() && !levels.empty()) {
        Level& l = levels.back();
        if (l.values && l.value < l.values->size()) { enter((*l.values)[l.value++].text); continue; }
        l.values = nullptr;
        if (l.name >= l.names.size()) { levels.pop_back(); continue; }
        const std::string& n = l.names[l.name++];
        const std::string k = v.key(n);
        if (!done.insert(k).second) continue;
        const auto& vs = lookup(file, k);
        if (!vs.empty()) { l.values = &vs; l.value = 0; continue; }
        if (startsWith(k, "ENV{")) continue;
        if (cm ? cmakeOwn(k) : msbuildOwn(k)) continue;
        if (fn) {
            if (k == "ARGN" || k == "ARGV" || std::find(fn->params.begin(), fn->params.end(), k) != fn->params.end()) continue;
            if (std::any_of(fn->parses.begin(), fn->parses.end(), [&](const Function::Parse& p) { return startsWith(k, p.prefix + "_"); })) continue;
        }
        found = cm ? "${" + n + "}" : "$(" + n + ")";
    }
    // a property has no name that somebody would know, the variable it came from has
    for (; !levels.empty(); levels.pop_back()) if (levels.back().values && startsWith(found, "${PROPERTY/")) found = "${" + levels.back().names[levels.back().name - 1] + "}";
    return found;
}

// The values a variable gets in this function, or else outside of every function
std::vector<Value> Project::inside(int file, const Function& fn, const std::string& name) const {
    const Extracted& e = read(file);
    auto* own = e.vars.find(name);
    if (!own) return {};
    std::vector<Value> here, top;
    for (auto& v : *own) {
        if (v.line >= fn.line && v.line <= fn.end) here.push_back(v);
        else if (std::none_of(e.functions.begin(), e.functions.end(), [&](const Function& f) { return v.line >= f.line && v.line <= f.end; })) top.push_back(v);
    }
    return !here.empty() ? here : !top.empty() ? top : *own;
}

// False when the keywords cannot be told from the file
bool Project::keywords(int file, const Function& fn, Keywords& k) const {
    if (fn.parses.empty()) return false;
    const Function::Parse& p = fn.parses[0];
    // a second look for options among the words that are left over
    for (size_t i = 1; i < fn.parses.size(); ++i) {
        const Function::Parse& more = fn.parses[i];
        if (!more.again || more.prefix != p.prefix || !more.one.empty() || !more.multi.empty() || more.options.find('$') != std::string::npos) return false;
        std::string t = more.options;
        std::replace(t.begin(), t.end(), ';', ' ');
        for (auto& w : words(t)) k.later.insert(w);
    }
    k.from = p.from;
    const Vars& v = read(file).vars;
    for (auto [text, out] : {std::pair{&p.options, &k.options}, {&p.one, &k.one}, {&p.multi, &k.multi}}) {
        std::vector<std::string> todo{*text};
        for (size_t i = 0; i < todo.size(); ++i) {
            if (i > 60) return false;
            std::string t = todo[i];
            std::replace(t.begin(), t.end(), ';', ' ');
            for (auto& w : words(t)) {
                if (w.find('$') == std::string::npos) { out->insert(w); continue; }
                const auto names = v.names(w);
                if (names.size() != 1 || w != "${" + names[0] + "}") return false;
                const auto values = inside(file, fn, names[0]);
                if (values.empty()) return false;
                for (auto& x : values) todo.push_back(x.text);
            }
        }
    }
    return true;
}

// Which arguments of the function does this text use?
Reach Project::reach(int file, const Function& fn, const std::string& text, bool program, const Keywords* k) const {
    const Vars& v = read(file).vars;
    Reach r;
    std::vector<std::string> todo = v.names(text);
    std::set<std::string> done;
    while (!todo.empty()) {
        const std::string n = todo.back();
        todo.pop_back();
        if (!done.insert(n).second) continue;
        bool argument = true;
        if (auto p = std::find(fn.params.begin(), fn.params.end(), n); p != fn.params.end()) r.params.insert(static_cast<size_t>(p - fn.params.begin()));
        else if (n == "ARGN") r.rest = std::min(r.rest, fn.params.size());
        else if (n == "ARGV") r.all = true;
        else if (n.size() > 4 && startsWith(n, "ARGV") && n.find_first_not_of("0123456789", 4) == std::string::npos) r.params.insert(static_cast<size_t>(std::stoul(n.substr(4, 3))));
        else {
            argument = false;
            for (auto& p : fn.parses) {
                if (!startsWith(n, p.prefix + "_")) continue;
                const std::string key = n.substr(p.prefix.size() + 1);
                if (!k) r.all = argument = true;
                else if (key == "UNPARSED_ARGUMENTS" || k->options.count(key) || k->one.count(key) || k->multi.count(key)) {
                    r.names.insert(key);
                    argument = true;
                } else if (k->later.count(key)) {
                    r.names.insert("UNPARSED_ARGUMENTS");
                    argument = true;
                }
            }
        }
        const auto own = inside(file, fn, n);
        const bool starts = std::any_of(own.begin(), own.end(), [](const Value& x) { return !x.more && !x.text.empty() && x.text != "\"\""; });
        for (auto& x : own) {
            // an argument with a default, but not a variable of the same name elsewhere
            if (argument && (x.line < fn.line || x.line > fn.end)) continue;
            if (program && x.more && starts) continue;
            for (auto& m : v.names(program ? programs(x.text) : x.text)) todo.push_back(m);
        }
    }
    return r;
}

// Do the function's own arguments end up in this command?
bool Project::wraps(int file, const Function& fn, const std::string& decides, const std::string& folder, const std::string& text, const std::string& name, Wrapper& w) const {
    const bool known = keywords(file, fn, w.keywords);
    if (!known) w.keywords = {};
    const Keywords* k = known ? &w.keywords : nullptr;
    w.program = reach(file, fn, decides, w.cls != Command::Class::download, k);
    w.folder = reach(file, fn, folder, false, k);
    w.name = reach(file, fn, name, false, k);
    w.text = reach(file, fn, text + "\n" + folder, false, k);
    return w.program.any() || w.text.any();
}

// The arguments of a call that get there
std::string Project::relevant(int file, const Call& c, const Wrapper& w, const Reach& r, bool withNames) {
    std::string s, key;
    bool single = false;
    const Keywords& k = w.keywords;
    auto brings = [&](const std::string& a) {
        for (auto& [n, vs] : behind(file, a))
            for (auto& v : vs) for (auto& x : words(v.text)) if (k.one.count(x) || k.multi.count(x)) return true;
        return false;
    };
    for (size_t i = 0; i < c.args.size(); ++i) {
        const std::string& a = c.args[i];
        bool take = r.all || i >= r.rest || r.params.count(i);
        if (!r.names.empty() && i >= k.from) {
            const bool one = k.one.count(a) > 0, option = k.options.count(a) > 0;
            if (one || option || k.multi.count(a)) {
                key = option ? "" : a;
                single = one;
                take = take || (withNames && r.names.count(a));
            } else {
                // a variable that stands alone can bring its own keywords
                take = take || r.names.count(key.empty() ? "UNPARSED_ARGUMENTS" : key) || (startsWith(a, "${") && (key.empty() || brings(a)));
                if (single) { key.clear(); single = false; }
            }
        }
        if (take) s += (s.empty() ? "" : " ") + a;
    }
    return s;
}

// An option can make a program load or start something else, a file name or a title does not
static bool hasOption(const std::string& text) {
    for (auto& w : words(text)) if (w.size() > 1 && w[0] == '-' && !(w[1] >= '0' && w[1] <= '9')) return true;
    return false;
}

// git describe and the like are asked about many folders, and none of them makes git run something else
static bool asksGit(const Command& c) {
    const std::string p = lower(c.decides.substr(0, c.decides.find('\n')));
    return c.cls == Command::Class::files || p == "git" || endsWith(p, "/git") || p.find("git_executable") != std::string::npos;
}

const std::vector<std::pair<int, const Call*>>& Project::callsTo(const std::string& name) {
    static const std::vector<std::pair<int, const Call*>> none;
    if (!countedCalls) {
        countedCalls = true;
        for (size_t i = 0; i < files.size(); ++i) for (auto& c : files[i].read->calls) callsOf[c.name].emplace_back(static_cast<int>(i), &c);
    }
    const auto it = callsOf.find(name);
    return it == callsOf.end() ? none : it->second;
}

std::set<std::string> Project::handedTo(int file, const Function& fn, const std::string& name, int steps, const Call* only) {
    std::set<std::string> out;
    const auto& calls = callsTo(fn.name);
    if (calls.empty()) return out;
    const size_t at = static_cast<size_t>(std::find(fn.params.begin(), fn.params.end(), name) - fn.params.begin());
    std::string key;
    for (auto& p : fn.parses) if (startsWith(name, p.prefix + "_")) key = name.substr(p.prefix.size() + 1);
    const bool rest = name == "ARGN" || name == "ARGV", nth = !rest && startsWith(name, "ARGV") && name.size() < 7 && name.find_first_not_of("0123456789", 4) == std::string::npos;
    if (at == fn.params.size() && key.empty() && !rest && !nth) return out;
    for (auto& [f, c] : calls) {
        if (only && c != only) continue;
        if (out.size() >= mostNames) { over.insert(file); break; }
        std::string v;
        const size_t one = nth ? std::stoul(name.substr(4)) : at;
        if (rest) for (size_t i = name == "ARGN" ? fn.params.size() : 0; i < c->args.size() && v.size() < 2000; ++i) v += (v.empty() ? "" : " ") + c->args[i];
        else if (!key.empty()) { for (size_t i = 0; i + 1 < c->args.size(); ++i) if (c->args[i] == key) { v = c->args[i + 1]; break; } }
        else if (one < c->args.size()) v = c->args[one];
        if (!rest && v.size() > 1 && v[0] == '"') v = v.substr(1, v.size() - 2);
        if (v.empty()) continue;
        if (v.find('$') == std::string::npos) { out.insert(v); continue; }
        if (rest) continue;
        // a parameter of the function around that call
        const auto& all = read(f).functions;
        const auto in = read(f).vars.names(v);
        if (in.size() != 1 || v != "${" + in[0] + "}") continue;
        if (steps && c->function >= 0) for (auto& x : handedTo(file, all[static_cast<size_t>(c->function)], in[0], steps - 1)) out.insert(x);
        for (auto& x : lookup(f, in[0])) if (wordOfCmake(x.text)) out.insert(x.text);
    }
    return out;
}

// Could the name of a setting have this in it? Most functions that give a value to what they are told are for other names.
static bool settingWord(const std::string& v) {
    if (startsWith(v, "ENV{") || startsWith(v, "CACHE{")) return true;
    for (auto* part : {"CMAKE", "COMPILER", "LAUNCHER", "LINKER", "FLAGS", "TOOL", "PROGRAM", "EXECUTABLE", "PATH", "DIR", "ROOT", "VCPKG", "CPACK", "CTEST", "RULE", "PREFIX", "PYTHON", "PERL", "NINJA", "GLOBALS", "TLS", "CONFIG"}) if (v.find(part) != std::string::npos) return true;
    return v.size() < 6;
}

const std::vector<Command>& Project::opened(int file) {
    auto [it, fresh] = openedBefore.try_emplace(file);
    std::vector<Command>& out = it->second;
    if (!fresh) return out;
    const Extracted& e = read(file);
    if (e.open.empty()) return out;
    const bool port = forPorts(path(file));
    std::set<std::string> had;
    auto key = [](const Command& c) { return std::to_string(c.line) + '\x1f' + c.kind + '\x1f' + c.text; };
    for (auto& c : e.commands) had.insert(key(c));
    for (auto& o : e.open) {
        // what one call hands over belongs together, two calls are never mixed
        std::set<std::map<std::string, std::string>> ways;
        const Function* fn = o.function >= 0 ? &e.functions[static_cast<size_t>(o.function)] : nullptr;
        if (fn) for (auto& call : callsTo(fn->name)) {
            std::vector<std::map<std::string, std::string>> here{{}};
            for (auto& n : o.names) {
                std::vector<std::map<std::string, std::string>> next;
                for (std::string v : handedTo(file, *fn, n, 3, call.second)) {
                    if (v.size() > 1 && v[0] == '"') if (const auto one = words(v); one.size() == 1) v = one[0];
                    // no keyword and hardly a setting is without a capital letter
                    if (v.size() > 2000 || (o.name == "set" && !settingWord(v)) || std::none_of(v.begin(), v.end(), [](unsigned char x) { return std::isupper(x); })) continue;
                    for (auto& w : here) {
                        if (next.size() >= mostNames) { over.insert(file); break; }
                        next.push_back(w);
                        next.back()[n] = v;
                    }
                }
                if (!next.empty()) here = std::move(next);
            }
            if (ways.size() >= mostNames) { over.insert(file); break; }
            ways.insert(here.begin(), here.end());
        }
        for (auto& w : ways) if (!w.empty()) for (auto& c : readOpen(o, w, port)) {
            // set(${name} ${${name}} PARENT_SCOPE) hands on what is there
            if (startsWith(c.text, "${") && endsWith(c.kind, " " + c.text.substr(2, c.text.size() - 3))) continue;
            if (had.insert(key(c)).second) out.push_back(std::move(c));
        }
    }
    return out;
}

Wrappers Project::wrappers() {
    Wrappers out;
    std::set<std::string> fresh;
    auto note = [&](const std::string& name, Wrapper w) {
        auto& v = out[name];
        for (auto& x : v)
            if (x.program == w.program && x.folder == w.folder && x.name == w.name && x.text == w.text && x.keywords == w.keywords && x.cls == w.cls) return;
        v.push_back(std::move(w));
        fresh.insert(name);
    };
    std::vector<int> withFunctions;
    for (size_t i = 0; i < files.size(); ++i) {
        const int f = static_cast<int>(i);
        const Extracted& e = *files[i].read;
        if (e.functions.empty()) continue;
        withFunctions.push_back(f);
        std::set<std::pair<int, std::string>> plain;
        for (auto& c : e.commands) if (!c.again) plain.emplace(c.line, c.kind);
        std::vector<Command> all = e.commands;
        for (auto& c : opened(f)) all.push_back(c);
        for (auto& c : all) {
            if (c.again && plain.count({c.line, c.kind})) continue;
            if (c.function < 0 || c.need == Command::Need::nothing || c.need == Command::Need::list || c.need == Command::Need::outside || c.need == Command::Need::script || c.need == Command::Need::options || c.need == Command::Need::value || c.need == Command::Need::handed || c.need == Command::Need::place) continue;
            Wrapper w{path(f) + ":" + std::to_string(c.line), c.kind, c.cls, {}, {}, {}, {}, {}};
            // the arguments may only pick the name of a script that this function writes itself. What is in it is one more command here.
            // A .cmake file in the build folder has to be written or copied by something, and that is looked at as well.
            std::string decides, name;
            for (size_t from = 0; from < c.decides.size();) {
                const size_t end = std::min(c.decides.find('\n', from), c.decides.size());
                const std::string one = c.decides.substr(from, end - from);
                const bool own = endsWith(one, ".cmake") && (startsWith(one, "${CMAKE_BINARY_DIR}/") || startsWith(one, "${CMAKE_CURRENT_BINARY_DIR}/") || startsWith(one, "${PROJECT_BINARY_DIR}/"));
                if (own) name += one + "\n";
                else if (!e.made.count({c.function, one})) decides += one + "\n";
                // or the file that the script is made from
                for (auto& x : e.placed) if (x.function == c.function && x.to == one) decides += x.from + "\n";
                from = end + 1;
            }
            const Function& fn = e.functions[static_cast<size_t>(c.function)];
            // for a download the whole address counts, github.com/${who} is anybody
            if (wraps(f, fn, c.cls == Command::Class::download ? c.text : decides, asksGit(c) ? "" : c.folder, c.text + "\n" + decides, name, w)) note(fn.name, std::move(w));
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
                    Wrapper w{x.where, x.kind, x.cls, {}, {}, {}, {}, {}};
                    const std::string decides = relevant(f, c, x, x.program, false);
                    if (wraps(f, fn, x.cls == Command::Class::download ? decides : programs(decides), relevant(f, c, x, x.folder, false), relevant(f, c, x, x.text, false), relevant(f, c, x, x.name, false), w)) note(fn.name, std::move(w));
                }
            }
        }
    }
    return out;
}

// The folder of a file means another one when its value is used elsewhere. ${//a/b} stands for a/b in the repository.
static std::string fromThere(const Value& v) {
    std::string t = v.text;
    std::vector<std::string> own{"${CMAKE_CURRENT_LIST_DIR}", "$(MSBuildThisFileDirectory)"};
    if (lower(lastPart(v.file)) == "cmakelists.txt") own.push_back("${CMAKE_CURRENT_SOURCE_DIR}");
    for (auto& o : own)
        if (!replaceIn(t, o, "${//" + folder(v.file) + "}/", 1 << 20)) return v.text;  // that folder can have this very name
    return t;
}

// What "with SUBSTRING 2 5" and the like make of a value that is known. False for those that are not worked out.
static bool workedOut(std::string& value, const std::string& how) {
    const auto w = words(how);
    auto number = [&](size_t i) { return i < w.size() && w[i].size() < 5 && !w[i].empty() && w[i].find_first_not_of("0123456789") == std::string::npos ? std::stoul(w[i]) : std::string::npos; };
    if (w.empty()) return false;
    const std::string& op = w[0];
    const size_t slash = value.rfind('/'), name = slash == std::string::npos ? 0 : slash + 1, dot = value.find('.', name + 1);
    auto item = [&](size_t n) {
        std::string list = value;
        std::replace(list.begin(), list.end(), ';', ' ');
        const auto all = words(list);
        if (n >= all.size()) return false;
        value = all[n];
        return true;
    };
    if (op == "REVERSE") std::reverse(value.begin(), value.end());
    else if (op == "REPEAT" && number(1) < 50 && value.size() < 50) { const std::string one = value; value.clear(); for (size_t k = number(1); k; --k) value += one; }
    else if (op == "SUBSTRING" && number(1) <= value.size()) value = value.substr(number(1), number(2));
    else if (op == "GET" && number(1) != std::string::npos) return item(number(1));
    else if ((op == "GET" && w.size() > 1 && w[1] == "PARENT_PATH") || op == "DIRECTORY" || op == "PATH") value.resize(slash == std::string::npos ? 0 : slash);
    else if ((op == "GET" && w.size() > 1 && w[1] == "FILENAME") || op == "NAME") value.erase(0, name);
    else if (op == "NAME_WE" || (op == "GET" && w.size() > 1 && w[1] == "STEM")) value = value.substr(name, dot == std::string::npos ? dot : dot - name);
    else if (op == "REPLACE_FILENAME" && w.size() > 1) value = value.substr(0, name) + w[1];
    else if (op == "REMOVE_FILENAME") value.resize(name);
    else if (op == "REPLACE_EXTENSION" || op == "REMOVE_EXTENSION") {
        if (dot != std::string::npos) value.resize(dot);
        if (op[2] == 'P' && w.size() > 1) value += (w[1][0] == '.' ? "" : ".") + w[1];
    }
    else if (op == "TRANSFORM" && w.size() > 2 && value.find_first_of(" ;") == std::string::npos) {
        if (w[1] == "APPEND") value += w[2];
        else if (w[1] == "PREPEND") value = w[2] + value;
        else if (w[1] == "REPLACE" && w.size() > 3 && w[2].find_first_of("$^*+?()[]|\\") == std::string::npos && !w[2].empty()) return replaceIn(value, w[2], w[3], 5000);
        else return false;
    }
    else return false;
    return true;
}

// "a/X/b with X -> hooks" is a/hooks/b, when there is nothing in it that would have to be worked out
static std::vector<std::string> replaced(const std::string& text) {
    // "a b with JOIN /" is a/b
    if (const size_t join = text.rfind(" with JOIN "); join != std::string::npos) {
        std::string value = text.substr(0, join), by = text.substr(join + 11);
        if (by == "\"\"") by.clear();
        if (value.find('"') != std::string::npos || value.find(" with ") != std::string::npos || by.find('"') != std::string::npos) return {text};
        std::replace(value.begin(), value.end(), ' ', ';');
        if (!replaceIn(value, ";", by, 5000)) return {text};
        return {value};
    }
    const size_t with = text.find(" with "), to = text.rfind(" -> ");
    if (with != std::string::npos && startsWith(std::string_view(text).substr(with), " with GLOB")) {
        std::vector<std::string> all;
        for (auto& w : words(text.substr(0, with))) if (w.find_first_of("/*?.") != std::string::npos) all.push_back(w);
        return all;
    }
    if (with != std::string::npos && to == std::string::npos && text.find('"') == std::string::npos && text.find(" with ", with + 6) == std::string::npos) {
        std::string value = text.substr(0, with);
        if (value.find('$') == std::string::npos && workedOut(value, text.substr(with + 6)) && !value.empty()) return {value, text};
        return {text};
    }
    if (with == std::string::npos || to == std::string::npos || to < with + 6 || text.find_first_of("\\\"") != std::string::npos) return {text};
    std::string value = text.substr(0, with);
    const std::string what = text.substr(with + 6, to - with - 6), by = text.substr(to + 4);
    if (what.empty() || what.find_first_of(" $^*+?()[]|") != std::string::npos || value.find(' ') != std::string::npos) return {text};
    if (!replaceIn(value, what, by, 5000)) return {text};
    // what a variable in it holds can have that part as well
    if (value.find('$') != std::string::npos) return {value, text};
    return {value};
}

std::set<std::string> Project::filled(int file, const std::string& text) {
    if (text.find_first_of("$@%") == std::string::npos) return {text};
    // the same folder is asked about by many commands
    const std::string key = std::to_string(file) + (deep ? "\x1e" + std::to_string(deep) : "") + '\x1f' + text;
    if (auto it = known.find(key); it != known.end()) return it->second;
    if (!deep) shortened = false;
    auto all = fill(file, text);
    if (!deep && shortened) notAll.insert(key);
    known.emplace(key, all);
    return all;
}

std::set<std::string> Project::fill(int file, const std::string& text) {
    const Vars& v = read(file).vars;
    const FileType type = typeOf(file);
    const bool ms = type == FileType::msbuild || type == FileType::unreal;
    std::set<std::string> out, done;
    std::vector<std::string> todo{text};
    for (size_t at; !ms && (at = todo[0].find("$CACHE{")) != std::string::npos;) todo[0].erase(at + 1, 5);
    const size_t most = deep ? 12 / static_cast<size_t>(deep) : 200;
    while (!todo.empty() && done.size() < most) {
        const std::string t = todo.back();
        todo.pop_back();
        if (!done.insert(t).second) continue;
        // that is as far as it goes, but the text itself still counts
        if (t.size() > 2000) { out.insert(t); continue; }
        bool any = false;
        for (auto& n : v.names(t)) {
            std::string how = ms && startsWith(n, "%(*.") ? "%(" + n.substr(4) : ms && (n[0] == '@' || n[0] == '%') ? n : !ms && startsWith(n, "ENV{") ? "$" + n : (ms ? "$(" : type == FileType::presets ? "$env{" : "${") + n + (ms ? ")" : "}");
            size_t at = t.find(how);
            if (type == FileType::cmake && at == std::string::npos) at = t.find(how = "@" + n + "@");
            if (type == FileType::xcode) for (auto& other : {"$(" + n + ")", "$" + n}) if (at == std::string::npos) at = t.find(how = other);
            if (type == FileType::cmake && startsWith(n, "PROPERTY/")) for (size_t p = 0; at == std::string::npos && (p = t.find("$<TARGET_PROPERTY:", p)) != std::string::npos; ++p) {
                const std::string whole = t.substr(p, std::min(t.find('>', p), t.size() - 1) + 1 - p);
                const auto same = v.names(whole);
                if (same.size() == 1 && same[0] == n) { how = whole; at = p; }
            }
            if (ms && at == std::string::npos && n[0] != '@' && n[0] != '%' && (at = t.find("$(" + n + ".")) != std::string::npos) {
                size_t e = at + 2;
                for (int depth = 1; e < t.size() && depth; ++e) depth += t[e] == '(' ? 1 : t[e] == ')' ? -1 : 0;
                const size_t calls = at + 2 + n.size();
                const std::string does = t.substr(calls, e - 1 - calls);
                // the variables in its arguments come first
                if (does.find("$(") != std::string::npos) continue;
                for (auto& x : lookup(file, v.key(n))) {
                    std::set<std::string> parts{x.text};
                    if (x.text.find('$') != std::string::npos && deep < 2) {
                        ++deep;
                        parts = filled(file, x.text);
                        --deep;
                    }
                    size_t some = 0;
                    for (auto& part : parts) if (std::string made = plainPath(part); ++some < 8 && propertyFunctions(made, does)) { todo.push_back(t.substr(0, at) + made + t.substr(e)); any = true; }
                }
                // it is still a name that nobody can read in the file
                if (any) { out.insert(t); break; }
                continue;
            }
            if (at == std::string::npos) continue;
            std::vector<std::string> values, more;
            std::string all;
            for (auto& x : lookup(file, v.key(n))) {
                if (x.text.empty() || x.text == "\"\"" || x.text == "(unset)") continue;
                // string(APPEND D .git/ho) and string(APPEND D oks)
                if (!x.glued) all.clear();
                if (x.text.find(how) == std::string::npos && x.text.find(' ') == std::string::npos) all += x.text;
                if (x.glued && all.size() > x.text.size() && all.size() < 500) values.push_back(all);
                (x.text.find(how) == std::string::npos ? values : more).push_back(x.file.empty() || x.file == path(file) ? x.text : fromThere(x));
            }
            // set(D ${D}/hooks), with what was in it before. One that only repeats itself says nothing.
            const size_t plain = values.size();
            // list(TRANSFORM D REPLACE a b)
            for (auto& x : more) if (const size_t with = x.find(" with "); with != std::string::npos && x.compare(0, with, how) == 0) for (size_t i = 0; i < plain && values.size() < plain + 10; ++i) {
                std::set<std::string> fronts{values[i]};
                if (startsWith(values[i], "${") && values[i].find('}') == values[i].size() - 1 && deep < 2) {
                    ++deep;
                    fronts = filled(file, values[i]);
                    --deep;
                }
                for (auto& front : fronts) if (values.size() < plain + 10) for (auto& one : replaced(front + x.substr(with))) if (one != front + x.substr(with)) values.push_back(one);
            }
            for (auto& x : more) for (size_t i = 0; i < plain && values.size() < plain + 10; ++i) if (x != how && x.find(' ') == std::string::npos) {
                std::string one = x;
                if (replaceIn(one, how, values[i], 5000)) values.push_back(std::move(one));
            }
            for (auto& x : values) {
                // the variables in front of "with JOIN" and "with X -> Y" come first
                const size_t with = x.find(" with "), dollar = x.find('$');
                std::set<std::string> parts{x};
                if (with != std::string::npos && dollar < with && deep < 2) {
                    parts.clear();
                    ++deep;
                    for (auto& front : filled(file, x.substr(0, with))) if (parts.size() < 8) parts.insert(front + x.substr(with));
                    --deep;
                }
                for (auto& part : parts) for (auto& one : replaced(part)) todo.push_back(t.substr(0, at) + one + t.substr(at + how.size()));
                any = true;
            }
            // whoever starts the build can set it as well
            if (any && how[1] == 'E') out.insert(t);
            if (any) break;
        }
        if (!any) out.insert(t);
    }
    shortened = shortened || !todo.empty();
    out.insert(todo.begin(), todo.end());
    return out;
}

// Where the system and package managers put things
static const char* const searched[] = {"/usr/", "/opt/homebrew/", "/opt/local/"};

// One by one, from a list of CMake or from an environment variable, where : or ; stands between them
static std::vector<std::string> folders(const std::string& text, bool environment) {
    std::vector<std::string> out;
    for (auto& w : words(text)) {
        std::string one;
        for (size_t i = 0; i < w.size(); ++i) {
            const bool drive = one.size() == 1 && std::isalpha(static_cast<unsigned char>(one[0])) && i + 1 < w.size() && (w[i + 1] == '/' || w[i + 1] == '\\');
            if (w[i] != ';' && w[i] != '|' && (w[i] != ':' || !environment || drive)) { one += w[i]; continue; }
            if (!one.empty()) out.push_back(one);
            one.clear();
        }
        if (!one.empty()) out.push_back(one);
    }
    return out;
}

// Is this build code in a file that is not read? The name was put together from variables, or has no ending.
bool Project::unread(int file, const std::string& kind, const std::string& where) const {
    std::string t = where;
    std::replace(t.begin(), t.end(), '\\', '/');
    const std::string last = lastPart(t);
    if (last.empty() || last.find_first_of("$<>*;@ ") != std::string::npos || endsWith(last, ")")) return false;
    if (last.find('.') != std::string::npos) {
        // a .sln can be built, and a .user file is read with its project
        const std::string l = lower(last);
        return (endsWith(kind, "include") || kind == "Import" || kind == "ProjectReference" || kind == "MSBuild" || kind == "project in a solution") && !endsWith(l, ".user") && unreadName(l) && !endsWith(l, "notfound");
    }
    if (kind == "project in a solution") return others && std::binary_search(others->begin(), others->end(), straight(folder(path(file)) + "/" + t).substr(folder(path(file)).empty() ? 1 : 0));
    if (!endsWith(kind, "include") || !others || !target(file, t).empty()) return false;
    // include(notes) takes a file of that name when there is no module
    const size_t v = t.rfind('}');
    if (v != std::string::npos) t = t.substr(v + 1);
    t = straight(t);
    while (startsWith(t, "/")) t = t.substr(1);
    const std::string dir = folder(path(file));
    if (std::binary_search(others->begin(), others->end(), (dir.empty() ? "" : dir + "/") + t)) return true;
    return v != std::string::npos && t.find('/') != std::string::npos && std::any_of(others->begin(), others->end(), [&](const std::string& o) { return o == t || endsWith(o, "/" + t); });
}

// A program in the bin folder below this one that find_program asks for, or nothing
std::string Project::programIn(const std::string& where) const {
    if (lookedAt.empty()) return "";
    std::string t = where;
    if (const size_t v = t.rfind('}'); v != std::string::npos) {
        // a variable from somewhere else is no folder of the repository
        const std::string from = t.substr(0, v + 1);
        if (!startsWith(from, "${//") && !endsWith(from, "_SOURCE_DIR}") && from != "${CMAKE_CURRENT_LIST_DIR}") return "";
        t = t.substr(v + 1);
    }
    t = straight(t);
    while (startsWith(t, "/")) t = t.substr(1);
    if (startsWith(where, "/") || startsWith(where, "$ENV") || t.find_first_of("$<") != std::string::npos) return "";
    for (auto& o : lookedAt) {
        if (t.empty() ? o.find('/') == std::string::npos && endsWith(o, ".pc") : endsWith(o, ".pc") && endsWith("/" + folder(o), "/" + t)) return o;
        for (auto* bin : {"bin/", "sbin/"}) {
            const std::string in = (t.empty() ? "" : t + "/") + bin;
            const size_t at = ("/" + o).find("/" + in);
            if (at == std::string::npos || (t.empty() && at)) continue;
            std::string name = lower(o.substr(at + in.size()));
            for (auto* e : {".exe", ".bat", ".cmd", ".com"}) if (endsWith(name, e)) name.resize(name.size() - 4);
            if (asksFor.count(name)) return o;
        }
    }
    return "";
}

// Does this path lead to a place that is not in the repository? here: it starts in the folder of the file for sure
bool Project::outside(int file, const std::string& raw, bool here, bool built) {
    std::string t = raw;
    std::replace(t.begin(), t.end(), '\\', '/');
    if (startsWith(t, "$ENV{") || startsWith(t, "$env{") || startsWith(t, "$penv{") || startsWith(t, "${sourceParentDir}") || startsWith(t, "/") || (t.size() > 2 && std::isalpha(static_cast<unsigned char>(t[0])) && t[1] == ':' && t[2] == '/')) return true;
    if (typeOf(file) == FileType::cmake)
        for (auto* dir : {"${CMAKE_BINARY_DIR}", "${CMAKE_CURRENT_BINARY_DIR}", "${PROJECT_BINARY_DIR}"}) if (startsWith(t, dir)) return built;
    std::string dir = folder(path(file));
    if (startsWith(t, "$")) {
        const size_t end = t.find_first_of("})");
        if (end == std::string::npos) return false;
        const std::string from = lower(t.substr(0, end + 1));
        if (startsWith(from, "${//")) {
            dir = t.substr(4, end - 4);
            here = true;
        } else if (from == "${cmake_source_dir}" || from == "${cmake_home_directory}") {
            // the highest CMakeLists.txt above this file
            for (std::string up = dir; !up.empty();) {
                up = folder(up);
                if (find((up.empty() ? "" : up + "/") + "CMakeLists.txt") >= 0) dir = up;
            }
            here = false;
        } else if (from == "${sourcedir}") {
            // a preset that another one includes still starts from the folder of that one
            for (std::string up = dir;; up = folder(up)) {
                if (find((up.empty() ? "" : up + "/") + "CMakePresets.json") >= 0) { dir = up; break; }
                if (up.empty()) break;
            }
            here = true;
        } else if (from == "${filedir}" || from == "${cmake_current_list_dir}" || from == "$(msbuildthisfiledirectory)") here = true;
        else if (from == "${project_source_dir}" || from == "$(msbuildprojectdirectory)") here = false;
        else if (from != "${cmake_current_source_dir}") return false;
        t = t.substr(end + 1);
    }
    int depth = dir.empty() ? 0 : 1 + static_cast<int>(std::count(dir.begin(), dir.end(), '/'));
    bool out = false;
    for (size_t at = 0; at <= t.size();) {
        const size_t e = std::min(t.find('/', at), t.size());
        const std::string part = t.substr(at, e - at);
        at = e + 1;
        if (part == "..") out = --depth < 0 || out;
        else if (!part.empty() && part != ".") {
            if (part[0] == '$') break;
            ++depth;
        }
    }
    // where the starting point is a guess, a file with that name in the repository is the better one
    return out && (here || (target(file, t).empty() && target(file, t + "/CMakeLists.txt").empty()));
}

// "x with REPLACE a -> b" is x and b. What was looked for is no part of the value.
std::string withoutPatterns(const std::string& text) {
    if (text.find(" with ") == std::string::npos && !startsWith(text, "with ")) return text;
    std::string out;
    // a text in quotes is one word, whatever is in it
    std::vector<std::string> all(1);
    bool quoted = false;
    for (char c : text) {
        if (c == '"') quoted = !quoted;
        if (!quoted && c == ' ') { if (!all.back().empty()) all.emplace_back(); continue; }
        all.back() += c;
    }
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i] == "with" && i + 1 < all.size()) {
            const std::string& how = all[i + 1];
            if (i + 3 < all.size() && all[i + 2] == "->") { i += all[i + 3] == ";" || all[i + 3] == "\";\"" ? 3 : 2; continue; }
            if (startsWith(how, "MATCH")) { i += 2; continue; }
            if (how == "JOIN" && i + 2 < all.size()) { i += all[i + 2] == ";" || all[i + 2] == "\";\"" ? 2 : 1; continue; }
            if (how == "TRANSFORM" && i + 4 < all.size() && all[i + 2] == "REPLACE") { i += 3; continue; }
            if (how == "FILTER" || how == "REMOVE_ITEM") { i = all.size(); continue; }
        }
        out += (out.empty() ? "" : " ") + all[i];
    }
    return out;
}

// The item lists of MSBuild that decide what a line starts, one in each line: that of "cmd /c @(X)" and of "cd a && %(X.Tool)"
static std::string listsThatRun(const std::string& text) {
    std::string out;
    if (text.find("@(") == std::string::npos && text.find("%(") == std::string::npos) return out;
    int depth = 0;
    std::string line;
    auto end = [&] {
        for (auto& w : deciding(words(line))) if (startsWith(w, "@(") || startsWith(w, "%(")) out += w + "\n";
        line.clear();
    };
    for (char c : text) {
        depth += c == '(' ? 1 : c == ')' && depth ? -1 : 0;
        if (c == '\n') depth = 0;
        if (c == '\n' || (!depth && (c == '&' || c == '|' || c == ';'))) { end(); continue; }
        // a blank in @(X->'a b') does not end the word
        line += depth && (c == ' ' || c == '"') ? '_' : c;
    }
    end();
    return out;
}

void Project::judge(int file, Command& c, const Wrappers& w) {
    const Extracted& e = read(file);
    const Function* fn = c.function >= 0 ? &e.functions[static_cast<size_t>(c.function)] : nullptr;
    c.file = path(file);
    if (!cut(file)) c.values = behind(file, c.matters.empty() ? c.text : c.matters, false, c.function, c.line);
    if (typeOf(file) == FileType::msbuild && !cut(file)) if (const std::string lists = listsThatRun(c.text); !lists.empty()) for (auto& [n, vs] : behind(file, lists)) c.values.emplace(n, vs);
    // each command keeps a copy of all that is behind it
    for (auto& [n, vs] : c.values) for (auto& v : vs) kept += sizeof(Value) + v.text.size() + v.file.size();
    if (kept > (256u << 20)) { over.insert(file); c.values.clear(); }
    if (c.cls == Command::Class::files) {
        bool plain = !e.vars.find("CMAKE_COMMAND");
        for (auto& [n, vs] : c.values)
            for (auto& v : vs) plain = plain && (startsWith(v.text, "find_") || !shellWord(v.worked ? withoutPatterns(v.text) : v.text));  // what find_file gives back is a path
        const bool worked = std::any_of(c.values.begin(), c.values.end(), [](const auto& x) { return std::any_of(x.second.begin(), x.second.end(), [](const Value& v) { return v.worked; }); });
        // the operation itself can be in a variable
        if (const auto w = words(c.text); w.size() > 2 && w[1] == "-E" && !fileOperation(w[2]))
            for (auto& one : filled(file, w[2])) plain = plain && fileOperation(one);
        if (plain && c.text.find('$') != std::string::npos) for (auto& t : filled(file, c.text)) for (auto& one : words(worked ? withoutPatterns(t) : t)) if (plain && (runsThere(one) || (one == "${CMAKE_COMMAND}" ? false : gitFolder(one)))) {
            plain = false;
            c.notes.push_back("not part of the build, but something else can run it from there");
        }
        // cmake -E echo x > ${F} and cmake -E copy a.txt ${F}
        if (plain && c.text.find('$') != std::string::npos) for (auto& t : filled(file, c.text)) {
            const auto w = words(t);
            if (!plain || t == c.text || w.size() < 5 || w[1] != "-E") continue;
            std::string to;
            for (size_t i = 3; i < w.size(); ++i) if (w[i][0] == '>') to = w[i].find_first_not_of('>') != std::string::npos ? w[i].substr(w[i].find_first_not_of('>')) : i + 1 < w.size() ? w[i + 1] : "";
            const bool copied = startsWith(w[2], "copy") || w[2] == "rename" || w[2] == "create_symlink" || w[2] == "create_hardlink", text = !to.empty() && (startsWith(w[2], "echo") || w[2] == "cat");
            if (copied) to = w.back();
            if ((!copied && !text) || (startsWith(w[2], "echo") && !pickedUp(to)) || !(pickedUp(to) || fileType(to) == FileType::cmake)) continue;
            if (!startsWith(w[2], "echo") && !std::any_of(w.begin() + 3, w.end() - (copied ? 1 : 0), [&](const std::string& x) { return x[0] != '>' && x != to && !endsWith(x, "}") && unreadName(x); })) continue;
            plain = false;
            c.notes.push_back("with its variables filled in it writes " + to + ", which becomes build code");
        }
        // cmake -E tar and the like put their files into the folder they run in
        if (plain && !c.folder.empty()) for (auto& t : filled(file, c.folder)) if (plain && (runsThere(t) || gitFolder(t))) {
            plain = false;
            c.notes.push_back("its folder is not part of the build, but something else can run what lies there");
        }
        if (!plain) c.cls = Command::Class::run;
    }
    if (!c.folder.empty())
        if (!cut(file)) for (auto& [n, vs] : behind(file, c.folder, false, c.function)) c.values.emplace(n, vs);
    if (!cut(file)) behindNames(file, c);
    // each target of Xcode has settings of its own
    if (!c.targets.empty()) for (auto it = c.values.begin(); it != c.values.end();) {
        auto& vs = it->second;
        vs.erase(std::remove_if(vs.begin(), vs.end(), [&](const Value& v) { return !v.target.empty() && !c.targets.count(v.target); }), vs.end());
        it = vs.empty() ? c.values.erase(it) : std::next(it);
    }
    if (c.need == Command::Need::value) return;
    if (c.need == Command::Need::options) {
        // those that can be read in one piece are found where they are written
        std::set<std::string> known;
        for (auto& [n, vs] : c.values) for (auto& v : vs) if (const int f = find(v.file); f >= 0)
            for (auto& k : read(f).commands) if (k.need == Command::Need::nothing && !k.again && endsWith(k.kind, "compiler option")) known.insert(k.text);
        if (endsWith(c.kind, "nativeToolOptions") || endsWith(c.kind, "IlcArg")) {
            for (auto& t : filled(file, c.decides)) if (endsWith(c.kind, "IlcArg") ? compilerForNative(t) : nativeSetting(t)) {
                c.need = Command::Need::nothing;
                c.notes.push_back("with its variables filled in it is " + t);
                return;
            }
            return;
        }
        for (auto& t : filled(file, c.decides)) for (auto& o : typeOf(file) == FileType::xcode ? swiftOptions(t) : loadingOptions(t, true)) {
            if (known.count(o) || o.find("${") != std::string::npos) continue;
            c.need = Command::Need::nothing;
            c.notes.push_back("with its variables filled in there is " + o);
            return;
        }
        return;
    }
    if (c.need == Command::Need::place) {
        const FileType type = fileType(c.file);
        auto counts = [&](const std::string& t) {
            // nothing but the name, for Xcode and for a file that is copied beside the product
            std::string way = t;
            std::replace(way.begin(), way.end(), '\\', '/');
            if ((type == FileType::xcode && startsWith(c.kind, "name of the product")) || c.kind == "copy of a file") return way.find("../") != std::string::npos || runsThere(t);
            if (startsWith(c.kind, "part of the path")) return t.find("..") != std::string::npos;
            if (type == FileType::cmake && startsWith(c.kind, "tool setting CPACK_")) return packageCommand(c.kind.substr(13), t);
            if (type == FileType::presets) return startsWith(c.kind, "preset setting ") ? packageCommand(c.kind.substr(15), t) : runsThere(t) || (endsWith(t, "/") && gitFolder(t));
            if (type == FileType::msbuild || type == FileType::cmake) return runsThere(t) || (endsWith(t, "/") && gitFolder(t)) || (type == FileType::msbuild && !endsWith(c.kind, " into a folder") && !startsWith(c.kind, "folder for") && !startsWith(c.kind, "name of") && fileType(t) == FileType::msbuild);
            return c.kind == "DEPLOYMENT_LOCATION" ? t == "YES" : c.kind.find("SDK") != std::string::npos ? sdkFolder(t) : startedFolder(t);
        };
        // written from something that is not read, under a name that build code has
        auto named = [&](const std::string& t) {
            if (c.from.empty() || t == c.decides || !(pickedUp(t) || (fileType(t) == FileType::cmake && c.from != "a text"))) return false;
            if (startsWith(c.from, "a ")) return true;
            const auto all = filled(file, c.from);
            return std::all_of(all.begin(), all.end(), [](const std::string& x) { return !endsWith(x, "}") && unreadName(x); });
        };
        for (auto& t : filled(file, c.decides)) if (counts(t) || named(t)) {
            c.need = Command::Need::nothing;
            if (!counts(t)) c.notes.push_back("becomes build code");
            c.notes.push_back("with its variables filled in it is " + t);
            return;
        }
        // the whole folder comes out of a file that is not read
        if (type == FileType::cmake && startsWith(c.decides, "${")) if (const size_t e = c.decides.find('}'); e != std::string::npos)
            for (auto& v : lookup(file, c.decides.substr(2, e - 2))) if (v.worked && (endsWith(v.text, " with STRINGS") || endsWith(v.text, " with READ"))) {
                c.need = Command::Need::nothing;
                c.notes.push_back("the folder is what stands in " + v.text.substr(0, v.text.rfind(" with ")));
                return;
            }
        return;
    }
    auto open = [&](const std::string& why) {
        c.unknown = true;
        c.notes.insert(c.notes.begin(), why);
    };
    if (c.need == Command::Need::list) return;
    if (c.need == Command::Need::handed && fileType(c.file) == FileType::cmake) {
        // -DX=y in a list that another project gets. Only what is written there, the own compiler is mostly passed on.
        std::string all;
        for (auto& [n, vs] : c.values) for (auto& v : vs) {
            std::string list = v.text;
            std::replace(list.begin(), list.end(), ';', ' ');
            const auto each = words(list);
            auto take = [&](const std::string& w) { if ((" " + all + " ").find(" " + w + " ") == std::string::npos) all += (all.empty() ? "" : " ") + w; };
            const bool make = startsWith(c.kind, "vcpkg_") && (c.kind.find("make") != std::string::npos || c.kind.find("msbuild") != std::string::npos) && c.kind.find("cmake") == std::string::npos, meson = startsWith(c.kind, "vcpkg_") && c.kind.find("meson") != std::string::npos;
            for (size_t i = 0; i < each.size(); ++i) if (const std::string& w = each[i]; !startsWith(w, "-D")) {
                if (make ? nativeSetting(w) && w.find('=') != std::string::npos : meson ? mesonFile(w) : startsWith(w, "--toolchain")) take(w + (w.find('=') == std::string::npos && i + 1 < each.size() ? " " + each[i + 1] : ""));
                else if (!make && !meson && w == "-C" && i + 1 < each.size()) take("-C " + each[i + 1]);
            } else {
                const size_t e = std::min(w.find_first_of(":="), w.size());
                const std::string name = w.substr(2, e - 2), value = w.substr(std::min(w.find('=') == std::string::npos ? w.size() : w.find('=') + 1, w.size()));
                // a folder for packages counts when it is outside for sure
                const bool outside = searchFolder(name) && (startsWith(value, "/") || startsWith(value, "~")) && !startsWith(value, "/usr") && !startsWith(value, "/opt/homebrew") && !startsWith(value, "/opt/local");
                if ((buildSetting(name) || uncheckedSetting(name, value) || outside || !loadingOptions(w, rawFlags(name)).empty()) && w.find("${" + name + "}") == std::string::npos) take(w);
            }
        }
        if (all.empty()) return;
        c.need = Command::Need::nothing;
        c.notes.push_back("in " + c.text);
        c.text = c.decides = all;
        c.values.clear();
        for (auto& [n, vs] : behind(file, c.text)) c.values.emplace(n, vs);
        return;
    }
    if (c.need == Command::Need::handed) {
        std::set<std::string> all = filled(file, c.decides);
        for (auto& [n, vs] : c.values) if (n[0] == '@') for (auto& v : vs) all.merge(filled(file, v.text));
        for (auto& t : all) for (auto& [name, value] : handedProperties(t)) {
            c.need = Command::Need::nothing;
            c.notes.push_back("with its variables filled in there is " + name + "=" + value);
            return;
        }
        return;
    }
    if (c.need == Command::Need::script) {
        // what a variable holds may be the command
        auto starts = [](const std::string& t) { return lower(t).find("execute_process") != std::string::npos || lower(t).find("exec_program") != std::string::npos || lower(t).find("file(download") != std::string::npos; };
        bool any = starts(c.text);
        for (auto& [n, vs] : c.values) for (auto& v : vs) any = any || starts(v.text);
        if (!any) for (auto& t : filled(file, c.text)) any = any || starts(t);
        if (!any) return;
        c.need = Command::Need::nothing;
        c.notes.push_back("CMake code that is written to a file here, to be run later");
        return;
    }
    if (c.need == Command::Need::outside) {
        if (!c.package.empty() && !sought.count(c.package)) return;
        const FileType type = fileType(c.file);
        const bool cm = type == FileType::cmake, lookedUp = !c.matters.empty();
        // what a .props file says about a project starts in the folder of that project
        const bool here = cm ? lower(lastPart(c.file)) == "cmakelists.txt" : c.kind != "ProjectReference" || endsWith(lower(c.file), "proj");
        for (auto t : filled(file, c.decides)) {
            if (type == FileType::msbuild && t != c.text) {
                if ((c.kind == "Import" || c.kind == "MSBuild") && rewrittenName(t)) {
                    c.need = Command::Need::nothing;
                    c.notes.push_back("run as build code, but its name is not one rsBuildRuns reads");
                    return;
                }
                std::replace(t.begin(), t.end(), ';', ' ');
            }
            if (lookedUp && cm) t = withoutPatterns(t);
            // "x with a -> b" is x and b, what was replaced is gone
            for (size_t at, to; (at = t.find(" with ")) != std::string::npos && (to = t.find(" -> ", at)) != std::string::npos;) t.replace(at, to + 4 - at, " ");
            // a list can hold several
            for (auto& one : lookedUp ? folders(t, c.kind.find("ENV{") != std::string::npos || c.kind.find("environment") != std::string::npos) : t == c.text ? std::vector<std::string>{t} : words(t)) {
                // from string(REPLACE "\\" "/")
                if (one == "/" && t != one) continue;
                // find_package looks there on its own
                if (lookedUp && one.find("..") == std::string::npos && std::any_of(std::begin(searched), std::end(searched), [&](const char* s) { return startsWith(one + "/", s); })) continue;
                if (!lookedUp && type != FileType::presets && unread(file, c.kind, one)) {
                    c.need = Command::Need::nothing;
                    c.notes.push_back(std::string("run as ") + (cm ? "CMake" : "build") + " code, but its name is not one rsBuildRuns reads");
                    return;
                }
                if (const std::string p = lookedUp && cm ? programIn(one) : ""; !p.empty()) {
                    c.need = Command::Need::nothing;
                    c.notes.push_back("programs or .pc files are looked up there, and it has " + p);
                    return;
                }
                // set(CPM_SOURCE_CACHE $ENV{CPM_SOURCE_CACHE}) is left to whoever starts the build
                if (c.kind == "folder of fetched projects" && startsWith(one, "$ENV{") && endsWith(one, "}") && sourceFolder(one.substr(5, one.size() - 6))) continue;
                if (!outside(file, one, here, c.built)) continue;
                c.need = Command::Need::nothing;
                c.notes.push_back(c.kind.find("PKG_CONFIG") != std::string::npos || c.kind == "cmake_pkg_config" ? "pkg-config takes options for the compiler from there. It is not in this repository" : lookedUp ? "packages are looked up there, and their CMake code is run. It is not in this repository"
                    : std::string("the ") + (cm ? "CMake" : "build") + " code there is run, and it is not in this repository");
                return;
            }
        }
        return;
    }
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
    for (auto& c : opened(file)) out.push_back(c);
    for (auto& c : e.calls) {
        bool there = false;
        if (putsFiles.count(c.name)) {
            there = std::any_of(c.args.begin(), c.args.end(), [](const std::string& a) { return runsThere(a); });
            if (!there) for (auto& t : landings(file, c)) there = there || runsThere(t) || (endsWith(t, "/") && gitFolder(t));
        }
        if (there) {
            Command k;
            k.kind = c.name + "()";
            for (auto& a : c.args) k.text += (k.text.empty() ? "" : " ") + a;
            k.line = c.line;
            k.function = c.function;
            k.condition = c.condition;
            k.again = c.again;
            k.notes.push_back("a function of this project that puts files somewhere. Something else can run what lies there");
            out.push_back(std::move(k));
            continue;
        }
        // f(CMAKE_C_COMPILER_LAUNCHER), when f() gives a value to what it is named
        const auto& back = returned[static_cast<size_t>(file)];
        if (!back.empty()) for (auto& a : c.args) if (auto to = back.find(a); to != back.end() && (buildSetting(a) || moduleProgram(a) || (portProgram(a) && forPorts(path(file))))) {
            Command k;
            k.kind = "tool setting " + a;
            k.text = c.name;
            for (auto& x : c.args) k.text += " " + x;
            for (auto& v : to->second) if (v.line) { k.notes.push_back("the function gives it the value " + v.text); break; }
            k.decides = k.text;
            k.matters = k.text + " ${" + a + "}";
            k.line = c.line;
            k.function = c.function;
            k.condition = c.condition;
            k.again = c.again;
            out.push_back(std::move(k));
            break;
        }
        // f(OUTPUT a COMMANDS COMMAND x y), when f() puts its own list where the command stands and nobody can follow it there
        auto listed = [&] {
            if (!takesList.count(c.name)) return;
            auto keyword = [](const std::string& a) { return a.size() > 3 && a.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") == std::string::npos; };
            for (size_t i = 0; i + 1 < c.args.size(); ++i) {
                if (c.args[i] != "COMMAND") continue;
                Command k;
                size_t p = i + 1;
                // the first word can be a condition
                std::vector<std::string> line;
                // the program can be written like a keyword, but then it is not one of the usual ones
                for (; p < c.args.size() && (!keyword(c.args[p]) || (line.empty() && !commandWord(c.args[p]))); ++p) { k.text += (k.text.empty() ? "" : " ") + c.args[p]; if (!line.empty() || !startsWith(c.args[p], "$<")) line.push_back(c.args[p]); }
                i = p - 1;
                // $<1:program> on its own is one
                if (k.text.find(':') != std::string::npos && line.empty()) line.push_back(k.text);
                if (line.empty()) continue;
                for (size_t q = 0; q + 1 < line.size(); ++q) if (line[q] == "-E") { if (fileOperation(line[q + 1]) && std::none_of(line.begin() + static_cast<long>(q) + 2, line.end(), shellWord)) k.cls = Command::Class::files; break; }
                k.kind = c.name + "()";
                k.line = c.line;
                k.function = c.function;
                k.condition = c.condition;
            k.again = c.again;
                k.decides = k.text;
                k.notes.push_back("a function of this project that makes a command of what is behind COMMAND");
                out.push_back(std::move(k));
            }
        };
        auto it = w.find(c.name);
        if (it == w.end()) { listed(); continue; }
        // the first one that says something is enough, the text is the same for all
        const Wrapper* best = nullptr;
        std::string matters;
        for (auto& x : it->second) {
            // the function's own command is judged where it stands, here only what this call decides
            if (relevant(file, c, x, x.program, false).empty() && relevant(file, c, x, x.folder, false).empty() && !hasOption(relevant(file, c, x, x.text, false))) {
                // a/../../b is more than a name
                bool leaves = false;
                if (const std::string name = relevant(file, c, x, x.name, false); !name.empty()) for (auto& t : filled(file, name)) leaves = leaves || t.find_first_of("/\\") != std::string::npos || t.find("..") != std::string::npos;
                if (!leaves) continue;
            }
            std::string t = relevant(file, c, x, x.text, true);
            if (!best || t.size() > matters.size()) { best = &x; matters = std::move(t); }
        }
        if (!best) { listed(); continue; }
        if (best->cls == Command::Class::download && (best->text.all || !best->text.names.empty())) {
            // named arguments, but none of them looks like an address
            std::string t = matters;
            bool worked = false;
            for (auto& [n, vs] : behind(file, t)) for (auto& v : vs) { t += " " + v.text; worked = worked || v.worked; }
            // from the environment, from a file that is read, or from nowhere: that can be any address
            std::set<std::string> done;
            if (t.find_first_of("/:") == std::string::npos && t.find("$ENV{") == std::string::npos && !worked && unresolved(file, matters, done, c.function >= 0 ? &e.functions[static_cast<size_t>(c.function)] : nullptr).empty()) continue;
        }
        Command k;
        k.kind = c.name + "()";
        k.by = best->kind;
        for (auto& a : c.args) k.text += (k.text.empty() ? "" : " ") + a;
        k.line = c.line;
        k.cls = best->cls == Command::Class::files ? Command::Class::files : best->cls;
        k.need = Command::Need::nothing;
        k.function = c.function;
        k.condition = c.condition;
            k.again = c.again;
        k.matters = matters;
        k.decides = relevant(file, c, *best, best->program, false);
        k.notes.push_back("a function of this project, its arguments end up in " + best->kind + " at " + best->where);
        out.push_back(std::move(k));
    }
    for (auto& c : out) {
        judge(file, c, w);
        // one of the values that were not tried can be the one that counts
        const bool waits = c.need == Command::Need::place;
        if (!waits || !tooMany(file, c.decides)) continue;
        // but a list of a thousand headers is no reason to ask
        auto could = [](const std::string& t) {
            const std::string l = lower(t);
            for (auto* part : {".git", "/hooks", "~", "$env{home", "$env{userprofile", "$env{appdata", "$(home", "$(userprofile", "$(appdata"}) if (l.find(part) != std::string::npos) return true;
            return false;
        };
        if (std::none_of(c.values.begin(), c.values.end(), [&](auto& x) { return std::any_of(x.second.begin(), x.second.end(), [&](const Value& v) { return could(v.text); }); })) continue;
        c.need = Command::Need::nothing;
        c.unknown = true;
        c.notes.insert(c.notes.begin(), "its variables can be filled in in more ways than are tried here");
    }
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Command& c) {
        if (c.need == Command::Need::outside || c.need == Command::Need::script || c.need == Command::Need::options || c.need == Command::Need::handed || c.need == Command::Need::place) return true;
        if (c.need == Command::Need::value) return c.values.empty();
        if (c.need != Command::Need::list) return false;
        // the word comes from a call
        if (c.function >= 0 && c.function < static_cast<int>(e.functions.size()) && getsCommand.count(e.functions[static_cast<size_t>(c.function)].name)) return false;
        for (auto& [n, vs] : c.values)
            for (auto& v : vs) for (auto& x : words(v.text)) if (x == "COMMAND") return false;
        return true;
    }), out.end());
    // what was seen in the plain way says it better. Work on files only does for other work on files.
    std::set<std::pair<int, std::string>> plain, copies, again;
    for (auto& c : out) if (!c.again && (c.text + c.decides + c.folder).find('$') != std::string::npos) (c.cls == Command::Class::files ? copies : plain).emplace(c.line, c.kind);
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Command& c) {
        return c.again && (plain.count({c.line, c.kind}) || (c.cls == Command::Class::files && copies.count({c.line, c.kind})) || !again.emplace(c.line, c.kind + '\x1f' + c.text).second);
    }), out.end());
    std::stable_sort(out.begin(), out.end(), [](const Command& a, const Command& b) { return a.line < b.line; });
    return out;
}
