// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <map>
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
    bool late = false;  // cmake_language(DEFER) keeps it for the end of the folder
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

    // CMake takes CMAKE\_AR for CMAKE_AR. A backslash in front of a letter, a bracket or a quote means something else, and stays.
    bool idle(size_t p) const { return at(p, '\\') && p + 1 < s.size() && std::string_view("_-./+:=<>,~%&|!*?^@").find(s[p + 1]) != std::string_view::npos; }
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
    // Where a word without quotes around it ends, the way the lexer of CMake has it: a"b c"d is one, but a"#"d is three. Or p when none starts there.
    size_t wordEnd(size_t p) const {
        // $(MAKE), a letter, or a sign behind a backslash
        auto piece = [&](size_t q) {
            if (q >= s.size()) return q;
            if (s[q] == '$' && at(q + 1, '(')) {
                size_t e = q + 2;
                while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
                if (at(e, ')')) return e + 1;
            }
            if (s[q] == '\\') return q + 1 < s.size() && s[q + 1] != '\n' ? q + 2 : q;
            return std::string_view(" \t\r\n()#\"[=").find(s[q]) == std::string_view::npos ? q + 1 : q;
        };
        for (size_t from = p;;) {
            size_t q = piece(p);
            if (q == p && p < s.size() && (s[p] == '[' || s[p] == '=')) q = p + 1;
            else if (q == p && p > from && s[p] == '"') {
                size_t e = p + 1;
                for (size_t next; (next = piece(e)) != e || at(e, ' ') || at(e, '\t') || at(e, '[') || at(e, '=');) e = next != e ? next : e + 1;
                if (at(e, '"')) q = e + 1;
            }
            if (q == p) return p;
            p = q;
        }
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
                    if (idle(i)) { a.t += s[i + 1]; i += 2; continue; }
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
            // It can hold several words with a ; between them. Quotes inside of a word do not keep a list together.
            const size_t end = std::max(wordEnd(i), i + 1);
            for (; i < end; ++i) {
                if (s[i] == ';') { if (!a.t.empty()) { c.a.push_back(a); a.t.clear(); } continue; }
                if (s[i] == '\n') ++line;
                if (idle(i)) ++i;
                else if (s[i] == '\\' && i + 1 < end) a.t += s[i++];
                a.t += s[i];
            }
            if (a.t.empty()) return true;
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
                else if (d == ' ' || d == '\t' || d == '\r') ++i;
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

bool off(const std::string& value) {
    const std::string l = lower(tidy(value));
    return l == "0" || l == "off" || l == "no" || l == "false" || l == "n";
}

// For the check of certificates CMake takes everything for off that is none of these
bool on(const std::string& value) {
    const std::string l = lower(tidy(value));
    return l == "1" || l == "on" || l == "yes" || l == "true" || l == "y" || l.find('$') != std::string::npos;
}

bool endsWithAny(const std::string& t, std::initializer_list<const char*> tails) {
    return std::any_of(tails.begin(), tails.end(), [&](const char* e) { return endsWith(t, e); });
}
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
// Where the value ends in set(X a b CACHE STRING "help" FORCE). CMake only knows CACHE and PARENT_SCOPE in their place at the end, elsewhere they are words like others.
size_t valueEnd(const std::vector<Arg>& a) {
    const size_t n = a.size();
    if (n > 1 && a[n - 1].t == "PARENT_SCOPE") return n - 1;
    const size_t last = n > 4 && a[n - 1].t == "FORCE" ? n - 1 : n;
    for (size_t e = last > 3 ? last - 3 : 1; e < last; ++e) if (a[e].t == "CACHE") return e;
    return n;
}

// Where CALL or EVAL stands in cmake_language(DEFER DIRECTORY x ID_VAR CALL CALL f), whose variable can be called like that
size_t calledAt(const std::vector<Arg>& a, size_t from) {
    const bool defer = from < a.size() && a[from].t == "DEFER";
    size_t i = from + defer;
    if (defer) while (i < a.size() && (a[i].t == "DIRECTORY" || a[i].t == "ID" || a[i].t == "ID_VAR")) i += 2;
    while (i < a.size() && a[i].t != "CALL" && a[i].t != "EVAL") ++i;
    // behind a word that is in a variable
    if (defer && i + 1 < a.size() && a[i + 1].t == "CALL") ++i;
    return std::min(i, a.size());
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
const Words portWords{"COMMAND", "SHELL", "WORKING_DIRECTORY", "LOGNAME", "LOGFILE_ROOT", "COUNT", "ALLOW_IN_DOWNLOAD_MODE", "NO_PARALLEL_COMMAND", "SAVE_LOG_FILES", "TARGET_BYPRODUCTS", "TIMEOUT", "OUTPUT_VARIABLE", "ERROR_VARIABLE", "RESULT_VARIABLE", "OUTPUT_STRIP_TRAILING_WHITESPACE", "ERROR_STRIP_TRAILING_WHITESPACE"};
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
    // only: the statements to look at, when the others are read for their variables alone
    Script(Extracted& out, bool port, const std::vector<bool>* only = nullptr) : out(out), port(port), only(only) {}

    void read(const std::vector<Statement>& all) {
        int at = 0;
        for (auto c : all) {
            builtIn(c);
            define(c);
            filledIn();
            if (!block(c) && (!only || (*only)[static_cast<size_t>(at)])) look(c);
            if (!only) open(c);
            // a template has the variables of the file that fills it in
            if (c.name == "configure_file" && !c.a.empty() && endsWith(c.a[0].t, ".cmake.in")) { out.links.push_back({c.a[0].t, c.line}); out.links.back().seen = true; }
            ++at;
        }
        spell();
        for (auto& m : made) if (!spoiled.count(m.second)) out.made.insert(m);
        for (auto& [to, w] : written) if (w.pieces > 1 || w.code.text.find("${") != std::string::npos) out.commands.push_back(std::move(w.code));
    }

private:
    using Scope = Value::Scope;
    // Keeps what could be another command, or give a value to a setting, for all that this file says
    void open(const Statement& c) {
        const auto& a = c.a;
        std::vector<size_t> words;
        if (c.name == "set" || c.name == "file" || c.name == "install" || c.name == "cmake_language") words = {0};
        else if (c.name == "list") words = {1};
        else if (c.name == "string") words = {0, 1};
        else if (c.name == "set_property" || (startsWith(c.name, "set_") && endsWith(c.name, "_properties"))) {
            size_t i = 0;
            while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
            if (i < a.size() && a[i].t == "PROPERTIES") for (size_t k = i + 1; k < a.size(); k += 2) words.push_back(k);
            else for (size_t k = 0; k < a.size() && k < 2; ++k) words.push_back(k);
            if (i < a.size() && a[i].t == "PROPERTY") words.push_back(i + 1);
        }
        Open o{c.name, {}, {}, c.line + shift, function, condition()};
        for (size_t w : words) if (w < a.size() && !a[w].bracket && a[w].t.find("${") != std::string::npos) for (auto& n : out.vars.names(a[w].t)) o.names.insert(n);
        if (o.names.empty()) return;
        for (auto& x : a) o.args.push_back({x.t, x.quoted, x.bracket});
        out.open.push_back(std::move(o));
    }
    void builtIn(Statement& c) const {
        // After somebody defined execute_process() again, the real one is called _execute_process()
        static const Words more{"execute_process", "exec_program", "add_custom_command", "add_custom_target", "try_run", "try_compile", "cmake_language", "variable_watch"};
        if (c.name.size() > 1 && c.name[0] == '_') {
            const std::string real = c.name.substr(1);
            if ((more.count(real) || common.count(real)) && std::none_of(out.functions.begin(), out.functions.end(), [&](const Function& f) { return f.name == c.name; })) c.name = real;
        }
        // set(CACHE{x} TYPE STRING HELP "..." VALUE a b), new in CMake 4.2, is written the old way here
        if (c.name == "set" && !c.a.empty() && startsWith(c.a[0].t, "CACHE{") && endsWith(c.a[0].t, "}")) {
            std::vector<Arg> old{c.a[0]};
            old[0].t = old[0].t.substr(6, old[0].t.size() - 7);
            auto v = std::find_if(c.a.begin(), c.a.end(), [](const Arg& x) { return x.t == "VALUE"; });
            if (v != c.a.end()) old.insert(old.end(), v + 1, c.a.end());
            old.push_back(c.a[0]);
            old.back().t = "CACHE";
            c.a = std::move(old);
        }
        // cmake_language(CALL set x y) is set(x y)
        if (c.name == "cmake_language") {
            const bool own = std::any_of(out.functions.begin(), out.functions.end(), [](const Function& f) { return f.name == "_cmake_language"; });
            size_t from = 0;
            // what it calls can be one of these again
            while (c.name == "cmake_language" || (c.name == "_cmake_language" && !own)) {
                const size_t i = calledAt(c.a, from);
                c.late = c.late || (from < c.a.size() && c.a[from].t == "DEFER");
                if (i + 1 >= c.a.size() || c.a[i].t != "CALL" || c.a[i + 1].t.find('$') != std::string::npos) break;
                c.name = lower(c.a[i + 1].t);
                from = i + 2;
            }
            if (c.name == "_cmake_language" && !own) c.name = "cmake_language";
            if (from) {
                c.a.erase(c.a.begin(), c.a.begin() + static_cast<long>(from));
                if (c.name != "cmake_language") { builtIn(c); return; }
            }
        }
        // vcpkg_host_path_list(PREPEND ENV{PATH} x)
        if (c.name == "vcpkg_host_path_list" && c.a.size() > 2 && startsWith(c.a[1].t, "ENV{")) {
            c.name = "set";
            c.a.erase(c.a.begin());
        }
        // vcpkg_list(APPEND x y) is list(APPEND x y)
        if (c.name == "vcpkg_list" && c.a.size() > 1) {
            c.name = c.a[0].t == "SET" ? "set" : "list";
            if (c.name == "set") c.a.erase(c.a.begin());
        }
        // the two macros of CMakeForceCompiler
        if (startsWith(c.name, "cmake_force_") && endsWith(c.name, "_compiler") && !c.a.empty()) {
            std::string language = c.name.substr(12, c.name.size() - 21);
            std::transform(language.begin(), language.end(), language.begin(), [](unsigned char x) { return static_cast<char>(std::toupper(x)); });
            c = {"set", {{"CMAKE_" + language + "_COMPILER", c.line}, c.a[0]}, c.line};
        }
    }

    void define(const Statement& c) {
        auto& a = c.a;
        auto until = [&](size_t from, std::initializer_list<const char*> stops) {
            size_t e = from;
            while (e < a.size() && std::none_of(stops.begin(), stops.end(), [&](const char* w) { return a[e].t == w; })) ++e;
            return join(a, from, e);
        };
        if (a.empty()) return;
        auto text = [&](size_t i) { return i < a.size() ? shown(a[i]) : std::string(); };
        // set() in a function stays there, in a macro it does not
        const Scope here = depth || (function >= 0 && !out.functions[static_cast<size_t>(function)].macro) ? Scope::local : Scope::file;
        out.vars.sure(ifs.empty() && function < 0 && !c.late);
        out.vars.running(function >= 0 || c.late);
        out.vars.always(ifs.empty() && function >= 0 && !c.late);
        if (filled(c, here)) return;
        // the help text of a cache entry is not part of its value
        if (c.name == "set" && a.size() > 1 && startsWith(a[0].t, "ENV{")) out.vars.add(a[0].t, text(1), a[0].line + shift, Scope::cache);
        else if (c.name == "set" && a.size() > 1) {
            const size_t e = valueEnd(a);
            out.vars.add(a[0].t, join(a, 1, e), a[0].line + shift, e == a.size() ? here : a[e].t == "CACHE" ? Scope::cache : Scope::file);
            if (e < a.size() && a[e].t == "PARENT_SCOPE" && function < 0) out.vars.raise(a[0].t);
        }
        else if (c.name == "unset") out.vars.add(a[0].t, "(unset)", c.line + shift, here);
        else if (c.name == "option") out.vars.add(a[0].t, a.size() > 2 ? a[2].t : "OFF", c.line + shift, Scope::cache);
        else if (c.name == "find_program" || c.name == "find_file" || c.name == "find_path" || c.name == "find_library")
            { given(a[0].t, c.name + " " + until(1, {"DOC", "REQUIRED"}), c.line, Scope::cache); if (c.name == "find_program") got.clear(); }
        else if (c.name == "string" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND" || a[0].t == "CONCAT")) {
            // nothing goes between the pieces
            std::string all;
            for (size_t i = 2; i < a.size(); ++i) all += a[i].t;
            out.vars.add(a[1].t, all, c.line + shift, here, a[0].t == "APPEND");
            if (a[0].t == "APPEND") out.vars.glue(a[1].t);
        } else if (c.name == "list" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND"))
            out.vars.add(a[1].t, join(a, 2, a.size()), c.line + shift, here, a[0].t == "APPEND");
        else if ((c.name == "list" && a[0].t == "INSERT" && a.size() > 3)) out.vars.add(a[1].t, join(a, 3, a.size()), c.line + shift, here, true);
        else if (c.name == "string" && a[0].t == "REPLACE" && a.size() > 4) replaced(a[3].t, join(a, 4, a.size()), shown(a[1]), shown(a[2]), c.line, here);
        else if (c.name == "string" && a.size() > 5 && a[0].t == "REGEX" && a[1].t == "REPLACE") replaced(a[4].t, join(a, 5, a.size()), shown(a[2]), shown(a[3]), c.line, here);
        else if (c.name == "string" && a[0].t == "JOIN" && a.size() > 3) given(a[2].t, join(a, 3, a.size()) + " with JOIN " + shown(a[1]), c.line, here);
        else if (c.name == "project") {
            for (size_t i = 1; i + 1 < a.size(); ++i)
                if (a[i].t == "VERSION") for (auto& n : {std::string("PROJECT_VERSION"), a[0].t + "_VERSION"}) out.vars.add(n, a[i + 1].t, a[i].line + shift);
        } else if (c.name == "return" && function >= 0 && a[0].t == "PROPAGATE") {
            // what the function set by then belongs to the caller
            for (size_t i = 1; i < a.size(); ++i) if (auto* own = out.vars.find(a[i].t)) {
                // each of them once, however often its name is written
                size_t& from = handedBack[a[i].t];
                const std::vector<Value> since(own->begin() + static_cast<long>(from), own->end());
                for (auto& v : since) if (v.line >= out.functions[static_cast<size_t>(function)].line) out.vars.add(a[i].t, v.text, v.line);
                from = out.vars.find(a[i].t)->size();
            }
        } else if (c.name == "load_cache" && a.size() > 3 && a[1].t == "READ_WITH_PREFIX") {
            for (size_t i = 3; i < a.size(); ++i) given(a[2].t + a[i].t, shown(a[0]) + " with load_cache " + a[i].t, c.line, here);
        } else if (c.name == "foreach" && a.size() > 1) {
            size_t zip = 1;
            while (zip < a.size() && a[zip].t != "ZIP_LISTS") ++zip;
            if (zip < a.size()) {
                // foreach(one two IN ZIP_LISTS a b), or a single name with _0 and _1 behind it
                for (size_t i = zip + 1; i < a.size(); ++i) {
                    const size_t k = i - zip - 1;
                    out.vars.add(zip == 2 ? a[0].t + "_" + std::to_string(k) : a[std::min(k, zip - 2)].t, "${" + a[i].t + "}", a[i].line + shift, Scope::local);
                }
                return;
            }
            bool lists = false;
            for (size_t i = 1; i < a.size(); ++i) {
                if (a[i].t == "IN" || a[i].t == "RANGE") continue;
                if (a[i].t == "LISTS" || a[i].t == "ITEMS") { lists = a[i].t == "LISTS"; continue; }
                given(a[0].t, lists ? "${" + a[i].t + "}" : shown(a[i]), a[i].line, Scope::local);
            }
        }
    }

    // A value that does not come from set(), which look() knows
    void given(const std::string& name, const std::string& value, int line, Scope scope) {
        out.vars.add(name, value, line + shift, scope);
        out.vars.work(name);
        got.push_back({name, value, line, std::string::npos, std::string::npos});
    }
    // The file can have " with " and " -> " in it as well, so the places of our own are kept
    void replaced(const std::string& name, const std::string& value, const std::string& old, const std::string& by, int line, Scope scope) {
        given(name, value + " with " + old + " -> " + by, line, scope);
        got.back().with = value.size();
        got.back().to = value.size() + 6 + old.size();
    }
    // A module of CMake, or a helper for the ports of vcpkg, starts what this variable names
    bool startsProgram(const std::string& n) const { return moduleProgram(n) || (port && portProgram(n)); }
    std::map<std::string, size_t> handedBack;  // how many values of a variable return(PROPAGATE) has seen
    // The same settings that assigned() looks for. string(JOIN "" CMAKE_C_COMPILER_LAUNCHER a b) is as good as set().
    void filledIn() {
        const auto all = std::move(got);
        got.clear();
        for (auto& [n, v, line, ownWith, ownTo] : all) {
            const std::string own = "${" + n + "}";
            // the last one is from this program, one further in front can be from the file
            static const Words ways{"REVERSE", "REPEAT", "SUBSTRING", "MATCH", "MATCHALL", "GET", "LENGTH", "FIND", "SUBLIST", "JOIN", "POP_FRONT", "POP_BACK", "TRANSFORM", "GLOB", "GLOB_RECURSE", "READ", "STRINGS", "SORT", "FILTER", "REMOVE_ITEM", "REMOVE_AT", "REMOVE_DUPLICATES",
                "STRIP", "TOLOWER", "TOUPPER", "GENEX_STRIP", "MAKE_C_IDENTIFIER", "HEX", "ASCII", "CONFIGURE", "RANDOM", "TIMESTAMP", "UUID", "load_cache"};
            const size_t to = ownTo;
            size_t with = to == std::string::npos ? v.rfind(" with ") : ownWith;
            if (with != std::string::npos && to == std::string::npos) {
                const std::string way = v.substr(with + 6, v.find(' ', with + 6) - with - 6);
                if (!ways.count(way) && !startsWith(way, "REPLACE_") && !startsWith(way, "REMOVE_") && !startsWith(way, "INSERT")) with = std::string::npos;
            }
            const bool looked = startsWith(v, "find_"), asked = startsWith(v, "the output of ");
            // file(TO_CMAKE_PATH "${X}" X) and list(SORT X) bring nothing new, string(STRIP "${X} y" X) does
            std::string rest = v.substr(0, with);
            for (size_t at; (at = rest.find(own)) != std::string::npos;) rest.erase(at, own.size());
            if (rest.find_first_not_of(" ;\"") == std::string::npos && to == std::string::npos && v.find(" with TRANSFORM ") == std::string::npos) continue;
            const bool whole = v.find_first_of(" ") == std::string::npos && startsWith(v, "${") && v.find('}') == v.size() - 1;
            if (buildSetting(n) || uncheckedSetting(n, v) || ((moduleProgram(n) || (port && portProgram(n))) && !whole && !looked)) { if (Command* c = add("tool setting " + n, v, line)) c->decides = c->text; }
            else if (looked || asked) continue;
            else if (rawFlags(n)) shell(n, v.find(" with TRANSFORM ") != std::string::npos ? v.substr(with + 6) : to != std::string::npos && with != std::string::npos ? v.substr(to + 4) : v.substr(0, with), v, line);
            else if (searchFolder(n)) search("search folder " + n, n, v, v, line, "", n.find("PKG_CONFIG") == std::string::npos && n != "VCPKG_INSTALLED_DIR");
            else if (const std::string package = packageOf(n); !package.empty()) search("search folder " + n, n, v, v, line, package);
            else if (startsWith(n, "CMAKE_") && n.find("_OUTPUT_DIRECTORY") != std::string::npos) lands("folder for the product " + n, "", v, line, true);
            else if (n == "CMAKE_INSTALL_PREFIX" || (startsWith(n, "CMAKE_INSTALL_") && endsWith(n, "DIR"))) lands("folder for the installation " + n, "", v, line, true);
            else if (packageCommand(n, v)) { if (Command* c = add("tool setting " + n, v, line)) c->decides = c->text; }
        }
    }

    // The other commands that put something into a variable. What they do to it is kept as text behind the value.
    bool filled(const Statement& c, Scope here) {
        auto& a = c.a;
        placed(c);
        auto put = [&](const std::string& name, const std::string& value) { given(name, value, c.line, here); return true; };
        const std::string& what = a[0].t;
        const size_t n = a.size();
        if (c.name == "string") {
            if ((what == "TOLOWER" || what == "TOUPPER" || what == "STRIP" || what == "GENEX_STRIP" || what == "MAKE_C_IDENTIFIER") && n > 2) return put(a[2].t, shown(a[1]));
            if (what == "CONFIGURE" && n > 2) return put(a[2].t, atSigns(shown(a[1])));
            if (what == "TIMESTAMP" && n > 2 && a[2].t != "UTC") return put(a[1].t, shown(a[2]));
            if (what == "REVERSE" && n > 2) return put(a[2].t, shown(a[1]) + " with REVERSE");
            if (what == "REPEAT" && n > 3) return put(a[3].t, shown(a[1]) + " with " + what + " " + a[2].t);
            if (what == "SUBSTRING" && n > 4) return put(a[4].t, shown(a[1]) + " with " + what + " " + join(a, 2, 4));
            if (what == "REGEX" && n > 3 && a[1].t == "QUOTE") return put(a[2].t, join(a, 3, n));
            if (what == "REGEX" && n > 4 && startsWith(a[1].t, "MATCH")) return put(a[3].t, join(a, 4, n) + " with " + a[1].t + " " + shown(a[2]));
            if (what == "JSON" && n > 3) {
                const size_t at = a[2].t == "ERROR_VARIABLE" ? 4 : 2;
                return at < n && put(a[1].t, join(a, at + 1, n) + (a[at].t == "GET" ? "" : " with " + a[at].t));
            }
            if (what == "LENGTH" && n > 2) return put(a[2].t, shown(a[1]) + " with LENGTH");
            if (what == "FIND" && n > 3) return put(a[3].t, join(a, 1, 3) + " with FIND");
            if (what == "ASCII" && n > 2) {
                std::string all;
                for (size_t i = 1; i + 1 < n; ++i) {
                    if (a[i].t.empty() || a[i].t.size() > 3 || a[i].t.find_first_not_of("0123456789") != std::string::npos) return put(a[n - 1].t, join(a, 0, n - 1));
                    all += static_cast<char>(std::stoi(a[i].t));
                }
                return put(a[n - 1].t, all);
            }
        } else if (c.name == "math" && n > 2 && what == "EXPR") return put(a[1].t, shown(a[2]));
        else if (c.name == "list" && n > 1 && (what == "REVERSE" || what == "SORT" || what == "REMOVE_AT" || what == "REMOVE_ITEM" || what == "FILTER" || (n == 2 && startsWith(what, "POP_"))))
            return put(a[1].t, "${" + a[1].t + "} with " + what + (n > 2 ? " " + join(a, 2, n) : ""));
        else if (c.name == "list" && n > 2) {
            const std::string from = "${" + a[1].t + "}";
            if (what == "GET" || what == "FIND" || what == "LENGTH") return put(a[n - 1].t, from + " with " + what + " " + join(a, 2, n - 1));
            if (what == "SUBLIST" && n > 4) return put(a[4].t, from + " with SUBLIST " + join(a, 2, 4));
            if (what == "JOIN" && n > 3) return put(a[3].t, from + " with JOIN " + shown(a[2]));
            if (what == "POP_FRONT" || what == "POP_BACK") {
                for (size_t i = 2; i < n; ++i) put(a[i].t, from + " with " + what + " " + std::to_string(i - 1));
                return true;
            }
            if (what == "TRANSFORM") {
                size_t e = 2;
                while (e < n && a[e].t != "OUTPUT_VARIABLE") ++e;
                return put(e + 1 < n ? a[e + 1].t : a[1].t, from + " with TRANSFORM " + join(a, 2, e));
            }
        } else if (c.name == "separate_arguments" && n > 1) {
            size_t i = 1;
            while (i < n && (endsWith(a[i].t, "_COMMAND") || a[i].t == "PROGRAM" || a[i].t == "SEPARATE_ARGS")) ++i;
            // the words of the command line, not one text
            std::string all;
            for (; i < n; ++i) all += (all.empty() ? "" : " ") + a[i].t;
            return put(what, all);
        } else if (c.name == "get_filename_component" && n > 2) return put(what, shown(a[1]) + (a[2].t == "PROGRAM" || a[2].t == "ABSOLUTE" || a[2].t == "REALPATH" ? "" : " with " + a[2].t));
        else if (c.name == "cmake_path" && n > 2) {
            size_t e = 2;
            while (e < n && a[e].t != "OUTPUT_VARIABLE") ++e;
            if (what == "CONVERT" && n > 3) return put(a[3].t, shown(a[1]));
            if (what == "SET") return put(a[1].t, join(a, a[2].t == "NORMALIZE" ? 3 : 2, n));
            if (startsWith(what, "APPEND")) {
                std::string all = "${" + a[1].t + "}";
                for (size_t i = 2; i < e; ++i) all += (what == "APPEND" ? "/" : "") + a[i].t;
                return put(e + 1 < n ? a[e + 1].t : a[1].t, all);
            }
            const std::string from = "${" + a[1].t + "}";
            if (what == "GET") return put(a[n - 1].t, from + " with GET " + join(a, 2, n - 1));
            if (startsWith(what, "REPLACE_") || startsWith(what, "REMOVE_")) return put(e + 1 < n ? a[e + 1].t : a[1].t, from + " with " + what + " " + join(a, 2, e));
            if (what == "NATIVE_PATH") return put(a[n - 1].t, from);
            if (what == "NORMAL_PATH" || what == "ABSOLUTE_PATH" || what == "RELATIVE_PATH") return put(e + 1 < n ? a[e + 1].t : a[1].t, from);
        } else if (c.name == "file" && n > 2) {
            if (what == "GLOB" || what == "GLOB_RECURSE") return put(a[1].t, join(a, 2, n) + " with " + what);
            if (what == "TO_CMAKE_PATH" || what == "TO_NATIVE_PATH" || what == "REAL_PATH" || what == "READ_SYMLINK") return put(a[2].t, shown(a[1]));
            if (what == "RELATIVE_PATH" && n > 3) return put(a[1].t, shown(a[3]));
            if (what == "READ" || what == "STRINGS") return put(a[2].t, shown(a[1]) + " with " + what);
        } else if (c.name == "execute_process") {
            // the text of the command itself does not say where its output goes
            for (size_t i = 0; i + 1 < n; ++i) if ((a[i].t == "OUTPUT_VARIABLE" || a[i].t == "ERROR_VARIABLE") && buildSetting(a[i + 1].t)) got.push_back({a[i + 1].t, "the output of " + join(a, what == "COMMAND" ? 1 : 0, i), a[i].line});
        } else if (c.name == "cmake_parse_arguments" && function < 0 && n > 4 && what != "PARSE_ARGV") {
            // outside of a function, where the words are all here
            Words options, keywords;
            for (auto& w : words(spaced(a[1].t))) options.insert(w);
            for (size_t k = 2; k < 4; ++k) for (auto& w : words(spaced(a[k].t))) keywords.insert(w);
            for (size_t i = 4; i < n; ++i) {
                if (!keywords.count(a[i].t)) continue;
                size_t e = i + 1;
                while (e < n && !keywords.count(a[e].t) && !options.count(a[e].t)) ++e;
                if (e > i + 1) put(what + "_" + a[i].t, join(a, i + 1, e));
                i = e - 1;
            }
            return true;
        } else if (c.name == "cmake_dependent_option" && n > 2 && buildSetting(what)) {
            return put(what, shown(a[2]));
        } else if (c.name == "set_property" && what == "GLOBAL") {
            size_t i = 1;
            while (i < n && a[i].t != "PROPERTY") ++i;
            if (i + 1 < n) out.vars.add("GLOBAL/" + a[i + 1].t, join(a, i + 2, n), c.line + shift, Scope::cache, i > 1);
            return true;
        } else if (c.name == "get_property" && n > 3) {
            size_t i = 1;
            while (i < n && a[i].t != "PROPERTY") ++i;
            if (i + 1 >= n) return false;
            const std::string& which = a[i + 1].t;
            if (a[1].t == "GLOBAL") return put(what, "${GLOBAL/" + which + "}");
            if (a[1].t == "VARIABLE") return put(what, "${" + which + "}");
            if (a[1].t == "CACHE") return put(what, which == "VALUE" ? "${" + a[2].t + "}" : "");
            return put(what, "${" + property(a[1].t != "DIRECTORY" && i > 2 ? a[2].t : "", which) + "}");
        } else if (c.name == "get_cmake_property" && n == 2) return put(what, "${GLOBAL/" + a[1].t + "}");
        else if ((c.name == "get_target_property" || c.name == "get_source_file_property") && n > 2) return put(what, "${" + property(a[1].t, a[n - 1].t) + "}");
        else if (c.name == "get_directory_property" && n > 1) return put(what, a[n - 2].t == "DEFINITION" ? "${" + (n > 4 && a[1].t == "DIRECTORY" ? inFolder(a[2].t) : "") + a[n - 1].t + "}" : "${" + property("", a[n - 1].t) + "}");
        else if (startsWith(c.name, "set_") && (c.name == "set_property" || endsWith(c.name, "_properties"))) properties(c);
        else if ((c.name == "add_executable" || c.name == "target_sources") && n > 1 && a[1].t != "IMPORTED" && a[1].t != "ALIAS")
            // for a program that the build makes and then runs
            out.vars.add("SOURCES/" + nameOf(what), join(a, 1, n), c.line + shift, Scope::cache, c.name == "target_sources");
        if ((c.name == "add_library" || c.name == "target_sources") && n > 1 && a[1].t != "IMPORTED" && a[1].t != "ALIAS") out.vars.add("LIBRARY/" + nameOf(what), join(a, 1, n), c.line + shift, Scope::cache, c.name == "target_sources");
        if (c.name == "add_library" && n > 2 && a[1].t == "ALIAS") out.vars.add("LINKS/" + nameOf(what), a[2].t, c.line + shift, Scope::cache, true);
        if (c.name == "link_libraries") out.vars.add("LINKS/.", join(a, 0, n), c.line + shift, Scope::cache, true);
        if (c.name == "target_link_libraries" && n > 1) out.vars.add("LINKS/" + nameOf(what), join(a, 1, n), c.line + shift, Scope::cache, true);
        return false;
    }

    // Properties are kept as variables, under the name of the target or file and also without it, for when it is in a variable
    static std::string nameOf(std::string s) {
        for (char& ch : s) if (!std::isalnum(static_cast<unsigned char>(ch)) && std::string_view("_-./+").find(ch) == std::string_view::npos) ch = '.';
        return s;
    }
    // A variable of another folder is "DIRECTORY/a/b/X", as far as its path is known
    static std::string inFolder(std::string dir) {
        dir = straight(dir.substr(dir.rfind('}') + 1));
        while (startsWith(dir, "/") || startsWith(dir, "../")) dir = dir.substr(dir.find('/') + 1);
        while (endsWith(dir, "/")) dir.pop_back();
        return dir.empty() || dir == "." || dir == ".." ? "" : "DIRECTORY/" + nameOf(dir) + "/";
    }
    static std::string property(const std::string& of, const std::string& name) {
        return "PROPERTY/" + (of.empty() || of.find('$') != std::string::npos ? "" : nameOf(of) + "/") + nameOf(name);
    }
    // Those that most targets have, so that the one of another target says nothing
    static bool usual(const std::string& name) {
        for (auto* part : {"DEFINITIONS", "DIRECTORIES", "OPTIONS", "FLAGS", "LIBRARIES", "SOURCES", "FEATURES", "FOLDER", "VERSION", "SUFFIX", "PREFIX", "_NAME"}) if (name.find(part) != std::string::npos) return true;
        return false;
    }
    void properties(const Statement& c) {
        auto& a = c.a;
        size_t i = 0;
        while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
        if (i + 1 >= a.size()) return;
        const bool pairs = a[i].t == "PROPERTIES", folder = c.name == "set_directory_properties" || a[0].t == "DIRECTORY";
        const bool more = std::any_of(a.begin(), a.begin() + static_cast<long>(i), [](const Arg& x) { return x.t == "APPEND" || x.t == "APPEND_STRING"; });
        const size_t of = pairs ? 0 : 1, last = i;
        for (++i; i < a.size(); i += 2) {
            const std::string value = join(a, i + 1, pairs ? i + 2 : a.size());
            std::string name = a[i].t;
            if (name.find('$') != std::string::npos || value.empty()) { if (pairs) continue; break; }
            if (startsWith(name, "IMPORTED_LOCATION_")) name = "IMPORTED_LOCATION";
            if (a[0].t == "CACHE") { for (size_t k = 1; k < last; ++k) if (name == "VALUE") given(a[k].t, value, a[i].line, Scope::cache); break; }
            if (!usual(name)) out.vars.add(property("", name), value, a[i].line + shift, Scope::cache, more);
            for (size_t k = of; k < last && !folder && a[k].t != "APPEND" && a[k].t != "APPEND_STRING"; ++k)
                if (a[k].t.find('$') == std::string::npos) out.vars.add(property(a[k].t, name), value, a[i].line + shift, Scope::cache, more);
            if (!pairs) break;
        }
    }

    // @name@ is ${name} for configure_file and string(CONFIGURE)
    static std::string atSigns(std::string t) {
        for (size_t p = 0; (p = t.find('@', p)) != std::string::npos; ++p) {
            size_t e = p + 1;
            while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) ++e;
            if (e > p + 1 && e < t.size() && t[e] == '@') t = t.substr(0, p) + "${" + t.substr(p + 1, e - p - 1) + "}" + t.substr(e + 1);
        }
        return t;
    }

    // Where this statement writes a file, and what goes into it: the text of it, or the file it is made from
    struct Output {
        std::string to, from;
        bool text = false, more = false;
        int line = 0;
    };
    static Output output(const Statement& c) {
        auto& a = c.a;
        const size_t n = a.size();
        auto behind = [&](const char* word) {
            for (size_t i = 0; i + 1 < n; ++i) if (a[i].t == word) return i + 1;
            return n;
        };
        auto text = [&](size_t from, size_t to) {
            std::string all;
            for (size_t i = from; i < to; ++i) all += unescape(a[i]);
            return all;
        };
        if (c.name == "configure_file" && n > 1) return {a[1].t, a[0].t};
        if (c.name == "write_file" && n > 1) return {a[0].t, text(1, n - (a[n - 1].t == "APPEND")), true, a[n - 1].t == "APPEND", a[1].line};
        if (c.name != "file" || n < 3) return {};
        const std::string& what = a[0].t;
        if (what == "WRITE" || what == "APPEND") return {a[1].t, text(2, n), true, what == "APPEND", a[2].line};
        if (what == "COPY_FILE" || what == "RENAME" || what == "CREATE_LINK") return {a[2].t, a[1].t};
        if (what == "COPY" || what == "INSTALL") if (const size_t to = behind("DESTINATION"); to < n) {
            const size_t name = behind("RENAME");
            return {a[to].t + (name < n ? "/" + a[name].t : ""), a[1].t == "FILES" && n > 2 ? a[2].t : a[1].t};
        }
        if (what == "GENERATE" || what == "CONFIGURE") if (const size_t to = behind("OUTPUT"); to < n) {
            if (const size_t in = behind("CONTENT"); in < n) return {a[to].t, unescape(a[in]), true, false, a[in].line};
            if (const size_t in = behind("INPUT"); in < n) return {a[to].t, a[in].t};
        }
        return {};
    }
    // A script that the build writes. A command that names it depends on what is in it.
    void placed(const Statement& c) {
        const Output o = output(c);
        if (const std::string name = o.to.substr(o.to.find_last_of('/') + 1); scriptName(lower(name)) && name.find('$') == std::string::npos)
            out.vars.add("WRITTEN/" + nameOf(lower(name)), o.from, c.line + shift, Scope::cache, o.more);
    }

    // set(${name}_tool x), when this file says what ${name} is
    void spell() {
        std::vector<std::pair<std::string, std::vector<Value>>> more;
        for (auto& [name, values] : out.vars.all()) {
            if (name.find("${") == std::string::npos) continue;
            std::vector<std::string> todo{name};
            std::set<std::string> done;
            while (!todo.empty() && done.size() < 200) {
                const std::string t = todo.back();
                todo.pop_back();
                if (!done.insert(t).second) continue;
                const auto names = out.vars.names(t);
                if (names.empty()) { if (t.find_first_of("$ ") == std::string::npos) more.emplace_back(t, values); continue; }
                const std::string how = "${" + names[0] + "}";
                const size_t at = t.find(how);
                auto* all = out.vars.find(names[0]);
                if (!all || at == std::string::npos) continue;
                for (auto& v : *all) for (auto& w : words(v.text)) if (w.find(how) == std::string::npos) todo.push_back(t.substr(0, at) + w + t.substr(at + how.size()));
            }
        }
        for (auto& [name, values] : more) for (auto& v : values) {
            out.vars.add(name, v.text, v.line, v.scope, v.more);
            // set(${n} ccache) when n is CMAKE_C_COMPILER_LAUNCHER
            const bool env = startsWith(name, "ENV{") && endsWith(name, "}");
            if (v.text.empty() || v.text == "\"\"" || buildSetting(v.name) || !(env ? environmentSetting(name.substr(4, name.size() - 5), v.text) : buildSetting(name) || startsProgram(name))) continue;
            Command c;
            c.kind = "tool setting " + name;
            c.text = c.decides = v.text;
            c.line = v.line;
            out.commands.push_back(std::move(c));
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
        // "$<$<BOOL:${dlls}>:${CMAKE_COMMAND};-E;copy;${dlls};x>", with COMMAND_EXPAND_LISTS behind it
        if (const std::string& t = a[from].t; to == from + 1 && startsWith(t, "$<") && t.back() == '>') {
            const size_t cmake = t.find(":${CMAKE_COMMAND};-E;");
            if (cmake == std::string::npos) return false;
            std::vector<Arg> inner(1);
            int depth = 0;
            for (size_t i = cmake + 1; i + 1 < t.size(); ++i) {
                depth += t.compare(i, 2, "$<") == 0 ? 1 : t[i] == '>' ? -1 : 0;
                if (depth < 0) return false;
                if (t[i] == ';' && !depth) inner.emplace_back();
                else inner.back().t += t[i];
            }
            return fileWork(inner, 0, inner.size());
        }
        if (to < from + 3 || (a[from].t != "${CMAKE_COMMAND}" && a[from].t != "@CMAKE_COMMAND@" && a[from].t != "cmake") || a[from + 1].t != "-E" || !(fileOperation(a[from + 2].t) || wholeVar(a[from + 2]))) return false;
        // the values of the variables are checked later, when all files are known
        for (size_t i = from + 3; i < to; ++i)
            // $ENV{DESTDIR} stands in front of everything that is installed
            if (shellWord(startsWith(a[i].t, "$ENV{DESTDIR}") ? "x" + a[i].t.substr(13) : a[i].t)) return false;
        return true;
    }
    void command(const std::string& kind, const std::vector<Arg>& a, size_t from, size_t to, int line) {
        if (from < to && a[from].t == "ARGS") ++from;
        if (from >= to || (to == from + 1 && a[from].t.empty())) return;
        const bool started = std::any_of(a.begin() + static_cast<long>(from), a.begin() + static_cast<long>(to), [](const Arg& x) { return runsThere(x.t); }) ||
            (to > from + 4 && startsWith(a[from + 2].t, "copy") && (gitFolder(a[to - 1].t) || (a[from + 3].t == "-t" && gitFolder(a[from + 4].t))));
        bool work = fileWork(a, from, to);
        // cmake -E echo "all: x" > GNUmakefile
        std::string written;
        for (size_t i = from + 2; i < to; ++i) if (const size_t p = a[i].t.find_first_not_of('>'); a[i].t[0] == '>') written = p != std::string::npos ? a[i].t.substr(p) : i + 1 < to ? a[i + 1].t : "";
        const bool picked = work && !written.empty() && (pickedUp(written) || startsCode(join(a, from, to)) || (fileType(written) == FileType::cmake && a[from + 2].t == "cat" && unreadName(a[from + 3].t)));
        if (picked) work = false;
        // cmake -E copy a.txt b.cmake
        const bool code = work && to > from + 4 && (fileType(a[to - 1].t) == FileType::cmake || pickedUp(a[to - 1].t)) && std::any_of(a.begin() + static_cast<long>(from) + 3, a.begin() + static_cast<long>(to) - 1, [](const Arg& x) { return !endsWith(x.t, "}") && unreadName(x.t); });
        Command* c = add(kind, join(a, from, to), line, work && !started && !code ? Command::Class::files : Command::Class::run);
        if (!c) return;
        if (code) c->notes.push_back(std::string("becomes ") + (pickedUp(a[to - 1].t) ? "build" : "CMake") + " code, but its name is not one rsBuildRuns reads");
        if (picked) c->notes.push_back("becomes build code");
        if (work && started) c->notes.push_back("not part of the build, but something else can run it from there");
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
        // what the program reads instead of the keyboard, and where its output goes
        if (c.name == "execute_process" && first < out.commands.size()) {
            // each command reads what the one before it wrote, so the text of "cmake -E echo" can be a script
            const bool many = std::count_if(c.a.begin(), c.a.end(), [](const Arg& x) { return x.t == "COMMAND"; }) > 1;
            if (many && std::any_of(out.commands.begin() + static_cast<long>(first), out.commands.end(), [](const Command& k) { return k.cls == Command::Class::run && k.need != Command::Need::list; }))
                for (size_t i = first; i + 1 < out.commands.size(); ++i) if (Command& k = out.commands[i]; k.cls == Command::Class::files && (k.text.find(" -E echo") != std::string::npos || k.text.find(" -E cat ") != std::string::npos)) {
                    k.cls = Command::Class::run;
                    k.decides += "\n" + k.text;
                    k.notes.push_back("the next command reads what this one writes");
                }
            std::string where;
            for (size_t i = 0; i + 1 < c.a.size(); ++i) if (c.a[i].t == "WORKING_DIRECTORY" && !words.count(c.a[i + 1].t)) where = c.a[i + 1].t + "/";
            for (size_t i = 0; i + 1 < c.a.size(); ++i) {
                const std::string& file = c.a[i + 1].t;
                if (words.count(file)) continue;
                if (c.a[i].t == "INPUT_FILE") {
                    // it goes to the first of the commands. An interpreter without a script runs it.
                    Command& k = out.commands[first];
                    k.text += " < " + shown(c.a[i + 1]);
                    if (interpreter(lower(k.decides.substr(k.decides.find_last_of("/\\\n") + 1)))) k.decides += "\n" + file;
                } else if (c.a[i].t == "OUTPUT_FILE" || c.a[i].t == "ERROR_FILE") {
                    Command& k = out.commands.back();
                    const std::string to = (!where.empty() && file.find_first_of("/$~") != 0 && file.find(':') != 1 ? where : "") + file;
                    const bool code = fileType(file) == FileType::cmake || pickedUp(file);
                    if (!code && !runsThere(to)) { if (to.find("${") != std::string::npos) lands(c.name, "the output of " + std::string(k.text) + " in ", to, c.a[i].line, false, "a command"); continue; }
                    k.text += (c.a[i].t[0] == 'O' ? " > " : " 2> ") + shown(c.a[i + 1]);
                    k.cls = Command::Class::run;
                    k.notes.push_back(code ? "its output becomes build code" : "not part of the build, but something else can run it from there");
                }
            }
        }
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
            if (i + 1 < a.size() && a[i].t == "TLS_VERIFY" && (!on(a[i + 1].t) || a[i + 1].t.find("${") != std::string::npos)) { noTls = !on(a[i + 1].t); text += " TLS_VERIFY " + shown(a[i + 1]); }
            if (i + 1 < a.size() && a[i].t == "TLS_CAINFO") text += " TLS_CAINFO " + shown(a[i + 1]);
            if (i > 2 && wholeVar(a[i])) var = true;
        }
        const std::string to = a.size() > 2 ? a[2].t : "";
        const bool code = fileType(to) == FileType::cmake || pickedUp(to), there = runsThere(to);
        if (!code && !there) lands("file(DOWNLOAD)", text + " to ", to, a[1].line, false, "a download");
        if (code || there) text += " to " + to;
        Command* c = add("file(DOWNLOAD)", text, a[1].line, Command::Class::download);
        sourceNotes(c, a[1].t);
        if (c && (code || there)) {
            c->decides += "\n" + to;
            c->notes.push_back(code ? "becomes build code" : "not part of the build, but something else can run it from there");
        }
        if (c && !hash && !var) c->notes.push_back("no hash to check it against");
        if (c && noTls) c->notes.push_back("certificate check turned off");
    }

    // What the portfile of a vcpkg package fetches
    void portSource(const Statement& c) {
        std::string text, url, patches, sum;
        bool hash = false;
        int line = c.line;
        for (size_t i = 0; i + 1 < c.a.size(); ++i) {
            const std::string& w = c.a[i].t;
            // the same version with other content
            if (w == "SHA512") { hash = c.a[i + 1].t != "0"; if (hash) sum = " SHA512 " + c.a[i + 1].t.substr(0, 16); continue; }
            // they change what is built from the sources
            if (w == "PATCHES") for (size_t k = i + 1; k < c.a.size() && endsWithAny(c.a[k].t, {".patch", ".diff", "}"}); ++k) patches += " " + shown(c.a[k]);
            const bool from = w == "REPO" || w == "URL" || w == "URLS";
            if (!from && w != "REF" && w != "GITHUB_HOST" && w != "GITLAB_URL" && w != "FETCH_REF" && w != "FILENAME") continue;
            if (from) { url = c.a[i + 1].t; line = c.a[i].line; }
            if (from || w != "FILENAME" || startsWith(c.name, "vcpkg_from")) text += (text.empty() ? "" : " ") + shown(c.a[i + 1]);
        }
        Command* k = add(c.name, text + sum + (patches.empty() ? "" : " PATCHES" + patches), line, Command::Class::download);
        if (url.find("://") != std::string::npos) sourceNotes(k, url);
        // a commit is its own hash
        if (k && !hash && c.name != "vcpkg_from_git") k->notes.push_back("no hash to check it against");
    }

    // -DCMAKE_C_COMPILER=x or "CMAKE_C_COMPILER x" for a project that is fetched
    void handed(const std::vector<Arg>& a, size_t from, size_t to, const std::string& kind, bool lists = true) {
        for (size_t i = from; i < to; ++i) {
            // a file that fills the cache, and the toolchain in its own form
            if (lists && (a[i].t == "-C" || a[i].t == "--toolchain") && i + 1 < to) { if (Command* c = add(kind + " setting " + a[i].t, a[i].t + " " + a[i + 1].t, a[i].line)) c->decides = c->text; ++i; continue; }
            if (lists && startsWith(a[i].t, "--toolchain=")) { if (Command* c = add(kind + " setting --toolchain", a[i].t, a[i].line)) c->decides = c->text; continue; }
            if (!lists && !startsWith(a[i].t, "-D")) continue;
            // a list of them, known once all values are
            if (lists && wholeVar(a[i])) { if (Command* c = add(kind + " settings", a[i].t, a[i].line)) c->need = Command::Need::handed; continue; }
            std::string n = startsWith(a[i].t, "-D") ? a[i].t.substr(2) : a[i].t;
            if (n.empty()) continue;
            const std::string value = n.substr(std::min(n.find_first_of("= "), n.size() - 1) + 1);
            n = n.substr(0, n.find_first_of(":= "));
            const auto load = loadingOptions(a[i].t, rawFlags(n));
            // superbuilds hand the build folder to every project, so only other folders count
            if (searchFolder(n)) { search(kind + " setting " + n, n, a[i].t, value, a[i].line, "", false); continue; }
            // passing the own compiler on is what everybody does
            if (((!buildSetting(n) && !uncheckedSetting(n, value)) || a[i].t.find("${" + n + "}") != std::string::npos) && load.empty()) continue;
            if (Command* c = add(kind + " setting " + n, a[i].t, a[i].line)) c->decides = c->text;
        }
    }

    // Which version of a project this takes, for those who want to look into it
    void pin(const Statement& c) {
        auto& a = c.a;
        if (a.empty()) return;
        Pin p{a[0].t, "", "", c.line + shift};
        const bool cpm = startsWith(c.name, "cpm");
        std::string plain, archive;  // the version without the v that CPM puts in front, and the address of a URL
        // A word given twice, or with more than one value behind it: CMake makes a list of them, and nobody takes that for an address or a version here
        auto more = [](std::string& to, const std::string& one) { if (!one.empty() && one != to) to += (to.empty() ? "" : ";") + one; };
        auto after = [&](size_t i) {
            std::string all;
            for (size_t k = i + 1; k < a.size() && !projectWord(a[k].t) && (k == i + 1 || a[k].t.size() < 4 || a[k].t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") != std::string::npos); ++k) all += (all.empty() ? "" : ";") + a[k].t;
            return all;
        };
        if (cpm && (a.size() == 1 || a[0].t == "URI")) {
            // gh:fmtlib/fmt#11.0.0 or gh:nlohmann/json@3.11.3
            std::string all = a.size() == 1 ? a[0].t : a[1].t;
            if (const size_t at = all.find('#'); at != std::string::npos) { p.version = all.substr(at + 1); all.resize(at); }
            if (const size_t at = all.rfind('@'); at != std::string::npos && at > all.find(':')) { plain = all.substr(at + 1); all.resize(at); }
            for (auto& [head, host] : {std::pair{"gh:", "https://github.com/"}, {"gl:", "https://gitlab.com/"}, {"bb:", "https://bitbucket.org/"}}) if (startsWith(all, head)) p.address = host + all.substr(3);
            if (p.address.empty() && startsWith(all, "https://")) p.address = all;
            p.name = all.substr(all.find_last_of("/:") + 1);
        } else for (size_t i = 0; i < a.size(); ++i) {
            const std::string& w = a[i].t;
            auto from = [&](const char* host) { if (p.address.empty()) p.line = a[i].line + shift; more(p.address, host + after(i)); };
            if (w == "GIT_TAG") more(p.version, after(i));
            else if (cpm && w == "VERSION") plain = after(i);
            else if (cpm && w == "NAME") p.name = after(i);
            else if (w == "GIT_REPOSITORY") from("");
            else if (w == "URL") { more(archive, after(i)); if (p.address.empty()) p.line = a[i].line + shift; }
            else if (cpm && w == "GITHUB_REPOSITORY") from("https://github.com/");
            else if (cpm && w == "GITLAB_REPOSITORY") from("https://gitlab.com/");
            else if (cpm && w == "BITBUCKET_REPOSITORY") from("https://bitbucket.org/");
        }
        // git goes first when both are there
        if (p.address.empty()) p.address = archive;
        if (p.version.empty() && !plain.empty()) p.version = "v" + plain;
        if (!p.address.empty()) out.pins.push_back(std::move(p));
    }

    // FetchContent_Declare, ExternalProject_Add, CPMAddPackage
    void project(const Statement& c, const std::string& kind) {
        pin(c);
        auto& a = c.a;
        std::string text, url, tag;
        int line = c.line;
        bool hash = false, git = false, archive = false, local = false, loose = false;
        bool asked = false;
        size_t folder = 0;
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
            } else if (w == "CMAKE_COMMAND" && e > i + 1 && a[i + 1].t != "${CMAKE_COMMAND}") command(kind + " " + w, a, i + 1, e, a[i].line);
            else if (e > i + 1) {
                const bool source = w == "URL" || endsWith(w, "_REPOSITORY");
                if (source) {
                    if (url.empty()) { url = a[i + 1].t; line = a[i].line; }
                    git = git || w == "GIT_REPOSITORY";
                    archive = archive || w == "URL";
                }
                if (w == "GIT_TAG") tag = a[i + 1].t;
                if (w == "URL_HASH" || w == "URL_MD5") hash = true;
                if (source || w == "GIT_TAG" || w == "URL_HASH" || w == "URL_MD5" || w == "SVN_REVISION" || w == "HG_TAG" || w == "CVS_TAG" || w == "VERSION" || w == "GIT_CONFIG" || w == "PATCHES" || w == "SOURCE_SUBDIR" || (w == "SVN_TRUST_CERT" && !off(a[i + 1].t)) || (w == "TLS_VERIFY" && (!on(a[i + 1].t) || a[i + 1].t.find("${") != std::string::npos)) || w == "TLS_CAINFO")
                    text += (text.empty() ? "" : " ") + w + " " + join(a, i + 1, e);
                if (w == "SOURCE_DIR") { local = true; folder = i + 1; }
                if (w == "EXCLUDE_FROM_ALL") asked = !off(a[i + 1].t);
                if (w == "OPTIONS" || w == "CMAKE_ARGS" || endsWith(w, "CACHE_ARGS") || w == "CMAKE_CACHE_DEFAULT_ARGS") handed(a, i + 1, e, kind);
            }
            i = e - 1;
        }
        if (url.empty()) {
            if (folder) path(kind + " SOURCE_DIR", a[folder].t, a[folder].line, false);
            if (!loose || local) return;
            Command* d = add(kind, join(a, 0, a.size()), c.line, Command::Class::download);
            if (d) { d->need = Command::Need::source; d->decides = d->text; }
            return;
        }
        for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "SOURCE_DIR" || a[i].t == "DOWNLOAD_DIR") lands(kind + " " + a[i].t, text + " in ", a[i + 1].t, a[i].line, true);
        Command* d = add(kind, text, line, Command::Class::download);
        sourceNotes(d, url);
        if (!d) return;
        if (asked) d->condition += std::string(d->condition.empty() ? "" : " and ") + "somebody asks for it";
        // nothing is fetched before FetchContent_MakeAvailable
        if (c.name == "fetchcontent_declare" && a[0].t.find('$') == std::string::npos) d->target = "fetched " + lower(a[0].t);
        static const Words branches{"", "main", "master", "develop", "dev", "trunk", "HEAD"};
        if (git && !loose && !startsWith(c.name, "cpm") && (branches.count(tag) || startsWith(tag, "origin/"))) d->notes.push_back("follows a branch, so what it brings can change");
        if (archive && !hash && !loose) d->notes.push_back("no hash to check it against");
    }

    // Code kept in a string: install(CODE ...) and cmake_language(EVAL CODE ...)
    void inner(const std::string& kind, const Arg& code) {
        const std::string text = unescape(code);
        Lexer lex{text};
        if (depth > 4 || !lex.run()) {
            Command* c = add(kind, text, code.line);
            if (c) c->decides = c->text;  // the file it was read from counts as well
            unknown(c, "this code is put together while CMake runs");
            return;
        }
        ++depth;
        const std::string before = prefix;
        const int was = shift;
        prefix += kind + " ";
        shift += code.line - 1;
        const auto conditions = ifs;
        const std::string passed[2] = {left[0], left[1]};
        const int outer = function;
        for (auto& c : lex.calls) {
            builtIn(c);
            define(c);
            filledIn();
            if (!block(c)) look(c);
            else if (function < 0) function = outer;
        }
        ifs = conditions;
        std::copy(std::begin(passed), std::end(passed), left);
        function = outer;
        prefix = before;
        shift = was;
        --depth;
    }

    // Whether it leaves the repository is known once all files are read
    void path(const std::string& kind, const std::string& to, int line, bool built = true) {
        // what is written into the build folder may well read something else from there
        if (startsWith(prefix, "file(") || startsWith(prefix, "write_file")) built = false;
        if (Command* c = add(kind, to, line)) { c->need = Command::Need::outside; c->decides = c->text; c->built = built; }
    }

    // The same for a list of folders where packages are looked up
    void search(const std::string& kind, const std::string& name, const std::string& text, std::string folders, int line, const std::string& package = "", bool built = true) {
        // what was in the variable before, and what find_package reads anyway
        std::vector<std::string> own{"${" + name + "}", "$CACHE{" + name + "}", "$ENV{" + name + "}"};
        if (!package.empty()) for (auto* e : {"_DIR", "_ROOT"}) own.push_back("$ENV{" + package + e + "}");
        for (auto& o : own) for (size_t at; (at = folders.find(o)) != std::string::npos;) folders.erase(at, o.size());
        if (tidy(folders).empty()) return;
        if (Command* c = add(kind, text, line)) {
            c->need = Command::Need::outside;
            c->decides = c->matters = tidy(folders);
            c->package = lower(package);
            c->built = built;
        }
    }

    // set(), list(APPEND) and string(APPEND) of a variable that means something to CMake
    void assigned(const Statement& c) {
        auto& a = c.a;
        size_t at = 0, from = 1;
        if (c.name != "set") {
            if (a.size() < 3 || (a[0].t != "APPEND" && a[0].t != "PREPEND" && a[0].t != "INSERT" && a[0].t != "CONCAT")) return;
            at = 1;
            from = a[0].t == "INSERT" ? 3 : 2;
        }
        if (a.size() <= from) return;
        const std::string& n = a[at].t;
        const bool env = startsWith(n, "ENV{") && endsWith(n, "}");
        const std::string bare = env ? n.substr(4, n.size() - 5) : n;
        size_t e = from;
        std::string raw;
        const size_t end = c.name == "set" ? valueEnd(a) : a.size();
        for (; e < end; ++e) raw += (raw.empty() ? "" : ";") + a[e].t;
        const std::string v = join(a, from, e);
        if (env ? environmentSetting(bare, v) : buildSetting(n) || uncheckedSetting(n, v) || (port && portProgram(n))) { setting(n, a, from, end); return; }
        // what a triplet hands to every package
        if (startsWith(n, "VCPKG_CMAKE_CONFIGURE_OPTIONS")) handed(a, from, a.size(), n);
        if (startsWith(n, "VCPKG_MESON_CONFIGURE_OPTIONS")) for (size_t i = from; i < e; ++i) if (mesonFile(a[i].t)) { setting(n, a, from, end); break; }
        if (startsWith(n, "VCPKG_MAKE_CONFIGURE_OPTIONS")) for (size_t i = from; i < e; ++i) if (nativeSetting(a[i].t) && a[i].t.find('=') != std::string::npos) { setting(n, a, from, end); break; }
        if (n == "VCPKG_INSTALL_OPTIONS" && vcpkgOptions(v)) setting(n, a, from, end);
        if (searchFolder(bare)) search("search folder " + n, bare, v, v, a[from].line, "", bare.find("PKG_CONFIG") == std::string::npos && bare != "VCPKG_INSTALLED_DIR");
        else if (sourceFolder(n)) path("folder of fetched projects", v, a[from].line, false);
        else if (const std::string package = packageOf(bare); !package.empty()) search("search folder " + n, bare, v, v, a[from].line, package);
        else if (n == "CMAKE_GENERATOR_TOOLSET" && ownToolset(v)) setting(n, a, from, end);
        else if (n == "CMAKE_VS_GLOBALS") { for (size_t i = from; i < e; ++i) if (startingProperty(lower(a[i].t.substr(0, a[i].t.find('='))))) setting(n, a, i, end); }
        else if (n == "CMAKE_FASTBUILD_ENV_OVERRIDES") {
            std::string list = v;
            std::replace(list.begin(), list.end(), ';', ' ');
            for (auto& w : words(list)) if (const size_t eq = w.find('='); eq != std::string::npos && environmentSetting(w.substr(0, eq), w.substr(eq + 1))) { setting(n, a, from, end); break; }
        }
        else if (startsWith(n, "CMAKE_") && n.find("_OUTPUT_DIRECTORY") != std::string::npos) lands("folder for the product " + n, "", v, a[from].line, true);
        else if (n == "PKG_CONFIG_ARGN" && pkgConfigOptions(v)) setting(n, a, from, end);
        else if (n == "CMAKE_DOTNET_SDK" && ownSdk(v)) setting(n, a, from, end);
        else if (n == "CMAKE_INSTALL_PREFIX" || n == "CMAKE_STAGING_PREFIX" || (startsWith(n, "CMAKE_INSTALL_") && endsWith(n, "DIR"))) lands("folder for the installation " + n, "", v, a[from].line, true);
        else if (packageCommand(n, v) || (n == "CMAKE_JAVA_COMPILE_FLAGS" && javaPlugin(v))) setting(n, a, from, end);
        else if (startsWith(n, "CPACK_") && v.find("${") != std::string::npos) { if (Command* c = add("tool setting " + n, v, a[from].line)) { c->need = Command::Need::place; c->decides = v; } }
        else if (n == "CMAKE_REQUIRED_LIBRARIES" || n == "CMAKE_REQUIRED_DEFINITIONS" || n == "CMAKE_REQUIRED_LINK_OPTIONS") inCommandLine(n, endsWith(n, "LIBRARIES") ? Raw::libraries : endsWith(n, "OPTIONS") ? Raw::options : Raw::flags, a, from, e);
        // CMake takes CFLAGS and the like over into its own variables
        else if (rawFlags(n) || (env && endsWith(bare, "FLAGS"))) shell(n, raw, v, a[from].line);
        // another variable or a target says it somewhere else
        else if (moduleProgram(n) && !(e == from + 1 && wholeVar(a[from])) && v.find("::") == std::string::npos && !startsWith(v, "$<TARGET_FILE:")) setting(n, a, from, end);
    }
    void shell(const std::string& name, const std::string& raw, const std::string& text, int line) {
        // a value that was filled in can say how a command made it from another one
        const bool made = only && raw.find("->") != std::string::npos;
        if (!shellInFlags(raw) || (made && (!shellInFlags(withoutPatterns(raw)) || !shellInFlags(withoutPatterns(text))))) return;
        if (Command* c = add("shell command in " + name, text, line)) c->decides = c->text;
    }

    // Something is put into this folder or file. It counts when git or the user's session runs what lies there.
    // from: what the file is made from, when it counts as well under a name that build code has
    void lands(const std::string& kind, const std::string& what, const std::string& to, int line, bool isFolder = false, const std::string& from = "") {
        const bool there = runsThere(to) || (isFolder && gitFolder(to));
        const auto names = out.vars.names(to);
        // these lead to the build folder and the like, or were looked at where they got their value
        static const Words own{"CMAKE_BINARY_DIR", "CMAKE_SOURCE_DIR", "CMAKE_CURRENT_BINARY_DIR", "CMAKE_CURRENT_SOURCE_DIR", "CMAKE_CURRENT_LIST_DIR", "PROJECT_BINARY_DIR", "PROJECT_SOURCE_DIR", "PROJECT_NAME", "CMAKE_PROJECT_NAME", "CMAKE_INSTALL_PREFIX", "CMAKE_CFG_INTDIR", "CMAKE_BUILD_TYPE"};
        if (!there && std::all_of(names.begin(), names.end(), [](const std::string& n) { return own.count(n) || (startsWith(n, "CMAKE_INSTALL_") && endsWith(n, "DIR")) || (startsWith(n, "CMAKE_") && n.find("_OUTPUT_DIRECTORY") != std::string::npos); })) return;
        Command* c = add(kind, what + to, line);
        if (!c) return;
        if (there) c->notes.push_back(startsWith(kind, "file(REMOVE") ? "deletes what lies outside of the build" : "not part of the build, but something else can run it from there");
        if (!there) { c->need = Command::Need::place; c->decides = isFolder ? to + "/" : to; c->from = from; }
    }

    void setting(const std::string& name, const std::vector<Arg>& a, size_t from, size_t end = std::string::npos) {
        const size_t e = std::max(from, std::min(end, a.size()));
        const std::string v = join(a, from, e);
        if (v.empty() || v == "\"\"") return;
        Command* c = add("tool setting " + name, v, a[from].line, startsWith(name, "ExternalData_URL_") ? Command::Class::download : Command::Class::run);
        if (!c) return;
        c->decides = c->text;
        // the compiler of another language, which says nothing new as long as nobody sets that one
        if (e == from + 1 && wholeVar(a[from]) && toolName(a[from].t.substr(2, a[from].t.size() - 3))) c->need = Command::Need::value;
    }

    void options(const Statement& c) {
        static const Words with{"add_compile_options", "target_compile_options", "add_link_options", "target_link_options", "target_link_libraries", "link_libraries",
            "set", "list", "string", "set_property", "set_target_properties", "set_source_files_properties", "set_directory_properties", "add_definitions", "try_compile"};
        const bool check = startsWith(c.name, "check_") && (endsWith(c.name, "_compiler_flag") || endsWith(c.name, "_linker_flag"));
        if (!with.count(c.name) && !check) return;
        bool flags = c.name != "set" && c.name != "list" && c.name != "string" && !startsWith(c.name, "set_");
        for (size_t i = 0; i < (startsWith(c.name, "set_") ? c.a.size() : 2) && i < c.a.size(); ++i) flags = flags || c.a[i].t.find("FLAGS") != std::string::npos || c.a[i].t.find("OPTIONS") != std::string::npos || c.a[i].t.find("_USING_") != std::string::npos;
        // an option and what belongs to it can be two arguments
        std::string all, open;
        for (auto& x : c.a) {
            all += x.t + " ";
            if (x.t.find("${") != std::string::npos && x.t.find("${" + c.a[0].t + "}") == std::string::npos) open += x.t + " ";
        }
        const size_t had = out.commands.size();
        for (auto& o : all.find("-load-plugin-") != std::string::npos || all.find("-external-plugin-path") != std::string::npos || all.find("-load-resolved-plugin") != std::string::npos ? swiftOptions(all) : loadingOptions(all, flags)) {
            // asking whether the compiler knows lld or mold is no choice yet
            if (check && o.find("-fuse-ld=") != std::string::npos && o.find('/') == std::string::npos) continue;
            const std::string first = o.substr(0, o.find(' '));
            const auto at = std::find_if(c.a.begin(), c.a.end(), [&](const Arg& x) { return x.t.find(first) != std::string::npos; });
            if (Command* k = add("compiler option", o, at == c.a.end() ? c.line : at->line)) k->decides = k->text;
        }
        // -f${x}=y, known once all values are
        if (flags && !open.empty() && out.commands.size() == had && c.name.find("libraries") == std::string::npos)
            if (Command* k = add("compiler option", open, c.line)) { k->need = Command::Need::options; k->decides = k->text; }
    }

    void look(const Statement& c) {
        auto& a = c.a;
        const std::string& n = c.name;
        options(c);
        // the first words for the shell in front of configure
        if (startsWith(n, "vcpkg_")) for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "PRERUN_SHELL") if (Command* k = add(n + " PRERUN_SHELL", a[i + 1].t, a[i].line)) k->decides = k->text;
        // options for Meson and GN that name programs
        if (startsWith(n, "vcpkg_") && (n.find("meson") != std::string::npos || n.find("gn_") != std::string::npos || endsWith(n, "_gn"))) for (size_t i = 0; i < a.size(); ++i)
            for (auto* o : {"--native-file", "--cross-file", "--script-executable", "cc_wrapper", "clang_base_path", "custom_toolchain", "host_toolchain"}) if (o[0] == '-' ? startsWith(a[i].t, o) : a[i].t.find(std::string(o) + "=") != std::string::npos || a[i].t.find(std::string(o) + " =") != std::string::npos) {
                if (Command* k = add(n + " option", a[i].t + (a[i].t == o && i + 1 < a.size() ? " " + a[i + 1].t : ""), a[i].line)) k->decides = k->text;
                break;
            }
        if (startsWith(n, "vcpkg_") && n.find("meson") != std::string::npos) for (auto& x : a) if (wholeVar(x)) if (Command* k = add(n + " settings", x.t, x.line)) k->need = Command::Need::handed;
        // [binaries] of the file that Meson reads
        if (startsWith(n, "vcpkg_")) for (size_t i = 0; i < a.size(); ++i) if (a[i].t.find(" = [") != std::string::npos && i && std::any_of(a.begin(), a.begin() + static_cast<long>(i), [](const Arg& x) { return x.t == "ADDITIONAL_BINARIES"; }))
            if (Command* k = add(n + " ADDITIONAL_BINARIES", a[i].t, a[i].line)) k->decides = k->text;
        if (startsWith(n, "vcpkg_") && (n.find("make") != std::string::npos || n.find("msbuild") != std::string::npos)) {
            // CC=x or /p:CLToolExe=x among the options, and another makefile
            for (auto& x : a) if (wholeVar(x)) if (Command* k = add(n + " settings", x.t, x.line)) k->need = Command::Need::handed;
            for (auto& x : a) if (nativeSetting(x.t) && x.t.find('=') != std::string::npos) if (Command* k = add(n + " option", x.t, x.line)) k->decides = k->text;
            // a function that the port has itself
            for (size_t i = 0; i < a.size(); ++i) if (a[i].t == "PRE_CONFIGURE_CMAKE_COMMANDS") for (size_t k = i + 1; k < a.size() && a[k].t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") != std::string::npos; ++k) {
                use("function " + lower(a[k].t), "PRE_CONFIGURE_CMAKE_COMMANDS", a[k].line);
                out.calls.push_back({lower(a[k].t), {}, a[k].line + shift, function, condition()});
            }
            for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "MAKEFILE") if (Command* k = add(n, "MAKEFILE " + shown(a[i + 1]), a[i].line)) k->decides = k->text;
        }
        if (n == "vcpkg_apply_patches" || startsWith(n, "vcpkg_extract_source_archive")) for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "PATCHES") {
            size_t e = i + 1;
            while (e < a.size() && a[e].t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_") != std::string::npos) ++e;
            if (Command* k = add(n, join(a, i, e), a[i].line)) k->notes.push_back("changes the source before it is built");
        }
        if (n == "vcpkg_replace_string" && a.size() > 2) {
            const std::string file = lower(a[0].t.substr(a[0].t.find_last_of("/}") + 1));
            static const Words others{"build", "workspace", "module.bazel", "sconstruct", "sconscript", "wscript", "jamroot", "jamfile", "cargo.toml", "build.rs", "package.json", "build.gradle", "gnumakefile", "autogen.sh"};
            bool built = others.count(file) > 0 || file.empty();
            for (auto* e : {".gyp", ".gypi", ".gn", ".gni", ".pro", ".pri", ".bazel", ".bzl", ".jam", ".am", ".ac", ".m4", "configure.in"}) built = built || endsWith(file, e);
            if (startsCode(a[2].t)) inner(n, a[2]);
            // a patch in another form
            else if (fileType(file) == FileType::cmake || fileType(file) == FileType::msbuild || startsWith(file, "makefile") || startsWith(file, "configure") || startsWith(file, "meson") || scriptName(file) || built)
                if (Command* k = add(n, join(a, 0, a.size()), c.line)) { k->decides = k->text; k->notes.push_back("changes how the source is built"); }
        }
        if (startsWith(n, "vcpkg_") && endsWith(n, "nmake")) for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "PROJECT_NAME") if (Command* k = add(n, "PROJECT_NAME " + shown(a[i + 1]), a[i].line)) k->decides = k->text;
        // a function that comes with Protobuf
        if (n == "protobuf_generate") for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "PLUGIN" || a[i].t == "PROTOC_EXE") if (Command* k = add(n + " " + a[i].t, a[i + 1].t, a[i].line)) k->decides = k->text;
        rawText(c);
        files(c);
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
        else if (n == "subdirs") for (auto& x : a) {
            if (x.t == "EXCLUDE_FROM_ALL" || x.t == "PREORDER") continue;
            out.links.push_back({x.t, x.line, condition(), true});
            path(n, x.t, x.line);
        }
        else if (n == "site_name") asked(n, "HOSTNAME", c.line);
        else if (n == "externalproject_add_step") commands(c, stepWords, 0);
        else if (n == "vcpkg_execute_required_process" || n == "vcpkg_execute_build_process" || n == "vcpkg_execute_required_process_repeat" || n == "vcpkg_execute_in_download_mode" || n == "vcpkg_run_shell" || n == "vcpkg_run_shell_as_build") {
            commands(c, portWords, 0);
            for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "SHELL" && a[i + 1].t.find("${") == std::string::npos) command(n + " SHELL", a, i + 1, i + 2, a[i].line);
                else if (a[i].t == "SHELL" && wholeVar(a[i + 1])) { if (Command* k = add(n + " SHELL", a[i + 1].t, a[i].line)) k->need = Command::Need::value; }
        }
        else if (n == "vcpkg_run_autoreconf" && !a.empty() && a[0].t.find("${") == std::string::npos) command(n, a, 0, 1, a[0].line);
        else if (n == "vcpkg_from_github" || n == "vcpkg_from_gitlab" || n == "vcpkg_from_bitbucket" || n == "vcpkg_from_sourceforge" || n == "vcpkg_from_git" || n == "vcpkg_download_distfile") portSource(c);
        else if (n == "vcpkg_cmake_configure" || n == "vcpkg_configure_cmake") handed(a, 0, a.size(), n);
        else if (n == "vcpkg_add_to_path") { if (!a.empty()) path(n, a.back().t, a.back().line, true); }
        else if (n == "vcpkg_acquire_msys") {
            for (size_t i = 0; i < a.size(); ++i) if (a[i].t.find("://") != std::string::npos) add(n, shown(a[i]) + (i + 1 < a.size() ? " " + shown(a[i + 1]) : ""), a[i].line, Command::Class::download);
        }
        else if (n == "x_vcpkg_get_python_packages" || n == "vcpkg_get_python_packages") add(n, join(a, 0, a.size()), c.line, Command::Class::download);
        else if (n == "cmake_instrumentation") {
            static const Words words{"API_VERSION", "DATA_VERSION", "HOOKS", "OPTIONS", "QUERIES", "CALLBACK", "CUSTOM_CONTENT"};
            for (size_t i = 0; i < a.size(); ++i) if (a[i].t == "CALLBACK") {
                size_t e = i + 1;
                while (e < a.size() && !words.count(a[e].t)) ++e;
                command(n, a, i + 1, e, a[i].line);
            }
        }
        else if (n == "cmake_pkg_config") {
            static const Words words{"REQUIRED", "EXACT", "QUIET", "STRICTNESS", "ENV_MODE", "PC_LIBDIR", "PC_PATH", "DISABLE_UNINSTALLED", "PC_SYSROOT_DIR", "TOP_BUILD_DIR", "SYSTEM_INCLUDE_DIRS", "SYSTEM_LIBRARY_DIRS", "ALLOW_SYSTEM_INCLUDES", "ALLOW_SYSTEM_LIBS",
                "NAME", "PREFIX", "BIND_PC_REQUIRES", "ALLOW_SYSTEM_LIBS"};
            for (size_t i = 0; i < a.size(); ++i) if (a[i].t == "PC_PATH" || a[i].t == "PC_LIBDIR") {
                size_t e = i + 1;
                while (e < a.size() && !words.count(a[e].t)) ++e;
                if (e > i + 1) search(n, "CMAKE_PKG_CONFIG_" + a[i].t, join(a, i, e), join(a, i + 1, e), a[i].line, "", false);
            }
        }
        else if (n == "load_command") { if (Command* k = add(n, join(a, 0, a.size()), c.line)) { k->decides = k->text; k->notes.push_back("CMake loads a library of that name"); } }
        else if (n == "include_external_msproject" && a.size() > 1) {
            if (unreadName(a[1].t) && !endsWith(a[1].t, "}")) { if (Command* k = add(n, a[1].t, a[1].line)) k->notes.push_back("built as a project, but its name is not one rsBuildRuns reads"); }
            else path(n, a[1].t, a[1].line);
        }
        else if (n == "exec_program") command(n, a, 0, a.size(), c.line);
        else if (n == "try_run" || n == "check_source_runs" || (startsWith(n, "check_") && endsWith(n, "_source_runs"))) add(n, join(a, 0, a.size()), c.line);
        else if (n == "try_compile") {
            handed(a, 0, a.size(), n);
            for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "COPY_FILE") lands(n, "COPY_FILE ", a[i + 1].t, a[i].line);
            // the forms that build a whole project
            size_t at = a.size();
            if (a.size() > 1 && a[1].t == "PROJECT") { for (size_t i = 2; i + 1 < a.size(); ++i) if (a[i].t == "SOURCE_DIR") at = i + 1; }
            else if (a.size() > 3 && !tryWord(a[2].t) && !tryWord(a[3].t)) at = 2;
            if (at < a.size()) path(n, a[at].t, a[at].line, false);
        }
        else if (n == "find_package" && !a.empty()) {
            out.sought.insert(lower(a[0].t));
            // a module or a description of the package in the project itself
            for (auto& file : {"Find" + a[0].t + ".cmake", a[0].t + "Config.cmake", a[0].t + "-config.cmake"}) { out.links.push_back({file, c.line}); out.links.back().seen = true; }
            // the files it looks for can have any name
            for (size_t i = 1; i < a.size(); ++i) if (a[i].t == "CONFIGS") for (++i; i < a.size() && a[i].t.find('.') != std::string::npos; ++i)
                if (a[i].t.find('$') == std::string::npos && unreadName(a[i].t)) if (Command* k = add("find_package CONFIGS", a[i].t, a[i].line)) k->notes.push_back("run as CMake code, but its name is not one rsBuildRuns reads");
            static const Words words{"PATHS", "HINTS", "PATH_SUFFIXES", "REQUIRED", "COMPONENTS", "OPTIONAL_COMPONENTS", "CONFIG", "MODULE", "NO_MODULE", "QUIET", "EXACT", "GLOBAL", "NAMES",
                "CONFIGS", "REGISTRY_VIEW", "NO_POLICY_SCOPE", "BYPASS_PROVIDER", "UNWIND_INCLUDE", "ONLY_CMAKE_FIND_ROOT_PATH"};
            for (size_t i = 1; i < a.size(); ++i) {
                if (a[i].t != "PATHS" && a[i].t != "HINTS") continue;
                size_t e = i + 1;
                while (e < a.size() && !words.count(a[e].t) && !startsWith(a[e].t, "NO_") && !startsWith(a[e].t, "CMAKE_FIND_")) ++e;
                search(n, "CMAKE_PREFIX_PATH", a[0].t + " " + join(a, i, e), join(a, i + 1, e), a[i].line, a[0].t);
                i = e - 1;
            }
        }
        else if (n == "find_program" && a.size() > 1) {
            if (buildSetting(a[0].t)) setting(a[0].t, a, 1);
            // the program for a module, looked for in a folder of the project
            else if (startsProgram(a[0].t) && std::any_of(a.begin() + 1, a.end(), [](const Arg& x) { return x.t.find("SOURCE_DIR}") != std::string::npos || x.t.find("LIST_DIR}") != std::string::npos || x.t.find("BINARY_DIR}") != std::string::npos || startsWith(x.t, "./") || startsWith(x.t, "../"); })) setting(a[0].t, a, 1);
            for (size_t i = 1; i + 1 < a.size(); ++i) if (a[i].t == "VALIDATOR") use("function " + lower(a[i + 1].t), "find_program", a[i].line);
        }
        else if (n == "load_cache" && !a.empty() && (a.size() < 2 || a[1].t != "READ_WITH_PREFIX")) {
            if (Command* k = add(n, join(a, 0, a.size()), c.line)) { k->decides = k->text; k->notes.push_back("takes every setting from the cache of another build, also those for a compiler or a launcher"); }
        }
        // the commands of a script for ctest -S
        else if (n == "ctest_configure") {
            handed(a, 0, a.size(), n);
            for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "OPTIONS" && startsWith(a[i + 1].t, "${")) if (Command* k = add(n + " OPTIONS", a[i + 1].t, a[i].line)) k->decides = k->text;
        }
        else if (n == "ctest_run_script") { if (Command* k = add(n, join(a, 0, a.size()), c.line)) { k->decides = k->text; k->notes.push_back("CMake runs this script"); } }
        else if (n == "ctest_read_custom_files" && !a.empty()) { if (Command* k = add(n, shown(a[0]), c.line)) { k->need = Command::Need::outside; k->decides = "\"" + a[0].t + "\""; k->built = false; } }
        else if (n == "ctest_submit" || n == "ctest_upload") {
            for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == (n == "ctest_submit" ? "SUBMIT_URL" : "FILES")) if (Command* k = add(n, join(a, i + 1, n == "ctest_submit" ? i + 2 : a.size()), a[i].line)) { k->decides = k->text; k->notes.push_back("sends files away"); break; }
        }
        else if (n == "ctest_build") { for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "FLAGS" && makeOptions(a[i + 1].t)) if (Command* k = add(n + " FLAGS", a[i + 1].t, a[i].line)) k->decides = k->text; }
        else if (n == "ctest_coverage_collect_gcov") { for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "GCOV_COMMAND") command(n, a, i + 1, i + 2, a[i].line); }
        // the functions of Qt that write a script for the installation
        else if (startsWith(n, "qt") && n.find("_generate_deploy_") != std::string::npos) { for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "CONTENT") inner(n, a[i + 1]); }
        else if (n == "file" && a.size() > 1 && a[0].t == "DOWNLOAD") fileDownload(a);
        else if (n == "fetchcontent_populate" && a.size() == 1) use("target fetched " + lower(a[0].t), "FetchContent_Populate", c.line);
        else if (n == "fetchcontent_declare" || n == "fetchcontent_populate") project(c, n == "fetchcontent_declare" ? "FetchContent_Declare" : "FetchContent_Populate");
        else if (n == "externalproject_add") project(c, "ExternalProject_Add");
        else if (n == "fetchcontent_makeavailable") for (auto& x : a) for (auto& w : words(spaced(x.t))) use("target fetched " + lower(w), "FetchContent_MakeAvailable", c.line);
        else if (n == "cpmaddpackage" || n == "cpmfindpackage" || n == "cpmdeclarepackage") project(c, "CPM package");
        else if (n == "install") {
            for (size_t i = 0; i + 1 < a.size(); ++i) {
                if (a[i].t == "CODE") inner("install(CODE)", a[i + 1]);
                else if (a[i].t == "SCRIPT") add("install(SCRIPT)", a[i + 1].t, a[i].line);
                else if (a[i].t == "DESTINATION") {
                    lands(n, join(a, 0, i + 1) + " ", a[i + 1].t, a[i + 1].line, true);
                    for (size_t k = i + 2; k + 1 < a.size() && a[k].t != "DESTINATION"; ++k) if (a[k].t == "RENAME") lands(n, join(a, 0, i + 1) + " ", a[i + 1].t + "/" + a[k + 1].t, a[k].line);
                }
            }
        } else if (n == "doxygen_add_docs") {
            // its settings can name programs, and so can the skeleton of Bison
            for (size_t i = 1; i + 1 < a.size(); ++i) if (a[i].t == "CONFIG_FILE") if (Command* f = add(n, "CONFIG_FILE " + a[i + 1].t, a[i].line)) f->decides = a[i + 1].t;
        } else if (n == "bison_target") {
            for (size_t i = 3; i < a.size(); ++i) for (auto& w : words(a[i].t)) if (startsWith(w, "-S") || startsWith(w, "--skeleton")) { add(n, a[i].t, a[i].line); break; }
        } else if (n == "cmake_language" && a.size() > 1 && a[0].t == "SET_DEPENDENCY_PROVIDER") use("function " + lower(a[1].t), "cmake_language", c.line);
        else if (n == "cmake_language" && !a.empty()) {
            const size_t i = calledAt(a, 0);
            if (i + 1 >= a.size()) return;
            if (a[i].t == "EVAL") {
                Arg code = a[i + 1].t == "CODE" && i + 2 < a.size() ? a[i + 2] : a[i + 1];
                for (size_t k = i + 3; k < a.size(); ++k) code.t += " " + a[k].t;
                inner("cmake_language(EVAL)", code);
            } else if (a[i + 1].t.find('$') != std::string::npos) {
                unknown(add("cmake_language(CALL)", join(a, i + 1, a.size()), c.line), "which command it calls is worked out while CMake runs");
            }
        } else if (n == "include" && !a.empty()) {
            out.links.push_back({a[0].t, c.line, condition()});
            out.links.back().late = function >= 0 || c.late;
            if (!endsWith(a[0].t, "}") && unreadName(a[0].t))
                if (Command* f = add("include", a[0].t, c.line)) { f->notes.push_back("included as CMake code, but its name is not one rsBuildRuns reads"); return; }
            path(n, a[0].t, c.line);
        } else if (n == "set" || n == "list" || n == "string") assigned(c);
        else if (n == "variable_watch" && a.size() > 1) add(n, a[1].t, a[1].line);
        else if (n == "set_property" || n == "set_target_properties" || n == "set_directory_properties" || n == "set_source_files_properties") {
            size_t i = 0;
            while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
            const bool pairs = i < a.size() && a[i].t == "PROPERTIES";
            const size_t targets = i;
            for (++i; i + 1 < a.size(); i += 2) {
                if (a[i].t == "EXCLUDE_FROM_ALL") for (size_t k = 0; k < targets; ++k) use("target " + a[k].t, "EXCLUDE_FROM_ALL " + a[i + 1].t, a[i].line);
                const std::vector<Arg> v = pairs ? std::vector<Arg>{a[i + 1]} : std::vector<Arg>(a.begin() + static_cast<long>(i) + 1, a.end());
                if (toolName(a[i].t) || a[i].t == "VS_PROJECT_IMPORT" || a[i].t == "VS_USER_PROPS" || (a[i].t == "VS_SETTINGS" && lower(join(v, 0, v.size())).find("command=") != std::string::npos)) setting(a[i].t, v, 0);
                else if (a[i].t == "DOTNET_SDK" && ownSdk(v[0].t)) setting(a[i].t, v, 0);
                else if (a[i].t.find("_OUTPUT_DIRECTORY") != std::string::npos) lands("folder for the product " + a[i].t, "", v[0].t, v[0].line, true);
                else if (a[i].t == "PREFIX" || a[i].t == "SUFFIX" || a[i].t.find("OUTPUT_NAME") != std::string::npos) lands("name of the product " + a[i].t, "", v[0].t, v[0].line);
                else if (a[i].t == "VS_PACKAGE_REFERENCES") {
                    // name_1.0;other_2.0
                    for (auto& x : v) for (auto& w : words(spaced(x.t))) if (const size_t cut = w.rfind('_'); cut != std::string::npos && cut) out.packages.push_back({w.substr(0, cut), w.substr(cut + 1), x.line});
                }
                else if (rawFlags(a[i].t)) shell(a[i].t, join(v, 0, v.size()), join(v, 0, v.size()), v[0].line);
                else rawProperty(a[i].t, v);
                if (!pairs) break;
            }
        } else if (n == "cmake_parse_arguments" && function >= 0 && !a.empty()) {
            // the older form starts with the prefix, the newer one with PARSE_ARGV <n>
            Function& f = out.functions[static_cast<size_t>(function)];
            const bool numbered = a[0].t == "PARSE_ARGV" && a.size() > 2;
            const size_t p = numbered ? 2 : 0;
            auto at = [&](size_t i) { return i < a.size() ? a[i].t : std::string(); };
            Function::Parse parse{at(p), at(p + 1), at(p + 2), at(p + 3), 0, false, c.line};
            if (numbered) parse.from = !a[1].t.empty() && a[1].t.find_first_not_of("0123456789") == std::string::npos && a[1].t.size() < 3 ? std::stoul(a[1].t) : 0;
            else if (std::any_of(a.begin(), a.end(), [](const Arg& x) { return x.t == "${ARGN}"; })) parse.from = f.params.size();
            parse.again = !numbered && a.size() == 5 && a[4].t == "${" + parse.prefix + "_UNPARSED_ARGUMENTS}";
            for (auto* list : {&parse.options, &parse.one, &parse.multi}) for (auto& w : words(spaced(*list))) if (const std::string name = parse.prefix + "_" + w; buildSetting(name))
                if (Command* k = add("tool setting " + name, "what " + f.name + "() is given", c.line)) k->decides = k->text;
            f.parses.push_back(std::move(parse));
        } else if (!common.count(n)) {
            use("function " + n, "a call", c.line);
            ::Call call{n, {}, c.line + shift, function, condition()};
            for (auto& x : a) call.args.push_back(shown(x));
            out.calls.push_back(std::move(call));
            // a function of the project that hands them on
            handed(a, 0, a.size(), n + "()", false);
        }
    }

    // A program that CMake or one of its modules starts when this variable names one
    void asked(const std::string& by, const std::string& variable, int line) {
        if (Command* c = add(by, "${" + variable + "}", line)) { c->need = Command::Need::value; c->decides = c->text; }
    }

    // Is this one of the words of try_compile, or a file to compile?
    static bool tryWord(const std::string& t) {
        static const Words words{"CMAKE_FLAGS", "COMPILE_DEFINITIONS", "LINK_OPTIONS", "LINK_LIBRARIES", "OUTPUT_VARIABLE", "COPY_FILE", "COPY_FILE_ERROR", "SOURCES", "LOG_DESCRIPTION", "NO_CACHE", "NO_LOG"};
        const size_t dot = t.rfind('.');
        return words.count(t) || startsWith(t, "SOURCE_FROM_") || endsWith(t, "_STANDARD") || endsWith(t, "_STANDARD_REQUIRED") || endsWith(t, "_EXTENSIONS") || (dot != std::string::npos && t.size() - dot < 5 && t.find('/', dot) == std::string::npos);
    }

    // Texts that CMake puts into a command line as they are, outside of set(). Of a definition that is the name, of an option only a word such as |.
    enum class Raw { flags, definitions, libraries, options };
    void inCommandLine(const std::string& name, Raw kind, const std::vector<Arg>& a, size_t from, size_t to) {
        static const Words operators{"|", "||", "&&"};
        for (size_t i = from; i < to; ++i) {
            // a pattern of a value that was filled in, as in shell()
            if (only && i > from && i + 1 < to && a[i - 1].t == "with" && a[i + 1].t == "->") continue;
            const std::string t = only ? withoutPatterns(a[i].t) : a[i].t;
            bool found = false;
            // a list goes on behind a ; but \; is one that stays, and so does every one in add_definitions()
            std::vector<std::string> items(1);
            for (size_t k = 0; k < t.size(); ++k) {
                if (t[k] == '\\' && k + 1 < t.size() && t[k + 1] == ';') { items.back() += ';'; ++k; }
                else if (t[k] == ';' && kind != Raw::flags) items.emplace_back();
                else items.back() += t[k];
            }
            for (auto& one : items) {
                if (kind == Raw::options) {
                    const auto all = words(startsWith(one, "SHELL:") ? one.substr(6) : "\"" + one + "\"");
                    found = found || std::any_of(all.begin(), all.end(), [](const std::string& w) { return operators.count(w) > 0; });
                    continue;
                }
                if (kind == Raw::flags) {
                    // -DNAME=value is a definition, and its value is put into quotes
                    size_t e = 2;
                    while (e < one.size() && (std::isalnum(static_cast<unsigned char>(one[e])) || one[e] == '_')) ++e;
                    if ((startsWith(one, "-D") || startsWith(one, "/D")) && (e == one.size() || one[e] == '=')) continue;
                }
                const std::string raw = kind == Raw::definitions ? one.substr(0, one.find('=')) : one;
                found = found || (kind == Raw::flags ? shellInFlags(raw) : raw.find_first_of("`|&;") != std::string::npos || (kind == Raw::libraries && shellInFlags(raw)));
            }
            if (!found) continue;
            if (Command* c = add("shell command in " + name, kind == Raw::options ? join(a, from, to) : t, a[i].line)) c->decides = c->text;
            if (kind == Raw::options) return;
        }
    }
    void rawText(const Statement& c) {
        const std::string& n = c.name;
        if (n == "target_link_libraries" || n == "link_libraries") inCommandLine(n, Raw::libraries, c.a, 0, c.a.size());
        else if (n == "add_definitions") inCommandLine(n, Raw::flags, c.a, 0, c.a.size());
        else if (n == "target_compile_definitions" || n == "add_compile_definitions") inCommandLine(n, Raw::definitions, c.a, 0, c.a.size());
        else if (n == "add_compile_options" || n == "add_link_options" || n == "target_compile_options" || n == "target_link_options") inCommandLine(n, Raw::options, c.a, 0, c.a.size());
        else if (n == "try_compile") for (size_t i = 0; i < c.a.size(); ++i) {
            const std::string& w = c.a[i].t;
            if (w != "COMPILE_DEFINITIONS" && w != "LINK_LIBRARIES" && w != "LINK_OPTIONS") continue;
            size_t e = i + 1;
            while (e < c.a.size() && !(tryWord(c.a[e].t) && c.a[e].t.find('.') == std::string::npos)) ++e;
            inCommandLine(n + " " + w, w == "LINK_OPTIONS" ? Raw::options : w == "LINK_LIBRARIES" ? Raw::libraries : Raw::flags, c.a, i + 1, e);
        }
    }
    void rawProperty(const std::string& name, const std::vector<Arg>& v) {
        if (name.find("COMPILE_DEFINITIONS") != std::string::npos) inCommandLine(name, Raw::definitions, v, 0, v.size());
        else if (endsWith(name, "LINK_LIBRARIES") || startsWith(name, "LINK_INTERFACE_LIBRARIES") || startsWith(name, "IMPORTED_LINK_INTERFACE_LIBRARIES")) inCommandLine(name, Raw::libraries, v, 0, v.size());
        else if (endsWith(name, "_OPTIONS")) inCommandLine(name, Raw::options, v, 0, v.size());
    }
    static std::string spaced(std::string list) {
        std::replace(list.begin(), list.end(), ';', ' ');
        return list;
    }

    // CMake code that is written, copied or unpacked, and files put where something else will run them
    void files(const Statement& c) {
        auto& a = c.a;
        if (c.name == "file" && a.size() > 1 && a[0].t == "ARCHIVE_EXTRACT") {
            add("file(ARCHIVE_EXTRACT)", join(a, 1, a.size()), c.line, Command::Class::files);
            for (size_t i = 1; i + 1 < a.size(); ++i) if (a[i].t == "DESTINATION") lands("archive unpacked into a folder", join(a, 1, i + 1) + " ", a[i + 1].t, c.line, true);
            return;
        }
        if (c.name == "file" && a.size() > 1 && startsWith(a[0].t, "REMOVE")) for (size_t i = 1; i < a.size(); ++i) if (runsThere(a[i].t) || (function < 0 && a[i].t.find("${") != std::string::npos)) lands("file(" + a[0].t + ")", "", a[i].t, a[i].line);
        if (c.name == "file" && a.size() > 2 && a[0].t == "UPLOAD") if (Command* f = add("file(UPLOAD)", shown(a[1]) + " " + shown(a[2]), c.line)) {
            f->need = Command::Need::address;
            f->decides = f->text;
            f->notes.push_back("sends this file away");
        }
        static const std::map<std::string, size_t> writers{{"configure_package_config_file", 1}, {"write_basic_package_version_file", 0}, {"create_test_sourcelist", 1}};
        if (auto w = writers.find(c.name); w != writers.end() && w->second < a.size()) lands(c.name, "", a[w->second].t, a[w->second].line);
        if (c.name == "export" || c.name == "generate_export_header") for (size_t i = 0; i + 1 < a.size(); ++i) if (a[i].t == "FILE" || a[i].t == "EXPORT_FILE_NAME") lands(c.name, join(a, 0, i + 1) + " ", a[i + 1].t, a[i].line);
        const Output o = output(c);
        if (o.to.empty() || tidy(o.from).empty()) return;
        // a list of files, in a build folder that somebody checked in
        if (o.from == "${CMAKE_INSTALL_MANIFEST_CONTENT}" && endsWith(o.to, "/install_local_manifest.txt")) return;
        const std::string kind = c.name == "file" ? "file(" + a[0].t + ")" : c.name;
        if (!o.text || o.more || !startsCode(o.from)) spoiled.insert(o.to);
        if (!o.text && function >= 0) out.placed.push_back({function, o.to, o.from});
        const bool isFolder = c.name == "file" && (a[0].t == "COPY" || a[0].t == "INSTALL");
        lands(kind, o.from + " ", o.to, c.line, isFolder, isFolder || o.to.find("${", o.to.find_last_of('/') + 1) == std::string::npos ? "" : o.text ? "a text" : o.from);
        if (runsThere(o.to) || (isFolder && gitFolder(o.to))) return;
        // every step of the build calls what is asked for in there
        if (o.to.find("instrumentation/") != std::string::npos && o.to.find("/query") != std::string::npos) {
            if (Command* f = add(kind, o.from + " " + o.to, c.line)) f->notes.push_back("CMake starts the callbacks in a file that lies there");
            return;
        }
        if (!o.text) {
            const bool code = fileType(o.to) == FileType::cmake;
            if ((code || pickedUp(o.to)) && !endsWith(o.from, "}") && unreadName(o.from))
                if (Command* f = add(kind, o.from + " " + o.to, c.line)) f->notes.push_back(std::string("becomes ") + (code ? "CMake" : "build") + " code, but its name is not one rsBuildRuns reads");
            return;
        }
        if (pickedUp(o.to)) {
            // what is in it, or all of it when a part is missing here
            const Extracted read = fileType(o.to) == FileType::msbuild ? extract(o.to, o.from) : Extracted{};
            if (o.more || !read.error.empty() || fileType(o.to) != FileType::msbuild) add(kind + " " + lower(o.to.substr(o.to.find_last_of("/}") + 1)), o.from, o.line);
            else for (auto& x : read.commands) if (Command* f = add(kind + " " + x.kind, x.text, o.line, x.cls)) f->notes.push_back("written into " + tidy(o.to));
            return;
        }
        const bool cmake = fileType(o.to) == FileType::cmake;
        const Arg code{o.from, o.line, true, true};
        if (startsCode(o.from)) {
            made.emplace(function, o.to);
            inner(kind, code);
            return;
        }
        if (!cmake) return;
        // all of it here, or the rest of it in a variable or in the next file(APPEND)
        const size_t had = out.commands.size();
        if (Lexer whole{o.from}; !o.more && whole.run()) inner(kind, code);
        if (out.commands.size() > had) return;
        if (!add(kind, o.from, o.line)) return;
        Written& w = written[o.to];
        if (w.pieces++) w.code.text += out.commands.back().text;
        else { w.code = std::move(out.commands.back()); w.code.need = Command::Need::script; }
        out.commands.resize(had);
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
        else if (n == "foreach" || n == "block") { out.vars.opens(); return false; }
        // a loop over nothing sets nothing, and what block() sets is gone behind it
        else if (n == "endforeach" || n == "endblock") { out.vars.ends(c.line + shift); return false; }
        else if (n == "return") {
            // if(NOT DOCS) return() endif() is a condition for all that follows
            const std::string when = around();
            std::string& all = left[function >= 0];
            const std::string rest = when.empty() ? "behind return()" : "not (" + when + ")";
            if (all.find(rest) == std::string::npos) all += (all.empty() ? "" : " and ") + rest;
        }
        else if ((n == "function" || n == "macro") && !c.a.empty()) {
            Function f{lower(c.a[0].t), {}, {}, c.line + shift, INT_MAX, n == "macro"};
            for (size_t i = 1; i < c.a.size(); ++i) {
                f.params.push_back(c.a[i].t);
                if (n == "function" && (buildSetting(c.a[i].t) || startsProgram(c.a[i].t))) if (Command* k = add("tool setting " + c.a[i].t, "what " + f.name + "() is given", c.line)) k->decides = k->text;
            }
            function = static_cast<int>(out.functions.size());
            left[1].clear();
            out.functions.push_back(std::move(f));
        } else if (n == "endfunction" || n == "endmacro") {
            if (function >= 0) out.functions[static_cast<size_t>(function)].end = c.line + shift;
            function = -1;
        }
        else return false;
        return true;
    }
    std::string condition() const {
        const std::string& gone = left[function >= 0];
        if (!out.room(0)) return "";
        const std::string in = around();
        if (!out.room(gone.size() + in.size())) return "";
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
        "include", "include_guard", "subdirs", "write_file", "site_name", "load_cache", "set_source_files_properties", "set_directory_properties", "get_source_file_property",
        "get_directory_property", "get_cmake_property", "cmake_path", "separate_arguments", "block", "endblock", "mark_as_advanced", "fetchcontent_makeavailable", "fetchcontent_getproperties"};

    static bool startsCode(const std::string& code) {
        const std::string l = lower(code);
        for (auto* w : {"execute_process", "exec_program", "file(download"}) if (l.find(w) != std::string::npos) return true;
        return false;
    }

    // CMake code this file writes, by the name of the file it goes to
    struct Written {
        Command code = {};
        int pieces = 0;
    };
    std::map<std::string, Written> written;
    struct Got {
        std::string name, value;
        int line;
        size_t with = std::string::npos, to = std::string::npos;  // where the value ends and what it was replaced with begins
    };
    std::vector<Got> got;                        // what the last statement gave a value to
    std::set<std::pair<int, std::string>> made;  // read in one piece, and by which function
    std::set<std::string> spoiled;               // written in another way as well

    Extracted& out;
    bool port;  // vcpkg reads it: a portfile, a triplet or what a port brings for others
    const std::vector<bool>* only;
    std::vector<std::pair<std::string, std::string>> ifs;
    std::string left[2];  // what holds once a return() was passed, in the file and in the function
    int function = -1;
    std::string prefix;
    int shift = 0, depth = 0;
};
}  // namespace

