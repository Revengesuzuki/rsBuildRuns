// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "git.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

// Git by its full path. Only whole folders in PATH count, because "." and an empty one stand for the folder this
// runs in, and what lies there comes from the repository that is looked at. Windows alone would even look there first.
static std::filesystem::path findGit() {
    using Path = std::filesystem::path;
#ifdef _WIN32
    const wchar_t* const all = _wgetenv(L"PATH");
    const wchar_t between = L';';
    const Path name = L"git.exe";
#else
    const char* const all = std::getenv("PATH");
    const char between = ':';
    const Path name = "git";
#endif
    const Path::string_type folders = all ? all : Path::string_type{};
    for (size_t at = 0; at <= folders.size();) {
        const size_t end = std::min(folders.find(between, at), folders.size());
        Path::string_type folder = folders.substr(at, end - at);
        at = end + 1;
#ifdef _WIN32
        std::erase(folder, L'"');
#endif
        const Path file = Path(folder) / name;
        std::error_code ec;
        if (!file.is_absolute() || !std::filesystem::is_regular_file(file, ec)) continue;
#ifndef _WIN32
        if (access(file.c_str(), X_OK) != 0) continue;
#endif
        return file;
    }
    throw GitError("cannot start git, no folder in PATH has it");
}

// Files of a commit can look like a repository, HEAD and objects and a config of their own. Git takes the first it
// finds on its way up, so in such a folder the answers, and the settings, would come from whoever wrote that commit.
static void ownRepository(const std::string& dir) {
    namespace fs = std::filesystem;
    if (std::getenv("GIT_DIR")) return;
    std::error_code ec;
    fs::path at = fs::canonical(fs::path(std::u8string(dir.begin(), dir.end())), ec), inside;
    if (ec) return;  // git says what is wrong with it
    // git takes a HEAD that is a link to nothing, as long as it says refs/heads/x
    auto lies = [&](const fs::path& p) { return fs::exists(fs::symlink_status(p, ec)); };
    for (;; at = at.parent_path()) {
        if (lies(at / ".git")) break;
        if (lies(at / "HEAD") && (lies(at / "objects") || lies(at / "commondir"))) inside = at;
        if (at == at.parent_path()) return;
    }
    if (!inside.empty() && inside != at / ".git") throw GitError("the files in this folder look like a repository inside of another one, so git would read the wrong one. Start from the top folder");
}

#ifdef _WIN32
static std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
// The quoting CommandLineToArgvW undoes
static std::wstring quoted(const std::wstring& a) {
    std::wstring o = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; continue; }
        o.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        o += c;
    }
    o.append(slashes * 2, L'\\');
    return o + L"\"";
}

// Whoever stops this program in the middle stops git with it. Windows ends all in a job when its last handle is gone.
static HANDLE together() {
    static const HANDLE job = [] {
        const HANDLE j = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION how{};
        how.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (j) SetInformationJobObject(j, JobObjectExtendedLimitInformation, &how, sizeof how);
        return j;
    }();
    return job;
}

