// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <chrono>
#include <functional>
#include <string>
#include <utility>

#include "compare.hpp"
#include "git.hpp"

// What a new version of a dependency brings. This is the one part that uses the network, and only when somebody asks for it.
// The address, the name and the version come from whoever wrote the change, so:
// - only https, and only the hosts that are listed in dependencies.cpp. The address is put together anew from its parts.
// - a version is a commit id or a plain word, and git only ever gets the id that the host has for it
// - git knows no password and cannot ask for one, and follows no redirection
// - all of it lies in a folder of its own that is deleted again, also when this program is stopped
// - objects are read from there. Nothing is checked out, and no submodule or hook of it counts.

// https://host/owner/name when this is the address of a repository on one of the known hosts, otherwise nothing
std::string knownAddress(const std::string& address);
// The repository and the version behind the address of an archive that such a host makes. Nothing when it is none.
std::pair<std::string, std::string> behindArchive(const std::string& address);
// Can this be the name of a tag or a branch, with nothing in it that git takes for something else?
bool plainVersion(const std::string& version);

struct Way {
    // where a known address leads, for the tests
    std::function<std::string(const std::string&)> to = [](const std::string& known) { return known; };
    std::string protocol = "https";
    size_t megabytes = 150;                // for one of them
    std::chrono::seconds one{60}, all{240};
    size_t most = 20;
};

// Before the program does anything else: when it is stopped, the folder is deleted first
void deleteWhenStopped();
// The addresses of submodules, from .gitmodules in both versions
void findModules(Git& git, const std::string& from, const std::string& to, Report& r);
// Puts Report::dependencies in the place of Report::bumps. accepted: as for check().
// After that git in this process no longer knows the settings of the user.
void lookInto(Report& r, const std::string& accepted, const Way& way = {});