bool commandWord(const std::string& t) { return customCommandWords.count(t) || projectWord(t); }

bool interpreter(const std::string& p) {
    for (auto* w : {"python", "bash", "perl", "ruby", "node", "powershell", "pwsh"})
        if (p.find(w) != std::string::npos) return true;
    // php8.3 and lua5.4
    const std::string plain = p.substr(0, p.find_last_not_of("0123456789.") + 1);
    for (auto* w : {"sh", "zsh", "dash", "php", "lua", "tclsh", "rscript", "osascript", "groovy", "elixir"}) if (plain == w) return true;
    return false;
}

bool fileOperation(const std::string& word) {
    static const Words ops{"copy", "copy_if_different", "copy_if_newer", "copy_directory", "copy_directory_if_different", "copy_directory_if_newer",
        "make_directory", "echo", "echo_append", "cmake_echo_color", "touch", "touch_nocreate", "rm", "remove", "remove_directory", "rename", "create_symlink",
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
    if (startsWith(n, "RULE_LAUNCH_") || n == "CMAKE_CROSSCOMPILING_EMULATOR" || n == "CROSSCOMPILING_EMULATOR" || n == "CMAKE_TEST_LAUNCHER" || n == "TEST_LAUNCHER") return true;
    for (auto* e : {"_COMPILER_LAUNCHER", "_LINKER_LAUNCHER", "_CLANG_TIDY", "_CPPCHECK", "_CPPLINT", "_INCLUDE_WHAT_YOU_USE", "_ICSTAT", "_PVS_STUDIO"})
        if (endsWith(n, e)) return true;
    const std::string own = startsWith(n, "CMAKE_") ? n.substr(6) : n;
    if (own == "AUTOMOC_EXECUTABLE" || own == "AUTOUIC_EXECUTABLE" || own == "AUTORCC_EXECUTABLE" || own == "XCODE_XCCONFIG" || own == "XCODE_SCHEME_LLDB_INIT_FILE") return true;
    if (startsWith(own, "VS_GLOBAL_") && startingProperty(lower(own.substr(10)))) return true;
    if (startsWith(own, "XCODE_ATTRIBUTE_")) {
        // the name may end in [variant=Debug]
        return xcodeTool(own.substr(16, own.find('[') == std::string::npos ? std::string::npos : own.find('[') - 16));
    }
    if (!startsWith(n, "CMAKE_")) return false;
    // the command lines CMake fills in for every source file or library
    for (auto* e : {"_COMPILE_OBJECT", "_LINK_EXECUTABLE", "_CREATE_SHARED_LIBRARY", "_CREATE_SHARED_MODULE", "_CREATE_STATIC_LIBRARY", "_ARCHIVE_CREATE", "_ARCHIVE_APPEND", "_ARCHIVE_FINISH",
            "_ARCHIVE_CREATE_IPO", "_ARCHIVE_APPEND_IPO", "_ARCHIVE_FINISH_IPO", "_DEPENDS_EXTRA_COMMANDS", "_SCANDEP_SOURCE", "_COMPILER_AR", "_COMPILER_RANLIB", "_COMPILER_CLANG_SCAN_DEPS", "_COMPILER_PREDEFINES_COMMAND", "_HOST_LINK_LAUNCHER", "_COMPILER_EXTERNAL_TOOLCHAIN"})
        if (endsWith(n, e)) return true;
    if (endsWith(n, "_CREATE_PREPROCESSED_SOURCE") || endsWith(n, "_CREATE_ASSEMBLY_SOURCE")) return true;
    return n.size() > 15 && endsWith(n, "_COMPILER");
}

bool forPorts(const std::string& path) {
    const std::string p = "/" + lower(path);
    return p.find("/ports/") != std::string::npos || p.find("triplets/") != std::string::npos || endsWith(p, "/portfile.cmake") || endsWith(p, "/vcpkg-port-config.cmake");
}

bool portProgram(const std::string& n) {
    static const Words ok{"7Z", "BAZEL", "BISON", "CLANG", "DARK", "DOXYGEN", "FASTBUILD", "FLEX", "GASPREPROCESSOR", "GIT", "GN", "GO", "GPERF", "JOM", "MESON", "NASM", "NINJA", "NMAKE", "NUGET", "PATCHELF",
        "PERL", "PKGCONFIG", "PWSH", "PYTHON2", "PYTHON3", "RUBY", "SCONS", "SWIG", "YASM"};
    return ok.count(n) > 0;
}

bool mesonFile(const std::string& option) { return startsWith(option, "--native-file") || startsWith(option, "--cross-file"); }

bool pickedUp(const std::string& path) {
    const std::string n = lower(path.substr(path.find_last_of("/}") + 1));
    return startsWith(n, "directory.build.") || startsWith(n, "directory.solution.") || startsWith(n, "directory.packages.") || n == "gnumakefile" || (endsWith(n, "proj") && n.find('.') != std::string::npos);
}

// a//b, a/./b and a/x/../b are a/b
static std::string shortest(std::string t) {
    std::replace(t.begin(), t.end(), '\\', '/');
    return t.find("//") == std::string::npos && t.find("/.") == std::string::npos ? t : straight(t);
}

// What $<...> can become where the build files are generated, for the kinds that say it. A condition is taken to hold.
static std::vector<std::string> withoutExpressions(const std::string& text) {
    std::vector<std::string> done, todo{text};
    size_t made = 0;
    for (int round = 0; round < 4000 && made < (4u << 20) && !todo.empty(); ++round) {
        std::string t = todo.back();
        todo.pop_back();
        // the last one that starts has no other inside
        const size_t at = t.rfind("$<"), end = at == std::string::npos ? at : t.find('>', at);
        if (end == std::string::npos) { done.push_back(t); continue; }
        const std::string one = t.substr(at + 2, end - at - 2);
        const size_t colon = one.find(':');
        const std::string name = one.substr(0, colon);
        std::vector<std::string> parts(1);
        if (colon != std::string::npos) for (char ch : one.substr(colon + 1)) { if (ch == ',') parts.emplace_back(); else parts.back() += ch; }
        auto from = [&](size_t k, const char* between) {
            std::string all;
            for (size_t i = k; i < parts.size(); ++i) all += (i > k ? between : "") + parts[i];
            return all;
        };
        auto listed = [&](size_t k) {
            std::string all;
            if (k + 1 < parts.size()) for (char ch : parts[k]) { if (all.size() > (1u << 20)) break; if (ch == ';') all += parts[k + 1]; else all += ch; }
            return all;
        };
        std::vector<std::string> by;
        static const Words same{"1", "BUILD_INTERFACE", "BUILD_LOCAL_INTERFACE", "INSTALL_INTERFACE", "GENEX_EVAL", "REMOVE_DUPLICATES", "SHELL_PATH", "LOWER_CASE", "UPPER_CASE"};
        if (same.count(name)) by = {from(0, ",")};
        else if (name == "TARGET_GENEX_EVAL") by = {from(1, ",")};
        else if (name == "0") by = {""};
        else if (name == "IF" && parts.size() > 2) by = {parts[1], from(2, ",")};
        else if (name == "JOIN") by = {listed(0)};
        else if (name == "LIST" && parts[0] == "JOIN") by = {listed(1)};
        else if (name == "PATH" && parts[0] == "APPEND") by = {from(parts.size() > 1 && parts[1] == "NORMALIZE" ? 2 : 1, "/")};
        else if (name == "PATH" && (parts[0] == "CMAKE_PATH" || parts[0] == "NATIVE_PATH" || parts[0] == "NORMAL_PATH" || parts[0] == "ABSOLUTE_PATH")) by = {parts.size() > 1 ? parts[parts[1] == "NORMALIZE" && parts.size() > 2 ? 2 : 1] : ""};
        else if (colon == std::string::npos ? name.empty() || name == "CONFIG" || name == "PLATFORM_ID" : false) by = {"x"};
        else if (name == "TARGET_PROPERTY" || startsWith(name, "TARGET_") || startsWith(name, "INSTALL_PREFIX") || colon == std::string::npos) by = {"${" + (name.empty() ? "x" : name) + "}"};
        // CONFIG:Debug, NOT:x and the like
        else by = {"1"};
        for (auto& b : by) { todo.push_back(t.substr(0, at) + b + t.substr(end + 1)); made += todo.back().size(); }
    }
    // nobody writes a path with so many choices in it, or such a long one, so it counts like one that leads there
    if (!todo.empty()) done.push_back(".git/hooks/");
    return done;
}

// The names git gives to its hooks
static bool hookName(const std::string& n) {
    static const Words ok{"applypatch-msg", "pre-applypatch", "post-applypatch", "pre-commit", "pre-merge-commit", "prepare-commit-msg", "commit-msg", "post-commit", "pre-rebase", "post-checkout", "post-merge", "pre-push",
        "pre-receive", "update", "proc-receive", "post-receive", "post-update", "reference-transaction", "push-to-checkout", "pre-auto-gc", "post-rewrite", "sendemail-validate", "fsmonitor-watchman", "post-index-change", "p4-changelist", "p4-prepare-changelist", "p4-post-changelist", "p4-pre-submit"};
    return ok.count(n) > 0;
}

// Could file(GLOB) mean this name by a pattern with * and ? in it?
static bool matches(std::string_view pattern, std::string_view name) {
    if (pattern.empty()) return name.empty();
    if (const size_t e = pattern[0] == '[' ? pattern.find(']', 2) : std::string_view::npos; e != std::string_view::npos) {
        // [a-z] and [!x] are taken to fit
        const std::string_view in = pattern.substr(1, e - 1);
        const bool range = in.find('-') != std::string_view::npos || in[0] == '!' || in[0] == '^';
        return !name.empty() && (range || in.find(name[0]) != std::string_view::npos) && matches(pattern.substr(e + 1), name.substr(1));
    }
    if (pattern[0] == '*') return matches(pattern.substr(1), name) || (!name.empty() && matches(pattern, name.substr(1)));
    return !name.empty() && (pattern[0] == '?' || pattern[0] == name[0]) && matches(pattern.substr(1), name.substr(1));
}

bool runsThere(const std::string& path) {
    std::string t = shortest(lower(plainPath(tidy(path))));
    // find_path(D HEAD PATHS .git)
    if (startsWith(t, "find_path ")) { for (auto& w : words(t)) if (gitFolder(w) || runsThere(w)) return true; return false; }
    // $<1:$ENV{HOME}/bin>
    if (t.find("$<") != std::string::npos) {
        const auto all = withoutExpressions(tidy(path));
        if (std::any_of(all.begin(), all.end(), [](const std::string& x) { return x.find("$<") == std::string::npos && runsThere(x); })) return true;
    }
    // an expression cannot be worked out here, but the pieces are there
    if ((t.find("regex") != std::string::npos || (t.find(" with ") != std::string::npos && t.find(" -> ") != std::string::npos)) && t.find(".git") != std::string::npos && t.find("hook") != std::string::npos) return true;
    // $penv{HOME} is how a preset writes it, and install() looks at \$ENV{HOME} once more
    if (startsWith(t, "$penv{")) t.erase(1, 1);
    if (startsWith(t, "/$env{")) t.erase(0, 1);
    for (auto* h : {"home", "userprofile", "appdata", "localappdata", "programdata", "allusersprofile", "homepath", "homedrive", "public", "xdg_config_home", "xdg_data_home", "zdotdir"})
        for (auto* open : {"$env{", "$("}) if (startsWith(t, open) && (open[1] == 'e' || std::string(h) != "public") && startsWith(t.substr(std::string(open).size()), h) && t.find_first_of("})") == std::string(open).size() + std::string(h).size()) return true;
    for (auto* h : {"~", "$([system.environment]::getfolderpath(", "/home/", "/root/", "/users/", "c:/users/", "c:/programdata/", "/library/launch", "/var/spool/cron", "/usr/lib/systemd/", "/lib/systemd/", "/usr/lib/udev/", "/lib/udev/", "/usr/lib/tmpfiles.d", "/usr/lib/binfmt.d", "/usr/lib/modules-load.d", "/usr/lib/modprobe.d", "/usr/share/autostart"}) if (startsWith(t, h)) return true;
    // %HOME% in a response file of MSBuild
    for (auto* h : {"%home%", "%userprofile%", "%appdata%", "%localappdata%", "%programdata%"}) if (startsWith(t, h)) return true;
    // what a login or the start of the system runs
    if (startsWith(t, "/etc/")) for (auto* e : {"profile", "cron", "init.d", "rc", "ld.so.preload", "bash", "zsh", "environment", "xdg/autostart", "sudoers", "systemd", "udev",
        "csh", "fish", "gitconfig", "pam.d", "inittab", "init/", "x11/xsession", "x11/xinit", "ld.so.conf", "modules-load.d", "modprobe.d", "networkmanager/dispatcher.d", "network/if-", "apt/apt.conf", "update-motd.d", "logrotate.d",
        "anacron", "skel", "kernel/", "acpi/", "dhcp/", "ppp/", "periodic/", "pacman.d/hooks", "tmpfiles.d", "binfmt.d"}) if (startsWith(t.substr(5) + "/", e)) return true;
    // what git copies into every new clone, and the folders that people name in core.hooksPath
    if (t.find("/git-core/templates/hooks") != std::string::npos || startsWith(t, ".husky/") || t.find("/.husky/") != std::string::npos || t.find(".githooks/") != std::string::npos) return true;
    // ${GIT_DIR}/hooks/pre-commit, when that is not a folder of the project itself
    if (const size_t name = t.rfind('/'); t[0] == '$' && name != std::string::npos && endsWith(t.substr(0, name), "}/hooks") && t.find("source_dir}") == std::string::npos && t.find("list_dir}") == std::string::npos && t.find("binary_dir}") == std::string::npos && hookName(t.substr(name + 1))) return true;
    const size_t git = t.find(".git/");
    if (t.find_first_of("*?[") != std::string::npos) for (size_t from = 0, e; (e = t.find('/', from)) != std::string::npos; from = e + 1) {
        const std::string one = t.substr(from, e - from), next = t.substr(e + 1, t.find('/', e + 1) - e - 1);
        if (one.size() < 20 && next.size() < 20 && one != "*" && matches(one, ".git") && matches(next, "hooks")) return true;
    }
    return git != std::string::npos && (t.find("/hooks", git) != std::string::npos || endsWith(t, "/config") || endsWith(t, "/config.worktree"));
}

bool gitFolder(const std::string& path) {
    std::string t = shortest(lower(plainPath(tidy(path))));
    while (endsWith(t, "/")) t.pop_back();
    return t == ".git" || endsWith(t, "/.git") || endsWith(t, ".husky") || endsWith(t, ".githooks") || endsWith(t, ").git") || t.find(".git/%(") != std::string::npos;
}

bool buildSetting(const std::string& n) {
    static const Words ok{"CMAKE_TOOLCHAIN_FILE", "VCPKG_CHAINLOAD_TOOLCHAIN_FILE", "VCPKG_OVERLAY_PORTS", "VCPKG_OVERLAY_TRIPLETS", "VCPKG_POST_PORTFILE_INCLUDES", "CMAKE_TLS_CAINFO", "CMAKE_MAKE_PROGRAM", "CMAKE_LINKER", "CMAKE_AR", "CMAKE_RANLIB",
        "CMAKE_NM", "CMAKE_READELF", "CMAKE_ADDR2LINE", "CMAKE_TAPI", "CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND", "CMAKE_GENERATOR_INSTANCE", "CMAKE_STRIP", "CMAKE_MT", "CMAKE_DLLTOOL", "CMAKE_OBJCOPY", "CMAKE_OBJDUMP", "CMAKE_INSTALL_NAME_TOOL", "CMAKE_LINK_WHAT_YOU_USE_CHECK",
        "CMAKE_PROGRAM_PATH", "CMAKE_SYSTEM_PROGRAM_PATH", "CMAKE_MSVCIDE_RUN_PATH",
        // the modules of CMake itself, and the folders with a whole toolchain
        "CMAKE_ROOT", "CMAKE_COMMAND", "CMAKE_GET_OS_RELEASE_FALLBACK_SCRIPTS", "CMAKE_ANDROID_NDK", "CMAKE_ANDROID_STANDALONE_TOOLCHAIN", "EMSCRIPTEN_ROOT_PATH", "QT_HOST_PATH", "GHS_TOOLSET_ROOT", "VCPKG_VISUAL_STUDIO_PATH",
        // the folder with the program vcpkg, and the shell it starts for every program that is linked
        "Z_VCPKG_ROOT_DIR", "Z_VCPKG_PWSH_PATH", "Z_VCPKG_BUILTIN_POWERSHELL_PATH", "Z_VCPKG_POWERSHELL_PATH", "Z_VCPKG_POWERSHELL_CORE", "Z_VCPKG_EXECUTABLE",
        // what a script for ctest -S starts instead of CMake and make
        "CTEST_CUSTOM_PRE_TEST", "CTEST_CUSTOM_POST_TEST", "CTEST_CUSTOM_PRE_MEMCHECK", "CTEST_CUSTOM_POST_MEMCHECK", "MEMORYCHECK_COMMAND", "COVERAGE_COMMAND", "CTEST_MEMORYCHECK_COMMAND", "CTEST_COVERAGE_COMMAND",
        "CTEST_GIT_COMMAND", "CTEST_SVN_COMMAND", "CTEST_CVS_COMMAND", "CTEST_HG_COMMAND", "CTEST_BZR_COMMAND", "CTEST_P4_COMMAND", "CTEST_CONFIGURE_COMMAND", "CTEST_BUILD_COMMAND", "CTEST_UPDATE_COMMAND", "CTEST_CHECKOUT_COMMAND", "CTEST_GIT_UPDATE_CUSTOM",
        "CMAKE_VS_SDK_EXECUTABLE_DIRECTORIES", "GIT_EXECUTABLE", "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE",
        "CPACK_PRE_BUILD_SCRIPTS", "CPACK_POST_BUILD_SCRIPTS", "CPACK_INSTALL_SCRIPT", "CPACK_INSTALL_SCRIPTS", "CPACK_PROJECT_CONFIG_FILE",
        "CPACK_RPM_SPEC_INSTALL_POST", "CPACK_RPM_USER_BINARY_SPECFILE", "CPACK_DMG_DS_STORE_SETUP_SCRIPT", "CPACK_WIX_ROOT", "CPACK_IFW_ROOT",
        "CPACK_APK_SDK_ROOT", "CPACK_APK_NDK_ROOT", "CPACK_APK_BUILD_TOOLS_DIRECTORY", "CPACK_APK_AAPT", "CPACK_APK_JAVA_HOME", "CPACK_APK_MAVEN_REPOSITORIES", "CPACK_APK_MAVEN_DEPENDENCIES",
        "CPACK_INSTALL_COMMANDS", "CPACK_EXTERNAL_PACKAGE_SCRIPT", "CPACK_PROPERTIES_FILE",
        // doxygen_add_docs writes them into the file that Doxygen reads, and Doxygen starts them
        "DOXYGEN_INPUT_FILTER", "DOXYGEN_FILTER_PATTERNS", "DOXYGEN_FILTER_SOURCE_PATTERNS", "DOXYGEN_FILE_VERSION_FILTER", "DOXYGEN_DOT_PATH", "DOXYGEN_MSCGEN_TOOL", "DOXYGEN_MSCGEN_PATH", "DOXYGEN_QHG_LOCATION", "DOXYGEN_HHC_LOCATION",
        "DOXYGEN_LATEX_CMD_NAME", "DOXYGEN_MAKEINDEX_CMD_NAME", "DOXYGEN_PLANTUML_JAR_PATH", "DOXYGEN_DIA_PATH"};
    return ok.count(n) || startsWith(n, "VCPKG_MESON_CROSS_FILE") || startsWith(n, "VCPKG_MESON_NATIVE_FILE") || startsWith(n, "ExternalData_CUSTOM_SCRIPT_") || startsWith(n, "FETCHCONTENT_SOURCE_DIR_") || startsWith(n, "ExternalData_URL_") || (startsWith(n, "CPM_") && endsWith(n, "_SOURCE")) || startsWith(n, "CMAKE_USER_MAKE_RULES_OVERRIDE") || (startsWith(n, "CMAKE_") && toolName(n)) ||
        (startsWith(n, "CMAKE_PROJECT_") && (endsWith(n, "_INCLUDE") || endsWith(n, "_INCLUDE_BEFORE"))) || (startsWith(n, "CPACK_") && endsWith(n, "_EXECUTABLE")) || startsWith(n, "CPACK_COMMAND_");
}

// %define __strip x and the like: the names rpmbuild has for the shell, the tools and the steps of its own
static bool rpmMacro(const std::string& v) {
    static const Words nothing{"%{nil}", "0", "1", ":", "true", "/bin/true", "/usr/bin/true", "%{?nil}"};
    // %{define __strip x} and %{define:__strip x} do the same
    for (auto* how : {"define", "global"}) for (size_t p = 0; (p = v.find(how, p)) != std::string::npos;) {
        const size_t at = p;
        p += 6;
        if (!at || (v[at - 1] != '%' && v[at - 1] != '{') || p >= v.size() || std::string_view(" \t:").find(v[p]) == std::string_view::npos) continue;
        p = v.find_first_not_of(" \t:", p);
        if (p == std::string::npos) break;
        const size_t e = std::min(v.find_first_of(" \t(\n;", p), v.size());
        const std::string name = v.substr(p, e - p);
        if (!startsWith(name, "__") && name != "_buildshell") continue;
        if (name.find("exclude") != std::string::npos || name.find("jar_repack") != std::string::npos) continue;
        const size_t b = v.find_first_not_of(" \t", e);
        std::string what = b == std::string::npos ? "" : v.substr(b, v.find_first_of(" \n;\"\\", b) - b);
        if (v[at - 1] == '{' && endsWith(what, "}") && !startsWith(what, "%{")) what.pop_back();
        if (!what.empty() && !nothing.count(what)) return true;
    }
    return false;
}

// Settings of CPack that rpmbuild, NSIS or WiX run or load while the package is made, but only with something like this in them
bool packageCommand(const std::string& n, const std::string& v) {
    // ctest_build() hands these to make
    if (n == "CTEST_BUILD_FLAGS") return makeOptions(v);
    // what CPack starts for a package, when a preset or its own settings file names another one
    static const Words started{"RPMBUILD_EXECUTABLE", "RPM_EXECUTABLE", "DEBUGEDIT_EXECUTABLE", "LSB_RELEASE_EXECUTABLE", "DPKG_EXECUTABLE", "SHLIBDEPS_EXECUTABLE", "FILE_EXECUTABLE", "NUGET_EXECUTABLE"};
    if (started.count(n)) return true;
    if (!startsWith(n, "CPACK_")) return false;
    // rpmbuild fills these in wherever they stand
    if (v.find("%(") != std::string::npos || v.find("%{lua:") != std::string::npos || v.find("%include") != std::string::npos || v.find("%{load:") != std::string::npos) return true;
    if (n == "CPACK_RPM_SPEC_MORE_DEFINE" && rpmMacro(v)) return true;
    // folder;name;component;/ again and again. The build folder itself is what everybody packs.
    if (n == "CPACK_INSTALL_CMAKE_PROJECTS") {
        std::string list = v;
        for (char& ch : list) if (ch == ';' || ch == '"') ch = ' ';
        const auto all = words(list);
        for (size_t i = 0; i < all.size(); i += 4) if (all[i].find("BINARY_DIR}") == std::string::npos || all[i].find("/..") != std::string::npos) return true;
        return false;
    }
    // files whose text goes into the spec, where rpmbuild fills in %(...) as well
    if (n == "CPACK_RPM_CHANGELOG_FILE" || (startsWith(n, "CPACK_RPM_") && endsWith(n, "_SCRIPT_FILE"))) return true;
    // the preprocessor of Inno Setup can run programs, and so can a tool that signs
    if (n == "CPACK_INNOSETUP_EXTRA_SCRIPTS" || n == "CPACK_INNOSETUP_CODE_FILES" || n == "CPACK_INNOSETUP_EXECUTABLE_ARGUMENTS" || startsWith(n, "CPACK_INNOSETUP_SETUP_SignTool")) return true;
    if (startsWith(n, "CPACK_INNOSETUP_")) return v.find("{#") != std::string::npos;
    // processors of annotations and plugins of javac
    if (n == "CPACK_APK_JAVAC_EXTRA_OPTIONS") return javaPlugin(v);
    if (startsWith(n, "CPACK_NSIS_")) for (auto* w : {"!system", "!execute", "!include", "!finalize", "!uninstfinalize", "!packhdr", "!makensis", "!addplugindir", "!appendfile", "!tempfile"}) if (lower(v).find(w) != std::string::npos) return true;
    return startsWith(n, "CPACK_WIX_") && lower(v).find(".dll") != std::string::npos;
}

// Is there an option among them that names another makefile, runs $(shell) or sets a variable?
bool makeOptions(const std::string& v) {
    if (v.find_first_of("=$") != std::string::npos) return true;
    for (auto& w : words(v)) for (auto* o : {"-f", "-I", "-C", "-E", "--eval", "--file", "--makefile", "--directory", "--include-dir"}) if (startsWith(w, o)) return true;
    return false;
}

bool uncheckedSetting(const std::string& n, const std::string& v) {
    // git asks only whether it is there
    if (n == "GIT_SSL_NO_VERIFY") return true;
    if (n == "CMAKE_TLS_VERIFY") return !on(v);
    // the keys that packages are signed with
    if (n == "COREPACK_INTEGRITY_KEYS") return true;
    const std::string l = lower(n);
    return ( n == "NODE_TLS_REJECT_UNAUTHORIZED" || n == "PYTHONHTTPSVERIFY" || l == "npm_config_strict_ssl" || n == "YARN_ENABLE_STRICT_SSL" || n == "GOSUMDB" || n == "DOTNET_NUGET_SIGNATURE_VERIFICATION") && off(v);
}

bool environmentSetting(const std::string& n, const std::string& v) {
    static const Words ok{"CC", "CXX", "OBJC", "OBJCXX", "FC", "RC", "ASM", "ASM_NASM", "CUDACXX", "HIPCXX", "CUDAHOSTCXX", "HIPHOSTCXX", "SYCLCXX", "JAVA_COMPILER", "WX_CONFIG", "MY_RUBY_HOME", "ISPC", "CSC", "SWIFTC", "PATH", "LD_PRELOAD", "DYLD_INSERT_LIBRARIES",
        // what a compiler, a shell, an interpreter or git loads or starts on its own
        "LD_LIBRARY_PATH", "LD_AUDIT", "DYLD_LIBRARY_PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH", "CCACHE_COMPILER", "CCACHE_PREFIX", "RUSTC", "RUSTC_WRAPPER",
        "BASH_ENV", "PYTHONPATH", "PYTHONHOME", "PERL5OPT", "PERL5LIB", "RUBYOPT", "RUBYLIB", "NODE_OPTIONS", "NODE_PATH", "JAVA_TOOL_OPTIONS", "DOTNET_STARTUP_HOOKS",
        "GIT_SSH", "GIT_SSH_COMMAND", "GIT_EXEC_PATH", "GIT_DIR", "GIT_CONFIG_GLOBAL", "GIT_CONFIG_SYSTEM", "GIT_CONFIG_PARAMETERS", "GIT_TEMPLATE_DIR", "GIT_ASKPASS", "SSH_ASKPASS",
        "GIT_EXTERNAL_DIFF", "GIT_PROXY_COMMAND", "HOME", "XDG_CONFIG_HOME", "PYTHONUSERBASE", "MAKEFILES", "PKG_CONFIG", "CARGO_BUILD_RUSTC", "CARGO_BUILD_RUSTC_WRAPPER",
        "JDK_JAVA_OPTIONS", "_JAVA_OPTIONS", "NUGET_PLUGIN_PATHS", "NUGET_NETCORE_PLUGIN_PATHS", "DEVELOPER_DIR", "NUGET_NETFX_PLUGIN_PATHS", "NUGET_CREDENTIALPROVIDERS_PATH",
        // callbacks of CMake 4.3 and later, a settings file that Emscripten runs as Python, and the programs it starts
        "CMAKE_CONFIG_DIR", "EM_CONFIG", "EM_COMPILER_WRAPPER", "EM_LLVM_ROOT", "EM_BINARYEN_ROOT", "EM_NODE_JS", "EMSDK_PYTHON", "COREPACK_HOME", "COREPACK_ENV_FILE",
        "CCACHE_CONFIGPATH", "CCC_OVERRIDE_OPTIONS", "GCONV_PATH", "OPENSSL_CONF", "OPENSSL_MODULES", "OPENSSL_ENGINES", "WGETRC", "CURL_HOME", "BROWSER", "PERL5DB", "PS4",
        "GOENV", "GOROOT", "CARGO_HOME", "RUSTUP_HOME", "RUSTC_WORKSPACE_WRAPPER", "CARGO_BUILD_RUSTC_WORKSPACE_WRAPPER", "RUSTDOC", "CARGO_BUILD_RUSTDOC",
        // where find_package(Python3) and find_package(Java) look first, and then start what they find
        "VIRTUAL_ENV", "CONDA_PREFIX", "JAVA_HOME",
        // the same for CUDA and Android
        "CUDA_PATH", "CUDA_BIN_PATH", "CUDA_TOOLKIT_ROOT", "ANDROID_NDK", "ANDROID_NDK_ROOT", "ANDROID_NDK_HOME",
        // read by every zsh, Lua, PHP, Java, Ruby or .NET program
        "ZDOTDIR", "PHPRC", "PHP_INI_SCAN_DIR", "CLASSPATH", "GEM_PATH", "GEM_HOME",
        // where packages and finished object files come from
        "UV_INDEX_URL", "UV_DEFAULT_INDEX", "UV_EXTRA_INDEX_URL", "UV_INDEX", "UV_CONFIG_FILE", "COREPACK_NPM_REGISTRY", "YARN_REGISTRY", "NUGET_PACKAGES", "CCACHE_REMOTE_STORAGE", "CCACHE_SECONDARY_STORAGE",
        "PIP_INDEX_URL", "PIP_EXTRA_INDEX_URL", "PIP_FIND_LINKS", "PIP_CONFIG_FILE", "GOPROXY", "RUSTUP_DIST_SERVER",
        // a program that vcpkg fetches with, and where it takes finished packages from
        "X_VCPKG_ASSET_SOURCES", "VCPKG_BINARY_SOURCES", "VCPKG_DEFAULT_BINARY_CACHE", "VCPKG_NUGET_REPOSITORY", "X_VCPKG_REGISTRIES_CACHE", "VCPKG_DOWNLOADS", "VCPKG_ROOT", "VCPKG_COMMAND",
        // who is believed when a server shows its certificate
        "SSL_CERT_FILE", "SSL_CERT_DIR", "CURL_CA_BUNDLE", "REQUESTS_CA_BUNDLE", "GIT_SSL_CAINFO", "GIT_SSL_CAPATH", "PIP_CERT", "NODE_EXTRA_CA_CERTS", "CARGO_HTTP_CAINFO",
        "PIP_TRUSTED_HOST", "UV_INSECURE_HOST", "GOINSECURE",
        // more programs that a tool starts because one of these says so
        "TAR_OPTIONS", "CONFIG_SITE", "CONFIG_SHELL", "M4", "GOCACHEPROG", "GOAUTH", "CCACHE_COMPILERCHECK", "CCACHE_PREFIX_CPP", "RSYNC_RSH", "DISTCC_SSH", "CVS_RSH", "SVN_SSH",
        "GIT_EDITOR", "GIT_SEQUENCE_EDITOR", "JAVA_OPTS", "MAVEN_OPTS", "GRADLE_OPTS", "ANT_OPTS", "SBT_OPTS",
        // and more places for code, settings or packages
        "PERLLIB", "PYTHONPYCACHEPREFIX", "BUNDLE_GEMFILE", "GRADLE_USER_HOME", "BISON_PKGDATADIR", "QMAKEFEATURES", "QMAKESPEC", "MAGICK_CONFIGURE_PATH", "PIP_CONSTRAINT", "PIP_BUILD_CONSTRAINT",
        "MONO_PATH", "PSMODULEPATH", "CDPATH", "TOOLCHAINS", "VULKAN_SDK", "DYLD_FRAMEWORK_PATH", "DYLD_FALLBACK_LIBRARY_PATH", "DYLD_FALLBACK_FRAMEWORK_PATH",
        "DISTCC_HOSTS", "DISTCC_POTENTIAL_HOSTS", "SCCACHE_ENDPOINT", "SCCACHE_REDIS", "SCCACHE_REDIS_ENDPOINT", "SCCACHE_WEBDAV_ENDPOINT", "SCCACHE_MEMCACHED",
        // the steps of autoreconf, what configure and make take for the other tools, and the plug-ins of Graphviz
        "AUTOCONF", "AUTOHEADER", "AUTOMAKE", "ACLOCAL", "AUTOM4TE", "LIBTOOLIZE", "AUTOPOINT", "ACLOCAL_PATH", "AR", "AS", "LD", "NM", "RANLIB", "STRIP", "CPP", "YACC", "LEX", "GVBINDIR",
        // other parts for Swift and Xcode
        "SWIFT_EXEC", "SWIFT_EXEC_MANIFEST", "SWIFT_DRIVER_SWIFT_FRONTEND_EXEC", "XCODE_XCCONFIG_FILE",
        "NUGET_FALLBACK_PACKAGES", "JAVACMD", "MVNW_REPOURL", "YARN_RC_FILENAME", "YARN_YARN_PATH", "YARN_NPM_REGISTRY_SERVER", "CONDARC", "PIP_PYTHON", "UV_FIND_LINKS", "SCCACHE_CONF", "SCCACHE_BUCKET", "CARGO_HTTP_PROXY", "QMAKEPATH",
        // variables that make takes from the environment, and more that were seen to start a program or load code
        "MAKE", "RM", "CO", "GET", "MAKEINFO", "ANT_HOME", "RAKEOPT", "M4PATH", "RSYNC_CONNECT_PROG", "SYSTEM_WGETRC", "TCLLIBPATH", "R_PROFILE", "R_PROFILE_USER", "R_ENVIRON", "R_ENVIRON_USER",
        "CCACHE_PATH", "CCACHE_CC", "PIP_REQUIREMENT", "UV_ENV_FILE", "CARGO_REGISTRY_CREDENTIAL_PROVIDER", "CARGO_REGISTRY_GLOBAL_CREDENTIAL_PROVIDERS",
        // these are from the documents of the program they are for
        "HGRCPATH", "GEMRC", "BUNDLE_APP_CONFIG", "BUNDLE_USER_CONFIG", "PERL5SHELL", "PERL_CPANM_OPT", "GUILE_LOAD_PATH", "JULIA_LOAD_PATH", "JULIA_DEPOT_PATH", "TEXMFCNF", "ZIG_LIB_DIR",
        "BAZEL_SH", "BAZELISK_BASE_URL", "BAZELISK_FORMAT_URL", "XMAKE_RCFILES", "XMAKE_PROGRAM_DIR", "XMAKE_GLOBALDIR", "BUILDCACHE_LUA_PATH", "HIP_CLANG_PATH", "NVCC_CCBIN", "ICPXCFG", "ICXCFG", "IFXCFG",
        "ESBUILD_BINARY_PATH", "ELECTRON_MIRROR", "PLAYWRIGHT_DOWNLOAD_HOST", "BUN_CONFIG_REGISTRY", "DOCKER_CONFIG", "UV_OVERRIDE", "UV_CONSTRAINT", "UV_PYTHON_INSTALL_MIRROR", "RUSTUP_UPDATE_ROOT",
        "SWIFTPM_CUSTOM_BIN_DIR", "SWIFTPM_CUSTOM_LIBS_DIR"};
    // ext::sh -c x is an address then
    if (n == "GIT_ALLOW_PROTOCOL") return v.find("ext") != std::string::npos;
    if (uncheckedSetting(n, v)) return true;
    if (n == "MAKEFLAGS" || n == "GNUMAKEFLAGS" || n == "MFLAGS") return makeOptions(v);
    if (n == "CL" || n == "_CL_" || n == "LINK" || n == "_LINK_") return !loadingOptions(v, true).empty();
    if (n == "GOFLAGS") return v.find("-toolexec") != std::string::npos || v.find("-overlay") != std::string::npos || v.find("-modfile") != std::string::npos || v.find("-extld") != std::string::npos;
    if (n.find("RUST") != std::string::npos && endsWith(n, "FLAGS")) return v.find("linker=") != std::string::npos || v.find("codegen-backend") != std::string::npos || !loadingOptions(v, true).empty();
    if (startsWith(n, "CARGO_TARGET_") && (endsWith(n, "_LINKER") || endsWith(n, "_RUNNER"))) return true;
    if (startsWith(n, "CARGO_ALIAS_") || (startsWith(n, "CARGO_REGISTRIES_") && (endsWith(n, "_INDEX") || endsWith(n, "_CREDENTIAL_PROVIDER"))) || (startsWith(n, "SWIFT_DRIVER_") && endsWith(n, "_EXEC")) || startsWith(n, "BUNDLE_MIRROR__")) return true;
    // a name such as nightly or 3.12 picks one that is known, and lib64 is a usual part of a path
    for (auto* o : {"RUSTUP_TOOLCHAIN", "UV_PYTHON", "USE_BAZEL_VERSION", "PYTHONPLATLIBDIR", "GOWORK"}) if (n == o) return v.find_first_of("/\\") != std::string::npos;
    // "|x" is a program that tells gcc where modules are
    if (n == "CXX_MODULE_MAPPER") return v.find('|') != std::string::npos;
    if (n == "CMAKE_GENERATOR_TOOLSET") return ownToolset(v);
    if (n == "ANT_ARGS" || n == "MAVEN_ARGS") {
        // the value can be one word in quotes
        for (auto& all : words(v)) for (auto& w : words(all)) for (auto* o : {"-f", "--file", "-buildfile", "-lib", "-logger", "-listener", "-inputhandler", "-propertyfile", "-main", "-s", "-gs", "--settings", "--global-settings", "-t", "--toolchains", "-Dmaven.ext.class.path"}) if (w == o || startsWith(w, o + std::string("="))) return true;
        return false;
    }
    // what these write ends up in a file that something else runs. The name of a target can stand behind it.
    if (startsWith(n, "GIT_TRACE") || n == "DEPENDENCIES_OUTPUT" || n == "SUNPRO_DEPENDENCIES" || n == "CC_PRINT_OPTIONS_FILE" || n == "CCACHE_LOGFILE" || n == "PIP_LOG") {
        const auto all = words(v);
        return !all.empty() && runsThere(all[0]);
    }
    // ccache.conf lies in there and can name a program, and NuGet.Config in the other one. A folder in the build folder is new and empty.
    if (n == "CCACHE_DIR" || n == "DOTNET_CLI_HOME") return v.find("BINARY_DIR") == std::string::npos && v.find("binaryDir") == std::string::npos;
    const std::string l = lower(n);
    // npm takes them in both cases
    for (auto* o : {"script_shell", "cafile", "userconfig", "globalconfig", "registry", "node_options", "git", "prefix", "python", "node_gyp", "nodedir", "disturl", "proxy", "https_proxy"}) if (l == std::string("npm_config_") + o) return true;
    // MSBuild and dotnet take every environment variable for a property
    if (l == "path" || l == "comspec" || l == "msbuildsdkspath" || l == "psmodulepath" || startsWith(l, "dotnet_gcpath") || startsWith(l, "dotnet_gcname") || startsWith(l, "complus_gcpath") || startsWith(l, "complus_gcname") || startsWith(n, "LUA_PATH") || startsWith(n, "LUA_CPATH") || l == "msbuildenableallpropertyfunctions" || l == "appdata" || l == "userprofile" || l == "http_proxy" || l == "https_proxy" || l == "all_proxy" || packageSource(l) || startsWith(n, "DOTNET_ROOT") || startsWith(n, "LUA_INIT") || startsWith(n, "CORECLR_PROFILER_PATH") || startsWith(n, "COR_PROFILER_PATH")) return true;
    if (startingProperty(l)) return true;
    return ok.count(n) || startsWith(n, "BASH_FUNC_") || startsWith(n, "GIT_CONFIG_KEY_") || startsWith(n, "GIT_CONFIG_VALUE_") || buildSetting(n);
}

// Programs that the find modules of CMake start as soon as they know them
bool moduleProgram(const std::string& n) {
    static const Words ok{"PKG_CONFIG_EXECUTABLE", "DOXYGEN_EXECUTABLE", "BISON_EXECUTABLE", "FLEX_EXECUTABLE", "SWIG_EXECUTABLE", "PERL_EXECUTABLE", "PYTHON_EXECUTABLE", "Python_EXECUTABLE",
        "Python2_EXECUTABLE", "Python3_EXECUTABLE", "Ruby_EXECUTABLE", "RUBY_EXECUTABLE", "HG_EXECUTABLE", "Subversion_SVN_EXECUTABLE", "Java_JAVA_EXECUTABLE", "Java_JAVAC_EXECUTABLE",
        "Java_JAR_EXECUTABLE", "GETTEXT_MSGFMT_EXECUTABLE", "GETTEXT_MSGMERGE_EXECUTABLE", "Protobuf_PROTOC_EXECUTABLE", "PROTOBUF_PROTOC_EXECUTABLE", "QT_MOC_EXECUTABLE", "QT_UIC_EXECUTABLE",
        "QT_RCC_EXECUTABLE", "QT_QMAKE_EXECUTABLE", "CUDA_NVCC_EXECUTABLE", "CUDAToolkit_NVCC_EXECUTABLE", "CURL_CONFIG_EXECUTABLE", "GSL_CONFIG_EXECUTABLE", "CONAN_COMMAND", "KDE4_KDECONFIG_EXECUTABLE",
        // each of these was seen to run with CMake 4.5
        "CMAKE_UNAME", "wxWidgets_CONFIG_EXECUTABLE", "CMAKE_WXWINDOWS_WXCONFIG_EXECUTABLE", "FLTK_CONFIG_SCRIPT", "GDAL_CONFIG", "ODBC_CONFIG", "XMLRPC_C_CONFIG", "TCL_TCLSH", "GNUPLOT_EXECUTABLE", "ICOTOOL_EXECUTABLE",
        "ASPELL_EXECUTABLE", "Ice_SLICE2CPP_EXECUTABLE", "Ruby_RBENV_EXECUTABLE", "CXXTEST_PYTHON_TESTGEN_EXECUTABLE", "Matlab_MAIN_PROGRAM", "Matlab_MEXEXTENSIONS_PROG", "EnvModules_COMMAND", "_CUDA_NVCC_EXECUTABLE",
        "CUDA_TOOLKIT_ROOT_DIR_NVCC", "KDECONFIG_EXECUTABLE", "KDE_UIC_EXECUTABLE", "SQUISH_CLIENT_EXECUTABLE", "CVS_EXECUTABLE", "Java_JAVADOC_EXECUTABLE"};
    return ok.count(n) > 0 || startsWith(n, "ProcessorCount_cmd_");
}

bool searchFolder(const std::string& n) {
    static const Words ok{"CMAKE_MODULE_PATH", "CMAKE_PREFIX_PATH", "CMAKE_FIND_ROOT_PATH", "CMAKE_FRAMEWORK_PATH", "CMAKE_APPBUNDLE_PATH", "CMAKE_SYSTEM_PREFIX_PATH",
        "CMAKE_SYSTEM_FRAMEWORK_PATH", "CMAKE_SYSTEM_APPBUNDLE_PATH", "PKG_CONFIG_PATH", "PKG_CONFIG_LIBDIR",
        "CPACK_MODULE_PATH", "CMAKE_SYSROOT", "CMAKE_SYSROOT_COMPILE", "CMAKE_SYSROOT_LINK", "CMAKE_OSX_SYSROOT",
        "CMAKE_PKG_CONFIG_PC_PATH", "CMAKE_PKG_CONFIG_PC_LIB_DIRS", "QT_ADDITIONAL_PACKAGES_PREFIX_PATH", "QT_ADDITIONAL_HOST_PACKAGES_PREFIX_PATH", "VCPKG_INSTALLED_DIR"};
    return ok.count(n) > 0;
}

std::string packageOf(const std::string& n) {
    if ((!endsWith(n, "_DIR") && !endsWith(n, "_ROOT")) || endsWith(n, "_SOURCE_DIR") || endsWith(n, "_BINARY_DIR") || startsWith(n, "CMAKE_")) return n == "JAVA_HOME" ? "Java" : "";
    // Python3_ROOT_DIR
    return n.substr(0, endsWith(n, "_ROOT_DIR") ? n.size() - 9 : n.rfind('_'));
}

bool ownToolset(const std::string& toolset) {
    const std::string l = lower(toolset);
    if (l.find("vctargetspath=") != std::string::npos) return true;
    // cuda=11.8 picks one that is installed, cuda=folder brings its own
    const size_t cuda = l.find("cuda=");
    return cuda != std::string::npos && (!cuda || l[cuda - 1] == ',') && l.substr(cuda, l.find(',', cuda) - cuda).find_first_of("/\\$") != std::string::npos;
}

// Options for pkg-config that bring in other .pc files, which hold options for the compiler
bool pkgConfigOptions(const std::string& v) { return v.find("--with-path") != std::string::npos; }
// An SDK package of NuGet for C# projects that is not from Microsoft
bool ownSdk(const std::string& v) { return !v.empty() && v != "\"\"" && !startsWith(lower(v), "microsoft."); }

// Processors of annotations and plug-ins of javac, which run while it compiles
bool javaPlugin(const std::string& v) { return v.find("-processor") != std::string::npos || v.find("-Xplugin") != std::string::npos || v.find("-J-") != std::string::npos || v.find('@') != std::string::npos; }

// Folders whose content is used in place of a download
bool sourceFolder(const std::string& n) { return n == "FETCHCONTENT_BASE_DIR" || n == "CPM_SOURCE_CACHE" || n == "HUNTER_ROOT" || n == "VCPKG_MANIFEST_DIR"; }

bool rawFlags(const std::string& n) {
    // the one for Java is a list of its own
    if (startsWith(n, "VCPKG_") && n.find("_FLAGS") != std::string::npos && n != "VCPKG_FEATURE_FLAGS") return true;
    return (startsWith(n, "CMAKE_") && !startsWith(n, "CMAKE_JAVA_") && (n.find("_FLAG") != std::string::npos || n.find("_COMPILE_OPTIONS_") != std::string::npos || n.find("_USING_LINKER_") != std::string::npos || endsWith(n, "_COMPILER_ARG1") || endsWith(n, "_STANDARD_LIBRARIES"))) || n == "COMPILE_FLAGS" || startsWith(n, "LINK_FLAGS") || startsWith(n, "STATIC_LIBRARY_FLAGS");
}

bool shellInFlags(const std::string& t) {
    if (t.find_first_of("`|&") != std::string::npos || t.find("$$(") != std::string::npos) return true;
    // $(shell), but not the $(Macro) of Visual Studio
    for (size_t p = 0; (p = t.find("$(", p)) != std::string::npos; ++p) {
        const size_t e = t.find_first_of(" )", p);
        if (e != std::string::npos && t[e] == ' ') return true;
    }
    for (size_t p = 0; (p = t.find(';', p)) != std::string::npos; ++p) {
        const size_t b = t.find_first_not_of("; \"'\\", p);
        if (b == std::string::npos) break;
        const std::string w = t.substr(b, t.find_first_of("; ", b) - b);
        // -Wall and /W4 are options that somebody put into a list
        if (std::isalnum(static_cast<unsigned char>(w[0])) || std::string_view("_.~{(![").find(w[0]) != std::string_view::npos || (w[0] == '/' && w.find('/', 1) != std::string::npos)) return true;
        // $X and $$X are for the shell, ${X} and $<...> for CMake
        if (w[0] == '$' && w.size() > 1 && (w[1] == '$' || w[1] == '_' || (std::isalpha(static_cast<unsigned char>(w[1])) && !startsWith(w, "$ENV{") && !startsWith(w, "$CACHE{")))) return true;
        // ${X}/evil
        if (const size_t close = w.find('}'); w[0] == '$' && w.find('{') < 7 && close != std::string::npos && close + 1 < w.size() && (std::isalnum(static_cast<unsigned char>(w[close + 1])) || std::string_view("/._").find(w[close + 1]) != std::string_view::npos)) return true;
    }
    return false;
}

// An option for the linker that names a plugin, with -Wl, or LINKER: in front
static bool linkerPlugin(const std::string& w, bool flags) {
    if (!flags && !startsWith(w, "-Wl,") && !startsWith(w, "LINKER:")) return false;
    static const Words starts{"plugin", "lto_library", "load-pass-plugin", "thinlto-distributor", "thinlto-remote-compiler", "error-handling-script"}, writes{"Map", "map", "dependency-file", "reproduce", "out-implib", "output-def", "MAP", "PDB", "IMPLIB", "MANIFESTFILE"};
    for (size_t from = w.find(':') == 6 ? 7 : 0; from < w.size();) {
        const size_t e = std::min(w.find(',', from), w.size());
        const std::string one = w.substr(from, e - from);
        // -plugin x, --plugin=x, and /thinlto-distributor:x for the linker of LLVM that works like the one of Visual Studio
        const size_t dash = std::min(one.find_first_not_of(one[0] == '/' ? "/" : "-"), one.size()), end = std::min(one.find_first_of("=:", dash), one.size());
        std::string name = one.substr(dash, end - dash);
        // ld takes --audi for --audit
        if (dash == 2 && name.size() > 3) for (auto* full : {"plugin", "error-handling-script", "dynamic-linker", "audit", "depaudit", "dependency-file", "out-implib", "output-def"}) if (startsWith(full, name)) name = full;
        if (dash && end < one.size() ? starts.count(name) > 0 || (writes.count(name) && runsThere(one.substr(end + 1))) : dash && (name == "plugin" || name == "lto_library" || (e < w.size() && starts.count(name)))) return true;
        const std::string value = end < one.size() ? one.substr(end + 1) : e < w.size() ? w.substr(e + 1, w.find(',', e + 1) - e - 1) : "";
        if (dash && end == one.size() && writes.count(name) && runsThere(value)) return true;
        // what the system starts in front of a program that is linked like this, and what it loads into it. The build may start that program.
        if (dash && (name == "dynamic-linker" || name == "audit" || name == "depaudit" || ((startsWith(w, "-Wl,") || startsWith(w, "LINKER:")) && (name == "I" || name == "P"))) && !value.empty() && !startsWith(value, "/lib") && !startsWith(value, "/system/") && ownProgram(value)) return true;
        if (dash == 1 && startsWith(w, "-Wl,") && name.size() > 2 && (name[0] == 'I' || name[0] == 'P') && name.find('/') != std::string::npos && ownProgram(one.substr(2))) return true;
        if (one[0] == '@' && one.size() > 1 && !startsWith(one, "@rpath") && !startsWith(one, "@loader_path") && !startsWith(one, "@executable_path") && std::count(one.begin(), one.end(), '@') == 1) return true;
        from = e + 1;
    }
    return false;
}

// -B, -specs and the like: where the compiler takes its own parts and options from
static bool compilerParts(const std::string& w) {
    static const Words shipped{"nosys.specs", "nano.specs", "rdimon.specs", "rdpmon.specs", "picolibc.specs", "picolibcpp.specs"};
    // other parts of the compiler of Visual Studio: /B1c1xx.dll, /B2c2.dll and /Bxc1xx.exe
    if (w.size() > 3 && w[0] == '/' && w[1] == 'B' && (w[2] == '1' || w[2] == '2' || w[2] == 'x')) return true;
    if (w[0] == '@') return w.size() > 1 && !startsWith(w, "@rpath") && !startsWith(w, "@loader_path") && !startsWith(w, "@executable_path") && std::count(w.begin(), w.end(), '@') == 1;
    if (startsWith(w, "-B")) return !startsWith(w, "-Bstatic") && !startsWith(w, "-Bdynamic") && !startsWith(w, "-Bsymbolic") && !startsWith(w, "-Bgroup") && w != "-Brepro";
    // where the compiler of Intel finds another tool
    if (startsWith(w, "-Qlocation,") || startsWith(w, "/Qlocation,")) return true;
    for (auto* p : {"-specs=", "--specs="}) if (startsWith(w, p)) return !shipped.count(w.substr(w.find('=') + 1));
    for (auto* p : {"--prefix=", "--gcc-toolchain=", "--gcc-install-dir=", "--config=", "--config-user-dir=", "--config-system-dir=", "--dyld-prefix="}) if (startsWith(w, p)) return true;
    return false;
}

// Options of clang and nvcc for a program or a folder with programs, as "-ccbin x" or "-ccbin=x". What comes with the system does not count,
// and neither does the compiler that CMake has found.
static bool compilerProgram(const std::string& w, const std::string& next, bool& two) {
    static constexpr std::string_view programs[] = {"-ccbin", "--compiler-bindir", "-optf", "--options-file", "-ccc-install-dir", "-resource-dir", "--ptxas-path", "--cuda-path", "--rocm-path", "--hip-path", "--nvptx-arch-tool", "--amdgpu-arch-tool", "--offload-arch-tool", "-fthinlto-distributor", "-fthinlto-remote-compiler", "--hipspv-pass-plugin"};
    for (auto o : programs) {
        two = w == o;
        if (!two && (!startsWith(w, o) || w[o.size()] != '=')) continue;
        const std::string v = two ? next : w.substr(o.size() + 1);
        return !v.empty() && (o == "-optf" || o == "--options-file" || ownProgram(v)) && v.find("COMPILER}") == std::string::npos;
    }
    // a finished program among the hooks of git, or a list of files behind "evil;:" in the settings of a shell
    std::string to;
    static constexpr std::string_view writes[] = {"-o", "--output", "-MF", "-MJ", "-aux-info", "-dumpdir", "--serialize-diagnostics", "/OUT:", "/Fe", "/Fo", "/Fd", "/Fa", "/Fm", "/FR"};
    for (auto o : writes) {
        two = w == o;
        if (two || startsWith(w, o)) to = two ? next : w.substr(o.size() + (w[o.size()] == '=' || w[o.size()] == ':' ? 1 : 0));
        if (!to.empty()) break;
    }
    return !to.empty() && runsThere(to);
}

std::vector<std::string> loadingOptions(const std::string& text, bool flags) {
    std::vector<std::string> out;
    // most texts have none of these. For flags no such list is kept, twice an option was missing in it.
    if (!flags && text.find("-f") == std::string::npos && text.find("-wrapper") == std::string::npos && text.find("-load") == std::string::npos && text.find("plugin") == std::string::npos && text.find("-ld-path") == std::string::npos && text.find("-lto") == std::string::npos
        && text.find("-Wl,") == std::string::npos && text.find("LINKER:") == std::string::npos && text.find("-Xlinker") == std::string::npos && text.find("--for-linker") == std::string::npos) return out;
    std::string line = text;
    if (flags) std::replace(line.begin(), line.end(), ';', ' ');
    for (size_t at; (at = line.find("SHELL:")) != std::string::npos;) line.erase(at, 6);
    const auto all = words(line);
    for (size_t i = 0; i < all.size(); ++i) {
        std::string w = all[i];
        // -Xlinker a -Xlinker b and --for-linker=a --for-linker=b are -Wl,a,b
        auto handsOn = [](const std::string& x) { return x == "-Xlinker" || x == "--for-linker" || startsWith(x, "--for-linker="); };
        if (handsOn(w)) {
            std::string one = "-Wl", shown;
            for (; i < all.size() && handsOn(all[i]); ++i) {
                shown += (shown.empty() ? "" : " ") + all[i];
                const size_t eq = all[i].find('=');
                if (eq != std::string::npos) one += "," + all[i].substr(eq + 1);
                else if (i + 1 < all.size()) { one += "," + all[++i]; shown += " " + all[i]; }
            }
            --i;
            if (linkerPlugin(one, flags)) out.push_back(shown);
            continue;
        }
        // $<$<CONFIG:Debug>:-Bfolder>
        if (flags && startsWith(w, "$<")) for (auto* p : {":-", ":@"}) if (const size_t at = w.rfind(p); at != std::string::npos) {
            w = w.substr(at + 1, w.find('>', at) - at - 1);
            break;
        }
        // a word such as Release, or the name of a library
        if (w.empty() || (std::isalnum(static_cast<unsigned char>(w[0])) && w.find_first_of(",=:") == std::string::npos)) continue;
        if ((linkerPlugin(w, flags)) || (flags && w == "-B")) { out.push_back(all[i] + ((w.back() == 'n' || w == "-B" || w == "-lto_library") && i + 1 < all.size() ? " " + all[i + 1] : "")); continue; }
        if (flags && compilerParts(w)) { out.push_back(all[i]); continue; }
        if (bool two = false; flags && compilerProgram(w, i + 1 < all.size() ? all[i + 1] : "", two)) { out.push_back(w + (two ? " " + all[i + 1] : "")); continue; }
        // "--config Release" belongs to cmake --build
        if (flags && (w == "--config" || w == "-specs" || w == "--specs") && i + 1 < all.size() && all[i + 1].find_first_of("./") != std::string::npos) { out.push_back(w + " " + all[i + 1]); continue; }
        if (endsWith(w, "analyze:plugin") || w == "-wrapper" || (flags && w == "-lto-library") || (w == "-load" && i && all[i - 1] == "-Xclang")) {
            std::string o = w;
            for (size_t k = i + 1; k < all.size() && k < i + 3; ++k) { o += " " + all[k]; if (all[k] != "-Xclang") break; }
            out.push_back(o);
            continue;
        }
        for (auto* p : {"-fplugin=", "-iplugindir=", "-fpass-plugin=", "-fmodule-mapper=", "-fuse-ld=", "--ld-path=", "analyze:plugin"})
            if (w.find(p) != std::string::npos) { out.push_back(all[i]); break; }
    }
    return out;
}

// file(${how} a DESTINATION b) and set(${name} x): CMake fills in the variables before it looks at a word, so it is read once more like that
static void again(Extracted& out, const std::vector<Statement>& calls, bool port, const Vars* with) {
    readAgain(out, "${", "}", [&](KnownValues& known, Extracted& more) {
        std::vector<Statement> all = calls;
        std::vector<bool> changed(all.size());
        static const Words not_{"if", "elseif", "while", "function", "macro", "foreach", "endif", "endfunction", "endmacro", "endforeach", "endwhile", "else"};
        bool any = false;
        for (size_t i = 0; i < all.size(); ++i) if (!not_.count(all[i].name)) {
            std::vector<Arg> args;
            for (auto& a : all[i].a) {
                if (a.bracket || a.t.find("${") == std::string::npos) { args.push_back(a); continue; }
                Arg b = a;
                const bool whole = !a.quoted && wholeVar(a);
                if (!known.fill(b.t, whole)) { args.push_back(a); continue; }
                changed[i] = any = true;
                if (!whole) { args.push_back(b); continue; }
                for (auto& w : words(b.t)) { args.push_back(b); args.back().t = w; }
            }
            if (changed[i]) all[i].a = std::move(args);
        }
        // a script can be written in two pieces
        for (size_t i = 0; any && i < all.size(); ++i) changed[i] = changed[i] || all[i].name == "file";
        if (any) Script(more, port, &changed).read(all);
        return any;
    }, with);
}

std::vector<Command> readOpen(const Open& o, const std::map<std::string, std::string>& values, bool port) {
    Statement c{o.name, {}, o.line};
    for (auto& x : o.args) {
        Arg b{x.text, o.line, x.quoted, x.bracket};
        if (x.bracket) { c.a.push_back(std::move(b)); continue; }
        const bool whole = !x.quoted && wholeVar(b);
        bool any = false;
        for (auto& [n, v] : values) for (size_t p = 0; (p = b.t.find("${" + n + "}", p)) != std::string::npos; p += v.size()) { b.t.replace(p, n.size() + 3, v); any = true; }
        if (!whole || !any) { c.a.push_back(std::move(b)); continue; }
        for (auto& w : words(b.t)) { c.a.push_back(b); c.a.back().t = w; }
    }
    Extracted out;
    Script(out, port).read({c});
    for (auto& k : out.commands) {
        k.again = true;
        for (auto& [n, v] : values) k.notes.push_back("${" + n + "} is " + v + " here, from a call or another file");
        k.line = o.line;
        k.function = o.function;
        k.condition = o.condition;
    }
    return std::move(out.commands);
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
    const bool port = forPorts(path);
    Script(out, port).read(lex.calls);
    again(out, lex.calls, port, nullptr);
    std::set<std::string> own;
    for (auto& f : out.functions) own.insert(f.params.begin(), f.params.end());
    for (auto& c : lex.calls) for (auto& a : c.a) if (!a.bracket && a.t.find("${") != std::string::npos)
        for (auto& n : out.vars.names(a.t)) if (!out.vars.find(n) && !own.count(n) && n.find_first_of("/{") == std::string::npos && !startsWith(n, "ARG")) out.asks.insert(n);
    if (!out.asks.empty()) out.raw = std::make_shared<const std::string>(text);
    return out;
}

void cmakeAgain(Extracted& out, const std::string& path, const Vars& known) {
    Lexer lex{*out.raw};
    if (lex.run()) again(out, lex.calls, forPorts(path), &known);
}

// A keyword of a command or the name of a setting. Values such as ON are everywhere and are neither.
bool wordOfCmake(const std::string& value) {
    static const Words no{"ON", "OFF", "TRUE", "FALSE", "YES", "NO", "NOTFOUND", "CXX", "ASM", "CUDA", "HIP", "OBJC", "OBJCXX", "RC", "NONE", "UNKNOWN"};
    if (startsWith(value, "ENV{") || startsWith(value, "CACHE{")) return true;
    for (auto* head : {"CMAKE_", "CPACK_", "FETCHCONTENT_", "ExternalData_", "VCPKG_", "VS_"}) if (startsWith(value, head) && value.size() < 80) return true;
    if (value.size() < 2 || value.size() > 80 || no.count(value) || !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; })) return false;
    // Python3_EXECUTABLE has a name of its own in front
    const size_t last = value.rfind('_');
    const std::string_view tail = std::string_view(value).substr(last == std::string::npos ? 0 : last + 1);
    return tail.size() > 1 && std::isupper(static_cast<unsigned char>(tail[0])) && std::none_of(tail.begin(), tail.end(), [](unsigned char c) { return std::islower(c); });
}
