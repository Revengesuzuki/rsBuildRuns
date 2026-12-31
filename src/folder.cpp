// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "folder.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <system_error>

#include "check.hpp"
#include "text.hpp"

namespace fs = std::filesystem;

static std::string utf8(const fs::path& p) {
#ifdef _WIN32
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
#else
    return p.string();  // the bytes as they are, whatever they mean
#endif
}
static fs::path fromUtf8(const std::string& s) {
#ifdef _WIN32
    return fs::path(std::u8string(s.begin(), s.end())).make_preferred();
#else
    return s;
#endif
}

enum class Kind { file, folder, link, other, unknown };
static Kind kindOf(const fs::directory_entry& e) {
    std::error_code ec;
    const fs::file_status s = e.symlink_status(ec);
    if (ec) return Kind::unknown;
#ifdef _MSC_VER
    // it leads somewhere else like a link
    if (s.type() == fs::file_type::junction) return Kind::link;
#endif
    return fs::is_symlink(s) ? Kind::link : fs::is_directory(s) ? Kind::folder : fs::is_regular_file(s) ? Kind::file : Kind::other;
}

// Where a link leads. One that names a place in this folder from the top of the disk, as junctions do, is told from where it lies.
static std::string target(const fs::path& link, const std::string& name, const std::string& top) {
    std::error_code ec;
    std::string to = utf8(fs::read_symlink(link, ec));
    if (ec) return "/";  // counts as one that leads out
    std::string all = to;
    for (auto* start : {"//?/", "/?" "?/", "\\?" "?\\"}) if (startsWith(all, start)) all.erase(0, 4);
#ifdef _WIN32
    const bool in = startsWith(lower(all) + "/", lower(top) + "/");
#else
    const bool in = startsWith(all + "/", top + "/");
#endif
    if (!in) return to;
    std::string back = ".";
    for (char c : name) if (c == '/') back += "/..";
    return back + all.substr(top.size());
}

// A little more than what is read of a file at most, so that one too many can be told
static constexpr size_t mostOfFile = (16u << 20) + 1;
static constexpr size_t mostFiles = 1000000;

static std::string content(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw FileError("cannot be opened");
    std::string s;
    char b[65536];
    while (s.size() < mostOfFile && in.read(b, sizeof b).gcount() > 0) s.append(b, static_cast<size_t>(in.gcount()));
    if (in.bad()) throw FileError("cannot be read to its end");
    return s;
}

// A branch or a tag can be called a.cmake, and git keeps files of that name in refs and logs. All they hold is ids of commits.
static bool branch(const fs::path& p, const std::string& name) {
    if ((name.find("/refs/") == std::string::npos && !startsWith(name, "refs/")) || !buildFile(name)) return false;
    std::ifstream in(p, std::ios::binary);
    std::string start(41, '\0');
    if (!in.read(start.data(), 41)) return false;
    // logs has more in a line behind it, all of it written by git
    std::error_code ec;
    return start.find_first_not_of("0123456789abcdef") >= 40 && (start[40] == '\n' ? fs::file_size(p, ec) == 41 : start[40] == ' ' && (("/" + name).find("/logs/") != std::string::npos));
}

Folder::Folder(const std::string& path) {
    std::error_code ec;
    top = fs::canonical(fromUtf8(path), ec);
    if (ec || !fs::is_directory(top, ec)) throw GitError("there is no folder '" + path + "'");
    const std::string all = utf8(top);
#ifdef _WIN32
    // paths longer than 260 letters need this in front
    if (const std::wstring w = top.native(); w.rfind(L"\\\\", 0) != 0) top = L"\\\\?\\" + w;
#endif
    std::vector<std::string> todo{""};
    while (!todo.empty()) {
        const std::string name = std::move(todo.back());
        todo.pop_back();
        const fs::path at = name.empty() ? top : top / fromUtf8(name);
        fs::directory_iterator it(at, ec);
        if (ec) { unread.push_back({name.empty() ? "." : name, 0, "a folder that cannot be listed"}); continue; }
        bool head = false, config = false, objects = false;
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            std::string file;
            try { file = utf8(it->path().filename()); }
            catch (const std::system_error&) { unread.push_back({name.empty() ? "." : name, 0, "a name in this folder is no text"}); continue; }
            const std::string full = name.empty() ? file : name + "/" + file, id = ":" + full;
            const Kind kind = kindOf(*it);
            const std::string l = lower(file);
            head = head || l == "head";
            config = config || l == "config";
            objects = objects || l == "objects" || l == "commondir";
            if (kind == Kind::folder) todo.push_back(full);
            else if (kind == Kind::link) {
                links.emplace(full, target(it->path(), full, all));
                files.push_back({"120000", id, full});
            } else if (kind == Kind::file && !branch(it->path(), full)) files.push_back({"100644", id, full});
            else if (kind == Kind::unknown) unread.push_back({full, 0, "this system does not say what it is"});
            else if (kind == Kind::other && buildFile(full)) unread.push_back({full, 0, "not a plain file"});
            if (files.size() + todo.size() > mostFiles) throw GitError("there are more than a million files in this folder, so it was not checked");
        }
        if (ec) unread.push_back({name.empty() ? "." : name, 0, "a folder that cannot be listed to its end"});
        // .git, or one that lies among the files. Git takes that for the repository of everything in it.
        if (head && config && objects) repository(at, name.empty() ? "." : name);
    }
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.path < b.path; });
}

