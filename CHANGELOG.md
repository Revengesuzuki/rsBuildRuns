# Changelog

Older versions are described on the [release page](https://github.com/Revengesuzuki/rsBuildRuns/releases).

## 3.1.0, 1 January 2027

Only corrections. There is no new option. The first one matters most: a pull request could use it to hide a command.

In CMake files:

- After a semicolon in a plain word, `[[` was taken for the start of a text in brackets. CMake does not do that, so in `set(X a;[[)` everything up to the next `]]` ran and was not listed.
- `COMMENT a"b;COMMAND;sh;x.sh"` and `COMMENT a"#"COMMAND sh x.sh` have a command in them for CMake, and were taken for a comment. Words are taken apart the way CMake does it now.

With `--dependencies`:

- Of a `GIT_REPOSITORY` and a `URL` in the same call, the first was looked into. CMake takes the one from git, so a harmless address in front could hide the other.
- When CMake or `.gitmodules` is told two addresses or versions, or two sections are for the same folder, one of them was picked. It is listed as not looked into now.
- The report said that `.gitmodules` was not read when it was.
- When the folder for it could not be set up, a part of it stayed behind.

Everywhere:

- Bytes that are no character in UTF-8, such as a longer way to write a line break, went into the report as they were. They are spelled out like other hidden signs, and so are a few more signs that nobody can see.
- Started with a closed standard input, the program could not read the files and ended with exit code 2. Started with `SIGCHLD` ignored, `--dependencies` would wait until its time was up.
- In a project of Xcode, `\u0062` is no `b`, only `\U0062` is. A backslash at the very end of a settings file of git is no part of the value.
- A failure to write the job summary is mentioned in the log.
- A change that adds entries to the list of accepted commands beside a source file was reported "in 0 build files".
- Two versions of the action in one job: when the second had to compile, CMake refused the folder of the first.

In 20 public projects, read from the first file to the last, the findings are the same as with 3.0.0. In one of them, `-DX="a;b"` is shown as `-DX="a b"` now, as CMake hands it on. An accepted command of that kind needs a new entry.

## 3.0.0, 1 January 2027

When a pull request moves a submodule or a `GIT_TAG`, rsBuildRuns can show what the build of that dependency runs now and did not before. Until now it only said that there is another version.

- `--dependencies`, or `dependencies: true` in the action, fetches both versions and compares their build files. Without it the program uses no network, as before.
- It reads submodules, `FetchContent`, `ExternalProject`, CPM, and archives that GitHub or GitLab makes of a tag or a commit.
- New commands in there fail the check. They can be accepted in `.github/rsbuildruns-accepted.txt`, for that dependency, that address and that version.
- It only goes to github.com, gitlab.com, bitbucket.org and codeberg.org over https, without a password and without your settings of git. Nothing is checked out or started, there is a limit for size and time, and the folder is deleted at the end.
- What could not be looked into is listed with the reason. JSON has `dependencies`.

Without the option, reports are the same as with 2.0.0.

## 2.0.0, 1 January 2027

A command that is fine can be accepted. Until now the check stayed red until the pull request was merged.

- The job summary has an entry for each command. In `.github/rsbuildruns-accepted.txt` on the target branch, it accepts exactly that command. `--format accept` prints the same entries.
- The list is never taken from the pull request. New entries in one are findings themselves, unless it changes nothing else.
- Another argument, variable, folder or condition turns the check red again. So does a changed script or other file in the pull request that the command may use.
- The action asks the target branch without a token each time it runs. Where that is not possible, as in a private repository, it reads the list from the commit that the pull request was merged with for the check.
- `--accepted <file>` takes the list from somewhere else. JSON has `entry` for each finding, `accepted` and `acceptsInAdvance`.

Nothing else is different. A repository without that file gets the same findings as with 1.0.0.

## 1.0.0, 1 January 2027

`rsbuildruns --folder <folder>` lists everything that the build files of a project run or download, for a project that you want to build for the first time. Until now the program could only say what is new between two commits.

- It needs no git and no history. The files are read as they lie there, and nothing is started.
- The list is in the order in which things run: as soon as an editor opens the project, when it is configured, when it is built, and only when somebody asks. Settings that pick a tool come last.
- It lists the settings and hooks of git that start a program, in `.git` and in any other repository among the files. A repository without settings, or with them in another folder than its `HEAD`, is found as well.
- `--format json` has the same with a field `when`.

Also new, for both ways to use it:

- A type library in a `COMFileReference` is reported, because Windows loads it when the project is opened or built.
- A `.suo` file of Visual Studio is named when it is new.
- Files behind a symbolic link that only count as build files under the name of the link are read.
- Many symbolic links in a project with many files, as pnpm makes them, take a fraction of the time.
- More signs that nobody can see are spelled out in a report, such as `U+180E` and the empty Braille pattern.
- `cmake_language(DEFER ID_VAR CALL CALL execute_process ...)` runs the program, and nothing was reported.
- `"CMAKE_TLS_VERIFY": false` without quotes, in a preset or in the settings of VS Code, turns off the check of certificates like `"OFF"`.
- A registry for vcpkg with an empty `path` is reported, and so is an SDK package that starts with `Microsoft.` and has `..` in its name.
- A file for Gradle in an `_UPL.xml` is reported when its name is in a variable of the file.
- A command behind `|` or `&` in compiler flags is reported. So is one behind a `;` when it starts with `~`, `_`, a quote or a variable of the shell. Until now only `;` with a plain name, `&&`, `||` and backticks were.
- CMake hands more than flags to a shell as it stands: the name of a definition, libraries to link, and a `|` between compiler or linker options. A command in there is reported, in `target_compile_definitions`, `target_link_libraries`, `add_compile_options` and their relatives, in the properties behind them, and in `try_compile`.
- `cmake_parse_arguments` outside of a function gives values to settings such as `CMAKE_CXX_COMPILER_LAUNCHER`, and nothing was reported.
- `list(APPEND CMAKE_PREFIX_PATH CACHE a /tmp/x)` was only read up to the word `CACHE`.
- The linker takes `--audi=x` for `--audit=x`. Such short forms are reported like the whole name.
- A file with a value of its own for a variable hid what others say about it. With `if(NOT TOOL) set(TOOL python3)`, a `CACHE` entry or `<Tool Condition="'$(Tool)' == ''">`, a new value in a parent folder, a preset or `Directory.Build.props` was not seen. Neither was one that came in after the file had set its own, from `include()`, an `Import`, `Directory.Build.targets`, `Directory.Build.rsp` or `set(TOOL x PARENT_SCOPE)` in a folder below.
- Another number in an address that a program is given, as in `curl http://${IP}/x`, was only listed as a number.
- Files of a commit that look like a repository were not recognized when `HEAD` among them was a symbolic link to nothing.
- `--folder` lists `gc.recentObjectsHook`, extensions of Git LFS and `instaweb.httpd` in the settings of git.
- A line break in an argument is written out in error messages, so that it cannot start a line with `::` in the log of GitHub.
- A value that a file sets itself hides what others say only where the variable is used behind it. In front of that line, behind a loop or `block()`, in a function that another file calls, or after a macro or a target of another file has run, a new value in another file was not seen.
- What a macro or function is given is followed into the variables it sets for its caller, as in `set_tool(TOOL x)`. So is what a function or a loop has set when it calls another function, includes a file or adds a folder.
- Files that `include()` in a loop, `file(GLOB)`, `find_package` or `<Import Project="x/*.targets" />` bring in count for the variables, and so does the toolchain of a preset. `@X@` in a `.cmake.in` is filled in.
- Properties of targets, global properties and written scripts are seen when a folder below sets them.
- Item lists and their metadata are followed when another file fills them, behind `cmd /c` and `&&`, and as `%(Tool)` without the name of the list. `<MSBuild Properties="X=y">` gives `X` to the project it builds.
- `XslTransformation` with `UseTrustedSettings` or a compiled stylesheet, and `RoslynTargetsPath`, are reported.
- What a macro is given is followed when it hands it on to another one, when a keyword stands there twice, and when it has no keyword. `get_directory_property(x DIRECTORY a DEFINITION X)` reads the variable of that folder.
- What a target gives back to `CallTarget` or the `MSBuild` task is followed, and so are paths that `ConvertToAbsolutePath`, `CombinePath` and `RemoveDuplicates` work out. `AdditionalProperties` count in `<ProjectReference Update="...">` and for all projects in an `ItemDefinitionGroup`.
- A file that comes in because a macro or a loop names it, or because the file that includes it comes in now, is listed with what decides whether an unchanged command runs.
- A parameter of a CMake function has nothing to do with a variable of that name in another function. Neither has a variable that the function sets first. Changes in those were findings before.
- `$(shell ...)` in any name of an MPLAB X, CodeLite or Eclipse project is reported, and a command in a folder or a library of Code::Blocks.
- In the variables of `CMakeSettings.json`, `value` can stand in front of `name`.
- More settings of VS Code are read: the debugger and the switches of the extension for make, options for CPack, and `compilerArgs` and `env` in `c_cpp_properties.json`.
- In `Package.swift`, `a!/b` and a pattern behind `try` or `if` hid what stood behind them in the line.

## 0.25.3, 31 December 2026

- The files of a commit can look like a repository of their own, with `HEAD`, `objects` and settings. When `-C` or `working-directory` named a folder with such files, git read that one instead, and the report could say that nothing was new. The program now stops with exit code 2, and the action does not let git use such a folder. The top folder of a checkout, which is the default, was never affected. Everybody who sets `working-directory` to a folder further down should update.
- A changed variable was not seen when more than 400 others stood behind the same command. The same went for the name of a setting, or the word `DOWNLOAD`, that came from one of more than 200 calls of a function. The limit is now 20,000, and above it the file counts as not read.
- On Windows, a folder or a branch with letters outside the code page of the system was not found.
- When the program is stopped in the middle, git stops with it on Linux and Windows.

## 0.25.2, 31 December 2026

Things that could hide a command:

- CMake takes `CMAKE\_CXX_COMPILER_LAUNCHER` for `CMAKE_CXX_COMPILER_LAUNCHER`, and `cmake_language(CALL execute\_process ...)` runs the program. With a backslash like that in the name of a setting, a property or a called command, nothing was reported.
- NuGet reads `<x:add x:value="...">` in a `nuget.config` like `<add value="...">`. A package source written that way was not reported.
- In a `.cs` file that is built without a project, a `#:` line behind one of the other line ends of C#, such as U+2028, or behind a blank such as U+00A0 was not seen.
- Some programs read an XML file in the encoding its first line names. When the bytes could say something else in that encoding, the file now counts as not read, with exit code 2.

Smaller things:

- A `.cs` file with a million empty comments, or a project with a million letters written as `%65`, took minutes. Now it takes less than a second.
- The finished programs are attached to the release, and the action fetches them.

## 0.25.1, 31 December 2026

- The action compiled itself in the folder of the checked out repository. CMake looks for its own files next to a file named `cmake` in the folder it is started in, so a pull request with such a file, and a few more beside it, could run CMake code of its own in the job. The action now works in the temporary folder of the runner. Everybody who uses the action should update.
- Thirty folders that became links to the top of the repository used up all memory, because each link doubled the number of files. Links are now followed among the real files only, and up to 200,000 names. Above that the result is exit code 2.
- A folder named after the CMake or MSBuild variable for the current folder made the check run without an end.
- A few thousand commands with other conditions, other folders or very long arguments, and long lists of packages or .NET tools took minutes or all memory. Now they take seconds.
- When a comparison takes more than ten minutes or 4 GB of memory, the program stops, says that nothing was checked and exits with 2.

## 0.25.0, 31 December 2026

Things that could hide a command:

- A symbolic link with `..` behind another link was looked for in the wrong folder. A link that goes through a changed link counts as changed now.
- When a package source went away in the same change, a new address behind a variable of the others was not reported.
- A project with an ending such as `.wixproj` was skipped when an XML instruction with a `>` in it stood in front.
- A broken `.vscode/settings.json` gives exit code 2, whatever is in it. The editor reads what it can of such a file.
- A `cmake_parse_arguments` with an empty number stopped the whole check.

Files that are made to use up memory, time or stack:

- Thirty small files of that kind are part of the tests. With 0.24.1 twenty of them ran out of memory, crashed, stopped with an error or did not end within 40 seconds. Now each ends, the slowest after eleven seconds, with what was found and exit code 1 or 2.

Smaller things:

- One changed link no longer turns an unrelated new link into findings.
- A note about a switched off package source no longer ends up at another one.
- The name of a folder is shown as plain text in the job summary.
- A finished program that does not start is removed, so that the action takes the one it compiles.

## 0.24.1, 31 December 2026

- On Windows, a `git.exe` in the top folder of the checked out repository could be started instead of the installed git. So could one next to the program, and on every system one in a folder that `PATH` names as `.` or leaves empty. Git is now looked for in the whole folders of `PATH` only and started by its full path. Everybody who uses rsBuildRuns on Windows should update.
- When no folder in `PATH` has git, the program says so and exits with 2, as before.
