// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "command.hpp"
#include "text.hpp"
#include "xml.hpp"

namespace {
// A property list in the old style: { name = value; list = ( a, b, ); }
struct Node {
    std::string text;
    int line = 0;
    std::vector<std::pair<std::string, Node>> dict = {};
    std::vector<Node> list = {};

    // the last one counts when a name is there twice
    const Node* get(std::string_view name) const {
        for (size_t k = dict.size(); k--;) if (dict[k].first == name) return &dict[k].second;
        return nullptr;
    }
    // a list has one line in each of its entries
    std::string str(std::string_view name, const char* between = "\n") const {
        const Node* n = get(name);
        if (!n || n->list.empty()) return n ? n->text : "";
        std::string all;
        for (auto& x : n->list) all += (all.empty() ? "" : between) + x.text;
        return all;
    }
    int at(std::string_view name) const {
        const Node* n = get(name);
        return n ? n->line : line;
    }
};

struct Plist {
    const std::string& s;
    size_t i = 0;
    int line = 1;
    int depth = 0;
    std::string error = {};

    bool fail(const char* e) { if (error.empty()) error = e; return false; }
    void ws() {
        while (i < s.size()) {
            if (std::isspace(static_cast<unsigned char>(s[i]))) { line += s[i++] == '\n'; continue; }
            if (s.compare(i, 3, "\u2028") == 0 || s.compare(i, 3, "\u2029") == 0) { i += 3; continue; }
            if (s[i] != '/' || i + 1 >= s.size() || (s[i + 1] != '/' && s[i + 1] != '*')) return;
            const bool block = s[i + 1] == '*';
            size_t e = block ? s.find("*/", i + 2) : s.find_first_of("\r\n", i + 2);
            // these end a line as well
            if (!block) for (auto* end : {"\u2028", "\u2029"}) if (const size_t in = std::string_view(s).substr(i + 2, std::min(e, s.size()) - i - 2).find(end); in != std::string_view::npos) e = i + 2 + in;
            // one that never ends is left standing and fails
            if (block && e == std::string::npos) return;
            for (const size_t to = e == std::string::npos ? s.size() : block ? e + 2 : e; i < to;) line += s[i++] == '\n';
        }
    }
    bool is(char c) { ws(); return i < s.size() && s[i] == c; }
    bool string(std::string& o) {
        if (s[i] == '"' || s[i] == '\'') {
            const char q = s[i++];
            while (i < s.size() && s[i] != q) {
                line += s[i] == '\n';
                if (s[i] != '\\') { o += s[i++]; continue; }
                if (++i >= s.size()) break;
                const char c = s[i++];
                if (c == 'n') o += '\n';
                else if (c == 't') o += '\t';
                else if (c == 'r') o += '\r';
                else if (c == 'a' || c == 'b' || c == 'f' || c == 'v') o += ' ';
                else if (c == 'U') {  // a small u is a plain letter
                    unsigned long u = 0;
                    int k = 0;
                    for (; k < 4 && i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i])); ++k, ++i)
                        u = u * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(s[i])) ? s[i] - '0' : std::tolower(static_cast<unsigned char>(s[i])) - 'a' + 10);
                    if (k) appendUtf8(o, u);
                } else if (c >= '0' && c < '8') {
                    unsigned long u = static_cast<unsigned long>(c - '0');
                    for (int k = 0; k < 2 && i < s.size() && s[i] >= '0' && s[i] < '8'; ++k, ++i) u = u * 8 + static_cast<unsigned long>(s[i] - '0');
                    appendUtf8(o, u);
                } else {
                    line += c == '\n';
                    o += c;
                }
            }
            if (i >= s.size()) return fail("a string that never ends");
            ++i;
            return true;
        }
        const size_t from = i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || static_cast<unsigned char>(s[i]) >= 0x80 || std::string_view("_$/:.-+@~").find(s[i]) != std::string_view::npos)) ++i;
        o = s.substr(from, i - from);
        return i > from || fail("something that is not a property list");
    }
    bool value(Node& n) {
        ws();
        n.line = line;
        if (i >= s.size()) return fail("the file ends too early");
        if (++depth > 100) return fail("more than 100 nested levels");
        if (s[i] == '{') {
            for (++i; !is('}');) {
                if (i >= s.size()) return fail("a bracket that is never closed");
                std::pair<std::string, Node> one;
                if (!string(one.first)) return false;
                if (!is('=')) return fail("a name without a value");
                ++i;
                if (!value(one.second)) return false;
                if (!is(';')) return fail("a missing semicolon");
                ++i;
                n.dict.push_back(std::move(one));
            }
            ++i;
        } else if (s[i] == '(') {
            for (++i; !is(')');) {
                if (i >= s.size()) return fail("a bracket that is never closed");
                n.list.emplace_back();
                if (!value(n.list.back())) return false;
                if (is(',')) ++i;
                else if (!is(')')) return fail("a missing comma or bracket");
            }
            ++i;
        } else if (s[i] == '<') {
            i = s.find('>', i);
            if (i == std::string::npos) { i = s.size(); return fail("a bracket that is never closed"); }
            ++i;
        } else if (!string(n.text)) return false;
        --depth;
        return true;
    }
    bool file(Node& n) {
        if (!value(n)) return false;
        ws();
        return i >= s.size() || fail("text after the end of the property list");
    }
};

