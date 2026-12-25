// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>

#include "command.hpp"
#include "text.hpp"

namespace {
struct Arg {
    std::string t;
    int line = 0;
    bool quoted = false, bracket = false;
};
struct Call {
    std::string name;
    std::vector<Arg> a;
    int line = 0;
};
using Words = std::set<std::string>;

struct Lexer {
    const std::string& s;
    bool isTemplate;  // a .cmake.in file may have a line like @PACKAGE_INIT@
    int line = 1;
    size_t i = 0;
    std::string error = {};
    std::vector<Call> calls = {};

    bool fail(const char* e) { error = e; return false; }
    bool at(size_t p, char c) const { return p < s.size() && s[p] == c; }

    // Number of characters in "[==[" at p, or 0
    size_t bracketOpen(size_t p) const {
        if (!at(p, '[')) return 0;
        size_t q = p + 1;
        while (at(q, '=')) ++q;
        return at(q, '[') ? q - p + 1 : 0;
    }
    std::optional<std::string> bracket(size_t open) {
        const std::string close = "]" + std::string(open - 2, '=') + "]";
        const size_t b = i + open, e = s.find(close, b);
        if (e == std::string::npos) return {};
        std::string t = s.substr(b, e - b);
        line += static_cast<int>(std::count(t.begin(), t.end(), '\n'));
        i = e + close.size();
        return t;
    }
    bool comment() {
        ++i;
        if (const size_t open = bracketOpen(i)) return bracket(open) || fail("a comment that never ends");
        while (i < s.size() && s[i] != '\n') ++i;
        return true;
    }
    bool arg(Call& c) {
        Arg a;
        a.line = line;
        if (s[i] == '"') {
            a.quoted = true;
            for (++i; i < s.size() && s[i] != '"';) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    if (s[i + 1] == '\n') { ++line; i += 2; continue; }
                    a.t += s[i++];
                }
                if (s[i] == '\n') ++line;
                a.t += s[i++];
            }
            if (i >= s.size()) return fail("a quote that is never closed");
            ++i;
        } else if (const size_t open = bracketOpen(i)) {
            auto t = bracket(open);
            if (!t) return fail("a bracket argument that never ends");
            a.quoted = a.bracket = true;
            a.t = *t;
        } else {
            bool q = false;
            while (i < s.size()) {
                const char ch = s[i];
                if (!q) {
                    // $(MAKE) is one word
                    if (ch == '$' && at(i + 1, '(')) {
                        size_t e = i + 2;
                        while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
                        if (at(e, ')')) { a.t += s.substr(i, e + 1 - i); i = e + 1; continue; }
                    }
                    if (std::isspace(static_cast<unsigned char>(ch)) || ch == '(' || ch == ')' || ch == '#' || ch == ';') break;
                }
                if (ch == '\n') ++line;
                if (ch == '\\' && i + 1 < s.size()) a.t += s[i++];
                else if (ch == '"') q = !q;
                a.t += s[i++];
            }
            if (q) return fail("a quote that is never closed");
        }
        c.a.push_back(std::move(a));
        return true;
    }
    bool run() {
        while (i < s.size()) {
            const char c = s[i];
            if (c == '\n') { ++line; ++i; continue; }
            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
            if (c == '#') { if (!comment()) return false; continue; }
            if (c == '@' && isTemplate) { while (i < s.size() && s[i] != '\n') ++i; continue; }
            if (!std::isalpha(static_cast<unsigned char>(c)) && c != '_') return fail("something that is not a CMake command");
            Call k;
            k.line = line;
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) k.name += s[i++];
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) line += s[i++] == '\n';
            if (!at(i, '(')) return fail("a command without its parentheses");
            ++i;
            for (int depth = 1; depth;) {
                if (i >= s.size()) return fail("a parenthesis that is never closed");
                const char d = s[i];
                if (d == '\n') { ++line; ++i; }
                else if (std::isspace(static_cast<unsigned char>(d)) || d == ';') ++i;
                else if (d == '#') { if (!comment()) return false; }
                else if (d == '(') { ++depth; ++i; }
                else if (d == ')') { --depth; ++i; }
                else if (!arg(k)) return false;
            }
            k.name = lower(k.name);
            calls.push_back(std::move(k));
        }
        return true;
    }
};

