// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "dependencies.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <thread>
#include <tuple>

#include "check.hpp"
#include "limits.hpp"
#include "text.hpp"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

static const std::set<std::string> hosts{"github.com", "gitlab.com", "bitbucket.org", "codeberg.org"};
static const char* const hostNames = "github.com, gitlab.com, bitbucket.org and codeberg.org";

static std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}

// ---- addresses and versions ----

static bool plain(const std::string& s, std::string_view also) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [&](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || also.find(c) != std::string_view::npos; });
}
// The host and the parts of the path, or nothing
static std::vector<std::string> parts(const std::string& address) {
    if (address.size() > 500 || lower(address.substr(0, 8)) != "https://") return {};
    std::vector<std::string> out;
    for (size_t i = 8; i <= address.size();) {
        const size_t e = std::min(address.find('/', i), address.size());
        const std::string one = address.substr(i, e - i);
        i = e + 1;
        if (one.empty() && e == address.size() && !out.empty()) break;  // a slash at the end
        // no user, no port, no query, and no .. either
        if (!plain(one, "._-+") || one[0] == '.' || (one[0] == '-' && one != "-")) return {};
        out.push_back(one);
    }
    if (!out.empty()) out[0] = lower(out[0]);
    return out;
}
static std::string joined(const std::vector<std::string>& p, size_t from, size_t to) {
    std::string o;
    for (size_t i = from; i < to; ++i) o += (i == from ? "" : "/") + p[i];
    return o;
}

std::string knownAddress(const std::string& address) {
    auto p = parts(address);
    if (p.size() < 3 || !hosts.count(p[0]) || std::count(p.begin(), p.end(), "-")) return "";
    // groups of GitLab can have groups in them
    if (p.size() > (p[0] == "gitlab.com" ? 12u : 3u)) return "";
    if (endsWith(p.back(), ".git")) p.back().resize(p.back().size() - 4);
    return p.back().empty() ? "" : "https://" + joined(p, 0, p.size());
}

std::pair<std::string, std::string> behindArchive(const std::string& address) {
    const auto p = parts(address);
    auto bare = [](std::string s) {
        for (auto* end : {".tar.gz", ".tgz", ".tar.bz2", ".tar", ".zip"}) if (endsWith(s, end)) { s.resize(s.size() - std::string_view(end).size()); break; }
        return s;
    };
    if (p.size() > 4 && p[0] == "github.com" && p[3] == "archive") return {"https://" + joined(p, 0, 3), bare(joined(p, 4, p.size()))};
    if (p.size() > 4 && p[0] == "codeload.github.com") return {"https://github.com/" + joined(p, 1, 3), joined(p, 4, p.size())};
    if (!p.empty() && p[0] == "gitlab.com") {
        const auto dash = std::find(p.begin(), p.end(), "-");
        const auto at = static_cast<size_t>(dash - p.begin());
        if (at > 2 && at + 3 < p.size() && p[at + 1] == "archive") return {"https://" + joined(p, 0, at), joined(p, at + 2, p.size() - 1)};
    }
    return {};
}

bool plainVersion(const std::string& v) {
    return v.size() <= 200 && plain(v, "._-+/") && v[0] != '-' && v[0] != '+' && v[0] != '.' && v[0] != '/' && v.back() != '/' && v.back() != '.' &&
        v.find("..") == std::string::npos && v.find("//") == std::string::npos && v.find("/.") == std::string::npos && !endsWith(v, ".lock");
}
static bool hex(const std::string& s) { return !s.empty() && s.find_first_not_of("0123456789abcdef") == std::string::npos; }
static bool commitId(const std::string& s) { return (s.size() == 40 || s.size() == 64) && hex(s); }

// ---- submodules ----

// git@github.com:a/b.git and ssh://git@github.com/a/b.git are the same place as https://github.com/a/b.git, and that one needs no key
static std::string overHttps(std::string a) {
    for (auto& h : hosts) for (const std::string& head : {"git@" + h + ":", "ssh://git@" + h + "/", "git://" + h + "/", "http://" + h + "/"})
        if (startsWith(a, head)) return "https://" + h + "/" + a.substr(head.size());
    return a;
}

static const std::string twice = "\n";  // no address has a line break