Command& push(Extracted& out, std::string kind, const std::string& text, int line) {
    Command c;
    c.kind = std::move(kind);
    c.text = tidy(text);
    c.line = line;
    if (const size_t pad = longestPadding(text); pad >= 40)
        c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
    out.commands.push_back(std::move(c));
    return out.commands.back();
}

// A path that is written from the folder with the .xcodeproj. up: the way there from the folder of this file
void path(Extracted& out, const char* kind, std::string t, int line, const std::string& up) {
    for (auto* own : {"$(SRCROOT)", "${SRCROOT}", "$(SOURCE_ROOT)", "${SOURCE_ROOT}", "$(PROJECT_DIR)", "${PROJECT_DIR}"})
        if (startsWith(t, own)) { t = t.substr(std::string(own).size()); while (startsWith(t, "/")) t = t.substr(1); }
    if (t.empty()) return;
    const std::string text = t;
    if (startsWith(t, "~") || startsWith(t, "$(HOME)") || startsWith(t, "${HOME}")) t = "/" + t;
    Command& c = push(out, kind, text, line);
    c.need = Command::Need::outside;
    c.decides = "\"" + (startsWith(t, "/") ? t : up + t) + "\"";
}

}  // namespace

bool startedFolder(const std::string& folder) {
    std::string t = tidy(folder);
    if (startsWith(t, "$HOME/")) t = "$(HOME)" + t.substr(5);
    // $(HOME:standardizepath)
    if (startsWith(t, "$(") || startsWith(t, "${")) if (const size_t e = t.find_first_of(":)}"); e != std::string::npos && t[e] == ':')
        if (const size_t to = t.find(t[1] == '(' ? ')' : '}', e); to != std::string::npos) t.erase(e, to - e);
    if (t.find('/') != std::string::npos) t = straight(t);
    // the disk of a Mac mostly does not tell capital letters from small ones
    t = lower(t);
    for (auto* h : {"~", "$(home)", "${home}", "$(user_library_dir)", "$(user_apps_dir)", "/users/", "/library/launch", "$(local_library_dir)/launch"}) if (startsWith(t, h)) return true;
    return t.find("../library/launch") != std::string::npos || runsThere(t) || gitFolder(t);
}

bool sdkFolder(const std::string& text) {
    if (text.find('/') == std::string::npos && text.find(".sdk") == std::string::npos) return false;
    return text.find("..") != std::string::npos || (!startsWith(text, "$(DEVELOPER") && !startsWith(text, "/Applications/Xcode"));
}

