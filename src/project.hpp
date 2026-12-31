// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "command.hpp"

// All build files of one version
struct Snapshot {
    struct File {
        std::string path;
        std::shared_ptr<const Extracted> read;
    };
    std::vector<File> files;
    // the names of all other files, sorted
    std::shared_ptr<const std::vector<std::string>> others = {};
};

// The arguments of a CMake function that end up in one place
struct Reach {
    bool all = false;             // any argument can end up there
    std::set<size_t> params;      // otherwise these
    size_t rest = SIZE_MAX;       // and everything from here on
    std::set<std::string> names;  // and what follows these keywords
    bool any() const { return all || !params.empty() || rest != SIZE_MAX || !names.empty(); }
    bool operator==(const Reach&) const = default;
};
// What cmake_parse_arguments looks for
struct Keywords {
    std::set<std::string> options, one, multi;
    std::set<std::string> later;  // options that are looked for in what is left over
    size_t from = 0;
    bool operator==(const Keywords&) const = default;
};
// A CMake function that hands its arguments to a command
struct Wrapper {
    std::string where;         // file:line of the command inside it
    std::string kind;          // execute_process, file(DOWNLOAD), ...
    Command::Class cls = Command::Class::run;
    Reach program;             // what decides which program runs, or the address
    Reach folder;              // where it runs
    Reach name;                // only the name of a .cmake file in the build folder
    Reach text;                // the whole command, with its folder
    Keywords keywords;
};
using Wrappers = std::map<std::string, std::vector<Wrapper>>;

// A condition and the file it is written in
struct Gate {
    std::string file, condition;
};

// Looks things up across files: a variable set in a parent folder, a property from Directory.Build.props
class Project {
public:
    explicit Project(const Snapshot& s);

    int find(const std::string& path) const;
    size_t size() const { return files.size(); }
    // Does one of these files bring this one in?
    bool enteredFrom(int file, const std::set<int>& from) const {
        for (auto& e : entries[static_cast<size_t>(file)]) if (from.count(e.from)) return true;
        return false;
    }
    const std::string& path(int f) const { return files[static_cast<size_t>(f)].path; }
    FileType typeOf(int f) const { return types[static_cast<size_t>(f)]; }
    const Extracted& read(int f) const { return *files[static_cast<size_t>(f)].read; }

    // Files whose variables this one can see, itself not included
    const std::vector<bool>& seen(int file);
    // Does a CMakeLists.txt bring this file in, or is it one?
    bool configured(int file);
    // Files that can see one of these, and these themselves
    std::vector<bool> seeing(const std::set<int>& these) const;
    // Everything the text depends on. With program only what decides which program runs, not its arguments.
    Values behind(int file, const std::string& text, bool program = false);
    // What decides whether this command runs at all: the conditions around it and around the files that bring its file in
    std::vector<Gate> gates(int file, const Command& c) const;
    // The variables in such conditions. Files that are not here are left out.
    Values behind(const std::vector<Gate>& gates);
    // Who names the target or function the command stands in, and who brings this file in
    Values callers(int file, const Command& c);
    Wrappers wrappers();
    // The text with the values of its variables in it, one for each way to fill it in
    std::set<std::string> filled(int file, const std::string& text);
    // The commands of one file with their values, and the calls of these wrappers
    std::vector<Command> commands(int file, const Wrappers& w);
    // The commands that statements of this file turn into with what other files, a preset or a call put into their variables
    const std::vector<Command>& opened(int file);
    // The files of the libraries in a program that the build makes and this command starts
    std::set<std::string> libraryFiles(int file, const Command& c);
    // Was there more behind the commands of this file than can be followed?
    bool cut(int file) const { return over.count(file) > 0; }

private:
    void index();
    bool readWithOthers();
    void wait(const Extracted& e, int file, const Command& c);
    void connect();
    void spread(const std::vector<std::vector<int>>& to, std::vector<bool>& found, std::vector<int> todo) const;
    std::vector<int> target(int from, const std::string& name) const;
    int below(int from, const std::string& folder) const;
    std::string asked(int file, const std::string& condition) const;
    const std::vector<Value>& lookup(int file, const std::string& name);
    // Files with commands that have more values behind them than can be kept
    std::set<int> over;
    size_t kept = 0;
    std::string unresolved(int file, const std::string& text, std::set<std::string>& done, const Function* fn);
    std::vector<Value> inside(int file, const Function& fn, const std::string& name) const;
    bool keywords(int file, const Function& fn, Keywords& k) const;
    Reach reach(int file, const Function& fn, const std::string& text, bool program, const Keywords* k) const;
    bool wraps(int file, const Function& fn, const std::string& decides, const std::string& folder, const std::string& text, const std::string& name, Wrapper& w) const;
    std::string relevant(int file, const Call& c, const Wrapper& w, const Reach& r, bool withNames);
    bool outside(int file, const std::string& path, bool here, bool built = true);
    void giveBack();
    std::vector<std::string> namesIn(int file, const std::string& text);
    void behindNames(int file, Command& c);
    bool unread(int file, const std::string& kind, const std::string& path) const;
    std::string programIn(const std::string& folder) const;
    void judge(int file, Command& c, const Wrappers& w);