void findModules(Git& git, const std::string& from, const std::string& to, Report& r) {
    if (std::none_of(r.bumps.begin(), r.bumps.end(), [](const Bump& b) { return !b.said.empty(); })) return;
    std::string own = overHttps(git.origin());
    // actions can leave a token in it
    if (const size_t at = own.find('@'), slash = own.find('/', 8); startsWith(own, "https://") && at < slash) own.erase(8, at - 7);
    bool all = true;  // whether git could read it
    auto addresses = [&](const std::string& tree) {
        std::map<std::string, std::string> path, url, out;
        // git takes one of two values or sections for the same folder, and not every git the same one
        auto one = [](std::map<std::string, std::string>& all, const std::string& key, const std::string& value) {
            if (const auto [it, first] = all.emplace(key, value); !first && it->second != value) it->second = twice;
        };
        for (auto& e : git.list(tree, ".gitmodules")) if (e.path == ".gitmodules" && startsWith(e.mode, "100")) try {
            for (auto& [key, value] : git.settings(e.id)) {
                if (!startsWith(key, "submodule.")) continue;
                if (endsWith(key, ".path")) one(path, key.substr(0, key.size() - 5), value);
                if (endsWith(key, ".url")) one(url, key.substr(0, key.size() - 4), value);
            }
        } catch (const GitError&) { all = false; }
        // a folder that is named twice in one section can be either of them
        if (std::any_of(path.begin(), path.end(), [](auto& p) { return p.second == twice; })) for (auto& [name, a] : url) a = twice;
        for (auto& [name, p] : path) {
            std::string a = url[name];
            if (startsWith(a, "./") || startsWith(a, "../")) {
                std::string base = knownAddress(own);
                while (startsWith(a, "./") || startsWith(a, "../")) {
                    const bool up = a[1] == '.';
                    a.erase(0, up ? 3 : 2);
                    if (up) base.resize(std::min(base.size(), base.rfind('/') == std::string::npos ? 0 : base.rfind('/')));
                }
                a = base + "/" + a;
            }
            one(out, p, a == twice ? a : overHttps(a));
        }
        return out;
    };
    auto old = addresses(from), now = addresses(to);
    std::set<std::string> moved;
    for (auto& b : r.bumps) if (!b.said.empty()) {
        moved.insert(b.name);
        b.to = now.count(twice) ? twice : now[b.name];
        b.from = old.count(twice) ? twice : old[b.name];
        if (b.before.empty()) b.why = "it is new, so there is nothing to compare it with. --folder lists all that it runs";
        else if (b.to.empty()) b.why = ".gitmodules does not say where it comes from";
        else if (b.to == twice || b.from == twice) b.why = ".gitmodules says more than one thing about where it comes from";
        else if (b.from.empty()) b.from = b.to;
        for (auto* a : {&b.to, &b.from}) if (*a == twice) a->clear();
    }
    // it was read by now, and what it says about the others is the same as before
    if (all && std::all_of(now.begin(), now.end(), [&](auto& n) { return moved.count(n.first) || (old[n.first] == n.second && n.second != twice); })) std::erase(r.beyond, modulesUnread(".gitmodules"));
}

// ---- the folder ----

namespace {
// The folder that has to go, for whoever ends this program
std::mutex around;
fs::path apart;

bool wipe(const fs::path& p) {
    if (p.empty()) return true;
    for (int i = 0; i < 50; ++i) {
        std::error_code ec;
#ifdef _WIN32
        // git makes its objects read-only
        for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code one;
            if (!it->is_symlink(one)) fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, one);
        }
#endif
        fs::remove_all(p, ec);
        if (!fs::exists(fs::symlink_status(p, ec))) return true;
        // somebody else can still have a file open, such as a scanner
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::fprintf(stderr, "rsbuildruns: could not delete %s\n", printable(utf8(p)).c_str());
    return false;
}

void putAway() {
    // never given back, so that nothing starts after this
    static std::unique_lock<std::mutex> held, here;
    held = Git::stopOnline();
    here = std::unique_lock<std::mutex>(around);
    wipe(apart);
}

class Folder {
public:
    Folder() {
        const fs::path in = fs::temp_directory_path();
        const std::lock_guard<std::mutex> l(around);
#ifdef _WIN32
        std::random_device rd;
        char name[40];
        std::snprintf(name, sizeof name, "rsbuildruns-%08x%08x", static_cast<unsigned>(rd()), static_cast<unsigned>(rd()));
        at = in / name;
        // false when there is one already, which would be somebody else's
        if (!fs::create_directory(at)) throw GitError("cannot make a folder in " + utf8(in));
#else
        std::string name = (in / "rsbuildruns-XXXXXX").string();
        if (!mkdtemp(name.data())) throw GitError("cannot make a folder in " + in.string());
        at = name;
#endif
        apart = at;
        std::error_code ec;
        if (fs::create_directory(at / "home", ec)) return;
        wipe(at);
        apart.clear();
        throw GitError("cannot make a folder in " + utf8(in));
    }
    ~Folder() {
        const std::lock_guard<std::mutex> l(around);
        wipe(at);
        apart.clear();
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    fs::path at;
};

size_t bytes(const fs::path& p) {
    size_t all = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code one;
        if (it->is_regular_file(one)) if (const auto n = it->file_size(one); !one) all += n;
    }
    return all;
}
}  // namespace