static bool debuggerStarts(const std::string& command, int deep) {
    std::string l = lower(tidy(command));
    if (deep > 8) return true;
    // how VS Code hands a command to gdb as it is
    for (auto [before, plain] : {std::pair{"-gdb-set ", "set "}, {"-target-select ", "target "}, {"-exec ", ""}}) if (startsWith(l, before)) l = plain + l.substr(std::string(before).size());
    // -interpreter-exec console "x" and -break-commands 1 "x" "y"
    if (startsWith(l, "-interpreter-exec ") || startsWith(l, "-break-commands ")) {
        const auto all = words(l);
        for (size_t i = 2; i < all.size(); ++i) if (debuggerStarts(all[i], deep + 1)) return true;
        // the quotes are not in order, so the whole rest is looked at
        const size_t rest = l.find('"');
        l = rest == std::string::npos ? l : l.substr(rest + 1);
    }
    std::string close;
    for (char c : l) if (c != ' ') close += c;
    for (auto* call : {"system(", "popen(", "dlopen(", "dlsym(", "fork(", "execl", "execv", "posix_spawn", "nstask", "os.system", "subprocess", "nscreateobjectfile", "nsapplescript", "_shell("}) if (close.find(call) != std::string::npos) return true;
    const std::string first = l.substr(0, l.find(' '));
    auto has = [&](const char* word) { return l.find(word) != std::string::npos; };
    if (l.empty() || l[0] == '!' || l[0] == '|') return !l.empty();
    // both take the beginning of a name for the whole
    auto shortFor = [&](const char* name, size_t least) { return first.size() >= least && startsWith(name, first); };
    for (auto [name, least] : {std::pair{"shell", size_t(2)}, {"script", 2}, {"command", 3}, {"plugin", 2}, {"source", 2}, {"python", 2}, {"python-interactive", 2}, {"guile", 2}, {"pipe", 3}, {"make", 3}, {"compile", 5}, {"add-auto-load-safe-path", 5}}) if (shortFor(name, least)) return true;
    // gdb: "with print pretty -- x", "thread apply all -q x", "eval "x %s", "y"" and a second name for one of these
    if (shortFor("eval", 2)) return true;
    if (first == "with" || first == "w") if (const size_t at = l.find(" -- "); at != std::string::npos) return debuggerStarts(l.substr(at + 4), deep + 1);
    if (shortFor("alias", 3)) if (const size_t at = l.find('='); at != std::string::npos) return debuggerStarts(l.substr(at + 1), deep + 1);
    if (first == "faas" || first == "taas" || first == "tfaas" || (l.find(" apply ") != std::string::npos && (shortFor("thread", 1) || shortFor("frame", 1)))) {
        // nobody writes one that long
        if (l.size() > 4000) return true;
        for (size_t at = l.find(' '); at != std::string::npos; at = l.find(' ', at + 1)) if (l.compare(at + 1, 3, "all") != 0 && debuggerStarts(l.substr(at + 1), deep + 1)) return true;
    }
    if (shortFor("platform", 2)) return has(" sh") || has(" pr") || has(" put") || has(" get");
    if (shortFor("process", 3)) return has(" la") || has(" lo");
    if (first != "set" && shortFor("settings", 3)) return has("run-args") || has("env") || has("arg0") || has("load-script") || has("load-cwd") || has("exec-");
    if (shortFor("target", 2)) return has("stop-hook") || has("|") || has(" cr") || has("symbols add");
    if (shortFor("breakpoint", 2) || shortFor("watchpoint", 2)) return has(" com") || has(" -c ") || has(" -p ") || has("script");
    if (shortFor("type", 2) || shortFor("thread", 2) || shortFor("frame", 2)) return has("script") || has("python") || has("recognizer");
    // a file that something else runs
    for (auto& w : words(l)) if (runsThere(w)) return true;
    if (first == "set") return has("exec-wrapper") || has("run-args") || has("arg0") || has("load-script") || has("load-cwd") || has("exec-") || has(" env") || has("auto-load") || has("startup-with-shell") || has("environment") || has("solib-search-path") || has("sysroot");
    return false;
}
bool debuggerStarts(const std::string& command) { return debuggerStarts(command, 0); }

