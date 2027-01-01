// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "accept.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <set>

#include "report.hpp"
#include "text.hpp"

std::string sha256(std::string_view s) {
    static constexpr std::array<std::uint32_t, 64> k{
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
        0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
        0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
        0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::string all(s);
    all += '\x80';
    all.resize((all.size() + 8 + 63) / 64 * 64 - 8, '\0');
    for (int i = 56; i >= 0; i -= 8) all += static_cast<char>(static_cast<std::uint64_t>(s.size()) * 8 >> i & 255);
    for (size_t at = 0; at < all.size(); at += 64) {
        std::array<std::uint32_t, 64> w{};
        for (size_t i = 0; i < 64; ++i) w[i / 4] = w[i / 4] << 8 | static_cast<unsigned char>(all[at + i]);
        for (size_t i = 16; i < 64; ++i)
            w[i] = w[i - 16] + w[i - 7] + (std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + (std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
        auto v = h;
        for (size_t i = 0; i < 64; ++i) {
            const std::uint32_t a = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const std::uint32_t b = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {a + b, v[0], v[1], v[2], v[3] + a, v[4], v[5], v[6]};
        }
        for (size_t i = 0; i < 8; ++i) h[i] += v[i];
    }
    std::string o;
    for (auto x : h) for (int i = 28; i >= 0; i -= 4) o += "0123456789abcdef"[x >> i & 15];
    return o;
}

std::vector<Entry> entries(std::string_view file) {
    std::vector<Entry> out;
    int line = 0;
    bool in = false;
    for (size_t at = 0; at < file.size();) {
        const size_t e = std::min(file.find('\n', at), file.size());
        std::string_view one = file.substr(at, e - at);
        at = e + 1;
        ++line;
        // an editor may have changed the end of a line
        while (!one.empty() && (one.back() == '\r' || one.back() == ' ' || one.back() == '\t')) one.remove_suffix(1);
        if (startsWith(one, "accept ")) { out.push_back({std::string(one) + "\n", line}); in = true; }
        else if (in && startsWith(one, "  ")) (out.back().text += one) += '\n';
        else in = false;
    }
    return out;
}

namespace {
std::string ending(const std::string& path) {
    const std::string name = lower(path.substr(path.find_last_of('/') + 1));
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos || !dot ? "" : name.substr(dot + 1);
}
// Each part with its length in front, so that no two lists of parts look the same
void part(std::string& all, std::string_view s) { (all += std::to_string(s.size()) + ":") += s; }
void part(std::string& all, const ChangedFile& c) { for (auto* s : {&c.newMode, &c.newId, &c.newPath, &c.oldPath}) part(all, *s); }
const std::string& path(const ChangedFile& c) { return c.deleted() ? c.oldPath : c.newPath; }
}  // namespace

// Can a command have to do with this file without naming it? A script starts others, and npm reads the package.json where it
// runs. So every file counts that is no plain source, picture or text. Sources do when it starts a program that the build makes.
bool Touched::uses(bool made, const ChangedFile& c) {
    static const std::set<std::string> sources{"c", "cc", "cpp", "cxx", "c++", "h", "hh", "hpp", "hxx", "h++", "inl", "ipp", "ixx", "cppm", "m", "mm", "cs", "fs", "vb", "swift", "java", "kt", "rs", "go", "hlsl", "glsl", "metal", "xaml", "resx"};
    static const std::set<std::string> still{"md", "rst", "png", "jpg", "jpeg", "gif", "webp", "svg", "ico", "bmp", "ttf", "otf", "woff", "woff2", "wav", "mp3", "ogg", "pdf"};
    // a build file is read, and what is new in it is a finding of its own
    if (path(c) == acceptedPath || buildFile(path(c))) return false;
    if (startsWith(c.oldMode, "12") || startsWith(c.newMode, "12") || startsWith(c.newMode, "16")) return true;
    const std::string end = ending(path(c));
    return !still.count(end) && (made || !sources.count(end));
}

Touched::Touched(const std::vector<ChangedFile>& files) : changed(files) {
    std::string text[2];
    for (auto& c : changed) {
        paths.insert(path(c));
        names.push_back(lower(path(c).substr(path(c).find_last_of('/') + 1)));
        for (int made : {0, 1}) if (uses(made, c)) {
            part(text[made], c);
            if (++all[made].count <= 20) all[made].first.push_back(&c);
        }
    }
    for (int made : {0, 1}) all[made].digest = sha256(text[made]);
}

std::string entry(const Finding& f, const Touched& t, const std::string& dependency) {
    const Command& c = f.command;
    std::string all, shown;
    auto part = [&](std::string_view s) { ::part(all, s); };
    // on lines of its own, each with a mark in front that nothing inside of the text can get rid of
    auto show = [&](const std::string& before, const std::string& text) {
        std::string t = printable(text, true);
        for (size_t p = 0; (p = t.find('\n', p)) != std::string::npos; p += 5) t.replace(p, 1, "\n  |  ");
        shown += "  " + before + t + "\n";
    };
    std::string said = c.text + "\n" + c.folder;
    part("1");
    if (!dependency.empty()) {
        part("in a dependency");
        part(dependency);
        show("in ", dependency);
    }
    part(c.file);
    part(c.kind);
    show("", c.file + "  " + c.kind);
    part(c.text);
    show("| ", c.text);
    part(c.folder);
    if (!c.folder.empty()) show("runs in ", c.folder);
    part(c.condition);
    if (!c.condition.empty() && c.condition != "always") show("when ", c.condition);
    bool made = c.unknown;
    std::set<std::vector<std::string>> values;
    for (auto& [n, vs] : c.values) {
        made = made || startsWith(n, "SOURCES/");
        for (auto& v : vs) { values.insert({n, v.file, v.text}); said += "\n" + v.text; }
    }
    std::set<std::vector<std::string>> now;
    for (auto& v : f.changes) { now.insert(*values.insert({v.name, v.file, v.after}).first); said += "\n" + v.after; }
    size_t others = 0;
    for (auto& v : values) {
        for (auto& x : v) part(x);
        // all that come from this change can be read, and not every one of those that were there before
        if (!t.paths.count(v[1]) && !v[1].empty() && !now.count(v) && ++others > 10) continue;
        show("with ", readable(v[0]) + (v[1].empty() || v[1] == c.file ? "" : " in " + v[1]) + (v[2].empty() ? ", which nothing here sets" : ": " + v[2]));
    }
    if (others > 10) show("", "and " + std::to_string(others - 10) + " more values from files that did not change");
    for (auto* places : {&f.same, &f.also}) {
        std::map<std::string, size_t> in;
        for (auto& p : *places) ++in[p.file];
        part(std::to_string(in.size()));
        for (auto& [file, n] : in) {
            part(file);
            part(std::to_string(n));
            show(places == &f.same ? "the same in " : "also changes ", places == &f.same ? file : std::to_string(n) + (n == 1 ? " command in " : " commands in ") + (file.empty() ? c.file : file));
        }
    }
    said = lower(said);
    // programs that build others by themselves and start them
    for (auto* tool : {"dotnet", "cargo", "rustc", "go run", "go build", "go generate", "swift", "msbuild", "cmake", "ninja", "make", "meson", "scons", "bazel", "gradle", "java", "node-gyp", "csc", "gcc", "g++", "c++", "clang", "cl.exe", "compiler"}) made = made || said.find(tool) != std::string::npos;
    const auto& used = t.all[made];
    part(used.digest);
    auto with = [&](const ChangedFile& x) { show("together with ", x.deleted() ? x.oldPath + ", which is gone" : x.newPath + " as in " + x.newId.substr(0, 12)); };
    for (auto* x : used.first) with(*x);
    if (used.count > used.first.size()) show("", "and " + std::to_string(used.count - used.first.size()) + " more files that changed");
    // and what it names, whatever kind of file that is
    for (size_t i = 0; i < t.changed.size(); ++i) if (!Touched::uses(made, t.changed[i]) && said.find(t.names[i]) != std::string::npos && path(t.changed[i]) != c.file) {
        ::part(all, t.changed[i]);
        with(t.changed[i]);
    }
    const std::string head = "accept " + sha256(all) + "\n";
    // as it comes back from the file
    const auto read = entries(head + shown);
    return read.size() == 1 ? read[0].text : "";
}