std::string shown(const Arg& a) {
    if (a.t.empty()) return "\"\"";
    if (a.quoted && a.t.find_first_of(" \t\n;") != std::string::npos) return "\"" + a.t + "\"";
    return a.t;
}
std::string join(const std::vector<Arg>& a, size_t from, size_t to) {
    std::string o;
    for (size_t i = from; i < to && i < a.size(); ++i) o += (o.empty() ? "" : " ") + shown(a[i]);
    return o;
}
// The text a quoted argument holds once CMake has read it
std::string unescape(const Arg& a) {
    if (a.bracket) return a.t;
    std::string o;
    for (size_t i = 0; i < a.t.size(); ++i) {
        if (a.t[i] == '\\' && i + 1 < a.t.size()) {
            ++i;
            o += a.t[i] == 'n' ? '\n' : a.t[i] == 't' ? '\t' : a.t[i] == 'r' ? '\r' : a.t[i];
        } else o += a.t[i];
    }
    return o;
}
bool wholeVar(const Arg& a) { return startsWith(a.t, "${") && a.t.find('}') == a.t.size() - 1; }

const Words executeWords{"COMMAND", "WORKING_DIRECTORY", "TIMEOUT", "RESULT_VARIABLE", "RESULTS_VARIABLE", "OUTPUT_VARIABLE", "ERROR_VARIABLE",
    "INPUT_FILE", "OUTPUT_FILE", "ERROR_FILE", "OUTPUT_QUIET", "ERROR_QUIET", "COMMAND_ECHO", "OUTPUT_STRIP_TRAILING_WHITESPACE",
    "ERROR_STRIP_TRAILING_WHITESPACE", "ENCODING", "ECHO_OUTPUT_VARIABLE", "ECHO_ERROR_VARIABLE", "COMMAND_ERROR_IS_FATAL"};
const Words customCommandWords{"OUTPUT", "COMMAND", "MAIN_DEPENDENCY", "DEPENDS", "BYPRODUCTS", "IMPLICIT_DEPENDS", "WORKING_DIRECTORY", "COMMENT",
    "DEPFILE", "JOB_POOL", "JOB_SERVER_AWARE", "VERBATIM", "APPEND", "USES_TERMINAL", "CODEGEN", "COMMAND_EXPAND_LISTS", "DEPENDS_EXPLICIT_ONLY",
    "TARGET", "PRE_BUILD", "PRE_LINK", "POST_BUILD"};
const Words customTargetWords{"COMMAND", "DEPENDS", "BYPRODUCTS", "WORKING_DIRECTORY", "COMMENT", "JOB_POOL", "JOB_SERVER_AWARE", "VERBATIM",
    "USES_TERMINAL", "COMMAND_EXPAND_LISTS", "SOURCES"};
const Words stepWords{"COMMAND", "COMMENT", "DEPENDEES", "DEPENDERS", "DEPENDS", "INDEPENDENT", "BYPRODUCTS", "ALWAYS", "EXCLUDE_FROM_MAIN",
    "WORKING_DIRECTORY", "LOG", "USES_TERMINAL", "JOB_SERVER_AWARE"};
