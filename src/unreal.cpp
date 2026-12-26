// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "command.hpp"
#include "json.hpp"
#include "text.hpp"

Extracted extractUnreal(const std::string& text) {
    Extracted out;
    Json j{text, [&](const std::vector<std::string>& at, const std::string& v, int line) {
        if (at.size() == 2 && (lower(at[0]) == "additionalplugindirectories" || lower(at[0]) == "additionalrootdirectories")) {
            // plugins bring build steps of their own, those in the repository are read
            Command c;
            c.kind = at[0];
            c.text = c.decides = tidy(v);
            c.line = line;
            c.need = Command::Need::outside;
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
        for (size_t k = 0; k < at.size(); ++k) {
            const std::string n = lower(at[k]);
            if (n != "prebuildsteps" && n != "postbuildsteps") continue;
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
    if (!j.file()) {
        out.commands.clear();
        out.error = j.error;
        out.errorLine = j.line;
    }
    return out;
}
