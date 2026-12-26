// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include <map>

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

Extracted extractUnreal(const std::string& text) {
    Extracted out;
    // the plugins it names, and whether it is one that has to be named
    struct Plugin {
        std::string name;
        int line = 0;
        bool on = true;
    };
    std::map<int, Plugin> plugins;
    bool waits = false;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() == 2 && (lower(at[0]) == "additionalplugindirectories" || lower(at[0]) == "additionalrootdirectories")) {
            // plugins bring build steps of their own, those in the repository are read
            Command c;
            c.kind = at[0];
            c.text = c.decides = tidy(v);
            c.line = line;
            c.need = Command::Need::outside;
            out.links.push_back({c.text, line, "", true});
            if (!c.text.empty()) out.commands.push_back(std::move(c));
            return;
        }
        // a version, an id, or the folder of an engine
        if (at.size() == 1 && lower(at[0]) == "engineassociation" && v.find_first_of("/\\") != std::string::npos) {
            Command c;
            c.kind = at[0];
            c.text = c.decides = tidy(v);
            c.line = line;
            c.notes.push_back("the engine and its build tool are taken from this folder");
            out.commands.push_back(std::move(c));
            return;
        }
        if (at.size() == 3 && lower(at[0]) == "plugins" && lower(at[2]) == "name") {
            plugins[j.nth[1]].name = v;
            plugins[j.nth[1]].line = line;
            return;
        }
        for (size_t k = 0; k < at.size(); ++k) {
            const std::string n = lower(at[k]);
            // PreBuildSteps, PostBuildSteps and what an engine may call its others
            if (n != "prebuildsteps" && n != "postbuildsteps" && (k || !endsWith(n, "steps"))) continue;
            Command c;
            c.kind = at[k] + (k + 1 < at.size() && !at[k + 1].empty() ? " " + at[k + 1] : "");
            c.text = tidy(v);
            c.line = line;
            if (const size_t pad = longestPadding(v); pad >= 40)
                c.notes.push_back(std::to_string(pad) + " blanks in a row push part of it out of view");
            if (!c.text.empty()) out.commands.push_back(std::move(c));
            return;
        }
    }};
    j.onOther = [&](const std::vector<std::string>& at, const std::string& v, int) {
        if (at.size() == 3 && lower(at[0]) == "plugins" && lower(at[2]) == "enabled") plugins[j.nth[1]].on = v == "true";
        else if (at.size() == 1 && lower(at[0]) == "enabledbydefault") waits = v == "false";
    };
    if (!j.file()) {
        out.commands.clear();
        out.error = j.error;
        out.errorLine = j.line;
        return out;
    }
    for (auto& [n, p] : plugins) if (!p.name.empty()) out.links.push_back({p.name + ".uplugin", p.line, p.on ? "" : "switched off"});
    if (waits) for (auto& c : out.commands) c.condition = "only when something switches the plugin on";
    return out;
}