    std::vector<Snapshot::File> files;
    std::vector<FileType> types;
    std::shared_ptr<const std::vector<std::string>> others;
    std::vector<std::string> lookedAt;  // those of the others that lie in a bin folder, and .pc files
    std::set<std::string> asksFor;  // what some find_program asks for
    std::unordered_map<std::string, int> byPath;
    std::unordered_map<std::string, std::vector<int>> byName;  // last part of the path, lower case
    std::unordered_map<std::string, std::vector<int>> byPlace;  // folder and last part, the last part in lower case
    std::unordered_map<std::string, std::vector<int>> byTwo;   // the last two parts, lower case
    std::vector<std::vector<int>> includes, users;             // users: who includes it, or its parent folder
    struct Entry {
        int from = -1, line = 0;
        std::string condition;
        std::string targets = {};  // when only these are asked for
    };
    std::vector<std::vector<Entry>> entries;  // where a file is brought in, and when
    std::vector<std::vector<bool>> seenCache;
    // what a file brings in, with the line, for the values that are set there after its own
    std::vector<std::vector<std::pair<int, int>>> brings;  // line, file
    std::vector<std::optional<std::unordered_map<int, int>>> broughtBy;  // file, the last line that leads to it
    const std::unordered_map<int, int>& brought(int file);
    std::vector<bool> inConfigure;
    std::unordered_map<std::string, std::vector<int>> raised;  // variable to the files that set it for the folder above
    std::map<FileType, std::unordered_map<std::string, std::vector<int>>> sets;  // variable to the files that set it
    std::unordered_map<std::string, std::vector<Value>> cache, given;  // given: by a preset
    std::vector<std::unordered_map<std::string, std::vector<Value>>> looked;
    std::vector<std::unordered_map<std::string, std::vector<Value>>> returned;  // set by a function that was given their name
    // functions that put something into a folder they may be given: the function, its file and that folder
    struct Put {
        const Function* function;
        int file;
        std::string to;
        // the same with the values of its variables, and the names that are left in it. Set by landings().
        std::set<std::string> starts = {}, names = {};
    };
    std::map<std::string, std::vector<Put>> putsFiles;
    void passOn();
    std::set<std::string> getsCommand;  // functions that some call hands the word COMMAND
    std::set<std::string> takesList;  // functions that put a list of their own where COMMAND could stand
    // where a call of such a function puts something, with its arguments filled in
    std::set<std::string> landings(int file, const Call& c);
    std::set<std::string> fill(int file, const std::string& text);
    std::unordered_map<std::string, std::set<std::string>> known;  // what filled() gave back before
    // what the calls of a function give to one of its parameters
    std::set<std::string> handedTo(int file, const Function& fn, const std::string& name, int steps, const Call* only = nullptr);  // only: this one call
    const std::vector<std::pair<int, const Call*>>& callsTo(const std::string& name);
    std::map<std::string, std::vector<std::pair<int, const Call*>>> callsOf;  // of the functions with such a statement in them
    bool countedCalls = false;
    std::map<int, std::vector<Command>> openedBefore;
    int deep = 0;                  // filled() inside of itself
    std::set<std::string> sought;  // packages that some find_package asks for
};