std::vector<ChangedFile> Folder::changed(const std::string&, const std::string&, const std::vector<std::string>&) {
    std::vector<ChangedFile> out;
    out.reserve(files.size());
    for (auto& f : files) out.push_back({"000000", f.mode, "0", f.id, 'A', f.path, f.path});
    return out;
}

std::vector<Source::Entry> Folder::list(const std::string&, const std::string& path) {
    if (path.empty()) return files;
    const auto it = std::lower_bound(files.begin(), files.end(), path, [](const Entry& e, const std::string& p) { return e.path < p; });
    return it != files.end() && it->path == path ? std::vector<Entry>{*it} : std::vector<Entry>{};
}

std::string Folder::blob(const std::string& id) {
    const std::string path = id.substr(1);
    if (const auto l = links.find(path); l != links.end()) return l->second;
    return content(top / fromUtf8(path));
}

void Folder::repository(const fs::path& at, const std::string& name) {
    std::error_code ec;
    // git follows a link here, and this does not
    auto linked = [&](const std::string& file) {
        if (kindOf(fs::directory_entry(at / file, ec)) != Kind::link) return false;
        unread.push_back({name + "/" + file, 0, "a link in the place of what git reads"});
        return true;
    };
    for (const std::string file : {"config", "config.worktree"}) if (!linked(file) && fs::is_regular_file(at / file, ec)) try {
        for (auto& c : gitSettings(content(at / file))) {
            ofGit.push_back(c);
            ofGit.back().file = name + "/" + file;
        }
    } catch (const FileError& e) { unread.push_back({name + "/" + file, 0, e.what()}); }
    std::vector<std::string> hooks;
    if (!linked("hooks")) for (fs::directory_iterator it(at / "hooks", ec), end; !ec && it != end; it.increment(ec))
        if (const fs::path file = it->path().filename(); (!file.has_extension() || file.extension() == ".exe") && kindOf(*it) != Kind::folder) hooks.push_back(utf8(file));
    std::sort(hooks.begin(), hooks.end());
    for (auto& h : hooks) {
        Command c;
        c.file = name + "/hooks/" + h;
        c.kind = "git hook";
        c.text = h;
        c.notes.push_back("git starts it by itself. What is in it was not read");
        ofGit.push_back(std::move(c));
    }
}