struct Git::Child {
    HANDLE process = nullptr, in = nullptr, out = nullptr;
    Child(const std::filesystem::path& program, const std::vector<std::string>& args) {
        std::wstring line;
        for (auto& a : args) line += (line.empty() ? L"" : L" ") + quoted(wide(a));
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE inRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &in, &sa, 0) || !CreatePipe(&out, &outWrite, &sa, 0)) throw GitError("cannot create a pipe");
        SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = inRead;
        si.hStdOutput = outWrite;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        const BOOL ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (!ok) { CloseHandle(in); CloseHandle(out); throw GitError("cannot start git, is it installed?"); }
        // before it runs, since the git.exe in PATH starts another one
        if (together()) AssignProcessToJobObject(together(), pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        process = pi.hProcess;
    }
    size_t read(char* b, size_t n) {
        DWORD got = 0;
        return ReadFile(out, b, static_cast<DWORD>(n), &got, nullptr) ? got : 0;
    }
    bool write(const std::string& s) {
        DWORD put = 0;
        return WriteFile(in, s.data(), static_cast<DWORD>(s.size()), &put, nullptr) && put == s.size();
    }
    int finish() {
        if (in) { CloseHandle(in); in = nullptr; }
        if (!process) return -1;
        WaitForSingleObject(process, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(process, &code);
        CloseHandle(process);
        CloseHandle(out);
        process = nullptr;
        return static_cast<int>(code);
    }
    ~Child() { finish(); }
};
#else
struct Git::Child {
    pid_t pid = -1;
    int in = -1, out = -1;
    Child(const std::filesystem::path& program, const std::vector<std::string>& args) {
        int a[2], b[2];
        if (pipe(a) != 0) throw GitError("cannot create a pipe");
        if (pipe(b) != 0) { close(a[0]); close(a[1]); throw GitError("cannot create a pipe"); }
        std::vector<char*> argv;
        for (auto& x : args) argv.push_back(const_cast<char*>(x.c_str()));
        argv.push_back(nullptr);
#ifdef __linux__
        const pid_t self = getpid();
#endif
        pid = fork();
        if (pid == 0) {
#ifdef __linux__
            // git ends with this program. Elsewhere it ends by itself once nobody reads what it says.
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (getppid() != self) _exit(127);
#endif
            dup2(a[0], 0);
            dup2(b[1], 1);
            for (int fd : {a[0], a[1], b[0], b[1]}) close(fd);
            execv(program.c_str(), argv.data());
            _exit(127);
        }
        close(a[0]);
        close(b[1]);
        in = a[1];
        out = b[0];
        // so the next child does not hold these open
        fcntl(in, F_SETFD, FD_CLOEXEC);
        fcntl(out, F_SETFD, FD_CLOEXEC);
        if (pid < 0) { close(in); close(out); throw GitError("cannot start git"); }
    }
    size_t read(char* p, size_t n) {
        for (;;) {
            const ssize_t r = ::read(out, p, n);
            if (r >= 0) return static_cast<size_t>(r);
            if (errno != EINTR) return 0;
        }
    }
    bool write(const std::string& s) {
        size_t done = 0;
        while (done < s.size()) {
            const ssize_t r = ::write(in, s.data() + done, s.size() - done);
            if (r > 0) done += static_cast<size_t>(r);
            else if (errno != EINTR) return false;
        }
        return true;
    }
    int finish() {
        if (in >= 0) { close(in); in = -1; }
        if (pid < 0) return -1;
        close(out);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        pid = -1;
        return WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    }
    ~Child() { finish(); }
};
#endif

static void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

Git::Git(std::string d) : dir(std::move(d)), program(findGit()) {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    // Do not go online for objects a partial clone left out, say they are missing
    setEnv("GIT_NO_LAZY_FETCH", "1");
    // for a git that is too old to know that one
    setEnv("GIT_ALLOW_PROTOCOL", "none");
    setEnv("GIT_OPTIONAL_LOCKS", "0");
    // and what git starts itself is not to come from the folder it runs in either
    setEnv("NoDefaultCurrentDirectoryInExePath", "1");
    ownRepository(dir);
}
Git::~Git() = default;