const Words projectWords{"PREFIX", "TMP_DIR", "STAMP_DIR", "LOG_DIR", "DOWNLOAD_DIR", "SOURCE_DIR", "BINARY_DIR", "INSTALL_DIR", "DOWNLOAD_COMMAND",
    "URL", "URL_HASH", "URL_MD5", "DOWNLOAD_NAME", "DOWNLOAD_EXTRACT_TIMESTAMP", "DOWNLOAD_NO_EXTRACT", "DOWNLOAD_NO_PROGRESS", "TIMEOUT",
    "INACTIVITY_TIMEOUT", "HTTP_USERNAME", "HTTP_PASSWORD", "HTTP_HEADER", "TLS_VERSION", "TLS_VERIFY", "TLS_CAINFO", "NETRC", "NETRC_FILE",
    "GIT_REPOSITORY", "GIT_TAG", "GIT_REMOTE_NAME", "GIT_SUBMODULES", "GIT_SUBMODULES_RECURSE", "GIT_SHALLOW", "GIT_PROGRESS", "GIT_CONFIG",
    "GIT_REMOTE_UPDATE_STRATEGY", "SVN_REPOSITORY", "SVN_REVISION", "SVN_USERNAME", "SVN_PASSWORD", "SVN_TRUST_CERT", "HG_REPOSITORY", "HG_TAG",
    "CVS_REPOSITORY", "CVS_MODULE", "CVS_TAG", "UPDATE_COMMAND", "UPDATE_DISCONNECTED", "PATCH_COMMAND", "SOURCE_SUBDIR", "CONFIGURE_COMMAND",
    "CMAKE_COMMAND", "CMAKE_GENERATOR", "CMAKE_GENERATOR_PLATFORM", "CMAKE_GENERATOR_TOOLSET", "CMAKE_GENERATOR_INSTANCE", "CMAKE_ARGS",
    "CMAKE_CACHE_ARGS", "CMAKE_CACHE_DEFAULT_ARGS", "BUILD_COMMAND", "BUILD_IN_SOURCE", "BUILD_ALWAYS", "BUILD_BYPRODUCTS",
    "BUILD_JOB_SERVER_AWARE", "INSTALL_COMMAND", "INSTALL_BYPRODUCTS", "INSTALL_JOB_SERVER_AWARE", "TEST_COMMAND", "TEST_BEFORE_INSTALL",
    "TEST_AFTER_INSTALL", "TEST_EXCLUDE_FROM_MAIN", "DEPENDS", "EXCLUDE_FROM_ALL", "STEP_TARGETS", "INDEPENDENT_STEP_TARGETS", "LIST_SEPARATOR",
    "CONFIGURE_HANDLED_BY_BUILD", "OVERRIDE_FIND_PACKAGE", "FIND_PACKAGE_ARGS", "SYSTEM", "NAME", "VERSION", "GITHUB_REPOSITORY",
    "GITLAB_REPOSITORY", "BITBUCKET_REPOSITORY", "OPTIONS", "DOWNLOAD_ONLY", "PATCHES"};
bool projectWord(const std::string& t) { return projectWords.count(t) || startsWith(t, "LOG_") || startsWith(t, "USES_TERMINAL_"); }

class Script {
public:
    Script(const std::string& path, Extracted& out) : path(path), out(out) {}

