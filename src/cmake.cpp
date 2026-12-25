// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "command.hpp"
#include "text.hpp"

namespace {
struct Arg {
    std::string t;
    int line = 0;
    bool quoted = false, bracket = false;
};
struct Statement {
    std::string name;
    std::vector<Arg> a;
    int line = 0;
};
using Words = std::set<std::string>;

struct Lexer {
    const std::string& s;
    int line = 1;
    size_t i = 0;
    std::string error = {};
    std::vector<Statement> calls = {};

    bool fail(const char* e) { error = e; return false; }
    bool at(size_t p, char c) const { return p < s.size() && s[p] == c; }

    // Number of characters in "@NAME@" at p, or 0
    size_t placeholder(size_t p) const {
        if (!at(p, '@')) return 0;
        size_t q = p + 1;
        while (q < s.size() && (std::isalnum(static_cast<unsigned char>(s[q])) || std::string_view("_-.+/").find(s[q]) != std::string_view::npos)) ++q;
        return q > p + 1 && at(q, '@') ? q + 1 - p : 0;
    }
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
    bool arg(Statement& c) {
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
            if (!std::isalpha(static_cast<unsigned char>(c)) && c != '_' && !placeholder(i)) return fail("something that is not a CMake command");
            Statement k;
            k.line = line;
            while (i < s.size()) {
                const size_t n = placeholder(i) ? placeholder(i) : std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' ? 1 : 0;
                if (!n) break;
                k.name.append(s, i, n);
                i += n;
            }
            if (c == '@') {
                // a template has lines like @PACKAGE_INIT@ and may be named .cmake all the same
                size_t e = i;
                while (at(e, ' ') || at(e, '\t')) ++e;
                if (!at(e, '(')) { while (i < s.size() && s[i] != '\n') ++i; continue; }
            }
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
    explicit Script(Extracted& out) : out(out) {}

    void read(const std::vector<Statement>& all) {
        for (auto& c : all) {
            define(c);
            if (!block(c)) look(c);
        }
    }

private:
    using Scope = Value::Scope;
    void define(const Statement& c) {
        auto& a = c.a;
        auto until = [&](size_t from, std::initializer_list<const char*> stops) {
            size_t e = from;
            while (e < a.size() && std::none_of(stops.begin(), stops.end(), [&](const char* w) { return a[e].t == w; })) ++e;
            return join(a, from, e);
        };
        if (a.empty()) return;
        // set() in a function stays there, in a macro it does not
        const Scope here = function >= 0 && !out.functions[static_cast<size_t>(function)].macro ? Scope::local : Scope::file;
        auto has = [&](const char* w) { return std::any_of(a.begin(), a.end(), [&](const Arg& x) { return x.t == w; }); };
        // the help text of a cache entry is not part of its value
        if (c.name == "set" && a.size() > 1 && !startsWith(a[0].t, "ENV{")) out.vars.add(a[0].t, until(1, {"CACHE", "PARENT_SCOPE"}), a[0].line, has("CACHE") ? Scope::cache : has("PARENT_SCOPE") ? Scope::file : here);
        else if (c.name == "option") out.vars.add(a[0].t, a.size() > 2 ? a[2].t : "OFF", c.line, Scope::cache);
        else if (c.name == "find_program") out.vars.add(a[0].t, "find_program " + until(1, {"DOC", "REQUIRED"}), c.line, Scope::cache);
        else if (c.name == "string" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND" || a[0].t == "CONCAT")) {
            // nothing goes between the pieces
            std::string all;
            for (size_t i = 2; i < a.size(); ++i) all += a[i].t;
            out.vars.add(a[1].t, all, c.line, here, a[0].t == "APPEND");
        } else if (c.name == "list" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND"))
            out.vars.add(a[1].t, join(a, 2, a.size()), c.line, here, a[0].t == "APPEND");
        else if ((c.name == "list" && a[0].t == "INSERT" && a.size() > 3)) out.vars.add(a[1].t, join(a, 3, a.size()), c.line, here, true);
        else if (c.name == "string" && a[0].t == "REPLACE" && a.size() > 4) out.vars.add(a[3].t, join(a, 4, a.size()) + " with " + shown(a[1]) + " -> " + shown(a[2]), c.line, here);
        else if (c.name == "string" && a[0].t == "REGEX" && a[1].t == "REPLACE" && a.size() > 5) out.vars.add(a[4].t, join(a, 5, a.size()) + " with " + shown(a[2]) + " -> " + shown(a[3]), c.line, here);
        else if (c.name == "string" && a[0].t == "JOIN" && a.size() > 3) out.vars.add(a[2].t, join(a, 3, a.size()), c.line, here);
        else if (c.name == "project") {
            for (size_t i = 1; i + 1 < a.size(); ++i)
                if (a[i].t == "VERSION") for (auto& n : {std::string("PROJECT_VERSION"), a[0].t + "_VERSION"}) out.vars.add(n, a[i + 1].t, a[i].line);
        } else if (c.name == "foreach" && a.size() > 1) {
            bool lists = false;
            for (size_t i = 1; i < a.size(); ++i) {
                if (a[i].t == "IN" || a[i].t == "RANGE") continue;
                if (a[i].t == "LISTS" || a[i].t == "ITEMS") { lists = a[i].t == "LISTS"; continue; }
                out.vars.add(a[0].t, lists ? "${" + a[i].t + "}" : shown(a[i]), a[i].line, Scope::local);
            }
        }
    }

    Command* add(const std::string& kind, const std::string& raw, int line, Command::Class cls = Command::Class::run) {
        Command c;
        c.text = tidy(raw);
        if (c.text.empty()) return nullptr;
        c.kind = prefix + kind;
        c.line = line + shift;
        c.cls = cls;
        c.condition = condition();
        c.function = function;
        out.commands.push_back(std::move(c));
        return &out.commands.back();
    }
    void unknown(Command* c, const std::string& why) {
        if (!c) return;
        c->unknown = true;
        c->notes.push_back(why);
    }

    // cmake -E copy and its relatives, with nothing in them that could start something else
    static bool fileWork(const std::vector<Arg>& a, size_t from, size_t to) {
        if (to < from + 3 || (a[from].t != "${CMAKE_COMMAND}" && a[from].t != "cmake") || a[from + 1].t != "-E" || !(fileOperation(a[from + 2].t) || wholeVar(a[from + 2]))) return false;
        // the values of the variables are checked later, when all files are known
        for (size_t i = from + 3; i < to; ++i)
            if (shellWord(a[i].t)) return false;
        return true;
    }
    void command(const std::string& kind, const std::vector<Arg>& a, size_t from, size_t to, int line) {
        if (from < to && a[from].t == "ARGS") ++from;
        if (from >= to || (to == from + 1 && a[from].t.empty())) return;
        Command* c = add(kind, join(a, from, to), line, fileWork(a, from, to) ? Command::Class::files : Command::Class::run);
        if (!c) return;
        const std::string& prog = a[from].t;
        c->need = Command::Need::program;
        std::vector<std::string> whole;
        for (size_t i = from; i < to; ++i) whole.push_back(a[i].t);
        for (auto& w : deciding(whole)) c->decides += (c->decides.empty() ? "" : "\n") + w;
        if (prog.find("$<") != std::string::npos && !startsWith(prog, "$<TARGET_FILE")) unknown(c, "the program is worked out while the build files are generated");
    }

    // execute_process, add_custom_command, add_custom_target, ExternalProject_Add_Step
    void commands(const Statement& c, const Words& words, size_t implicit) {
        const size_t first = out.commands.size();
        commandsOf(c, words, implicit);
        for (size_t i = 0; i + 1 < c.a.size(); ++i) {
            if (c.a[i].t != "WORKING_DIRECTORY" || words.count(c.a[i + 1].t)) continue;
            for (size_t k = first; k < out.commands.size(); ++k) {
                out.commands[k].folder = c.a[i + 1].t;
                out.commands[k].folderLine = c.a[i + 1].line + shift;
            }
        }
    }
    void commandsOf(const Statement& c, const Words& words, size_t implicit) {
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
        // a list that was filled with COMMAND and the rest, known once all values are
        auto lists = [&] {
            for (size_t i = implicit ? 1 : 0; i < a.size(); ++i) {
                if (a[i].t == "COMMAND" || (implicit && i == implicit && !words.count(a[i].t))) { i = next(i + 1) - 1; continue; }
                if (!wholeVar(a[i])) continue;
                Command* k = add(c.name, a[i].t, a[i].line);
                k->need = Command::Need::list;
                k->decides = k->text;
            }
        };
        if (any) { lists(); return; }
        // no COMMAND in sight, but a variable stands where one could be
        static const Words loose{"PRE_BUILD", "PRE_LINK", "POST_BUILD", "VERBATIM", "APPEND", "USES_TERMINAL", "COMMAND_EXPAND_LISTS", "ALL"};
        for (size_t i = implicit ? 1 : 0; i < a.size(); ++i)  // the name of a target is not a command
            if (wholeVar(a[i]) && (c.name == "execute_process" || i == 0 || loose.count(a[i - 1].t))) {
                unknown(add(c.name, join(a, 0, a.size()), c.line), "the command itself is in a variable");
                return;
            }
        lists();
    }

    void sourceNotes(Command* c, const std::string& url) {
        if (!c) return;
        // up to the end of the host name, the rest does not change whom it comes from
        size_t e = url.find("://");
        e = url.find('/', e == std::string::npos ? 0 : e + 3);
        c->need = Command::Need::address;
        c->decides = url.substr(0, e);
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

    // -DCMAKE_C_COMPILER=x or "CMAKE_C_COMPILER x" for a project that is fetched
    void handed(const std::vector<Arg>& a, size_t from, size_t to, const std::string& kind) {
        for (size_t i = from; i < to; ++i) {
            std::string n = startsWith(a[i].t, "-D") ? a[i].t.substr(2) : a[i].t;
            n = n.substr(0, n.find_first_of(":= "));
            const auto load = loadingOptions(a[i].t);
            // passing the own compiler on is what everybody does
            if ((!buildSetting(n) || a[i].t.find("${" + n + "}") != std::string::npos) && load.empty()) continue;
            if (Command* c = add(kind + " setting " + n, a[i].t, a[i].line)) c->decides = c->text;
        }
    }

    // FetchContent_Declare, ExternalProject_Add, CPMAddPackage
    void project(const Statement& c, const std::string& kind) {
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
                if (source || w == "GIT_TAG" || w == "URL_HASH" || w == "URL_MD5" || w == "SVN_REVISION" || w == "HG_TAG" || w == "CVS_TAG" || w == "VERSION" || w == "GIT_CONFIG" || w == "PATCHES")
                    text += (text.empty() ? "" : " ") + w + " " + join(a, i + 1, e);
                local = local || w == "SOURCE_DIR";
                if (w == "OPTIONS" || w == "CMAKE_ARGS" || endsWith(w, "CACHE_ARGS") || w == "CMAKE_CACHE_DEFAULT_ARGS") handed(a, i + 1, e, kind);
            }
            i = e - 1;
        }
        if (url.empty()) {
            if (!loose || local) return;
            Command* d = add(kind, join(a, 0, a.size()), c.line, Command::Class::download);
            if (d) { d->need = Command::Need::source; d->decides = d->text; }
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
        Lexer lex{text};
        if (depth > 4 || !lex.run()) {
            unknown(add(kind, text, code.line), "this code is put together while CMake runs");
            return;
        }
        ++depth;
        const std::string before = prefix;
        const int was = shift;
        prefix += kind + " ";
        shift += code.line - 1;
        for (auto& c : lex.calls)
            if (c.name != "function" && c.name != "macro" && c.name != "if") look(c);
        prefix = before;
        shift = was;
        --depth;
    }

    // Whether it leaves the repository is known once all files are read
    void path(const std::string& kind, const std::string& to, int line) {
        if (Command* c = add(kind, to, line)) { c->need = Command::Need::outside; c->decides = c->text; }
    }

    void setting(const std::string& name, const std::vector<Arg>& a, size_t from) {
        size_t e = from;
        while (e < a.size() && a[e].t != "CACHE" && a[e].t != "PARENT_SCOPE") ++e;
        const std::string v = join(a, from, e);
        if (v.empty() || v == "\"\"") return;
        if (Command* c = add("tool setting " + name, v, a[from].line)) c->decides = c->text;
    }

    void options(const Statement& c) {
        static const Words with{"add_compile_options", "target_compile_options", "add_link_options", "target_link_options", "target_link_libraries", "link_libraries",
            "set", "list", "string", "set_property", "set_target_properties", "set_source_files_properties", "add_definitions"};
        if (!with.count(c.name)) return;
        for (auto& x : c.a)
            for (auto& o : loadingOptions(x.t)) if (Command* k = add("compiler option", o, x.line)) k->decides = k->text;
    }

    void look(const Statement& c) {
        auto& a = c.a;
        const std::string& n = c.name;
        options(c);
        if (n == "execute_process") commands(c, executeWords, 0);
        else if (n == "add_custom_command") { commands(c, customCommandWords, 0); needs(c, customCommandWords); }
        else if (n == "add_custom_target") {
            const bool all = a.size() > 1 && a[1].t == "ALL";
            const size_t first = out.commands.size();
            commands(c, customTargetWords, all ? 2 : 1);
            for (size_t i = first; i < out.commands.size(); ++i) out.commands[i].target = a[0].t;
            if (all) use("target " + a[0].t, "ALL", c.line);
            needs(c, customTargetWords);
        }
        else if (n == "add_dependencies") for (size_t i = 1; i < a.size(); ++i) use("target " + a[i].t, "add_dependencies of " + a[0].t, a[i].line);
        else if (n == "add_subdirectory" && !a.empty()) {
            out.links.push_back({a[0].t, c.line, condition(), true});
            path(n, a[0].t, c.line);
        }
        else if (n == "externalproject_add_step") commands(c, stepWords, 0);
        else if (n == "exec_program") command(n, a, 0, a.size(), c.line);
        else if (n == "try_run") add(n, join(a, 0, a.size()), c.line);
        else if (n == "file" && a.size() > 1 && a[0].t == "DOWNLOAD") fileDownload(a);
        else if (n == "file" && a.size() > 2 && (a[0].t == "WRITE" || a[0].t == "APPEND" || a[0].t == "GENERATE" || a[0].t == "CONFIGURE")) {
            // a script written here to be run later
            size_t from = 2;
            if (a[0].t == "GENERATE" || a[0].t == "CONFIGURE") while (from < a.size() && a[from - 1].t != "CONTENT") ++from;
            if (from >= a.size()) return;
            Arg code{"", a[from].line, true, true};
            for (size_t i = from; i < a.size(); ++i) code.t += unescape(a[i]);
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
                Statement k{lower(a[i + 1].t), {a.begin() + static_cast<long>(i) + 2, a.end()}, c.line};
                look(k);
            }
        } else if (n == "include" && !a.empty()) {
            out.links.push_back({a[0].t, c.line, condition()});
            const std::string l = lower(a[0].t);
            const size_t slash = l.find_last_of('/'), dot = l.rfind('.');
            if (dot != std::string::npos && (slash == std::string::npos || dot > slash) && !endsWith(l, "}") && fileType(l) != FileType::cmake)
                if (Command* f = add("include", a[0].t, c.line)) { f->notes.push_back("included as CMake code, but its name is not one rsBuildRuns reads"); return; }
            path(n, a[0].t, c.line);
        } else if (n == "set" && a.size() > 1 && buildSetting(a[0].t)) setting(a[0].t, a, 1);
        else if (n == "set" && a.size() > 1 && startsWith(a[0].t, "ENV{") && endsWith(a[0].t, "}") && environmentSetting(a[0].t.substr(4, a[0].t.size() - 5))) setting(a[0].t, a, 1);
        else if (n == "variable_watch" && a.size() > 1) add(n, a[1].t, a[1].line);
        else if (n == "set_property" || n == "set_target_properties") {
            size_t i = 0;
            while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
            const bool pairs = i < a.size() && a[i].t == "PROPERTIES";
            const size_t targets = i;
            for (++i; i + 1 < a.size(); i += 2) {
                if (a[i].t == "EXCLUDE_FROM_ALL") for (size_t k = 0; k < targets; ++k) use("target " + a[k].t, "EXCLUDE_FROM_ALL " + a[i + 1].t, a[i].line);
                if (toolName(a[i].t)) {
                    std::vector<Arg> v = pairs ? std::vector<Arg>{a[i + 1]} : std::vector<Arg>(a.begin() + static_cast<long>(i) + 1, a.end());
                    setting(a[i].t, v, 0);
                }
                if (!pairs) break;
            }
        } else if (n == "cmake_parse_arguments" && function >= 0 && !a.empty()) {
            // the older form starts with the prefix, the newer one with PARSE_ARGV <n>
            Function& f = out.functions[static_cast<size_t>(function)];
            const bool numbered = a[0].t == "PARSE_ARGV" && a.size() > 2;
            const size_t p = numbered ? 2 : 0;
            auto at = [&](size_t i) { return i < a.size() ? a[i].t : std::string(); };
            Function::Parse parse{at(p), at(p + 1), at(p + 2), at(p + 3), 0, c.line};
            if (numbered) parse.from = a[1].t.find_first_not_of("0123456789") == std::string::npos && a[1].t.size() < 3 ? std::stoul(a[1].t) : 0;
            else if (std::any_of(a.begin(), a.end(), [](const Arg& x) { return x.t == "${ARGN}"; })) parse.from = f.params.size();
            f.parses.push_back(std::move(parse));
        } else if (!common.count(n)) {
            use("function " + n, "a call", c.line);
            ::Call call{n, {}, c.line + shift, function, condition()};
            for (auto& x : a) call.args.push_back(shown(x));
            out.calls.push_back(std::move(call));
        }
    }

    // Somebody names this target or function. Kept as a variable, so that a change is found like any other.
    void use(const std::string& what, const std::string& by, int line) { out.vars.add(what, by, line + shift, Scope::cache); }

    void needs(const Statement& c, const Words& words) {
        for (size_t i = 0; i < c.a.size(); ++i)
            if (c.a[i].t == "DEPENDS") for (++i; i < c.a.size() && !words.count(c.a[i].t); ++i) use("target " + c.a[i].t, "DEPENDS of " + (c.name == "add_custom_target" ? c.a[0].t : c.name), c.a[i].line);
    }

    // if, else, function and their ends. True when there is nothing more to see in it.
    bool block(const Statement& c) {
        const std::string& n = c.name;
        if (n == "if") ifs.push_back({join(c.a, 0, c.a.size()), ""});
        else if (n == "elseif" && !ifs.empty()) ifs.back().second = "elseif " + join(c.a, 0, c.a.size());
        else if (n == "else" && !ifs.empty()) ifs.back().second = "else";
        else if (n == "while") ifs.push_back({join(c.a, 0, c.a.size()), ""});
        else if ((n == "endif" || n == "endwhile") && !ifs.empty()) ifs.pop_back();
        else if (n == "return") {
            // if(NOT DOCS) return() endif() is a condition for all that follows
            const std::string when = around();
            std::string& all = left[function >= 0];
            const std::string rest = when.empty() ? "behind return()" : "not (" + when + ")";
            if (all.find(rest) == std::string::npos) all += (all.empty() ? "" : " and ") + rest;
        }
        else if ((n == "function" || n == "macro") && !c.a.empty()) {
            Function f{lower(c.a[0].t), {}, {}, c.line, INT_MAX, n == "macro"};
            for (size_t i = 1; i < c.a.size(); ++i) f.params.push_back(c.a[i].t);
            function = static_cast<int>(out.functions.size());
            left[1].clear();
            out.functions.push_back(std::move(f));
        } else if (n == "endfunction" || n == "endmacro") {
            if (function >= 0) out.functions[static_cast<size_t>(function)].end = c.line;
            function = -1;
        }
        else return false;
        return true;
    }
    std::string condition() const {
        const std::string& gone = left[function >= 0];
        const std::string in = around();
        return gone.empty() || in.empty() ? gone + in : gone + " and " + in;
    }
    std::string around() const {
        std::string s;
        for (auto& [first, now] : ifs) s += (s.empty() ? "" : " and ") + (now.empty() ? first : now == "else" ? "not (" + first + ")" : now.substr(7));
        return s;
    }
    // Commands that cannot be a function of the project, so calls of them need not be kept
    static inline const Words common{"set", "unset", "message", "list", "string", "math", "file", "endforeach", "foreach", "while", "endwhile", "return", "break",
        "continue", "project", "option", "cmake_minimum_required", "cmake_policy", "add_library", "add_executable", "add_subdirectory", "add_dependencies",
        "add_test", "enable_testing", "target_link_libraries", "target_include_directories", "target_compile_definitions", "target_compile_options",
        "target_compile_features", "target_sources", "target_link_options", "set_target_properties", "set_property", "get_property",
        "get_target_property", "get_filename_component", "find_package", "find_library", "find_path", "find_file", "find_program", "include_directories",
        "link_directories", "add_definitions", "add_compile_options", "add_compile_definitions", "configure_file", "install", "source_group", "export",
        "include", "include_guard", "mark_as_advanced", "fetchcontent_makeavailable", "fetchcontent_getproperties"};

    Extracted& out;
    std::vector<std::pair<std::string, std::string>> ifs;
    std::string left[2];  // what holds once a return() was passed, in the file and in the function
    int function = -1;
    std::string prefix;
    int shift = 0, depth = 0;
};
}  // namespace

static bool interpreter(const std::string& p) {
    for (auto* w : {"python", "bash", "perl", "ruby", "node", "powershell", "pwsh"})
        if (p.find(w) != std::string::npos) return true;
    return p == "sh" || p == "zsh" || p == "dash";
}

bool fileOperation(const std::string& word) {
    static const Words ops{"copy", "copy_if_different", "copy_if_newer", "copy_directory", "copy_directory_if_different", "copy_directory_if_newer",
        "make_directory", "echo", "echo_append", "touch", "touch_nocreate", "rm", "remove", "remove_directory", "rename", "create_symlink",
        "create_hardlink", "compare_files", "cat", "sleep", "true", "false", "tar", "md5sum", "sha256sum"};
    return ops.count(word) > 0;
}

std::vector<std::string> deciding(const std::vector<std::string>& line) {
    static const Words before{"env", "time", "nice", "nohup", "sudo", "xcrun", "ccache", "sccache", "exec", "call", "start"};
    std::vector<std::string> out;
    size_t i = 0;
    auto is = [&](size_t k, const char* w) { return k < line.size() && line[k] == w; };
    auto options = [&] {
        while (i < line.size() && (startsWith(line[i], "-") || line[i].find('=') != std::string::npos)) i += is(i, "-sdk") || is(i, "--sdk") || is(i, "-u") ? 2 : 1;
    };
    while (i < line.size()) {
        out.push_back(line[i]);
        std::string p = lower(line[i].substr(line[i].find_last_of("/\\") + 1));
        if (endsWith(p, ".exe")) p.resize(p.size() - 4);
        ++i;
        if (p == "${cmake_command}" || p == "cmake") {
            if (is(i, "-E") && (is(i + 1, "env") || is(i + 1, "time"))) { i += 2; options(); continue; }
            if (is(i, "-E") && is(i + 1, "chdir")) { i += 3; continue; }
            for (; i + 1 < line.size(); ++i) if (is(i, "-P")) { out.push_back(line[i + 1]); break; }
            break;
        }
        if (before.count(p)) { options(); continue; }
        if (p == "cmd") { while (i < line.size() && startsWith(line[i], "/")) ++i; continue; }
        if (!interpreter(p)) break;
        while (i < line.size() && startsWith(line[i], "-")) ++i;
        if (i < line.size()) out.push_back(line[i]);
        break;
    }
    return out;
}

bool toolName(const std::string& n) {
    if (startsWith(n, "RULE_LAUNCH_") || n == "CMAKE_CROSSCOMPILING_EMULATOR" || n == "CROSSCOMPILING_EMULATOR") return true;
    for (auto* e : {"_COMPILER_LAUNCHER", "_LINKER_LAUNCHER", "_CLANG_TIDY", "_CPPCHECK", "_CPPLINT", "_INCLUDE_WHAT_YOU_USE"})
        if (endsWith(n, e)) return true;
    if (!startsWith(n, "CMAKE_")) return false;
    // the command lines CMake fills in for every source file or library
    for (auto* e : {"_COMPILE_OBJECT", "_LINK_EXECUTABLE", "_CREATE_SHARED_LIBRARY", "_CREATE_SHARED_MODULE", "_CREATE_STATIC_LIBRARY", "_ARCHIVE_CREATE", "_ARCHIVE_APPEND", "_ARCHIVE_FINISH"})
        if (endsWith(n, e)) return true;
    return n.size() > 15 && endsWith(n, "_COMPILER");
}

bool buildSetting(const std::string& n) {
    static const Words ok{"CMAKE_TOOLCHAIN_FILE", "VCPKG_CHAINLOAD_TOOLCHAIN_FILE", "CMAKE_MAKE_PROGRAM", "CMAKE_LINKER", "CMAKE_AR", "CMAKE_RANLIB",
        "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE",
        "CPACK_PRE_BUILD_SCRIPTS", "CPACK_POST_BUILD_SCRIPTS", "CPACK_INSTALL_SCRIPT", "CPACK_INSTALL_SCRIPTS", "CPACK_PROJECT_CONFIG_FILE"};
    return ok.count(n) || startsWith(n, "FETCHCONTENT_SOURCE_DIR_") || (startsWith(n, "CMAKE_") && toolName(n)) ||
        (startsWith(n, "CMAKE_PROJECT_") && (endsWith(n, "_INCLUDE") || endsWith(n, "_INCLUDE_BEFORE")));
}

bool environmentSetting(const std::string& n) {
    static const Words ok{"CC", "CXX", "OBJC", "OBJCXX", "FC", "RC", "ASM", "ASM_NASM", "CUDACXX", "HIPCXX", "ISPC", "CSC", "SWIFTC", "PATH", "LD_PRELOAD", "DYLD_INSERT_LIBRARIES"};
    return ok.count(n) || buildSetting(n);
}

std::vector<std::string> loadingOptions(const std::string& text) {
    std::vector<std::string> out;
    if (text.find("-f") == std::string::npos && text.find("-load") == std::string::npos && text.find("plugin") == std::string::npos && text.find("-ld-path") == std::string::npos) return out;
    const auto all = words(text);
    for (size_t i = 0; i < all.size(); ++i) {
        const std::string& w = all[i];
        if (endsWith(w, "analyze:plugin") || w == "-wrapper" || (w == "-load" && i && all[i - 1] == "-Xclang")) {
            std::string o = w;
            for (size_t k = i + 1; k < all.size() && k < i + 3; ++k) { o += " " + all[k]; if (all[k] != "-Xclang") break; }
            out.push_back(o);
            continue;
        }
        for (auto* p : {"-fplugin=", "-fpass-plugin=", "-fuse-ld=", "--ld-path=", "analyze:plugin"})
            if (w.find(p) != std::string::npos) { out.push_back(w); break; }
    }
    return out;
}

Extracted extractCmake(const std::string& path, const std::string& text) {
    Extracted out;
    const std::string p = lower(path);
    Lexer lex{text};
    if (!lex.run()) {
        // config.h.cmake is a header to fill in. CMake could not run it either.
        std::string name = p.substr(p.find_last_of('/') + 1);
        name.erase(name.rfind(".cmake") == std::string::npos ? 0 : name.rfind(".cmake"));
        for (auto* e : {".h", ".hh", ".hpp", ".hxx", ".c", ".cc", ".cpp", ".cxx", ".in", ".xml", ".pc", ".rc", ".json", ".plist", ".py", ".sh", ".txt", ".yml", ".html",
                ".iss", ".iss6", ".ini", ".cfg", ".conf", ".desktop", ".service", ".pod", ".md", ".yaml", ".nsi", ".nsh", ".wxs", ".qrc", ".bat", ".ps1", ".spec", ".java", ".cs", ".js", ".css", ".svg", ".tex"})
            out.notScript = out.notScript || endsWith(name, e);
        out.error = lex.error;
        out.errorLine = lex.line;
        return out;
    }
    Script(out).read(lex.calls);
    return out;
}