namespace {
// Is it one of those once its variables are filled in?
void place(Extracted& out, const std::string& kind, const std::string& text, int line) {
    if (text.find('$') == std::string::npos) return;
    Command& c = push(out, kind, text, line);
    c.need = Command::Need::place;
    c.decides = c.text;
}

// The first words of each line, without what a shell puts in front of them
std::string programs(const std::string& script) {
    std::string out;
    for (size_t at = 0; at < script.size();) {
        const size_t e = std::min(script.find('\n', at), script.size());
        auto w = words(script.substr(at, e - at));
        at = e + 1;
        while (!w.empty() && (w[0] == "if" || w[0] == "then" || w[0] == "else" || w[0] == "elif" || w[0] == "do" || w[0] == "while" || w[0] == "!" || w[0] == "{" || w[0] == "(")) w.erase(w.begin());
        if (w.empty() || w[0][0] == '#' || w[0].find('=') != std::string::npos) continue;
        for (auto& p : deciding(w)) out += (out.empty() ? "" : "\n") + p;
    }
    return out;
}

// Xcode puts a comment into every new phase
bool doesNothing(const std::string& script) {
    for (size_t at = 0; at < script.size();) {
        const size_t e = std::min(script.find('\n', at), script.size());
        if (script[at] != '#' || script.compare(at, 2, "#!") == 0) return false;
        at = e + 1;
    }
    return true;
}

Command* script(Extracted& out, const std::string& kind, std::string shell, const std::string& text, int line, const std::string& condition, const std::string& note) {
    shell = tidy(shell);
    // these all read the script as it is written
    const bool usual = shell.empty() || shell == "/bin/sh" || shell == "/bin/bash" || shell == "/bin/zsh" || shell == "/bin/dash" || shell == "/usr/bin/env bash" || shell == "/usr/bin/env zsh" || shell == "/usr/bin/env sh";
    if (usual && doesNothing(tidy(text))) return nullptr;
    Command& c = push(out, kind, usual ? text : shell + "\n" + text, line);
    c.decides = usual ? programs(c.text) : shell;
    c.condition = condition;
    if (!note.empty()) c.notes.push_back(note);
    return &c;
}

bool swiftPlugin(const std::string& w) {
    for (auto* p : {"-load-plugin", "-load-resolved-plugin", "-plugin-path", "-external-plugin-path", "-in-process-plugin-server-path", "-tools-directory", "-use-ld=", "-ld-path=", "-resource-dir", "-driver-use-frontend-path"})
        if (startsWith(w, p)) return true;
    return false;
}

std::vector<std::string> loads(const std::string& text, bool flags) { return flags ? swiftOptions(text) : loadingOptions(text); }

void setting(Extracted& out, const std::string& written, const std::string& value, int line, const std::string& target = "") {
    const std::string name = tidy(written.substr(0, written.find('['))), text = tidy(value);
    out.vars.add(name, text, line, Value::Scope::file, false, target);
    if (text.empty() || text == "\"\"") return;
    if ((name == "CONFIGURATION_BUILD_DIR" || name == "SYMROOT" || name == "DSTROOT" || name == "TARGET_BUILD_DIR" || name == "BUILD_DIR" || name == "BUILD_ROOT" || name == "OBJROOT" || name == "BUILT_PRODUCTS_DIR" || name == "INDEX_DATA_STORE_DIR" || name == "PROJECT_TEMP_ROOT" || name == "TEMP_ROOT" || name == "TEMP_DIR" || name == "SHARED_PRECOMPS_DIR" || name == "MODULE_CACHE_DIR" ||
        endsWith(name, "_TEMP_DIR") || endsWith(name, "_FILE_DIR") || endsWith(name, "_FILES_DIR") || endsWith(name, "_SOURCES_DIR") || endsWith(name, "_OUTPUT_DIR") || endsWith(name, "_INDEX_STORE_PATH"))) {
        if (startedFolder(text)) push(out, "folder for the product " + name, text, line).notes.push_back("not part of the build, but something else can run it from there");
        else place(out, "folder for the product " + name, text, line);
        return;
    }
    if (name == "PRODUCT_NAME" || name == "WRAPPER_NAME" || name == "EXECUTABLE_NAME" || name == "FULL_PRODUCT_NAME" || name == "EXECUTABLE_PREFIX" || name == "EXECUTABLE_SUFFIX" || name == "WRAPPER_SUFFIX" || name == "EXECUTABLE_EXTENSION" || name == "WRAPPER_EXTENSION" ||
        name == "EXECUTABLE_PATH" || name == "INFOPLIST_PATH" || name == "PRODUCT_MODULE_NAME" || name == "SWIFT_OBJC_INTERFACE_HEADER_NAME" || name == "LD_MAP_FILE_PATH" || (endsWith(name, "_FOLDER_PATH"))) {
        if (text.find("../") != std::string::npos) push(out, "name of the product " + name, text, line).notes.push_back("it leaves the folder for the product");
        else if (text != "$(TARGET_NAME)" && text != "$(PRODUCT_NAME)") place(out, "name of the product " + name, text, line);
        return;
    }
    if (name == "DEPLOYMENT_LOCATION" && text == "YES") {
        push(out, name, "$(DSTROOT)$(INSTALL_PATH)", line).notes.push_back("it is set to YES, so every build puts the product there");
        return;
    }
    if (name == "DEPLOYMENT_LOCATION") {
        place(out, name, text, line);
        if (!out.commands.empty() && out.commands.back().kind == name && out.commands.back().line == line) out.commands.back().notes.push_back("every build puts the product into $(DSTROOT)$(INSTALL_PATH)");
        return;
    }
    // a name such as macosx is one of Xcode's own. The settings of an SDK count for the whole build.
    const bool sdks = name == "SDKROOT" || name == "ADDITIONAL_SDKS", sdk = sdks && sdkFolder(text);
    if (sdks && !sdk) place(out, "tool setting " + tidy(written), text, line);
    if (sdk || xcodeTool(name) || environmentSetting(name, text)) {
        // the one everybody has
        if (name == "TOOLCHAINS" && (text == "default" || lower(text) == "com.apple.dt.toolchain.xcodedefault")) return;
        // $(inherited) alone changes nothing
        if (text != "$(inherited)" && text != "${inherited}" && text != "$(" + name + ")") push(out, "tool setting " + tidy(written), text, line).decides = text;
        return;
    }
    const bool flags = name.find("FLAGS") != std::string::npos;
    const auto found = loads(text, flags);
    for (auto& o : found) push(out, "compiler option", o, line).decides = o;
    if (flags && found.empty() && text.find('$') != std::string::npos) {
        Command& c = push(out, name, text, line);
        c.need = Command::Need::options;
        c.decides = text;
    }
}

// The values of a list the way a command line has them
std::string flat(const Node& n) {
    if (n.list.empty()) return n.text;
    std::string out;
    for (auto& x : n.list) out += (out.empty() ? "" : " ") + x.text;
    return out;
}

struct Pbx {
    Extracted out;
    std::map<std::string, const Node*> objects;
    std::map<std::string, std::string> parent;
    std::string top;  // the folder everything starts from, when it is not the one with the .xcodeproj

