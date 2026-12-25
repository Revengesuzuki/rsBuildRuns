// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <string>
#include <vector>

#include "vars.hpp"

enum class FileType { none, msbuild, cmake, presets, unreal };
FileType fileType(const std::string& path);
// The same names as git patterns
std::vector<std::string> buildFilePatterns();

struct Command {
    enum class Class {
        run,       // starts a program
        download,  // fetches something the build then uses
        files      // cmake -E copy and the like, plain file work
    };
    // What has to be known before a reader can judge it
    enum class Need { nothing, program, address, source };

    std::string file = {};
    std::string kind;  // where it was found: PreBuildEvent, execute_process, ...
    std::string text;
    int line = 0;
    std::string folder = {};  // where it runs, when the file says so
    int folderLine = 0;
    Class cls = Class::run;
    Need need = Need::nothing;
    std::string decides = {};    // the part of the text that need is about
    std::string condition = {};  // the conditions around it
    int function = -1;           // the CMake function it stands in
    bool unknown = false;
    std::vector<std::string> notes = {};
    Values values = {};         // the variables it uses, filled in once all files are read
    std::string matters = {};  // for a call of a wrapper: the arguments that end up in the command
};

// A CMake function or macro
struct Function {
    std::string name;
    std::vector<std::string> params;
    std::vector<std::string> prefixes;  // from cmake_parse_arguments
    int line = 0;
    bool macro = false;
};
struct Call {
    std::string name;
    std::vector<std::string> args;
    int line = 0;
    int function = -1;
    std::string condition;
};
// A NuGet package a project asks for
struct Package {
    std::string name, version;
    int line = 0;
};
struct Link {
    std::string target;  // what include() or Import names, variables and all
};

// One file on its own, before anything is looked up in other files
struct Extracted {
    std::vector<Command> commands = {};
    Vars vars = {};
    std::vector<Link> links = {};
    std::vector<Function> functions = {};
    std::vector<Call> calls = {};
    std::vector<Package> packages = {};
    std::string error = {};  // set when the file could not be read, so nothing in it was checked
    int errorLine = 0;
    bool notScript = false;  // a template such as config.h.cmake that CMake itself could not run
    bool other = false;      // a .json file that turned out not to hold CMake presets
};

Extracted extract(const std::string& path, const std::string& raw);
Extracted extractMsbuild(const std::string& text);
Extracted extractCmake(const std::string& path, const std::string& text);
Extracted extractPresets(const std::string& path, const std::string& text);
Extracted extractUnreal(const std::string& text);

// Could this word start something, or reach outside the project, when a shell sees it?
bool shellWord(const std::string& t);
// CMake variables and properties that name a compiler, a launcher or a checker run next to it
bool toolName(const std::string& variable);
