// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#pragma once
#include <climits>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vars.hpp"

enum class FileType { none, msbuild, solution, cmake, presets, globaljson, tools, unreal, xcode, scheme, swiftpins, swiftsources, swiftpackage, vcpkg, lock, tasks };
FileType fileType(const std::string& path);
// Is it read whatever stands in it? A .cs file is not, see projectInCode().
bool buildFile(const std::string& path);
// A project file of Eclipse, Keil and others, or an old one of Visual Studio, which shares its type with MSBuild but nothing else
bool olderProject(const std::string& path);
// The same names as git patterns
std::vector<std::string> buildFilePatterns();

struct Command {
    enum class Class {
        run,       // starts a program
        download,  // fetches something the build then uses
        files      // cmake -E copy and the like, plain file work
    };
    // What has to be known before a reader can judge it
    enum class Need {
        nothing, program, address, source,
        list,     // is there a COMMAND in the variable?
        outside,  // does the path leave the repository, or name a file we do not read?
        options,  // is there an option among them that loads something, once the variables are filled in?
        value,    // does anything here set the variable?
        script,   // does the CMake code written to a file start anything once its variables are filled in?
        place,    // does the folder for a product or an SDK, or the file that is written, turn out to be one that counts?
        handed    // is there a property among them that starts something, once the variables are filled in?
    };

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
    std::string target = {};     // the target it belongs to, when that one waits for somebody to name it
    std::string package = {};    // for a folder that only counts when find_package asks for this package
    bool built = true;           // whether the build folder is outside as well
    int function = -1;           // the CMake function it stands in
    bool unknown = false;
    std::vector<std::string> notes = {};
    Values values = {};         // the variables it uses, filled in once all files are read
    std::set<std::string> targets = {};  // those of Xcode that run it
    std::string from = {};     // what the file that is written is made from. Set when it counts as well under a name that build code has.
    std::string matters = {};  // for a call of a wrapper: the arguments that end up in the command
    bool again = false;        // only seen when the variables of the file were filled in first, see readAgain()
    std::string within = {};   // the MSBuild target around it, whoever starts that one
    std::string by = {};       // for a call of a wrapper: the kind of the command in it
    // When it runs in a project that is built for the first time, filled in by tellWhen()
    enum class When { opened, configured, built, asked, setting };
    When when = When::built;
};

// A target of MSBuild, with what makes it run and what it runs
struct BuildTarget {
    std::string name, hooks, depends, condition;  // hooks: BeforeTargets and AfterTargets. depends: also those it calls
    std::set<std::string> tasks = {};             // in lower case
};

// A CMake function or macro
struct Function {
    // cmake_parse_arguments(<prefix> <options> <one> <multi> <arguments>), as written
    struct Parse {
        std::string prefix, options, one, multi;
        size_t from = 0;  // the first argument it looks at
        bool again = false;  // it only looks at what the one before with this prefix did not know
        int line = 0;
    };
    std::string name;
    std::vector<std::string> params;
    std::vector<Parse> parses;
    int line = 0, end = INT_MAX;
    bool macro = false;
};
struct Call {
    std::string name;
    std::vector<std::string> args;
    int line = 0;
    int function = -1;
    std::string condition;
    bool again = false;  // the same call with a keyword that was in a variable
};
// A package a project asks for, or a .NET tool
extern const char* const withoutBuild;  // behind the version of a package whose build files are left out
struct Package {
    std::string name, version;
    int line = 0;
    bool adds = true;  // otherwise the line only gives a version to a package that another line adds
    std::vector<std::string> commands = {};  // what a tool is called by
    std::string from = {};  // Swift or vcpkg, otherwise it is from NuGet
    std::string key() const;
};
// What packages.lock.json says about a package
struct Locked {
    Package package;
    std::string content;
    bool named = false;  // by a project
};
// Where a build gets a project from and which version of it, both as they are written
struct Pin {
    std::string name, address, version;
    int line = 0;
};
struct Link {
    std::string target;     // what include() or Import names, variables and all
    int line = 0;
    std::string condition = {};
    bool below = false;     // add_subdirectory, whose variables stay there
    bool above = false;     // the next file of that name in a folder further up
    std::string targets = {};  // the task that builds the project asks for these, and nothing else is known about it
    bool apart = false;     // a solution or a workspace, which only says that the project is built. The path starts in its folder.
    bool hands = false;     // only says that properties are set for that project
    bool seen = false;      // only says that the variables of that file count here
    bool late = false;      // in a function, or kept for the end of the folder, so the line says nothing about the order
};