    const Node* find(const std::string& id) const {
        auto it = objects.find(id);
        return it == objects.end() ? nullptr : it->second;
    }
    // Where a file of the project lies, or nothing when that depends on the computer
    std::string where(const std::string& id, int depth = 0) const {
        const Node* n = find(id);
        if (!n || depth > 100) return "";
        const std::string tree = n->str("sourceTree"), own = n->str("path");
        if (tree == "<absolute>") return own;
        if (tree == "SOURCE_ROOT") return top + own;
        if (tree != "<group>" && !tree.empty()) return "";
        if (startsWith(own, "/")) return own;
        auto up = parent.find(id);
        const std::string in = up == parent.end() ? top : where(up->second, depth + 1);
        return in + (in.empty() || endsWith(in, "/") || own.empty() ? "" : "/") + own;
    }
    static std::string named(const Node& target) { return target.str("name").empty() ? target.str("productName") : target.str("name"); }
    void read(const Node& root) {
        const Node* all = root.get("objects");
        if (!all) return;
        struct Users {
            std::string names, first;
            std::set<std::string> ids;
        };
        std::map<std::string, Users> users;  // of a build phase or rule
        std::map<std::string, std::string> lists;  // of settings, and the target each is for
        for (auto& [id, n] : all->dict) {
            objects[id] = &n;
            if (auto* k = n.get("children")) for (auto& x : k->list) parent.emplace(x.text, id);
            for (auto* list : {"buildPhases", "buildRules"}) if (auto* k = n.get(list)) for (auto& x : k->list) {
                Users& u = users[x.text];
                if (u.names.empty()) u.first = named(n);
                u.names += (u.names.empty() ? "" : ", ") + named(n);
                u.ids.insert(id);
            }
            if (endsWith(n.str("isa"), "Target")) lists[n.str("buildConfigurationList")] = id;
            if (n.str("isa") == "PBXProject" && !n.str("projectDirPath").empty()) top = n.str("projectDirPath") + "/";
        }
        std::map<std::string, std::string> owner;  // of one configuration
        for (auto& [list, target] : lists)
            if (auto* l = find(list)) if (auto* k = l->get("buildConfigurations")) for (auto& x : k->list) owner[x.text] = target;
        for (auto& [id, n] : all->dict) {
            const std::string isa = n.str("isa");
            const auto user = users.find(id);
            if (endsWith(isa, "Target")) if (auto* k = n.get("dependencies")) for (auto& x : k->list) if (auto* d = find(x.text)) if (auto* t = find(d->get("target") || !find(d->str("targetProxy")) ? d->str("target") : find(d->str("targetProxy"))->str("remoteGlobalIDString")))
                out.vars.add("target " + named(*t), "a dependency of " + named(n), d->get("target") ? d->at("target") : d->at("targetProxy"));
            if (isa == "PBXShellScriptBuildPhase") {
                std::string when = user == users.end() ? "in no target" : "";
                if (n.str("runOnlyForDeploymentPostprocessing") == "1") when += when.empty() ? "for install builds only" : ", for install builds only";
                const std::string name = n.str("name");
                Command* c = script(out, isa, n.str("shellPath"), n.str("shellScript"), n.at("shellScript"), when,
                    (name.empty() ? "" : "\"" + name + "\"") + (user == users.end() ? "" : std::string(name.empty() ? "" : " ") + "in " + user->second.names));
                if (c && user != users.end()) { c->targets = user->second.ids; c->target = user->second.first; }
            } else if (isa == "PBXBuildRule") {
                // one that hands the files to a compiler of Xcode has none
                const std::string files = n.str("filePatterns").empty() ? n.str("fileType") : n.str("filePatterns");
                if (n.get("script")) script(out, isa, "", n.str("script"), n.at("script"), "for " + files + (user == users.end() ? ", in no target" : ""), user == users.end() ? "" : "in " + user->second.names);
            } else if (isa == "PBXLegacyTarget") {
                const std::string tool = n.str("buildToolPath");
                if (tidy(tool).empty()) continue;
                Command& c = push(out, isa, tool + " " + n.str("buildArgumentsString", " "), n.at("buildToolPath"));
                c.decides = programs(c.text);
                c.folder = tidy(n.str("buildWorkingDirectory"));
                c.folderLine = n.at("buildWorkingDirectory");
                c.targets.insert(id);
                c.notes.push_back("in " + n.str("name"));
            } else if (isa == "XCBuildConfiguration") {
                if (auto* b = n.get("buildSettings")) for (auto& [name, v] : b->dict) setting(out, name, flat(v), v.line, owner.count(id) ? owner.at(id) : "");
                std::string file = where(n.str("baseConfigurationReference"));
                int line = n.at("baseConfigurationReference");
                if (const std::string in = n.str("baseConfigurationReferenceRelativePath"); !in.empty()) {
                    const std::string from = where(n.str("baseConfigurationReferenceAnchor"));
                    file = from + (from.empty() || endsWith(from, "/") ? "" : "/") + in;
                    line = n.at("baseConfigurationReferenceRelativePath");
                }
                if (file.empty()) continue;
                out.links.push_back({file, line});
                if (endsWith(lower(file), ".xcconfig")) path(out, "build settings from a file", file, line, "../");
                else push(out, "build settings from a file", file, line).notes.push_back("its name is not one rsBuildRuns reads");
            } else if (isa == "PBXCopyFilesBuildPhase") {
                const std::string to = n.str("dstPath");
                const bool known = startedFolder(to);
                if (!known && to.find('$') == std::string::npos) continue;
                std::string files;
                if (auto* k = n.get("files")) for (auto& x : k->list) if (auto* f = find(x.text)) {
                    const std::string id2 = f->str("fileRef"), path = where(id2);
                    const Node* ref = find(id2);
                    files += (path.empty() && ref ? ref->str("name") : path) + " ";
                }
                Command& c = push(out, isa, files + to, n.at("dstPath"));
                if (!known) { c.need = Command::Need::place; c.decides = tidy(to); }
                c.condition = user == users.end() ? "in no target" : "";
                c.notes.push_back(lower(to).find(".git/hooks") != std::string::npos ? "git runs what lies there" : "not part of the build, but something else can run it from there");
            } else if (isa == "PBXBuildFile") {
                if (auto* s = n.get("settings")) if (auto* f = s->get("COMPILER_FLAGS")) for (auto& o : loads(flat(*f), true)) push(out, "compiler option", o, f->line).decides = o;
            } else if (auto* f = n.get("additionalCompilerFlagsByRelativePath")) {
                for (auto& [file, v] : f->dict) for (auto& o : loads(flat(v), true)) push(out, "compiler option", o, v.line).decides = o;
            } else if (isa == "XCSwiftPackageProductDependency") {
                const std::string what = n.str("productName");
                if (!startsWith(what, "plugin:")) continue;
                const Node* from = find(n.str("package"));
                push(out, "Swift package plug-in", what.substr(7) + (from ? " " + repository(from->str("repositoryURL")) : ""), n.at("productName")).notes.push_back("the build runs it");
            } else if (isa == "PBXFileReference") {
                const std::string p = where(id);
                const std::string type = n.str("lastKnownFileType").empty() ? n.str("explicitFileType") : n.str("lastKnownFileType");
                if (endsWith(lower(p), ".xcodeproj")) path(out, "project in a project", p, n.at("path"), "../");
                // this is how a package in a folder was written before it had an entry of its own
                else if ((type == "wrapper" || type == "folder") && !p.empty()) path(out, "Swift package in a folder", p, n.at("path"), "../");
            } else if (isa == "XCLocalSwiftPackageReference") path(out, "Swift package in a folder", n.str("relativePath"), n.at("relativePath"), "../");
            else if (isa == "XCRemoteSwiftPackageReference") {
                Package p{repository(n.str("repositoryURL")), "", n.at("repositoryURL")};
                p.from = "Swift";
                if (auto* r = n.get("requirement")) for (auto& [k, v] : r->dict) p.version += (p.version.empty() ? "" : " ") + v.text;
                if (!p.name.empty()) out.packages.push_back(std::move(p));
            }
        }
    }
};

std::string trimmed(const std::string& s) {
    const char* blank = " \t\r\v\f";
    const size_t b = s.find_first_not_of(blank), e = s.find_last_not_of(blank);
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}
}  // namespace

