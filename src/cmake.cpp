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
        spell();
        for (auto& [to, w] : written) if (w.pieces > 1 || w.code.text.find("${") != std::string::npos) out.commands.push_back(std::move(w.code));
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
        auto text = [&](size_t i) { return i < a.size() ? shown(a[i]) : std::string(); };
        // set() in a function stays there, in a macro it does not
        const Scope here = depth || (function >= 0 && !out.functions[static_cast<size_t>(function)].macro) ? Scope::local : Scope::file;
        auto has = [&](const char* w) { return std::any_of(a.begin(), a.end(), [&](const Arg& x) { return x.t == w; }); };
        if (filled(c, here)) return;
        // the help text of a cache entry is not part of its value
        if (c.name == "set" && a.size() > 1 && startsWith(a[0].t, "ENV{")) out.vars.add(a[0].t, text(1), a[0].line + shift, Scope::cache);
        else if (c.name == "set" && a.size() > 1) out.vars.add(a[0].t, until(1, {"CACHE", "PARENT_SCOPE"}), a[0].line + shift, has("CACHE") ? Scope::cache : has("PARENT_SCOPE") ? Scope::file : here);
        else if (c.name == "option") out.vars.add(a[0].t, a.size() > 2 ? a[2].t : "OFF", c.line + shift, Scope::cache);
        else if (c.name == "find_program") out.vars.add(a[0].t, "find_program " + until(1, {"DOC", "REQUIRED"}), c.line + shift, Scope::cache);
        else if (c.name == "string" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND" || a[0].t == "CONCAT")) {
            // nothing goes between the pieces
            std::string all;
            for (size_t i = 2; i < a.size(); ++i) all += a[i].t;
            out.vars.add(a[1].t, all, c.line + shift, here, a[0].t == "APPEND");
        } else if (c.name == "list" && a.size() > 2 && (a[0].t == "APPEND" || a[0].t == "PREPEND"))
            out.vars.add(a[1].t, join(a, 2, a.size()), c.line + shift, here, a[0].t == "APPEND");
        else if ((c.name == "list" && a[0].t == "INSERT" && a.size() > 3)) out.vars.add(a[1].t, join(a, 3, a.size()), c.line + shift, here, true);
        else if (c.name == "string" && a[0].t == "REPLACE" && a.size() > 4) out.vars.add(a[3].t, join(a, 4, a.size()) + " with " + shown(a[1]) + " -> " + shown(a[2]), c.line + shift, here);
        else if (c.name == "string" && a[0].t == "REGEX" && a[1].t == "REPLACE" && a.size() > 5) out.vars.add(a[4].t, join(a, 5, a.size()) + " with " + shown(a[2]) + " -> " + shown(a[3]), c.line + shift, here);
        else if (c.name == "string" && a[0].t == "JOIN" && a.size() > 3) out.vars.add(a[2].t, join(a, 3, a.size()), c.line + shift, here);
        else if (c.name == "project") {
            for (size_t i = 1; i + 1 < a.size(); ++i)
                if (a[i].t == "VERSION") for (auto& n : {std::string("PROJECT_VERSION"), a[0].t + "_VERSION"}) out.vars.add(n, a[i + 1].t, a[i].line + shift);
        } else if (c.name == "foreach" && a.size() > 1) {
            bool lists = false;
            for (size_t i = 1; i < a.size(); ++i) {
                if (a[i].t == "IN" || a[i].t == "RANGE") continue;
                if (a[i].t == "LISTS" || a[i].t == "ITEMS") { lists = a[i].t == "LISTS"; continue; }
                out.vars.add(a[0].t, lists ? "${" + a[i].t + "}" : shown(a[i]), a[i].line + shift, Scope::local);
            }
        }
    }

    // The other commands that put something into a variable. What they do to it is kept as text behind the value.
    bool filled(const Statement& c, Scope here) {
        auto& a = c.a;
        auto put = [&](const std::string& name, const std::string& value) { out.vars.add(name, value, c.line + shift, here); return true; };
        const std::string& what = a[0].t;
        const size_t n = a.size();
        if (c.name == "string") {
            if ((what == "TOLOWER" || what == "TOUPPER" || what == "STRIP" || what == "GENEX_STRIP" || what == "CONFIGURE" || what == "MAKE_C_IDENTIFIER") && n > 2) return put(a[2].t, shown(a[1]));
            if (what == "REPEAT" && n > 3) return put(a[3].t, shown(a[1]) + " with " + what + " " + a[2].t);
            if (what == "SUBSTRING" && n > 4) return put(a[4].t, shown(a[1]) + " with " + what + " " + join(a, 2, 4));
            if (what == "REGEX" && n > 4 && startsWith(a[1].t, "MATCH")) return put(a[3].t, join(a, 4, n) + " with " + a[1].t + " " + shown(a[2]));
            if (what == "JSON" && n > 3) {
                const size_t at = a[2].t == "ERROR_VARIABLE" ? 4 : 2;
                return at < n && a[at].t == "GET" && put(a[1].t, join(a, at + 1, n));
            }
            if (what == "ASCII" && n > 2) {
                std::string all;
                for (size_t i = 1; i + 1 < n; ++i) {
                    if (a[i].t.empty() || a[i].t.size() > 3 || a[i].t.find_first_not_of("0123456789") != std::string::npos) return put(a[n - 1].t, join(a, 0, n - 1));
                    all += static_cast<char>(std::stoi(a[i].t));
                }
                return put(a[n - 1].t, all);
            }
        } else if (c.name == "list" && n > 2) {
            const std::string from = "${" + a[1].t + "}";
            if (what == "GET") return put(a[n - 1].t, from + " with GET " + join(a, 2, n - 1));
            if (what == "SUBLIST" && n > 4) return put(a[4].t, from + " with SUBLIST " + join(a, 2, 4));
            if (what == "JOIN" && n > 3) return put(a[3].t, from);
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
            if (what == "SET") return put(a[1].t, join(a, a[2].t == "NORMALIZE" ? 3 : 2, n));
            if (startsWith(what, "APPEND")) {
                std::string all = "${" + a[1].t + "}";
                for (size_t i = 2; i < e; ++i) all += (what == "APPEND" ? "/" : "") + a[i].t;
                return put(e + 1 < n ? a[e + 1].t : a[1].t, all);
            }
        } else if (c.name == "file" && n > 2) {
            if (what == "TO_CMAKE_PATH" || what == "TO_NATIVE_PATH" || what == "REAL_PATH") return put(a[2].t, shown(a[1]));
            if (what == "READ" || what == "STRINGS") return put(a[2].t, shown(a[1]) + " with " + what);
        } else if (c.name == "set_property" && what == "GLOBAL") {
            size_t i = 1;
            while (i < n && a[i].t != "PROPERTY") ++i;
            if (i + 1 < n) out.vars.add("GLOBAL/" + a[i + 1].t, join(a, i + 2, n), c.line + shift, Scope::cache, i > 1);
            return true;
        } else if (c.name == "get_property" && n == 4 && a[1].t == "GLOBAL" && a[2].t == "PROPERTY") return put(what, "${GLOBAL/" + a[3].t + "}");
        else if (c.name == "get_cmake_property" && n == 2) return put(what, "${GLOBAL/" + a[1].t + "}");
        return false;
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
        for (auto& [name, values] : more) for (auto& v : values) out.vars.add(name, v.text, v.line, v.scope, v.more);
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
            if (n.empty()) continue;
            const std::string value = n.substr(std::min(n.find_first_of("= "), n.size() - 1) + 1);
            n = n.substr(0, n.find_first_of(":= "));
            const auto load = loadingOptions(a[i].t, rawFlags(n));
            // superbuilds hand the build folder to every project, so only other folders count
            if (searchFolder(n)) { search(kind + " setting " + n, n, a[i].t, value, a[i].line, "", false); continue; }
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
        const auto conditions = ifs;
        const std::string passed[2] = {left[0], left[1]};
        const int outer = function;
        for (auto& c : lex.calls) {
            define(c);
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
    void path(const std::string& kind, const std::string& to, int line) {
        if (Command* c = add(kind, to, line)) { c->need = Command::Need::outside; c->decides = c->text; }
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
        if (env ? environmentSetting(bare) : buildSetting(n)) { setting(n, a, from); return; }
        size_t e = from;
        std::string raw;
        for (; e < a.size() && a[e].t != "CACHE" && a[e].t != "PARENT_SCOPE"; ++e) raw += (raw.empty() ? "" : ";") + a[e].t;
        const std::string v = join(a, from, e);
        if (searchFolder(bare)) search("search folder " + n, bare, v, v, a[from].line);
        else if ((endsWith(bare, "_DIR") || endsWith(bare, "_ROOT")) && !endsWith(bare, "_SOURCE_DIR") && !endsWith(bare, "_BINARY_DIR") && !startsWith(bare, "CMAKE_"))
            search("search folder " + n, bare, v, v, a[from].line, bare.substr(0, bare.rfind('_')));
        else if (n == "CMAKE_GENERATOR_TOOLSET" && ownToolset(v)) setting(n, a, from);
        else if (n == "CMAKE_VS_GLOBALS") { for (size_t i = from; i < e; ++i) if (toolProperty(lower(a[i].t.substr(0, a[i].t.find('='))))) setting(n, a, i); }
        else if (rawFlags(n)) shell(n, raw, v, a[from].line);
    }
    void shell(const std::string& name, const std::string& raw, const std::string& text, int line) {
        if (!shellInFlags(raw)) return;
        if (Command* c = add("shell command in " + name, text, line)) c->decides = c->text;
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
            "set", "list", "string", "set_property", "set_target_properties", "set_source_files_properties", "add_definitions", "try_compile"};
        if (!with.count(c.name)) return;
        bool flags = c.name != "set" && c.name != "list" && c.name != "string" && !startsWith(c.name, "set_");
        for (size_t i = 0; i < (startsWith(c.name, "set_") ? c.a.size() : 2) && i < c.a.size(); ++i) flags = flags || c.a[i].t.find("FLAGS") != std::string::npos || c.a[i].t.find("OPTIONS") != std::string::npos;
        // an option and what belongs to it can be two arguments
        std::string all;
        for (auto& x : c.a) all += x.t + " ";
        for (auto& o : loadingOptions(all, flags)) {
            const std::string first = o.substr(0, o.find(' '));
            const auto at = std::find_if(c.a.begin(), c.a.end(), [&](const Arg& x) { return x.t.find(first) != std::string::npos; });
            if (Command* k = add("compiler option", o, at == c.a.end() ? c.line : at->line)) k->decides = k->text;
        }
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
        else if (n == "try_run" || n == "check_source_runs" || (startsWith(n, "check_") && endsWith(n, "_source_runs"))) add(n, join(a, 0, a.size()), c.line);
        else if (n == "try_compile") handed(a, 0, a.size(), n);
        else if (n == "find_package" && !a.empty()) {
            out.sought.insert(lower(a[0].t));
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
        else if (n == "find_program" && a.size() > 1 && buildSetting(a[0].t)) setting(a[0].t, a, 1);
        else if (n == "file" && a.size() > 1 && a[0].t == "DOWNLOAD") fileDownload(a);
        else if (n == "file" && a.size() > 2 && (a[0].t == "WRITE" || a[0].t == "APPEND" || a[0].t == "GENERATE" || a[0].t == "CONFIGURE")) {
            // a script written here to be run later
            size_t from = 2;
            if (a[0].t == "GENERATE" || a[0].t == "CONFIGURE") while (from < a.size() && a[from - 1].t != "CONTENT") ++from;
            if (from >= a.size()) return;
            Arg code{"", a[from].line, true, true};
            for (size_t i = from; i < a.size(); ++i) code.t += unescape(a[i]);
            if (startsCode(code.t)) { inner("file(" + a[0].t + ")", code); return; }
            // the rest of it can be in a variable or in the next file(APPEND)
            size_t to = 1;
            if (a[0].t == "GENERATE" || a[0].t == "CONFIGURE") while (to < a.size() && a[to - 1].t != "OUTPUT") ++to;
            if (to >= a.size() || fileType(a[to].t) != FileType::cmake || tidy(code.t).empty()) return;
            const size_t had = out.commands.size();
            if (!add("file(" + a[0].t + ")", code.t, a[from].line)) return;
            Written& w = written[a[to].t];
            if (w.pieces++) w.code.text += out.commands.back().text;
            else { w.code = std::move(out.commands.back()); w.code.need = Command::Need::script; }
            out.commands.resize(had);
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
        } else if (n == "set" || n == "list" || n == "string") assigned(c);
        else if (n == "variable_watch" && a.size() > 1) add(n, a[1].t, a[1].line);
        else if (n == "set_property" || n == "set_target_properties") {
            size_t i = 0;
            while (i < a.size() && a[i].t != "PROPERTY" && a[i].t != "PROPERTIES") ++i;
            const bool pairs = i < a.size() && a[i].t == "PROPERTIES";
            const size_t targets = i;
            for (++i; i + 1 < a.size(); i += 2) {
                if (a[i].t == "EXCLUDE_FROM_ALL") for (size_t k = 0; k < targets; ++k) use("target " + a[k].t, "EXCLUDE_FROM_ALL " + a[i + 1].t, a[i].line);
                const std::vector<Arg> v = pairs ? std::vector<Arg>{a[i + 1]} : std::vector<Arg>(a.begin() + static_cast<long>(i) + 1, a.end());
                if (toolName(a[i].t) || a[i].t == "VS_PROJECT_IMPORT" || a[i].t == "VS_USER_PROPS") setting(a[i].t, v, 0);
                else if (rawFlags(a[i].t)) shell(a[i].t, join(v, 0, v.size()), join(v, 0, v.size()), v[0].line);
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
            Function f{lower(c.a[0].t), {}, {}, c.line + shift, INT_MAX, n == "macro"};
            for (size_t i = 1; i < c.a.size(); ++i) f.params.push_back(c.a[i].t);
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
    for (auto* e : {"_COMPILER_LAUNCHER", "_LINKER_LAUNCHER", "_CLANG_TIDY", "_CPPCHECK", "_CPPLINT", "_INCLUDE_WHAT_YOU_USE", "_ICSTAT", "_PVS_STUDIO"})
        if (endsWith(n, e)) return true;
    const std::string own = startsWith(n, "CMAKE_") ? n.substr(6) : n;
    if (own == "AUTOMOC_EXECUTABLE" || own == "AUTOUIC_EXECUTABLE" || own == "AUTORCC_EXECUTABLE") return true;
    if (startsWith(own, "VS_GLOBAL_") && toolProperty(lower(own.substr(10)))) return true;
    if (startsWith(own, "XCODE_ATTRIBUTE_")) {
        static const Words tools{"CC", "CPLUSPLUS", "LD", "LDPLUSPLUS", "LIBTOOL", "SWIFT_EXEC", "C_COMPILER_LAUNCHER"};
        // the name may end in [variant=Debug]
        return tools.count(own.substr(16, own.find('[') == std::string::npos ? std::string::npos : own.find('[') - 16)) > 0;
    }
    if (!startsWith(n, "CMAKE_")) return false;
    // the command lines CMake fills in for every source file or library
    for (auto* e : {"_COMPILE_OBJECT", "_LINK_EXECUTABLE", "_CREATE_SHARED_LIBRARY", "_CREATE_SHARED_MODULE", "_CREATE_STATIC_LIBRARY", "_ARCHIVE_CREATE", "_ARCHIVE_APPEND", "_ARCHIVE_FINISH"})
        if (endsWith(n, e)) return true;
    return n.size() > 15 && endsWith(n, "_COMPILER");
}

bool buildSetting(const std::string& n) {
    static const Words ok{"CMAKE_TOOLCHAIN_FILE", "VCPKG_CHAINLOAD_TOOLCHAIN_FILE", "CMAKE_MAKE_PROGRAM", "CMAKE_LINKER", "CMAKE_AR", "CMAKE_RANLIB",
        "CMAKE_NM", "CMAKE_STRIP", "CMAKE_MT", "CMAKE_DLLTOOL", "CMAKE_OBJCOPY", "CMAKE_OBJDUMP", "CMAKE_INSTALL_NAME_TOOL", "CMAKE_LINK_WHAT_YOU_USE_CHECK",
        "CMAKE_PROGRAM_PATH", "CMAKE_SYSTEM_PROGRAM_PATH", "CMAKE_VS_SDK_EXECUTABLE_DIRECTORIES", "GIT_EXECUTABLE", "CMAKE_PROJECT_TOP_LEVEL_INCLUDES", "CMAKE_PROJECT_INCLUDE", "CMAKE_PROJECT_INCLUDE_BEFORE",
        "CPACK_PRE_BUILD_SCRIPTS", "CPACK_POST_BUILD_SCRIPTS", "CPACK_INSTALL_SCRIPT", "CPACK_INSTALL_SCRIPTS", "CPACK_PROJECT_CONFIG_FILE"};
    return ok.count(n) || startsWith(n, "FETCHCONTENT_SOURCE_DIR_") || startsWith(n, "CMAKE_USER_MAKE_RULES_OVERRIDE") || (startsWith(n, "CMAKE_") && toolName(n)) ||
        (startsWith(n, "CMAKE_PROJECT_") && (endsWith(n, "_INCLUDE") || endsWith(n, "_INCLUDE_BEFORE")));
}

bool environmentSetting(const std::string& n) {
    static const Words ok{"CC", "CXX", "OBJC", "OBJCXX", "FC", "RC", "ASM", "ASM_NASM", "CUDACXX", "HIPCXX", "ISPC", "CSC", "SWIFTC", "PATH", "LD_PRELOAD", "DYLD_INSERT_LIBRARIES",
        // what a compiler, a shell, an interpreter or git loads or starts on its own
        "LD_LIBRARY_PATH", "LD_AUDIT", "DYLD_LIBRARY_PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH", "CCACHE_COMPILER", "CCACHE_PREFIX", "RUSTC", "RUSTC_WRAPPER",
        "BASH_ENV", "PYTHONPATH", "PYTHONHOME", "PERL5OPT", "PERL5LIB", "RUBYOPT", "RUBYLIB", "NODE_OPTIONS", "NODE_PATH", "JAVA_TOOL_OPTIONS", "DOTNET_STARTUP_HOOKS",
        "GIT_SSH", "GIT_SSH_COMMAND", "GIT_EXEC_PATH", "GIT_CONFIG_GLOBAL"};
    return ok.count(n) || buildSetting(n);
}

bool searchFolder(const std::string& n) {
    static const Words ok{"CMAKE_MODULE_PATH", "CMAKE_PREFIX_PATH", "CMAKE_FIND_ROOT_PATH", "CMAKE_FRAMEWORK_PATH", "CMAKE_APPBUNDLE_PATH", "CMAKE_SYSTEM_PREFIX_PATH",
        "CMAKE_SYSTEM_FRAMEWORK_PATH", "CMAKE_SYSTEM_APPBUNDLE_PATH"};
    return ok.count(n) > 0;
}

bool ownToolset(const std::string& toolset) { return lower(toolset).find("vctargetspath=") != std::string::npos; }

bool rawFlags(const std::string& n) {
    // the one for Java is a list of its own
    return (startsWith(n, "CMAKE_") && !startsWith(n, "CMAKE_JAVA_") && n.find("_FLAGS") != std::string::npos) || n == "COMPILE_FLAGS" || startsWith(n, "LINK_FLAGS") || startsWith(n, "STATIC_LIBRARY_FLAGS");
}

bool shellInFlags(const std::string& t) {
    if (t.find('`') != std::string::npos || t.find("&&") != std::string::npos || t.find("||") != std::string::npos) return true;
    // $(shell), but not the $(Macro) of Visual Studio
    for (size_t p = 0; (p = t.find("$(", p)) != std::string::npos; ++p) {
        const size_t e = t.find_first_of(" )", p);
        if (e != std::string::npos && t[e] == ' ') return true;
    }
    for (size_t p = 0; (p = t.find(';', p)) != std::string::npos; ++p) {
        const size_t b = t.find_first_not_of("; ", p);
        if (b == std::string::npos) break;
        const std::string w = t.substr(b, t.find_first_of("; ", b) - b);
        // -Wall and /W4 are options that somebody put into a list
        if (std::isalnum(static_cast<unsigned char>(w[0])) || w[0] == '.' || (w[0] == '/' && w.find('/', 1) != std::string::npos)) return true;
    }
    return false;
}

// An option for the linker that names a plugin, with -Wl, or LINKER: in front
static bool linkerPlugin(const std::string& w, bool flags) {
    if (!flags && !startsWith(w, "-Wl,") && !startsWith(w, "LINKER:")) return false;
    for (size_t from = w.find(':') == 6 ? 7 : 0; from < w.size();) {
        const size_t e = std::min(w.find(',', from), w.size());
        const std::string one = w.substr(from, e - from);
        if (one == "-plugin" || one == "--plugin" || startsWith(one, "-plugin=") || startsWith(one, "--plugin=") || startsWith(one, "--load-pass-plugin=")) return true;
        from = e + 1;
    }
    return false;
}

// -B, -specs and the like: where the compiler takes its own parts and options from
static bool compilerParts(const std::string& w) {
    static const Words shipped{"nosys.specs", "nano.specs", "rdimon.specs", "rdpmon.specs", "picolibc.specs", "picolibcpp.specs"};
    if (w[0] == '@') return w.size() > 1 && !startsWith(w, "@rpath") && !startsWith(w, "@loader_path") && !startsWith(w, "@executable_path") && std::count(w.begin(), w.end(), '@') == 1;
    if (startsWith(w, "-B")) return !startsWith(w, "-Bstatic") && !startsWith(w, "-Bdynamic") && !startsWith(w, "-Bsymbolic") && !startsWith(w, "-Bgroup");
    for (auto* p : {"-specs=", "--specs="}) if (startsWith(w, p)) return !shipped.count(w.substr(w.find('=') + 1));
    for (auto* p : {"--prefix=", "--gcc-toolchain=", "--gcc-install-dir=", "--config="}) if (startsWith(w, p)) return true;
    return false;
}

std::vector<std::string> loadingOptions(const std::string& text, bool flags) {
    std::vector<std::string> out;
    const bool any = text.find("-f") != std::string::npos || text.find("-load") != std::string::npos || text.find("plugin") != std::string::npos || text.find("-ld-path") != std::string::npos;
    if (!any && !(flags && (text.find_first_of("@B") != std::string::npos || text.find("specs") != std::string::npos || text.find("--") != std::string::npos))) return out;
    std::string line = text;
    if (flags) std::replace(line.begin(), line.end(), ';', ' ');
    for (size_t at; (at = line.find("SHELL:")) != std::string::npos;) line.erase(at, 6);
    const auto all = words(line);
    for (size_t i = 0; i < all.size(); ++i) {
        std::string w = all[i];
        // $<$<CONFIG:Debug>:-Bfolder>
        if (flags && startsWith(w, "$<")) for (auto* p : {":-", ":@"}) if (const size_t at = w.rfind(p); at != std::string::npos) {
            w = w.substr(at + 1, w.find('>', at) - at - 1);
            break;
        }
        if (w.empty()) continue;
        if (linkerPlugin(w, flags) || (flags && w == "-B")) { out.push_back(all[i] + ((w.back() == 'n' || w == "-B") && i + 1 < all.size() ? " " + all[i + 1] : "")); continue; }
        if (flags && compilerParts(w)) { out.push_back(all[i]); continue; }
        if (endsWith(w, "analyze:plugin") || w == "-wrapper" || (w == "-load" && i && all[i - 1] == "-Xclang")) {
            std::string o = w;
            for (size_t k = i + 1; k < all.size() && k < i + 3; ++k) { o += " " + all[k]; if (all[k] != "-Xclang") break; }
            out.push_back(o);
            continue;
        }
        for (auto* p : {"-fplugin=", "-fpass-plugin=", "-fmodule-mapper=", "-fuse-ld=", "--ld-path=", "analyze:plugin"})
            if (w.find(p) != std::string::npos) { out.push_back(all[i]); break; }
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