// A statement of CMake with a variable where a word such as DOWNLOAD or the name of a setting could stand. Other files or a call can say which.
struct Open {
    struct Arg {
        std::string text;
        bool quoted = false, bracket = false;
    };
    std::string name;
    std::vector<Arg> args;
    std::set<std::string> names;  // those variables
    int line = 0, function = -1;
    std::string condition;
};

// One file on its own, before anything is looked up in other files
struct Extracted {
    std::vector<Command> commands = {};
    Vars vars = {};
    std::vector<Value> cache = {};  // cache variables a preset gives to the CMake files
    std::vector<Link> links = {};
    std::vector<Function> functions = {};
    std::vector<Call> calls = {};
    std::vector<Open> open = {};
    std::vector<Package> packages = {}, tools = {};
    std::vector<Pin> pins = {};
    std::vector<BuildTarget> targets = {};
    std::vector<Locked> locked = {};
    // files that a function makes from others, and out of what
    struct Placed {
        int function = -1;
        std::string to, from;
    };
    std::vector<Placed> placed = {};
    std::set<std::pair<int, std::string>> made = {};  // CMake code that a function writes, and where. It is read like the rest of the function.
    std::set<std::string> sought = {};  // what find_package asks for, in lower case
    std::string error = {};  // set when the file could not be read, so nothing in it was checked
    int errorLine = 0;
    size_t around = 0;       // how much text the conditions and targets of its commands take
    // Each command keeps the conditions around it. False when that gets too much, and the file counts as not read to its end then.
    bool room(size_t more) {
        if ((around += more) <= (64u << 20)) return true;
        cut = "the conditions around its commands are too long to keep for each of them";
        return false;
    }
    std::string cut = {};    // set when a part of it would take too much memory to follow. What was found still counts
    bool notScript = false;  // a template such as config.h.cmake that CMake itself could not run
    bool other = false;      // a .json file that turned out not to hold CMake presets
    // variables that the file uses and does not set, by their keys. When another file has a word for one of them, the text is read once more with it.
    std::set<std::string> asks = {};
    std::shared_ptr<const std::string> raw = {};
    mutable std::map<std::string, std::shared_ptr<const Extracted>> with = {};  // what came out, by those values
};

Extracted extract(const std::string& path, const std::string& raw);
Extracted extractMsbuild(const std::string& text);
Extracted extractResponseFile(const std::string& text);
Extracted extractSolution(const std::string& text);
Extracted extractCmake(const std::string& path, const std::string& text);
// The commands of such a statement, once its variables have these values
std::vector<Command> readOpen(const Open& o, const std::map<std::string, std::string>& values, bool port);
Extracted extractPresets(const std::string& path, const std::string& text);
Extracted extractGlobalJson(const std::string& text);
Extracted extractTools(const std::string& text);
Extracted extractUnreal(const std::string& text);
Extracted extractUnrealXml(const std::string& path, const std::string& text);
Extracted extractTasks(const std::string& text);
Extracted extractLaunch(const std::string& text);
Extracted extractEnvironment(const std::string& text);  // .env