bool xcodeTool(const std::string& n) {
    static const std::set<std::string> ok{"CC", "CPLUSPLUS", "OBJCC", "OBJCPLUSPLUS", "LD", "LDPLUSPLUS", "LIBTOOL", "AR", "LIPO", "CODESIGN", "LEX", "YACC", "C_COMPILER_LAUNCHER",
        "ALTERNATE_LINKER", "CLANG_ALTERNATE_LINKER", "SWIFTC_ALTERNATE_LINKER", "TOOLCHAINS", "TOOLCHAIN_DIR", "DT_TOOLCHAIN_DIR", "SWIFT_DEVELOPMENT_TOOLCHAIN", "SWIFT_TOOLS_DIR",
        "SWIFT_STDLIB_TOOL", "CHOWN", "CHMOD", "DIFF", "ALTERNATE_LINKER_PATH", "DEVELOPER_DIR", "CLANG_RESOURCE_DIR", "PRELINK_TOOL", "STRIP", "INSTRUMENTS_PACKAGE_BUILDER", "CLANG_EXPLICIT_MODULES_LIBCLANG_PATH", "COMPILATION_CACHE_REMOTE_SERVICE_PATH", "PBXCP_BITCODE_STRIP_TOOL", "RUN_SWIFT_ABI_CHECKER_TOOL", "RUN_SWIFT_ABI_GENERATION_TOOL", "DEVELOPER_BIN_DIR",
        // what the compilers and ibtool load
        "SWIFT_LOAD_BINARY_MACROS", "COMPILATION_CACHE_PLUGIN_PATH", "IBC_PLUGINS", "IBC_PLUGIN_SEARCH_PATHS", "IBC_OVERRIDING_PLUGINS_AND_FRAMEWORKS_DIR",
        // a file that names the compiler and the linker for Swift, and an app that is only copied
        "SWIFT_SDK_TOOLSETS", "XCTRUNNER_PATH"};
    // LD_arm64 is the linker for one kind of processor
    for (auto* linker : {"LD_", "LDPLUSPLUS_"}) if (startsWith(n, linker))
        for (auto* arch : {"arm64", "arm64e", "arm64_32", "armv7", "armv7k", "armv7s", "x86_64", "x86_64h", "i386", "$(CURRENT_ARCH)"}) if (n.substr(std::string(linker).size()) == arch) return true;
    return ok.count(n) > 0 || n == "PER_ARCH_LD" || n == "PER_ARCH_LDPLUSPLUS" || endsWith(n, "_EXEC") || endsWith(n, "PRODUCT_BINARY_SOURCE_PATH");
}

