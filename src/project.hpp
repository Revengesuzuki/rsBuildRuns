// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <algorithm>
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
    // Does a preset name one of these files as a toolchain?
    bool toolchain(const std::set<int>& these) const { return std::any_of(these.begin(), these.end(), [&](int f) { return handedFiles.count(f) > 0; }); }
    // Does one of these files set properties for the project that this one belongs to?
    bool handedFrom(int file, const std::set<int>& from) {
        if (typeOf(file) != FileType::msbuild) return false;
        for (int f : handers(file)) if (from.count(f)) return true;
        return false;
    }
    const std::string& path(int f) const { return files[static_cast<size_t>(f)].path; }
    FileType typeOf(int f) const { return types[static_cast<size_t>(f)]; }
    const Extracted& read(int f) const { return *files[static_cast<size_t>(f)].read; }

    // Files whose variables this one can see, itself not included
    const std::vector<bool>& seen(int file);
    // Does a command, a value or a call in this file have one of these words in it, in lower case?
    bool mentions(int file, const std::set<std::string>& words) const;
    // The highest folder above this file with a CMakeLists.txt, and none without one in between
    std::string top(int file) const;
    // Does a CMakeLists.txt bring this file in, or is it one?
    bool configured(int file);
    // Files that can see one of these, and these themselves
    std::vector<bool> seeing(const std::set<int>& these) const;
    // Everything the text depends on. With program only what decides which program runs, not its arguments.
    // in: the function that the text stands in, whose parameters have nothing to do with a variable of that name elsewhere
    Values behind(int file, const std::string& text, bool program = false, int in = -1, int line = INT_MAX);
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
    // include(${m}) and Import Project="a/*.targets", once the variables are known
    bool connectMore();
    std::set<std::string> fromCallers(int file, const Function& fn, const std::string& text);
    std::vector<int> matching(int from, const std::string& pattern) const;
    // The files that a preset hands to CMake, such as a toolchain
    std::set<int> handedFiles;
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
    // Where a file uses a variable, first and last. Only there can what it sets itself hide what others set.
    struct Uses {
        std::unordered_map<std::string, std::pair<int, int>> at = {};
        std::pair<int, int> nested = {INT_MAX, INT_MIN};  // ${a_${b}}, which can be any
    };
    std::vector<std::optional<Uses>> usedAt;
    const Uses& uses(int file);
    std::unordered_map<std::string, std::vector<std::pair<int, const Call*>>> calledBy;  // the calls of each function that some file defines
    bool countedNames = false;
    // From where a file or a function in it is started, over any number of steps. What a function or a loop there has set for itself can be seen in it.
    struct Site {
        int file, function, line;
    };
    struct Sites {
        std::unordered_map<int, std::vector<Site>> in = {};                 // by the file
        std::unordered_map<std::string, std::vector<Site>> given = {};      // by the names of what such a function is given
    };
    std::vector<std::optional<Sites>> startedAt;
    const Sites& sites(int file);
    void countNames();
    int functionAt(int file, int line) const;
    // What a call gives to a parameter, to ARGN or to what cmake_parse_arguments makes of it. Nothing when it gives none.
    static std::optional<std::string> argument(const Function& fn, const std::string& name, const Call& c);
    // The values of what is set to ${X} in a function that is given X, one for each call
    void fromCalls(int file, std::vector<Value>& values);
    std::vector<std::vector<int>> handsTo;  // the files that set properties for this one when they build it
    std::vector<int> handsAny;              // those where nobody can tell which project it is
    std::vector<std::optional<std::vector<int>>> handing;  // the same for a file and for all that bring it in
    const std::vector<int>& handers(int file);
    std::vector<bool> isReached;
    // Does anything that somebody configures or builds lead to this file?
    bool reached(int file);
    std::vector<bool> inConfigure;
    std::set<std::string> askedAbove;  // get_directory_property(x DIRECTORY a DEFINITION X)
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
    bool shortened = false;            // the last fill() stopped before it had tried all values
    std::set<std::string> notAll;      // what filled() gave back too little for
    bool tooMany(int file, const std::string& text) { filled(file, text); return notAll.count(std::to_string(file) + '\x1f' + text) > 0; }
    std::unordered_map<std::string, std::set<std::string>> known;  // what filled() gave back before
    std::unordered_map<std::string, std::vector<std::string>> meant;  // the names that ${a_${b}} can mean
    // what the calls of a function give to one of its parameters
    std::set<std::string> handedTo(int file, const Function& fn, const std::string& name, int steps, const Call* only = nullptr);  // only: this one call
    const std::vector<std::pair<int, const Call*>>& callsTo(const std::string& name);
    std::map<std::string, std::vector<std::pair<int, const Call*>>> callsOf;  // of the functions with such a statement in them
    bool countedCalls = false;
    std::map<int, std::vector<Command>> openedBefore;
    int deep = 0;                  // filled() inside of itself
    std::set<std::string> sought;  // packages that some find_package asks for
};