// What a file gives to its variables, one value of each. In the first turn only plain words, which can be one that a command looks for,
// then the first value of each and so on.
class KnownValues {
public:
    static constexpr size_t front = 5;  // this many from the start, and two from the end
    KnownValues(const Vars& vars, size_t turn, const std::string& open, const std::string& close) : vars(vars), turn(turn), open(open), close(close) {}
    // Puts them in their place. False when there is none. A value in quotes loses them, unless they are needed to tell where it ends.
    bool fill(std::string& text, bool quotes = false);
    bool over = false;  // there was more to fill in than anybody writes, and the rest was left as it is

private:
    const Value* choose(const std::string& name, const std::string& how);
    const Vars& vars;
    size_t turn;
    std::string open, close;  // ${ and }
    std::map<std::string, const Value*> chosen = {};
    size_t grown = 0;
};
// Reads a file a few times more with that done, and keeps what was not seen before. read gives false when it changed nothing.
// known: with the values of other files in it as well, those for asks
void readAgain(Extracted& out, const std::string& open, const std::string& close, const std::function<bool(KnownValues&, Extracted&)>& read, const Vars* known = nullptr);
// The same for a file that asks for them, and what a value has to look like for that
void cmakeAgain(Extracted& out, const std::string& path, const Vars& known);
void msbuildAgain(Extracted& out, const Vars& known);
bool wordOfCmake(const std::string& value);
bool wordOfMsbuild(const std::string& value);
// One configuration for the debugger of VS Code or Visual Studio: what it starts apart from the program that is debugged
struct Debugger {
    struct Part {
        std::string text;
        std::vector<std::string> words = {};
        int line = 0;
    };
    std::function<void(const std::string& kind, const std::string& what, int line, const char* note)> add = {};
    std::string type = {};
    std::map<std::pair<std::string, std::string>, Part> parts = {};  // by the system and the name of the field
    std::vector<std::pair<std::string, std::pair<std::string, int>>> environment = {};
    std::vector<std::pair<std::string, int>> files = {};  // with more of the environment
    // at: the way to the value inside of the configuration
    void read(const std::vector<std::string>& at, const std::string& v, int line);
    void done();
};
// The lines of a .cs file that is built without a project, "#:property X=y"
bool projectInCode(const std::string& path, const std::string& raw);
Extracted extractCsharp(const std::string& text);
Extracted extractOlder(const std::string& path, const std::string& text);
Extracted extractLock(const std::string& text);
Extracted extractXcode(const std::string& text);
Extracted extractXcconfig(const std::string& text);
Extracted extractScheme(const std::string& path, const std::string& text);
Extracted extractWorkspaceSettings(const std::string& text);
Extracted extractSwiftPackage(const std::string& text);
Extracted extractSwiftPins(const std::string& text);
Extracted extractSwiftSources(const std::string& text);
Extracted extractVcpkg(const std::string& path, const std::string& text);