std::vector<std::string> swiftOptions(const std::string& text) {
    std::vector<std::string> found = loadingOptions(text, true);
    const auto all = words(text);
    for (size_t i = 0; i < all.size(); ++i) {
        if (!swiftPlugin(all[i])) continue;
        std::string o = all[i];
        if (o.find('=') == std::string::npos) for (size_t k = i + 1; k < all.size(); ++k) if (all[k] != "-Xfrontend") { o += " " + all[k]; break; }
        found.push_back(o);
    }
    return found;
}

Extracted extractXcode(const std::string& text) {
    Pbx p;
    p.out.vars = Vars(Vars::Style::xcode);
    Node root;
    Plist list{text};
    if (!list.file(root)) {
        p.out.error = list.error;
        p.out.errorLine = list.line;
        return p.out;
    }
    p.read(root);
    return p.out;
}

Extracted extractXcconfig(const std::string& text) {
    Extracted out;
    out.vars = Vars(Vars::Style::xcode);
    int line = 0;
    size_t at = 0;
    auto next = [&] {
        size_t e = at;
        // U+2028 and U+2029 end a line here as well
        while (e < text.size() && text[e] != '\n' && text[e] != '\r' && text.compare(e, 3, "\u2028") != 0 && text.compare(e, 3, "\u2029") != 0) ++e;
        const std::string l = text.substr(at, e - at);
        at = e + (e < text.size() && static_cast<unsigned char>(text[e]) == 0xE2 ? 3 : text.compare(e, 2, "\r\n") == 0 ? 2 : 1);
        ++line;
        return l;
    };
    // without the comment and the semicolon at the end
    auto bare = [](const std::string& l) {
        std::string v = trimmed(l.substr(0, l.find("//")));
        return endsWith(v, ";") ? trimmed(v.substr(0, v.size() - 1)) : v;
    };
    while (at < text.size()) {
        const std::string whole = trimmed(next());
        std::string l = trimmed(whole.substr(0, whole.find("//")));
        if (startsWith(l, "#")) {
            // "//" can be a part of the path
            l = whole;
            const size_t b = l.find('"'), c = b == std::string::npos ? b : l.find('"', b + 1);
            if (trimmed(l.substr(1)).substr(0, 7) != "include" || c == std::string::npos) continue;
            const std::string file = l.substr(b + 1, c - b - 1);
            out.links.push_back({file, line});
            if (endsWith(lower(file), ".xcconfig")) path(out, "build settings from a file", file, line, "");
            else push(out, "build settings from a file", file, line).notes.push_back("its name is not one rsBuildRuns reads");
            continue;
        }
        // NAME[sdk=iphoneos*] = value
        size_t eq = 0;
        for (int in = 0; eq < l.size() && (l[eq] != '=' || in); ++eq) in += l[eq] == '[' ? 1 : l[eq] == ']' ? -1 : 0;
        if (eq == 0 || eq >= l.size()) continue;
        const int first = line;
        std::string v = bare(l.substr(eq + 1));
        // the newer build system goes on in the next line after a \, and older ones do not read on
        while (endsWith(v, "\\") && at < text.size()) {
            v.pop_back();
            while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
            v += " " + bare(next());
        }
        setting(out, trimmed(l.substr(0, eq)), v, first);
    }
    return out;
}