#ifdef _WIN32
static BOOL WINAPI stopped(DWORD) {
    putAway();
    return FALSE;  // and then Windows ends the program
}
#endif

void deleteWhenStopped() {
    beforeTheEnd(putAway);
#ifdef _WIN32
    SetConsoleCtrlHandler(stopped, TRUE);
#else
    static sigset_t these;
    sigemptyset(&these);
    for (int s : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) {
        struct sigaction now{};
        // nohup has SIGHUP ignored, and that is how it stays
        if (sigaction(s, nullptr, &now) == 0 && now.sa_handler != SIG_IGN) sigaddset(&these, s);
    }
    // every thread that starts after this has them blocked as well, so only the one that waits gets them
    pthread_sigmask(SIG_BLOCK, &these, nullptr);
    std::thread([] {
        int s = 0;
        if (sigwait(&these, &s) != 0) return;
        putAway();
        std::signal(s, SIG_DFL);
        sigset_t one;
        sigemptyset(&one);
        sigaddset(&one, s);
        pthread_sigmask(SIG_UNBLOCK, &one, nullptr);
        raise(s);
        _exit(128 + s);
    }).detach();
#endif
}

// ---- fetching ----

namespace {
using Clock = std::chrono::steady_clock;

struct Fetcher {
    const Way& way;
    fs::path dir;
    Clock::time_point end;
    std::string why = {};  // what stopped it

    bool git(const std::vector<std::string>& args, std::string* said = nullptr, const std::string& input = {}) {
        const Git::Said s = Git::online(utf8(dir), args, input, way.protocol, [&] {
            if (Clock::now() >= end) why = "fetching it takes too long";
            else if (bytes(dir) >> 20 >= way.megabytes) why = "it is larger than " + std::to_string(way.megabytes) + " MB";
            return why.empty();
        });
        if (said) *said = s.text;
        return why.empty() && s.code == 0;
    }
    std::string failed(const std::string& what) const { return why.empty() ? what : why; }
};

struct Wanted {
    std::string address, version;  // as they are written at first
    bool tag = true, branch = true;
    std::string id = {};
};

// What is to be fetched, or why it cannot be
std::string prepare(Wanted& w) {
    if (w.address.find('$') != std::string::npos || w.version.find('$') != std::string::npos) return "its address or version depends on a variable that nothing here sets";
    if (const auto [address, version] = behindArchive(w.address); !address.empty()) { w.address = address; w.version = version; }
    else if (w.address.find("/releases/download/") != std::string::npos) return "it is a file that was uploaded to a release, and git does not have that one";
    w.address = knownAddress(overHttps(w.address));
    if (w.address.empty()) return std::string("its address is not https:// with a repository on ") + hostNames;
    auto cut = [&](const char* head, bool tag) {
        if (!startsWith(w.version, head)) return false;
        w.version.erase(0, std::string_view(head).size());
        (tag ? w.branch : w.tag) = false;
        return true;
    };
    cut("refs/tags/", true) || cut("refs/heads/", false) || cut("refs/remotes/origin/", false) || cut("origin/", false);
    if (w.version.empty()) { w.version = "master"; w.tag = false; }  // as CMake does it
    if (!plainVersion(w.version) || startsWith(w.version, "refs/")) return "its version is not the plain name of a tag, a branch or a commit";
    if (commitId(w.version)) w.id = w.version;
    return "";
}

// The commit that the host has for a name right now. Only that id is fetched afterwards.
std::string resolve(Fetcher& f, const std::string& url, Wanted& w) {
    if (!w.id.empty()) return "";
    std::string said;
    const std::string tag = "refs/tags/" + w.version, branch = "refs/heads/" + w.version;
    if (!f.git({"ls-remote", "--quiet", "--", url, tag, branch}, &said)) return f.failed("its host did not say which versions there are. A repository that is private, renamed or gone looks the same from here");
    std::string ids[2];
    for (size_t i = 0; i < said.size();) {
        const size_t e = std::min(said.find('\n', i), said.size()), tab = said.find('\t', i);
        if (tab < e) for (int k : {0, 1}) if (said.compare(tab + 1, e - tab - 1, k ? branch : tag) == 0) ids[k] = said.substr(i, tab - i);
        i = e + 1;
    }
    if (!w.tag) ids[0].clear();
    if (!w.branch) ids[1].clear();
    if (!ids[0].empty() && !ids[1].empty() && ids[0] != ids[1]) return "'" + w.version + "' is the name of a tag and of a branch there, and they are not the same";
    w.id = ids[0].empty() ? ids[1] : ids[0];
    if (!commitId(w.id)) return "there is no tag or branch '" + w.version + "'" + (hex(w.version) ? ". It looks like the start of a commit id, and only a whole one can be fetched" : "");
    return "";
}

// Compares the two versions, or says why not
std::string compared(Fetcher& f, Wanted& was, Wanted& now, const std::string& name, const std::string& accepted, std::shared_ptr<const Report>& out) {
    std::error_code ec;
    if (!fs::create_directory(f.dir, ec)) return "there is no folder for it";
    if (!f.git({"init", "--quiet", "--template="})) return f.failed("git could not make a repository for it");
    const std::string from = f.way.to(was.address), to = f.way.to(now.address);
    for (auto [w, url] : {std::pair{&was, &from}, {&now, &to}}) if (const std::string why = resolve(f, *url, *w); !why.empty()) return why;
    if (was.id == now.id) return "both versions are the same commit";

    // the names of all files first, and then the few that are read
    std::vector<std::string> fetch{"fetch", "--quiet", "--depth=1", "--no-tags", "--no-recurse-submodules", "--filter=blob:none", "--"};
    auto with = [&](std::vector<std::string> ids) { auto all = fetch; all.insert(all.end(), ids.begin(), ids.end()); return all; };
    const char* const gone = "it could not be fetched. A commit that is no longer there and a repository that is private, renamed or gone look the same from here";
    if (from == to ? !f.git(with({to, was.id, now.id})) : !f.git(with({from, was.id})) || !f.git(with({to, now.id}))) return f.failed(gone);

    Git git(utf8(f.dir));
    const std::string a = git.tree(was.id), b = git.tree(now.id);
    std::set<std::string> ids[2];
    for (int k : {0, 1}) for (auto& e : git.list(k ? b : a)) if (e.mode == "120000" || (startsWith(e.mode, "100") && buildFile(e.path))) ids[k].insert(e.id);
    size_t sources = 0;
    for (auto& c : git.changed(a, b)) if (endsWith(lower(c.newPath), ".cs") && ++sources <= 2000) {
        if (!c.added() && startsWith(c.oldMode, "100")) ids[0].insert(c.oldId);
        if (!c.deleted() && startsWith(c.newMode, "100")) ids[1].insert(c.newId);
    }
    // without --depth, which would ask for the commits again
    std::erase(fetch, "--depth=1");
    fetch.insert(fetch.end() - 1, "--stdin");
    auto files = [&](const std::string& url, const std::set<std::string>& want) {
        std::string lines;
        for (auto& id : want) lines += id + "\n";
        auto all = fetch;
        all.push_back(url);
        return want.empty() || f.git(all, nullptr, lines);
    };
    if (from == to) { ids[1].merge(ids[0]); ids[0].clear(); }
    if (!files(from, ids[0]) || !files(to, ids[1])) return f.failed("its build files could not be fetched");

    ReadCache cache;
    out = std::make_shared<const Report>(checkWithin(git, a, b, cache, accepted, name + " from " + now.address));
    return "";
}
}  // namespace