std::vector<std::string> Git::command(std::vector<std::string> args) const {
    std::vector<std::string> all{"git", "--no-pager", "--no-replace-objects", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=/dev/null", "-C", dir};
    all.insert(all.end(), args.begin(), args.end());
    return all;
}

std::string Git::run(std::vector<std::string> args, int& code) const {
    Child c(program, command(std::move(args)));
    std::string o;
    char b[65536];
    while (const size_t n = c.read(b, sizeof b)) o.append(b, n);
    code = c.finish();
    if (code == 127) throw GitError("cannot start git, is it installed?");
    return o;
}

static std::string oneId(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    const bool ok = (s.size() == 40 || s.size() == 64) && s.find_first_not_of("0123456789abcdef") == std::string::npos;
    return ok ? s : "";
}

std::string Git::tree(const std::string& rev) {
    int code = 0;
    const std::string id = oneId(run({"rev-parse", "--verify", "--quiet", "--end-of-options", rev + "^{tree}"}, code));
    if (code || id.empty()) throw GitError("git does not know '" + rev + "' here. In a shallow clone, fetch more history first");
    return id;
}

std::string Git::mergeBase(const std::string& a, const std::string& b) {
    for (auto& r : {a, b}) tree(r);
    int code = 0;
    const std::string id = oneId(run({"merge-base", "--", a, b}, code));
    if (code || id.empty()) throw GitError("'" + a + "' and '" + b + "' have no common commit here. In a shallow clone, fetch more history first");
    return id;
}

std::vector<ChangedFile> Git::changed(const std::string& from, const std::string& to, const std::vector<std::string>& patterns) {
    int code = 0;
    std::vector<std::string> args{"diff-tree", "-r", "-z", patterns.empty() ? "--no-renames" : "-M", "--raw", "--no-abbrev", "--no-ext-diff", "--no-textconv", "--ignore-submodules=none", from, to, "--"};
    for (auto& p : patterns) args.push_back(":(icase)" + p);
    const std::string o = run(std::move(args), code);
    if (code) throw GitError("git could not compare the two versions. A partial clone has to fetch the build files first");
    std::vector<ChangedFile> out;
    size_t i = 0;
    auto field = [&] {
        const size_t e = o.find('\0', i);
        if (e == std::string::npos) throw GitError("git's list of changes ends in the middle");
        std::string f = o.substr(i, e - i);
        i = e + 1;
        return f;
    };
    while (i < o.size()) {
        const std::string h = field();
        char m1[8], m2[8], a[65], b[65], st[8];
        if (std::sscanf(h.c_str(), ":%7s %7s %64s %64s %7s", m1, m2, a, b, st) != 5) throw GitError("cannot read git's list of changes");
        ChangedFile c{m1, m2, a, b, st[0], field(), ""};
        c.newPath = st[0] == 'R' || st[0] == 'C' ? field() : c.oldPath;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<Git::Entry> Git::list(const std::string& tree, const std::string& path) {
    int code = 0;
    std::vector<std::string> args{"ls-tree", "-r", "-z", "--full-tree", tree};
    if (!path.empty()) args.insert(args.end(), {"--", ":(literal)" + path});
    const std::string o = run(std::move(args), code);
    if (code) throw GitError("git could not list the files of " + tree);
    std::vector<Entry> out;
    for (size_t i = 0; i < o.size();) {
        const size_t e = o.find('\0', i), tab = o.find('\t', i);
        if (e == std::string::npos || tab == std::string::npos || tab > e) throw GitError("cannot read git's list of files");
        const std::string head = o.substr(i, tab - i);
        const size_t a = head.find(' '), b = head.rfind(' ');
        out.push_back({head.substr(0, a), head.substr(b + 1), o.substr(tab + 1, e - tab - 1)});
        i = e + 1;
    }
    return out;
}

// What git answers, more of it at once than was asked for. A header would need a call of the system for each letter.
size_t Git::take(char* to, size_t n) {
    if (at == answer.size()) {
        answer.resize(1 << 16);
        answer.resize(cat->read(answer.data(), answer.size()));
        at = 0;
    }
    n = std::min(n, answer.size() - at);
    std::copy_n(answer.data() + at, n, to);
    at += n;
    return n;
}

std::string Git::blob(const std::string& id) {
    if (!cat) {
        cat = std::make_unique<Child>(program, command({"cat-file", "--batch"}));
        answer.clear();
        at = 0;
    }
    const GitError gone("git object " + id + " is not in this clone. A partial clone has to fetch it first");
    // git gives up when an object is missing, so the next request needs a new one
    auto lost = [&] { cat.reset(); throw gone; };
    if (!cat->write(id + "\n")) lost();
    std::string head;
    char c = 0;
    while (take(&c, 1) == 1 && c != '\n') head += c;
    char type[16];
    unsigned long long size = 0;
    char got[65];
    if (c != '\n' || std::sscanf(head.c_str(), "%64s %15s %llu", got, type, &size) != 3) lost();
    std::string s(static_cast<size_t>(size), '\0');
    size_t done = 0;
    while (done < s.size()) {
        const size_t n = take(s.data() + done, s.size() - done);
        if (!n) throw GitError("git stopped in the middle of an object");
        done += n;
    }
    if (take(&c, 1) != 1) throw GitError("git stopped in the middle of an object");
    return s;
}
