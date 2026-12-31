// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <map>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

std::string Package::key() const { return from.empty() ? lower(name) : from + '\x1f' + lower(name); }

// The same address can be written in three ways
std::string repository(std::string url) {
    while (endsWith(url, "/")) url.pop_back();
    if (endsWith(url, ".git")) url.resize(url.size() - 4);
    return url;
}

// Package.resolved: the versions Xcode settled on
Extracted extractSwiftPins(const std::string& text) {
    Extracted out;
    std::map<int, Package> pins;
    std::map<int, std::string> revisions;
    Json j{text, {}};
    j.onString = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        size_t k = 0;
        while (k < at.size() && at[k] != "pins") ++k;
        if (k + 2 >= at.size()) return;
        const int n = j.nth[k + 1];
        const std::string& what = at.back();
        Package& p = pins[n];
        if (what == "location" || what == "repositoryURL") {
            if (v.empty()) return;
            p.name = repository(v);
            p.line = line;
        }
        // one from a registry has no address
        else if (what == "identity" && p.name.empty()) { p.name = v; p.line = line; } else if (what == "revision") revisions[n] = v.substr(0, 12);
        else if (what == "version" || (what == "branch" && p.version.empty())) p.version = v;
    };
    if (!j.file()) {
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, p] : pins) {
        if (p.name.empty()) continue;
        // a tag can be moved, the revision cannot
        if (!revisions[n].empty()) p.version += (p.version.empty() ? "" : " at ") + revisions[n];
        p.from = "Swift";
        out.packages.push_back(std::move(p));
    }
    return out;
}

// mirrors.json and registries.json of the Swift package manager
Extracted extractSwiftSources(const std::string& text) {
    Extracted out;
    std::map<int, std::pair<std::string, Command>> mirrors;
    Json j{text, {}};
    j.onString = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.empty()) return;
        Command c;
        c.cls = Command::Class::download;
        c.text = c.decides = tidy(v);
        c.line = line;
        if (at.back() == "url" && at[0] == "registries") {
            c.kind = "Swift package registry";
            if (at.size() > 2 && at[1] != "[default]") c.text += " for " + at[1];
            out.commands.push_back(std::move(c));
        } else if (at.size() > 2 && at[0] == "object") {
            auto& [from, m] = mirrors[j.nth[1]];
            if (at.back() == "original") from = v;
            else if (at.back() == "mirror") m = std::move(c);
        }
    };
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, one] : mirrors) {
        if (one.second.text.empty()) continue;
        one.second.kind = "mirror of a Swift package";
        one.second.text += " for " + one.first;
        out.commands.push_back(std::move(one.second));
    }
    return out;
}

static bool microsofts(const std::string& url) { return lower(repository(url)) == "https://github.com/microsoft/vcpkg"; }

