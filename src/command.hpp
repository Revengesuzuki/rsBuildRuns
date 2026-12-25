// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <map>
#include <string>
#include <vector>

#include "vars.hpp"

struct Command {
    enum class Class {
        run,       // starts a program
        download,  // fetches something the build then uses
        files      // cmake -E copy and the like, plain file work
    };
    std::string file;
    std::string kind;  // where it was found: PreBuildEvent, execute_process, ...
    std::string text;
    int line = 0;
    Class cls = Class::run;
    bool unknown = false;  // the program or address cannot be worked out from this file
    std::vector<std::string> notes;
    std::map<std::string, std::vector<Value>> values;  // the variables it uses
};

struct Extracted {
    std::vector<Command> commands;
    std::string error;  // set when the file could not be read, so nothing in it was checked
    int errorLine = 0;
    bool notScript = false;  // a template such as config.h.cmake that CMake itself could not run
};

enum class FileType { none, msbuild, cmake, unreal };
FileType fileType(const std::string& path);
// The same names as git patterns
std::vector<std::string> buildFilePatterns();

Extracted extract(const std::string& path, const std::string& raw);
Extracted extractMsbuild(const std::string& path, const std::string& text);
Extracted extractCmake(const std::string& path, const std::string& text);
Extracted extractUnreal(const std::string& path, const std::string& text);