std::vector<Command> gitSettings(const std::string& text) {
    std::vector<Command> out;
    std::string section, sub;
    auto one = [&](const std::string& key, const std::string& value, int line) {
        const std::string k = lower(key), full = section + (sub.empty() ? "" : "." + sub) + "." + key;
        const std::string v = lower(value);
        auto is = [&](std::initializer_list<const char*> names) { return std::any_of(names.begin(), names.end(), [&](const char* n) { return k == n; }); };
        const std::string& s = section;
        const bool starts = (s == "core" && is({"hookspath", "sshcommand", "pager", "editor", "askpass", "gitproxy", "alternaterefscommand"})) ||
            // on and off mean the one that is built in
            (s == "core" && k == "fsmonitor" && v != "true" && v != "false" && v != "1" && v != "0" && v != "yes" && v != "no" && v != "on" && v != "off" && !v.empty()) ||
            (s == "diff" && is({"external", "command", "textconv"})) || (s == "filter" && is({"clean", "smudge", "process"})) || (s == "merge" && k == "driver") ||
            ((s == "mergetool" || s == "difftool" || s == "browser" || s == "man") && is({"cmd", "path"})) || (s == "gpg" && is({"program", "defaultkeycommand"})) ||
            (s == "credential" && k == "helper") || (s == "alias" && startsWith(value, "!")) || (s == "sequence" && k == "editor") || (s == "interactive" && k == "difffilter") ||
            (s == "uploadpack" && k == "packobjectshook") || (s == "remote" && (is({"uploadpack", "receivepack", "vcs"}) || (is({"url", "pushurl"}) && startsWith(v, "ext::")))) ||
            (s == "submodule" && k == "update" && startsWith(value, "!")) || (s == "trailer" && is({"command", "cmd"})) || (s == "hook" && k == "command") || (s == "pager" && v != "true" && v != "false") ||
            ((s == "include" || s == "includeif") && k == "path");
        if (!starts || value.empty()) return;
        Command c;
        c.kind = "git setting " + full;
        c.text = tidy(value);
        c.line = line;
        if (s == "include" || s == "includeif") c.notes.push_back("brings in more settings, which were not read");
        out.push_back(std::move(c));
    };
    int line = 1;
    for (size_t i = 0; i < text.size();) {
        // one line, with those that a backslash joins to it
        const int first = line;
        std::string key, value;
        auto blank = [&] { while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r')) ++i; };
        auto rest = [&] { while (i < text.size() && text[i] != '\n') ++i; };
        blank();
        if (i < text.size() && text[i] == '[') {
            section.clear(); sub.clear();
            for (++i; i < text.size() && text[i] != ']' && text[i] != '\n' && text[i] != '"'; ++i) if (text[i] != ' ' && text[i] != '\t') section += text[i];
            if (i < text.size() && text[i] == '"') for (++i; i < text.size() && text[i] != '"' && text[i] != '\n'; ++i) { if (text[i] == '\\' && i + 1 < text.size()) ++i; sub += text[i]; }
            // [diff.x] is an old way to write [diff "x"]
            if (const size_t dot = section.find('.'); sub.empty() && dot != std::string::npos) { sub = section.substr(dot + 1); section.resize(dot); }
            section = lower(section);
            while (i < text.size() && text[i] != ']' && text[i] != '\n') ++i;
            if (i < text.size() && text[i] == ']') ++i;
            blank();
        }
        if (i < text.size() && (text[i] == '#' || text[i] == ';')) rest();
        while (i < text.size() && text[i] != '=' && text[i] != '\n' && text[i] != ' ' && text[i] != '\t' && text[i] != '\r') key += text[i++];
        blank();
        if (i < text.size() && text[i] == '=') {
            ++i;
            blank();
            for (bool quoted = false; i < text.size() && text[i] != '\n'; ++i) {
                if (text[i] == '\\' && i + 1 < text.size()) {
                    if (text[i + 1] == '\r' && i + 2 < text.size() && text[i + 2] == '\n') ++i;
                    if (text[++i] == '\n') ++line;
                    else value += text[i] == 'n' ? '\n' : text[i] == 't' ? '\t' : text[i];
                } else if (text[i] == '"') quoted = !quoted;
                else if (!quoted && (text[i] == '#' || text[i] == ';')) { rest(); break; }
                else value += text[i];
            }
        } else rest();
        if (!key.empty()) one(key, value, first);
        if (i < text.size()) { ++i; ++line; }
    }
    return out;
}

Report checkFolder(const std::string& path) {
    Folder folder(path);
    ReadCache cache;
    Report r = check(folder, "", "", cache);
    r.whole = true;
    std::set<std::string> opened;
    for (auto& f : r.findings) {
        f.brought.clear();
        if (f.command.when == Command::When::opened) opened.insert(f.command.file + '\n' + f.command.text);
    }
    // a task that starts by itself can also be asked for, which says nothing more
    std::erase_if(r.findings, [&](const Finding& f) { return f.command.when == Command::When::asked && opened.count(f.command.file + '\n' + f.command.text); });
    for (auto& c : folder.ofGit) {
        Finding f;
        f.command = std::move(c);
        f.command.when = Command::When::opened;
        r.findings.push_back(std::move(f));
    }
    r.unread.insert(r.unread.end(), folder.unread.begin(), folder.unread.end());
    return r;
}