// vcpkg.json and vcpkg-configuration.json, which the first one can also have inside
Extracted extractVcpkg(const std::string& path, const std::string& text) {
    Extracted out;
    struct Registry {
        std::string kind, where, baseline, reference;
        std::vector<std::pair<std::string, int>> packages;
        int line = 0;
    };
    std::map<int, Registry> registries;  // -1 is the default one
    std::map<std::string, Package> packages;
    std::map<int, std::string> ports;  // the port-version of an override
    const bool configuration = endsWith(lower(path), "vcpkg-configuration.json");
    Json j{text, {}};
    j.comments = true;
    auto add = [&](const char* kind, const std::string& what, int line) -> Command& {
        Command c;
        c.kind = kind;
        c.text = c.decides = tidy(what);
        c.line = line;
        out.commands.push_back(std::move(c));
        return out.commands.back();
    };
    j.onString = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.empty()) return;
        size_t k = 0;
        if (!configuration) {
            if (at.size() > 1 && (at[0] == "vcpkg-configuration" || at[0] == "configuration")) k = 1;
            else {
                if (at.size() == 1 && at[0] == "builtin-baseline") {
                    Package p{"builtin-baseline", v, line, false};
                    p.from = "vcpkg";
                    out.packages.push_back(std::move(p));
                    return;
                }
                // of the project itself or of one of its features
                const size_t list = at[0] == "features" ? 2 : 0;
                if (list + 1 >= at.size() || (at[list] != "dependencies" && at[list] != "overrides")) return;
                const bool version = at[list] == "overrides";
                Package& p = packages[at[list] + '/' + (list ? at[1] : "") + '/' + std::to_string(j.nth[list + 1])];
                p.adds = !version;
                p.from = "vcpkg";
                if (at.size() == list + 2 || (at.size() == list + 3 && at.back() == "name")) { p.name = v; p.line = line; }
                else if (at.size() == list + 3 && startsWith(at.back(), "version")) p.version = v;
                return;
            }
        }
        // a tool that "vcpkg activate" fetches
        if (at.size() > k + 1 && at[at.size() - 2] == "requires") {
            Package p{at.back(), v, line};
            p.from = "vcpkg";
            out.packages.push_back(std::move(p));
            return;
        }
        const size_t n = at.size() - k;
        const std::string& first = at[k];
        if ((first == "overlay-ports" || first == "overlay-triplets") && n == 2) {
            add(first == "overlay-ports" ? "vcpkg overlay-ports" : "vcpkg overlay-triplets", v.empty() ? "\"\"" : v, line).notes.push_back(first == "overlay-ports"
                ? "the build scripts of packages in this folder are used instead of the usual ones" : "vcpkg reads its settings and the toolchain from the files in this folder");
            return;
        }
        const bool own = first == "default-registry";
        if (!own && first != "registries") return;
        if (n < (own ? 2u : 3u)) return;
        Registry& r = registries[own ? -1 : j.nth[k + 1]];
        const std::string& what = at[k + (own ? 1 : 2)];
        if (!r.line) r.line = line;
        if (what == "kind") r.kind = v;
        else if (what == "repository" || what == "path" || what == "location") { r.where = v.empty() && what == "path" ? "\"\"" : v; r.line = line; }
        else if (what == "baseline") r.baseline = v;
        else if (what == "reference") r.reference = v;
        else if (what == "packages") r.packages.emplace_back(v, line);
    };
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int) {
        if (at.size() == 3 && at[0] == "overrides" && at[2] == "port-version" && v != "0") ports[j.nth[1]] = v;
    };
    if (!j.file()) {
        out = {};
        out.error = j.error;
        out.errorLine = j.line;
        // one with a # in front is no JSON for vcpkg either. configure_file() makes the real one from it.
        out.notScript = startsWith(tidy(text), "#");
        return out;
    }
    for (auto& [n, v] : ports) if (auto it = packages.find("overrides//" + std::to_string(n)); it != packages.end()) it->second.version += "#" + v;
    for (auto& [k, p] : packages) if (!p.name.empty()) out.packages.push_back(std::move(p));
    for (auto& [n, r] : registries) {
        if (r.kind == "artifact" && startsWith(r.where, "https://github.com/microsoft/vcpkg-ce-catalog/") && r.where.find("..") == std::string::npos && r.where.find("/pull/") == std::string::npos) continue;
        // anybody can have a branch there, refs/pull/1/head is one
        if (r.where.empty() || (microsofts(r.where) && (r.reference.empty() || r.reference == "master" || r.reference == "HEAD"))) {
            if (r.baseline.empty()) continue;
            Package p{"builtin-baseline", r.baseline, r.line, false};
            p.from = "vcpkg";
            out.packages.push_back(std::move(p));
            continue;
        }
        const std::string more = (r.reference.empty() ? "" : " " + r.reference) + (r.baseline.empty() ? "" : " " + r.baseline);
        Command& c = add("vcpkg registry", r.where + more, r.line);
        c.cls = Command::Class::download;
        c.notes.push_back(n < 0 ? "all packages come from there that no other registry has to provide" : "the build scripts of its packages come from there");
        for (auto& [p, line] : r.packages) add("vcpkg package from a registry", p + " " + r.where, line).cls = Command::Class::download;
    }
    return out;
}

// packages.lock.json of NuGet, with every package that a restore takes
Extracted extractLock(const std::string& text) {
    Extracted out;
    std::map<std::pair<std::string, std::string>, Locked> all;  // by framework and name
    Json j{text, {}};
    j.onString = [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() != 4 || at[0] != "dependencies") return;
        Locked& p = all[{at[1], at[2]}];
        if (at[3] == "type") p.named = lower(v) != "transitive";
        else if (at[3] == "resolved") p.package = {at[2], v, line};
        else if (at[3] == "contentHash") p.content = v;
    };
    if (!j.file()) {
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, p] : all) if (!p.package.name.empty()) out.locked.push_back(std::move(p));
    return out;
}