    void read(const std::vector<Call>& calls) {
        for (auto& c : calls) define(c);
        for (auto& c : calls) look(c);
    }

private:
    void define(const Call& c) {
        auto& a = c.a;
        auto until = [&](size_t from, std::initializer_list<const char*> stops) {
            size_t e = from;
            while (e < a.size() && std::none_of(stops.begin(), stops.end(), [&](const char* w) { return a[e].t == w; })) ++e;
            return join(a, from, e);
        };
        if (a.empty()) return;
        // the help text of a cache entry is not part of its value
        if (c.name == "set" && a.size() > 1 && !startsWith(a[0].t, "ENV{")) vars.add(a[0].t, until(1, {"CACHE", "PARENT_SCOPE"}), a[0].line);
        else if (c.name == "option") vars.add(a[0].t, a.size() > 2 ? a[2].t : "OFF", c.line);
        else if (c.name == "find_program") vars.add(a[0].t, "find_program " + until(1, {"DOC"}), c.line);
        else if ((c.name == "list" || c.name == "string") && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND" || a[0].t == "CONCAT"))
            vars.add(a[1].t, join(a, 2, a.size()), c.line);
        else if ((c.name == "list" && a[0].t == "INSERT" && a.size() > 3)) vars.add(a[1].t, join(a, 3, a.size()), c.line);
        else if (c.name == "string" && a[0].t == "JOIN" && a.size() > 3) vars.add(a[2].t, join(a, 3, a.size()), c.line);
        else if (c.name == "foreach" && a.size() > 1) {
            bool lists = false;
            for (size_t i = 1; i < a.size(); ++i) {
                if (a[i].t == "IN" || a[i].t == "RANGE") continue;
                if (a[i].t == "LISTS" || a[i].t == "ITEMS") { lists = a[i].t == "LISTS"; continue; }
                vars.add(a[0].t, lists ? "${" + a[i].t + "}" : shown(a[i]), a[i].line);
            }
        }
    }

    static bool builtIn(const std::string& n) {
        static const Words ok{"PERL", "PYTHON", "BASH", "WGET", "CMAKE_COMMAND"};
        return ok.count(n) || startsWith(n, "CMAKE_") || startsWith(n, "PROJECT_") || endsWith(n, "_EXECUTABLE") || endsWith(n, "_SOURCE_DIR") || endsWith(n, "_BINARY_DIR");
    }
    bool unresolved(const std::string& t, std::set<std::string>& seen, std::string& which) const {
        if (vars.nested(t)) { which = t; return true; }
        for (auto& n : vars.names(t)) {
            if (!seen.insert(n).second) continue;
            auto* v = vars.find(n);
            if (!v) {
                if (builtIn(n)) continue;
                which = "${" + n + "}";
                return true;
            }
            for (auto& x : *v)
                if (unresolved(x.text, seen, which)) return true;
        }
        return false;
    }
    std::string unresolved(const std::string& t) const {
        std::set<std::string> seen;
        std::string which;
        return unresolved(t, seen, which) ? which : "";
    }
    // Is it clear which server this address points at?
    std::string unknownHost(const std::string& url) const {
        size_t e = url.find("://");
        e = url.find('/', e == std::string::npos ? 0 : e + 3);
        return unresolved(url.substr(0, e));
    }

    Command* add(const std::string& kind, const std::string& raw, int line, Command::Class cls = Command::Class::run) {
        Command c;
        c.text = tidy(raw);
        if (c.text.empty()) return nullptr;
        c.file = path;
        c.kind = prefix + kind;
        c.line = line + shift;
        c.cls = cls;
        c.values = vars.behind(c.text);
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    }
    void unknown(Command* c, const std::string& why) {
        if (!c) return;
        c->unknown = true;
        c->notes.push_back(why);
    }

    static bool shellWord(const std::string& t) {
        return t.find_first_of("&|`;\n~") != std::string::npos || t.find("$ENV{") != std::string::npos || t.find("$(") != std::string::npos ||
            startsWith(t, "/") || (t.size() > 2 && t[1] == ':' && (t[2] == '/' || t[2] == '\\'));
    }
    // cmake -E copy and its relatives, with nothing in them that could start something else
    bool fileWork(const std::vector<Arg>& a, size_t from, size_t to) const {
        static const Words ops{"copy", "copy_if_different", "copy_if_newer", "copy_directory", "copy_directory_if_different", "copy_directory_if_newer",
            "make_directory", "echo", "echo_append", "touch", "touch_nocreate", "rm", "remove", "remove_directory", "rename", "create_symlink",
            "create_hardlink", "compare_files", "cat", "true", "false", "tar", "md5sum", "sha256sum"};
        if (to < from + 3 || (a[from].t != "${CMAKE_COMMAND}" && a[from].t != "cmake") || a[from + 1].t != "-E" || !ops.count(a[from + 2].t)) return false;
        if (vars.find("CMAKE_COMMAND")) return false;
        for (size_t i = from + 3; i < to; ++i) {
            if (shellWord(a[i].t)) return false;
            for (auto& [n, vs] : vars.behind(a[i].t))
                for (auto& v : vs)
                    if (shellWord(v.text)) return false;
        }
        return true;
    }
    void command(const std::string& kind, const std::vector<Arg>& a, size_t from, size_t to, int line) {
        if (from < to && a[from].t == "ARGS") ++from;
        if (from >= to || (to == from + 1 && a[from].t.empty())) return;
        Command* c = add(kind, join(a, from, to), line, fileWork(a, from, to) ? Command::Class::files : Command::Class::run);
        if (!c) return;
        const std::string& prog = a[from].t;
        const std::string which = unresolved(prog);
        if (!which.empty()) unknown(c, "the program comes from " + which + ", which this file does not set");
        else if (prog.find("$<") != std::string::npos && !startsWith(prog, "$<TARGET_FILE")) unknown(c, "the program is worked out while the build files are generated");
    }

    // execute_process, add_custom_command, add_custom_target, ExternalProject_Add_Step
    void commands(const Call& c, const Words& words, size_t implicit) {
        auto& a = c.a;
        bool any = false;
        auto next = [&](size_t i) { while (i < a.size() && !words.count(a[i].t)) ++i; return i; };
        if (implicit && implicit < a.size() && !words.count(a[implicit].t)) {
            command(c.name, a, implicit, next(implicit), a[implicit].line);
            any = true;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].t != "COMMAND") continue;
            const size_t e = next(i + 1);
            command(c.name, a, i + 1, e, a[i].line);
            any = true;
        }
        if (any) return;
        // no COMMAND in sight, but a variable stands where one could be
        static const Words loose{"PRE_BUILD", "PRE_LINK", "POST_BUILD", "VERBATIM", "APPEND", "USES_TERMINAL", "COMMAND_EXPAND_LISTS", "ALL"};
        for (size_t i = 0; i < a.size(); ++i)
            if (wholeVar(a[i]) && (c.name == "execute_process" || i == 0 || loose.count(a[i - 1].t))) {
                unknown(add(c.name, join(a, 0, a.size()), c.line), "the command itself is in a variable");
                return;
            }
    }

    void sourceNotes(Command* c, const std::string& url) {
        if (!c) return;
        const std::string which = unknownHost(url);
        if (!which.empty()) unknown(c, "the address comes from " + which + ", which this file does not set");
        if (startsWith(url, "http://")) c->notes.push_back("plain http");
    }

    void fileDownload(const std::vector<Arg>& a) {
        std::string text = shown(a[1]);
        bool hash = false, noTls = false, var = false;
        for (size_t i = 2; i < a.size(); ++i) {
            if (i + 1 < a.size() && (a[i].t == "EXPECTED_HASH" || a[i].t == "EXPECTED_MD5")) { hash = true; text += " " + a[i].t + " " + shown(a[i + 1]); }
            if (i + 1 < a.size() && a[i].t == "TLS_VERIFY" && (a[i + 1].t == "OFF" || a[i + 1].t == "0" || a[i + 1].t == "FALSE")) noTls = true;
            if (i > 2 && wholeVar(a[i])) var = true;
        }
        Command* c = add("file(DOWNLOAD)", text, a[1].line, Command::Class::download);
        sourceNotes(c, a[1].t);
        if (c && !hash && !var) c->notes.push_back("no hash to check it against");
        if (c && noTls) c->notes.push_back("certificate check turned off");
    }

    // FetchContent_Declare, ExternalProject_Add, CPMAddPackage
    void project(const Call& c, const std::string& kind) {
        auto& a = c.a;
        std::string text, url, tag;
        int line = c.line;
        bool hash = false, git = false, archive = false, local = false, loose = false;
        if (startsWith(c.name, "cpm") && a.size() == 1 && !wholeVar(a[0])) { add(kind, a[0].t, a[0].line, Command::Class::download); return; }
        for (size_t i = 0; i < a.size(); ++i) {
            const std::string& w = a[i].t;
            if (!projectWord(w)) { loose = loose || (i > 0 && wholeVar(a[i])) || (i == 0 && startsWith(c.name, "cpm") && wholeVar(a[i])); continue; }
            size_t e = i + 1;
            while (e < a.size() && !projectWord(a[e].t)) ++e;
            if (endsWith(w, "_COMMAND") && w != "CMAKE_COMMAND") {
                size_t from = i + 1;
                for (size_t k = from; k <= e; ++k)
                    if (k == e || a[k].t == "COMMAND") { command(kind + " " + w, a, from, k, a[i].line); from = k + 1; }
                local = local || w == "DOWNLOAD_COMMAND";
            } else if (e > i + 1) {
                const bool source = w == "URL" || endsWith(w, "_REPOSITORY");
                if (source) {
                    if (url.empty()) { url = a[i + 1].t; line = a[i].line; }
                    git = git || w == "GIT_REPOSITORY";
                    archive = archive || w == "URL";
                }
                if (w == "GIT_TAG") tag = a[i + 1].t;
                if (w == "URL_HASH" || w == "URL_MD5") hash = true;
                if (source || w == "GIT_TAG" || w == "URL_HASH" || w == "URL_MD5" || w == "SVN_REVISION" || w == "HG_TAG" || w == "CVS_TAG" || w == "VERSION")
                    text += (text.empty() ? "" : " ") + w + " " + join(a, i + 1, e);
                local = local || w == "SOURCE_DIR";
            }
            i = e - 1;
        }
        if (url.empty()) {
            if (!loose || local) return;
            Command* d = add(kind, join(a, 0, a.size()), c.line, Command::Class::download);
            bool here = false;
            if (d) for (auto& [n, vs] : d->values) for (auto& v : vs) here = here || v.text.find("://") != std::string::npos;
            if (!here) unknown(d, "where it comes from is in a variable that this file does not set");
            return;
        }
        Command* d = add(kind, text, line, Command::Class::download);
        sourceNotes(d, url);
        if (!d) return;
        static const Words branches{"", "main", "master", "develop", "dev", "trunk", "HEAD"};
        if (git && !loose && !startsWith(c.name, "cpm") && (branches.count(tag) || startsWith(tag, "origin/"))) d->notes.push_back("follows a branch, so what it brings can change");
        if (archive && !hash && !loose) d->notes.push_back("no hash to check it against");
    }

    // Code kept in a string: install(CODE ...) and cmake_language(EVAL CODE ...)
    void inner(const std::string& kind, const Arg& code) {
        const std::string text = unescape(code);
        Lexer lex{text, false};
        if (depth > 4 || !lex.run()) {
            unknown(add(kind, text, code.line), "this code is put together while CMake runs");
            return;
        }
        ++depth;
        const std::string before = prefix;
        const int was = shift;
        prefix += kind + " ";
        shift += code.line - 1;
        for (auto& c : lex.calls) look(c);
        prefix = before;
        shift = was;
        --depth;
    }

    static bool toolName(const std::string& n) {
        if (startsWith(n, "RULE_LAUNCH_") || n == "CMAKE_CROSSCOMPILING_EMULATOR" || n == "CROSSCOMPILING_EMULATOR") return true;
        for (auto* e : {"_COMPILER_LAUNCHER", "_LINKER_LAUNCHER", "_CLANG_TIDY", "_CPPCHECK", "_CPPLINT", "_INCLUDE_WHAT_YOU_USE"})
            if (endsWith(n, e)) return true;
        return n.size() > 15 && startsWith(n, "CMAKE_") && endsWith(n, "_COMPILER");
    }
    void setting(const std::string& name, const std::vector<Arg>& a, size_t from) {
        size_t e = from;
        while (e < a.size() && a[e].t != "CACHE" && a[e].t != "PARENT_SCOPE") ++e;
        const std::string v = join(a, from, e);
        if (v.empty() || v == "\"\"") return;
        add("tool setting " + name, v, a[from].line);
    }

    void look(const Call& c) {
        auto& a = c.a;
        const std::string& n = c.name;
        if (n == "execute_process") commands(c, executeWords, 0);
        else if (n == "add_custom_command") commands(c, customCommandWords, 0);
        else if (n == "add_custom_target") commands(c, customTargetWords, a.size() > 1 && a[1].t == "ALL" ? 2 : 1);
        else if (n == "externalproject_add_step") commands(c, stepWords, 0);
        else if (n == "exec_program") command(n, a, 0, a.size(), c.line);
        else if (n == "try_run") add(n, join(a, 0, a.size()), c.line);
        else if (n == "file" && a.size() > 1 && a[0].t == "DOWNLOAD") fileDownload(a);
        else if (n == "file" && a.size() > 2 && (a[0].t == "WRITE" || a[0].t == "APPEND")) {
            // a script written here to be run later
            Arg code{"", a[2].line, true, true};
            for (size_t i = 2; i < a.size(); ++i) code.t += unescape(a[i]);
            const std::string l = lower(code.t);
            for (auto* w : {"execute_process", "exec_program", "file(download"})
                if (l.find(w) != std::string::npos) { inner("file(" + a[0].t + ")", code); break; }
        }
        else if (n == "fetchcontent_declare" || n == "fetchcontent_populate") project(c, n == "fetchcontent_declare" ? "FetchContent_Declare" : "FetchContent_Populate");
        else if (n == "externalproject_add") project(c, "ExternalProject_Add");
        else if (n == "cpmaddpackage" || n == "cpmfindpackage" || n == "cpmdeclarepackage") project(c, "CPM package");
        else if (n == "install") {
            for (size_t i = 0; i + 1 < a.size(); ++i) {
                if (a[i].t == "CODE") inner("install(CODE)", a[i + 1]);
                else if (a[i].t == "SCRIPT") add("install(SCRIPT)", a[i + 1].t, a[i].line);
            }
        } else if (n == "cmake_language" && !a.empty()) {
            size_t i = 0;
            while (i < a.size() && a[i].t != "CALL" && a[i].t != "EVAL") ++i;
            if (i + 1 >= a.size()) return;
            if (a[i].t == "EVAL") {
                Arg code = a[i + 1].t == "CODE" && i + 2 < a.size() ? a[i + 2] : a[i + 1];
                for (size_t k = i + 3; k < a.size(); ++k) code.t += " " + a[k].t;
                inner("cmake_language(EVAL)", code);
            } else if (a[i + 1].t.find('$') != std::string::npos) {
                unknown(add("cmake_language(CALL)", join(a, i + 1, a.size()), c.line), "which command it calls is worked out while CMake runs");
            } else {
                Call k{lower(a[i + 1].t), {a.begin() + static_cast<long>(i) + 2, a.end()}, c.line};
                look(k);
            }
        } else if (n == "include" && !a.empty()) {
            const std::string l = lower(a[0].t);
            const size_t slash = l.find_last_of('/'), dot = l.rfind('.');
            if (dot != std::string::npos && (slash == std::string::npos || dot > slash) && !endsWith(l, "}") && fileType(l) != FileType::cmake)
                if (Command* f = add("include", a[0].t, c.line)) f->notes.push_back("included as CMake code, but its name is not one rsBuildRuns reads");
        } else if (n == "set" && a.size() > 1 && toolName(a[0].t)) setting(a[0].t, a, 1);
        else if (n == "set_property" || n == "set_target_properties") {
            size_t i = 0;
            while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
            const bool pairs = i < a.size() && a[i].t == "PROPERTIES";
            for (++i; i + 1 < a.size(); i += 2) {
                if (toolName(a[i].t)) {
                    std::vector<Arg> v = pairs ? std::vector<Arg>{a[i + 1]} : std::vector<Arg>(a.begin() + static_cast<long>(i) + 1, a.end());
                    setting(a[i].t, v, 0);
                }
                if (!pairs) break;
            }
        }
    }

    const std::string& path;
    Extracted& out;
    Vars vars{Vars::Style::cmake};
    std::string prefix;
    int shift = 0, depth = 0;
};
}  // namespace

Extracted extractCmake(const std::string& path, const std::string& text) {
    Extracted out;
    const std::string p = lower(path);
    Lexer lex{text, endsWith(p, ".in")};
    if (!lex.run()) {
        // config.h.cmake is a header to fill in. CMake could not run it either.
        std::string name = p.substr(p.find_last_of('/') + 1);
        name.erase(name.rfind(".cmake") == std::string::npos ? 0 : name.rfind(".cmake"));
        for (auto* e : {".h", ".hh", ".hpp", ".hxx", ".c", ".cc", ".cpp", ".cxx", ".in", ".xml", ".pc", ".rc", ".json", ".plist", ".py", ".sh", ".txt", ".yml", ".html"})
            out.notScript = out.notScript || endsWith(name, e);
        out.error = lex.error;
        out.errorLine = lex.line;
        return out;
    }
    Script(path, out).read(lex.calls);
    return out;
}