// Schemes and workspaces
Extracted extractScheme(const std::string& file, const std::string& text) {
    Extracted out;
    const XmlResult x = parseXml(text);
    if (!x.error.empty()) {
        out.error = x.error;
        out.errorLine = x.errorLine;
        return out;
    }
    const bool workspace = endsWith(lower(file), ".xcworkspacedata");
    // a.xcodeproj/xcshareddata/xcschemes/a.xcscheme, or one more folder with the name of the user
    std::string up = "../";
    if (!workspace) {
        const std::string l = lower(file);
        size_t from = std::max(l.rfind(".xcodeproj/") == std::string::npos ? 0 : l.rfind(".xcodeproj/"), l.rfind(".xcworkspace/") == std::string::npos ? 0 : l.rfind(".xcworkspace/"));
        up.clear();
        for (; from && (from = l.find('/', from)) != std::string::npos; ++from) up += "../";
    }
    std::set<std::string> said;
    auto located = [&](const char* kind, std::string t, const std::string& in, int line) {
        const size_t colon = t.find(':');
        const std::string how = t.substr(0, colon == std::string::npos ? 0 : colon);
        t = colon == std::string::npos ? t : t.substr(colon + 1);
        if (how == "group" && !in.empty() && !t.empty()) t = in + "/" + t;
        if (how == "absolute" && !startsWith(t, "/")) t = "/" + t;
        if (endsWith(lower(t), ".xcodeproj")) {
            if (said.insert(t).second) path(out, kind, t, line, up);
            if (workspace) out.links.push_back({up + t + "/project.pbxproj", line, "", false, false, "", true});
        }
        // a folder can be a package, and one of the same name wins over the address in Package.swift
        else if (workspace && t.substr(t.find_last_of('/') + 1).find('.') == std::string::npos && t.find("..") != std::string::npos && said.insert(t).second) path(out, "Swift package in a folder", t, line, up);
        return t;
    };
    // what a breakpoint does. Most of the commands for the debugger print something.
    std::string off;  // while a breakpoint that is switched off is read
    auto breakpoint = [&](const XmlNode& n) {
        const size_t first = out.commands.size();
        const std::string note = "it runs when the debugger stops at this breakpoint";
        if (auto* a = n.attr("command"); a && !tidy(a->value).empty()) {
            auto* with = n.attr("arguments");
            Command& c = push(out, "command of a breakpoint", a->value + (with ? " " + with->value : ""), a->line);
            c.decides = c.text;
            c.notes.push_back(note);
        }
        if (auto* a = n.attr("script"); a && !tidy(a->value).empty()) push(out, "AppleScript of a breakpoint", a->value, a->line).notes.push_back(note);
        if (auto* a = n.attr("consoleCommand")) {
            if (debuggerStarts(a->value)) push(out, "debugger command of a breakpoint", a->value, a->line).notes.push_back(note);
        }
        for (size_t k = first; k < out.commands.size(); ++k) out.commands[k].condition = off;
    };
    auto walk = [&](auto&& self, const XmlNode& n, const std::string& action, const std::string& in) -> void {
        std::string now = action, folder = in;
        if (endsWith(n.name, "Action") && !n.is("ExecutionAction")) now = n.name;
        if (n.is("PreActions") || n.is("PostActions")) now += " " + n.name;
        if (n.is("ActionContent")) if (auto* s = n.attr("scriptText")) {
            auto *shell = n.attr("shellToInvoke"), *title = n.attr("title");
            script(out, now, shell ? shell->value : "", s->value, s->line, "", title && title->value != "Run Script" ? "\"" + title->value + "\"" : "");
        }
        if (n.is("BreakpointProxy")) off.clear();
        if (auto* a = n.attr("shouldBeEnabled"); a && !n.is("Location")) off = lower(a->value) == "no" ? "switched off" : "";
        if (n.is("ActionContent")) breakpoint(n);
        if (auto* a = n.attr("customLLDBInitFile"); a && !tidy(a->value).empty()) {
            Command& c = push(out, now + " customLLDBInitFile", a->value, a->line);
            c.decides = c.text;
            c.notes.push_back("the debugger runs the commands in this file");
        }
        if (auto* a = n.attr("ReferencedContainer")) located("project in a scheme", a->value, "", a->line);
        if (auto* a = n.attr("location")) {
            const std::string t = located("project in a workspace", a->value, in, a->line);
            if (n.is("Group")) folder = t;
        }
        for (auto& k : n.kids) self(self, k, now, folder);
    };
    walk(walk, x.root, "", "");
    return out;
}

// WorkspaceSettings.xcsettings, which can move everything a build makes
Extracted extractWorkspaceSettings(const std::string& text) {
    Extracted out;
    const XmlResult x = parseXml(text);
    out.error = x.error;
    out.errorLine = x.errorLine;
    if (!x.error.empty()) return out;
    auto walk = [&](auto&& self, const XmlNode& n) -> void {
        for (size_t i = 0; i < n.kids.size(); ++i) {
            const std::string name = n.kids[i].is("key") ? tidy(n.kids[i].text) : "";
            if (i + 1 < n.kids.size() && (startsWith(name, "Custom") || startsWith(name, "DerivedData")) && startedFolder(n.kids[i + 1].text)) {
                const XmlNode& v = n.kids[i + 1];
                push(out, "folder for the product " + name, v.text, v.textLine ? v.textLine : v.line).notes.push_back("not part of the build, but something else can run it from there");
            }
            self(self, n.kids[i]);
        }
    };
    walk(walk, x.root);
    return out;
}