void lookInto(Report& r, const std::string& accepted, const Way& way) {
    r.lookedInto = true;
    std::optional<Folder> folder;
    const auto end = Clock::now() + way.all;
    size_t n = 0;
    std::map<std::tuple<std::string, std::string, std::string, std::string>, std::string> done;
    for (auto& bump : r.bumps) {
        Dependency d{std::move(bump), nullptr};
        Bump& b = d.bump;
        Wanted was{b.from, b.before}, now{b.to, b.after};
        if (b.why.empty()) b.why = prepare(now);
        if (b.why.empty()) if (b.why = prepare(was); !b.why.empty()) b.why = "of the version before, " + b.why;
        if (b.why.empty()) {
            b.from = was.address;
            b.to = now.address;
            // an archive has its version in the address
            if (b.before.empty()) b.before = was.version;
            if (b.after.empty()) b.after = now.version;
            const auto [same, first] = done.emplace(std::tuple{was.address, was.version, now.address, now.version}, b.name);
            if (!first) b.why = "the same as " + same->second + ", which is listed already";
            else if (++n > way.most) b.why = "only " + std::to_string(way.most) + " of them are looked into at a time";
            else if (Clock::now() >= end) b.why = "fetching the others took too long";
        }
        if (b.why.empty()) try {
            if (!folder) {
                folder.emplace();
                Git::forget(utf8(folder->at / "home"));
            }
            Fetcher f{way, folder->at / std::to_string(n), std::min(end, Clock::now() + way.one)};
            b.why = compared(f, was, now, b.name, accepted, d.report);
            wipe(f.dir);
        } catch (const std::exception& e) { b.why = e.what(); }
        if (d.report && !b.said.empty()) std::erase(r.beyond, b.said);
        r.dependencies.push_back(std::move(d));
    }
    r.bumps.clear();
}