// The address of a repository without .git or a slash at its end
std::string repository(std::string url);
// Does a property function change the name of the file in this path?
bool rewrittenName(const std::string& path);
// A file name that build code would not be looked for in
bool unreadName(const std::string& path);
bool scriptName(const std::string& path);
// Is this an operation of "cmake -E" that only works on files?
bool fileOperation(const std::string& word);
// Is this program one of the project, or in another place where it does not come with the system or a tool?
bool ownProgram(const std::string& path);
// Does an option of "go build" or "go test" start something else, or take other files?
bool goStarts(const std::string& options);
// A script for OpenOCD that does not come with it
bool ownScript(const std::string& name);
// Does this command for lldb or gdb start a program, run a script or load code?
bool debuggerStarts(const std::string& command);
// A keyword of add_custom_command or ExternalProject_Add
bool commandWord(const std::string& t);
// Could this word start something, or reach outside the project, when a shell sees it?
bool shellWord(const std::string& t);
// The words of a command line that say what runs: the program, the one behind "cmake -E env", the script of an interpreter
std::vector<std::string> deciding(const std::vector<std::string>& line);
// CMake variables and properties that name a compiler, a launcher or a checker run next to it
bool toolName(const std::string& variable);
bool packageCommand(const std::string& variable, const std::string& value);
// The same, and what brings in more CMake code or other sources
bool buildSetting(const std::string& variable);
// The same for environment variables. Some only count with certain values, RUSTFLAGS when it names a linker.
bool environmentSetting(const std::string& variable, const std::string& value);
// Folders of the user, those the system starts programs from, and the hooks of git, as a project of Xcode writes them
bool startedFolder(const std::string& folder);
// The home folder and the hooks of git, as CMake and MSBuild write them
bool runsThere(const std::string& path);
// $([System.IO.Path]::Combine('a', 'b')) is a/b, and $([System.Environment]::GetEnvironmentVariable('X')) is $(X)
std::string plainPath(std::string path);
// What .Replace('a', 'b').Trim() and the like make of a value. False when one of them is not known here.
bool propertyFunctions(std::string& value, const std::string& calls);
// Does this option hand ilc, the compiler for native code in .NET, a library to load or a file with more options?
bool compilerForNative(const std::string& option);
// Does this option of MSBuild write a log or a result to where something else runs it?
bool logsThere(const std::string& option);
// Is this a file for vcpkg: a portfile, a triplet or what a port brings for others?
bool forPorts(const std::string& path);
// vcpkg_find_acquire_program(PYTHON3) takes what is in the variable already, and the helpers for a port start it
bool portProgram(const std::string& variable);
// Does this option of Meson name a file that can pick other programs?
bool mesonFile(const std::string& option);
// Files that MSBuild and make look for by themselves
bool pickedUp(const std::string& path);
// The folder .git itself, which counts when something is put into it
bool gitFolder(const std::string& path);
// python, bash and the like, by the last part of its path in lower case
bool interpreter(const std::string& name);
// Is this value of SDKROOT a folder that did not come with Xcode?
bool sdkFolder(const std::string& text);
bool javaPlugin(const std::string& options);
bool makeOptions(const std::string& options);
// Folders whose content is used in place of a download
bool sourceFolder(const std::string& variable);
// Options for pkg-config that bring in other .pc files
bool pkgConfigOptions(const std::string& options);
// An SDK for C# projects that is not from Microsoft
bool ownSdk(const std::string& name);
// Build settings of Xcode that name a compiler or another tool
bool xcodeTool(const std::string& setting);
// CMake variables with a program that a find module starts
bool moduleProgram(const std::string& variable);
// CMake variables with folders in which packages, modules and what belongs to them are looked up
bool searchFolder(const std::string& variable);
// The package that find_package looks for in this variable first, b for b_DIR and b_ROOT, or nothing
std::string packageOf(const std::string& variable);
// MSBuild properties that swap a tool or bring in more build code, in lower case
bool toolProperty(const std::string& property);
// Those that say where packages come from
bool packageSource(const std::string& property);
// One of these, or a build event
bool startingProperty(const std::string& property);
// The names in "a=b;c=d" that mean something for the project that is built with them, with their values
std::vector<std::pair<std::string, std::string>> handedProperties(const std::string& list);
// An argument for make, qmake or MSBuild that names another compiler, shell, makefile or build event
bool nativeSetting(const std::string& option);
// Options for vcpkg that bring in other build scripts or finished packages
bool vcpkgOptions(const std::string& options);
// Does this setting turn off the check of certificates?
bool uncheckedSetting(const std::string& variable, const std::string& value);
// A generator toolset for Visual Studio that brings its own MSBuild files
bool ownToolset(const std::string& toolset);
// The options in a text that load a plugin into the compiler or pick another linker.
// flags: the text is for the compiler or linker for sure, so that short options can be told too.
std::vector<std::string> loadingOptions(const std::string& text, bool flags = false);
// The same with those of the Swift compiler, for a text that holds nothing but options
std::vector<std::string> swiftOptions(const std::string& text);
// Is this a variable or property whose text CMake puts into the command line as it is?
bool rawFlags(const std::string& name);
// Would a shell start something else when it reads these flags?
bool shellInFlags(const std::string& flags);
// "x with a|b -> c" without the pattern, which is no part of a value
std::string withoutPatterns(const std::string& text);
