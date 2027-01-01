# Working notes

For whoever picks this up next. The README says what the program does, this says why it is built that way and what is left.

## State

3.1.0. Its tests pass on Linux, Windows and macOS. The finished programs come from a run of CI with `all` switched on. Their lines go into `downloads.txt` before the tag is set, and the workflow "Attach packages" adds the same files to the release. The repository is public since 31 December 2026. Versions go up in order. 1.0.0, 2.0.0 and 3.0.0 each bring one large thing that somebody who uses the program notices. Fixes, checks and texts get a small number.

## How it goes together

1. `git.cpp` lists what changed and reads files as git objects. Nothing is checked out. It starts git by its full path, found in the whole folders of `PATH`: `CreateProcessW` with a bare name would first try the folder of the program and the one it runs in, which is the repository. `ownRepository()` refuses a folder whose files look like a repository inside of another one: on its way up git takes the first it finds, with the settings in it. `safe.bareRepository` does the same in the action, but git knows that one only since 2.38.
2. `xml.cpp` with `msbuild.cpp`, `cmake.cpp`, `presets.cpp`, `globaljson.cpp`, `dotnettools.cpp`, `unreal.cpp`, `xcode.cpp`, `swiftpackage.cpp`, `packages.cpp`, `csharp.cpp`, `tasks.cpp` and `older.cpp` (project files of Eclipse, Keil and others as well) read one file each and know nothing about other files.
3. `project.cpp` holds all build files of one version. It follows variables across files and finds the CMake functions that hand their arguments to a command.
4. `compare.cpp` compares two such versions, `report.cpp` prints the result, `check.cpp` ties it to git.

5. `accept.cpp` writes the entry for a finding, and the second `check()` in `check.cpp` sorts out those that the target branch accepts.

6. `dependencies.cpp` fetches two versions of a dependency and gives them to `check()` like any other repository. `Git::online()` is the only place that lets git use the network. `compare()` says which dependencies have another version, from `Extracted::pins`.

7. `folder.cpp` puts the files of a folder in the place of git, as if all of them were new. `when.cpp` says when each command runs.

## Plan

**1.0.0, `--folder`.** Campaigns that hide a command in the project files of a whole repository go on, and the program could not help there: with one commit there is nothing to compare. Other scanners that were found look for suspicious words in single files. None of them follows variables from file to file, reads CMake as well as MSBuild, or says when a command runs. It does not judge, for the same reason as before.

**2.0.0, saying yes.** A pull request with a command that is fine stayed red until it was merged. Somebody with the right to do so can accept exactly the commands that were shown, without a token for the action, and another command after that turns it red again. Apps that ask for an approval of the whole pull request exist, and package managers for JavaScript keep a list of packages that may run scripts. Nothing was found that does it for single commands of CMake or MSBuild.

**3.0.0, what a new version brings.** When a pull request moves a submodule or a `GIT_TAG`, only that was reported. What the build of that dependency runs now and did not before is the question behind it. Before it was written, somebody looked for a maintained tool that does this. The dependency review of GitHub compares versions with known vulnerabilities and licenses. Depdive, from a study of 2022, asks whether the changes in a package of Cargo, npm, PyPI or RubyGems were reviewed. Actions that raise a `GIT_TAG` do not look at what is in it. Nothing was found that lists new build commands of a dependency for CMake or submodules. That was a short search with two queries.

How it is kept from doing harm, and `tests/dependencies.cpp` tries each of these:

- `knownAddress()` takes an address apart and puts it together anew. Whatever is left cannot be an option, another protocol or another host. `plainVersion()` does the same for names.
- A name is looked up with `ls-remote` first, and then only the id is fetched. When a tag and a branch have the same name and are not the same, CMake and this program could take different ones, so it is not looked into.
- `Git::forget()` gives git an empty home folder. Otherwise it would read `.netrc`, which can hold a password, and settings that start programs. The settings of the system still count, because Git for Windows keeps its certificates there. What could hurt in them is set on the command line.
- Commits and trees come first, without any file. Then the build files are fetched by their ids, a few hundred in most projects.
- `deleteWhenStopped()` blocks the signals before there is another thread and waits for them in one of its own. On Windows a console handler does that. `limit()` calls `putAway()` before it ends the program. After `SIGKILL` the folder stays. In the action it lies in the folder that the runner empties.
- `http.followRedirects` is off, so a renamed repository counts as gone.

**3.1.0, the last one with a list.** All source files were read once from the first line to the last, and every fault found got a test that fails with 3.0.0. No feature is planned after this. What is known and stays as it is:

- Scripts made by `configure_file()` are not read, so a variable in the template is not followed.
- Other tasks of MSBuild that work something out of what they are given, and projects that give something back to the `MSBuild` task of another one.
- Nothing says that an old entry in the list of accepted commands is no longer needed, and many commands of a copied project need one entry each.
- `--dependencies`: a renamed repository counts as gone, the start of a commit id is not looked up, and Swift packages, registries of vcpkg and a submodule that only gets another address are not compared. Commands for the tests and documentation of a dependency stand beside those that the project really starts. Private dependencies are left out, since the action has no way to hand over a token.
- A command in a folder that was there but could not be reached, and now can, is listed and not counted, over any number of steps. `gates` and `callers()` see it.

## Decisions

- Two values for one thing in `.gitmodules`: git 2.43 takes the last one, and of two sections for the same folder the last in the file. Others may not, so that submodule is not looked into. For CMake, `GIT_REPOSITORY` wins over `URL` wherever it stands, and a word given twice becomes a list (tried with 3.28), which is no address and no version here.
- `Lexer::wordEnd()` follows the rules for `UNQUOTED` and `LEGACY` in `cmListFileLexer.in.l` of CMake. 2,500 random calls were given to both. What is left: CMake keeps `[a;b]` in one piece, and here it is two words, so more is shown and not less.
- The readers of JSON and XML gave the same as those of Python for 6,000 random files each, and the reader of git settings the same as git for 6,000. The one for YAML refuses many files and agreed on the others, apart from blanks at the ends of a text. The one for Xcode projects was compared with `openstep-plist`; only numbers above 127 behind a backslash come out in another way.
- `printable()` takes only whole characters of UTF-8. A longer way to write a line break would otherwise reach the log as it is.
- `main()` fills in 0, 1 and 2 when they are closed. `/dev/null` is opened for reading, so that a report that goes nowhere is an error and not a clean result.
- The action empties its folder in `RUNNER_TEMP` first. Another version of it in the same job leaves a program there, and CMake refuses a build folder that belongs to other sources.
- Accepted commands stand in a file of the target branch, because that is what somebody without the right to merge cannot change, and git shows it without a token. A comment or a label would need one to find out who wrote it. A variable of the repository may not reach a pull request from a fork, and nothing in git shows who set it.
- An entry has all of the text and a digest. The digest alone would let somebody add a harmless description to it. The text alone is not enough, since `printable()` writes a hidden sign like the letters `\u202E`.
- The digest covers every file of the change that is no source, picture or `.md`, and not only those that the command names. `npm ci` names nothing, and a script starts others. Sources are added when the command may start what the build makes.
- Numbers of lines and the text before are not in an entry, because they change with other commits of the target branch.
- The action fetches the target branch into a folder of its own. In the checkout, `--depth 1` would cut off the history for the steps after it.
- An entry shows all values from files that the change touches and ten of the others. In a large project one name can have thousands.

- `whenOpened` in `when.cpp` was made by hooking a target in front of each target of the .NET SDK and building what an editor asks for, with `DesignTimeBuild` set. When an SDK changes that, make it again. `CompileDependsOn` in a project of the new kind is overwritten by the SDK, so what it names is listed as opened and does not run. It does in one of the old kind.
- A build file inside of `.git` is read with `--folder`, since `include(.git/x.cmake)` works. Branches called `x.cmake` have files of that name in `refs`, and those are left out by what is in them: one id and the end of the line, or two ids in a row. One id with a blank behind it is not enough, since CMake would call a function of that name.
- Git takes a folder for a repository when it has `HEAD`, `objects` and `refs`. It needs no `config` to start a hook. With a file `commondir`, `HEAD` lies in one folder and the rest in another, so any two of these names next to `config` or `hooks` are enough here. A `commondir` that leads out of the folder counts as not read, because git would take its settings from there, also from a share in the network.
- "Only when somebody asks" is said when nothing names the script, the function or the target. A `.cmake` file that no `include()` reaches gets the time of the first command that names it. When only a variable or a preset does, it can be a toolchain or what `project()` includes, and counts as configured. The same goes for a function with the name of a command of CMake, and for `include(x-${a}.cmake)` with an `a` that is not known.
- With `--folder` an absolute link into the folder counts as one that stays in it, as junctions of Windows always are absolute.

- A finding needs a new text or a new value. Whether a command looks harmful is never judged.
- `add_test` is left out because it does not run in the build.
- A plain number or on/off value that changes in an argument is not counted. In the program, the address or a script name it is. Without this rule, one project with a daily version number had a finding in every commit. The same goes for names of source files, since a project that runs clang-format over a list of its sources had one in half of its commits.
- A changed working directory is a finding, whatever the program is. In a year of the first 27 projects that happened twice, both times for npm, where it decides what runs.
- A new NuGet package is listed but not counted. Most of them bring nothing, and the package itself is not read. `Update` and `PackageVersion` lines are left out, they add no package.
- Any `.json` file with "preset" in its path is opened, because `CMakePresets.json` can include files of any name. Those that hold no CMake presets are ignored, even when they are broken.
- Environment variables of test presets are left out, like `add_test`.
- A cache variable from a preset is one more value of that variable in the CMake files, unless a plain `set()` outside of every condition hides it.
- What decides whether an unchanged command runs is listed and not counted. The command was a finding when it came in. Counting it would also fail every pull request that changes the default of an option.
- In such a condition a changed path, version or address is left out. With them, about twice as many lines were printed for 27 projects.
- Targets and functions that somebody names are kept as variables called `target x` and `function x`, so that a first use is found by the code that compares variables.
- `behind()` knows in which function a text stands. A parameter there only has the values that the function gives it, since each call is judged by itself. When the function sets a variable outside of every condition, the values from other functions of the file are dropped, unless it calls them.
- `if(NOT X) return() endif()` is read as a condition for all that follows in the file or function.
- Ten findings are the limit for the block of a new folder. Below that, the detail of each is worth its lines.
- `global.json` is only read as such when it has `sdk` or `msbuild-sdks` in it. Web projects have files of that name with translations.
- The same edit in many files is one finding with a list of places. What has to match is in `group()`: kind, text, folder, values, the text before, the notes and the changes of variables. A variable that every file sets for itself is compared by its values, one that is set elsewhere by its place. A relative path counts as the same text, although it can lead to another script in each folder. That is why all places are printed, up to 50.
- A finding that is also made outside a new folder stays out of the block of that folder.
- A .NET tool counts when a command in a build file names it, together with `dotnet`, `dnx` or `tool run`. Its place in the folders is not looked at, so a tool list that the command would not reach counts as well. `dotnet tool restore` alone starts nothing.
- A new version of a package is listed when no build file named that version before. One project that catches up with the others is no news. It is not counted, for the same reason a new package is not.
- For `add_subdirectory`, `include` and `Import` the path is followed through its variables. It leads outside when it is absolute, comes from the environment, or has more `..` than folders above it. In a `.cmake` file nobody knows what a relative path starts from, so there a file in the repository with that path is taken to be the one that is meant.
- The build folder counts as outside, since nothing in it can be read here. For an external project it does not, because superbuilds hand it to every one of them in `CMAKE_PREFIX_PATH`.
- A folder where packages are looked up counts when it is outside. `/usr`, `/opt/homebrew` and `/opt/local` do not, CMake looks there anyway. Neither does the environment variable of the same name.
- `<name>_DIR` and `<name>_ROOT` only count when some `find_package` asks for `<name>`. Projects have many other variables that end like this.
- A folder for programs, such as `CMAKE_PROGRAM_PATH`, counts wherever it leads, like `PATH`.
- What `string()`, `list()`, `cmake_path()` and `file(READ)` do to a value is kept as text behind it, "x with GET 1". Nothing is calculated, a change in either part is enough.
- `set(${name}_x ...)` is filled in with the values the same file gives to `name`. A function that sets the variable it is given a name for (`set(${out} ... PARENT_SCOPE)`) counts as setting it for the caller.
- `$ENV{X}` is followed when a file sets it, but never taken as known, since it can come from outside all the same.
- CMake code that is written to a file is only looked at when the name of that file is one CMake code has. Functions and variables inside it stay there.
- The value of a variable from another file starts in the folder of that file, `${//folder}` in `project.cpp`.
- `-B`, `@file` and the like are only read as options where the text is for the compiler or linker for sure. `set(ARGS -S . -Bbuild)` is not.
- A `;` in flags counts when a word without `-` follows. `"/W4;/EHsc"` is a common mistake and starts nothing.
- An item list is followed when a command starts with it. As an argument it is mostly a list of files.
- `BaseIntermediateOutputPath` counts when it leads outside, because MSBuild imports `*.targets` from there.
- A variable that nothing sets any more is only a change when the command, its folder or one of its values still names it.
- `cmake -E ${op}` is file work when every value of `op` is a file operation.
- nuget.org as a package source is not mentioned, it is the default.
- Variables set in a CMake function or loop are not visible to other files.
- A call of a project's own function counts when its arguments decide the program, the script, the address or the folder, or when an option (a word that starts with `-`) reaches the command. A file name for a program that stays the same does not count. Before this, functions that add a sample and list its files were the largest group of findings nobody needs.
- The arguments of such a function are followed one by one, also through `cmake_parse_arguments`. Where the keywords cannot be told, all arguments count.
- A function that runs git in a folder it is given does not count for the folder.
- Every option that loads a plugin into the compiler or picks another linker is a finding, wherever it is set.
- Properties of targets, files and folders are variables called `PROPERTY/<target>/<name>`, and once more without the target for the case that a loop gives its name. Properties that most targets have, such as `COMPILE_DEFINITIONS`, are only kept with their target. `SOURCES/<program>` and `WRITTEN/<script>` are kept in the same way. `called()` in `report.cpp` turns these names into something to read.
- A value of its own hides what other files say only when it stands outside of every condition (`Value::settled`). A default behind `if(NOT X)` or `Condition="'$(X)' == ''"` and an entry in the cache do not. What the file brings in after that line counts again: `include()`, `Import`, `Directory.Build.targets`, `Directory.Build.rsp`, and `set(X y PARENT_SCOPE)` in a folder below. `Project::lookup()` has all of it.
- `Value::settled` only hides something when every use of the variable in the file lies behind that line and inside of the loop around it. `Project::uses()` knows where the uses are. A function runs where it is called, and at any time when another file calls it. `Value::late` marks what a function, a macro or a target sets: its line says nothing about the order.
- `Project::sites()` has the places from where a file or its functions are started. Local values there are seen, since functions of CMake see the variables of their caller. `Project::fromCalls()` puts the arguments of each call into what a function sets. A function with a command in it is left out there, its calls are judged as wrappers. So is a local name that more than one function of a file uses, since values are kept by name and not by function.
- When a folder can be filled in in more than 200 ways, the command is only reported if one of the values has `.git`, `/hooks` or a home folder in it. Otherwise lists of headers would be findings.
- Not followed: `get_directory_property(x DIRECTORY y DEFINITION z)`, and variables that `configure_file` puts into a script for a shell.
- An entry in the cache counts for all files when a `CMakeLists.txt` brings its file in. One in a toolchain that nothing includes does not, or each new toolchain would be news for all the others.
- What `unset()` leaves is the value `(unset)`. In a file that only cleans up a variable, the values from other files still count.
- When a variable has the same values in another order, that is listed only if they are all in one file, and only for the variable with the program. Which one wins depends on the conditions around them.
- An option for the compiler is reported where it is written. Where it only shows up once the variables are filled in, `add_compile_options(-f${x}=y)`, it is reported there.
- `include(notes)` counts when there is a file `notes` and no module of that name. For this and for programs in a `bin` folder, `Snapshot::others` has the names of all files that are not build files.
- A folder in `CMAKE_PREFIX_PATH` that is in the repository counts when its `bin` has a program that some `find_program` asks for, or when a `.pc` file lies in it. Everything else in it is read anyway.
- `<name>_EXECUTABLE` counts for the names that the modules of CMake start themselves. A command of the project that uses such a variable is followed as always.
- `check_cxx_compiler_flag(-fuse-ld=lld)` only asks, so it does not count. With a plugin it does, the compiler loads it to find out.
- A copy or a written file counts when it becomes CMake code from a name that is not read, or when it goes to `.git/hooks` or to the home folder.
- A changed file without the ending of a script is listed when the command starts it. `./configure` and other names without a folder have to lie next to the build file, most of them belong to a downloaded project.
- Files with an unknown ending in `proj` are left alone when their outermost element is not `<Project>`. Other tools use such endings too, and one of them has a `<Project>` further inside.
- A file that does not parse gives exit code 2. `config.h.cmake` and its kind are listed but do not, since CMake could not run them either.
- A script phase of Xcode is never marked `cannot tell`. A shell script has variables of its own, and nobody can say from here which ones the build sets.
- Settings of Xcode belong to a target. Without that, a search path of one target was news for a script in another. Those from an `.xcconfig` count for all, since the file does not say who uses it.
- `$(TOOL_$(CONFIGURATION))` can be any setting that starts with `TOOL_`.
- An empty script phase, or one with only the comment that Xcode writes into it, is left out.
- Paths in a project start in the folder of the `.xcodeproj`, which is one above the file. They go through the groups they are in.
- A phase that no target has is a finding when it is new, like a command behind `if(OFF)`. When a target gets it later, that is a changed condition.
- A package for Swift is listed like one from NuGet. Xcode asks before it runs a plug-in or a macro of a package for the first time. Only the use of a plug-in is a finding.
- `Package.swift` is read as a list of words, strings and brackets, and only a few calls mean something. A call such as `Process()` is a finding with the eight lines after it, the other lines that use the same variable and the lines where their names get a value. A function of the manifest that starts something makes every call of it a finding. What is on a line that was already printed is not printed again.
- A name in `Package.swift` is filled in with everything the file gives it, joined by ` | `, because nobody can say from here which one is used. Before 0.11.0 the last `let` won, and a second one further down hid a change of the first.
- In a manifest for one version of Swift the same things count, because it wins over the plain one.
- Test plans are left out like `add_test`: they pick tests, arguments and variables for a program that is finished.
- An `.xcconfig` line that ends in `\` goes on in the next one, and U+2028 ends a line. That is how the build system reads them that Apple has published. An older one may not, then the setting has a `\` at its end and nothing else changes.
- An environment variable counts by its name, and some only with certain values: `MAKEFLAGS` with more than `-j`, `RUSTFLAGS` with a linker, `RUSTUP_TOOLCHAIN` with a folder. `CCACHE_DIR` does not when it is in the build folder. MSBuild takes every one for a property, so the names of those count as well.
- `BASH_ENV` and the like matter to programs that CMake starts while it configures. In a preset they reach the build too.
- Files in the libraries of a program that the build makes get one line for each program, with the first name and the number. That is the limit, whatever the size of the project. Libraries are followed through `target_link_libraries`.
- `Directory.Build.targets`, `GNUmakefile` and `*proj` files that CMake writes count, because MSBuild and make pick them up without being told. For other names, such as `Makefile`, the command that starts make is what counts.
- The version a project asks for and the one in `Package.resolved` are compared apart. Otherwise a new `Package.resolved` had a new version for every package.
- An `Import` through `$([MSBuild]::GetPathOfFileAbove(x))` is followed to the next file of that name above, other property functions by the last file name in them.
- Properties for another project (`Properties` of the MSBuild task, `AdditionalProperties` and `SetConfiguration` of a reference) count when they would count in a `<PropertyGroup>`. The same goes for the output of a task.
- Which properties make the .NET SDK import something was found by setting each one that occurs in an `Import` of the SDK 10 to a file of our own. Those that only work with a file that the SDK does not have were left out.
- A script that a target writes or copies is kept as `WRITTEN/<name>`, as for CMake.
- For `dotnet run --project x`, an analyzer that is built first and a plug-in of Unreal's tools, a changed `.cs`, `.fs` or `.vb` file below the folder of the project is listed. What else is in that folder is not asked.
- `*.Automation.csproj` only counts below a folder `Build`, where AutomationTool looks. Other projects use that name too.
- `<name>_DIR` and `<name>_ROOT` in a preset follow the same rule as in a CMake file.
- A proxy counts, because every download goes through it.
- A registry of vcpkg counts, and so does another commit of it, because the build scripts of the packages come from there. Microsoft's own is listed with its baseline, like the version of a package.
- `overlay-ports` and `overlay-triplets` count wherever they lead. What is in such a folder decides over a package that everybody else gets from the registry.
- A `port-version` is a number in JSON, that is what `onOther` in `json.hpp` is for.
- The action needs the merge commit with both parents. It stops when it does not have it, because a wrong base would hide commits.
- A name for a file that a property function changes, `Replace`, `ChangeExtension` and the like, cannot be read here, so such an import counts. `Replace('\', '/')` does not.
- `Properties="$(X)"` is a finding when the value of `X`, filled in, names a property that would count by itself. The value alone is not, nobody can tell what it is for.
- `%2E` is read as a dot in paths and in properties for another project, because MSBuild does so.
- A solution, a workspace and a `.uproject` only say that something is built. The project does not see properties through them, that is what `Link::apart` is for. A project in a second solution is no news.
- A line of a `.sln` is read from its end. MSBuild takes the longest name it can, and that can have quotes and commas in it.
- When a list in a project of Xcode has a name twice, the last one counts, as in Apple's own reader.
- `ENABLE_USER_SCRIPT_SANDBOXING = NO` does not count. It brings no command, and many tools for packages ask for it.
- A `~/Library` folder as the place for a product counts, although plug-ins for audio programs do that on purpose.
- A setting that turns off the check of certificates counts, although it starts nothing: whoever is on the way can then decide what is downloaded. One that turns it on does not.
- In `Package.swift`, what a call hands to a function of the manifest is one more value of the parameter, and so is a list for the names of a loop or of the code behind `.map`. Parameters of the same name in two functions share their values.
- Commands in `Package.swift` that start within eight lines of each other are one finding. Before 0.12.0 the second was left out, together with what stood below the eighth line.
- Code inside a text comes at the end of the list of words in `swiftpackage.cpp`, so that brackets in it cannot close anything outside.
- Another commit for Microsoft's registry of vcpkg is listed and not counted, though GitHub hands out commits of any fork under that address. Nobody can tell the two apart from here.
- What the .NET SDK loads or starts from a property was found by looking for properties in `UsingTask`, `Exec` and `ToolExe` of the SDK 10 that are only set when they are empty, and giving each one a file of our own. For four of them, the tasks for containers, publishing, WPF and the .NET Framework, that did not come so far, but they are set in the same way.
- `NuGetPackageRoot` stands in front of every import that a restore writes, so it counts wherever it leads.
- A `Known...Pack` item only counts with a name that does not start with `Microsoft.` or `runtime.`. Other versions of Microsoft's own are common and not mentioned.
- A package with `ExcludeAssets="build"`, or without `build` in `IncludeAssets`, has " without its build files" behind its version. So it is listed when they are taken again, and not when they go.
- An SDK package that another project had with the same text is no finding for one more project. NuGet packages are treated like that as well.
- `XmlPoke` counts only for a file with the name of an MSBuild file. Most uses change settings of a program.
- `TrimEnd('props')`, `GetFileNameWithoutExtension` and the like count in an import when no other file name stands beside them. `$(X.TrimEnd('\'))` does not.
- `CMAKE_TLS_VERIFY` and `TLS_VERIFY` are off with every word but `ON`, `1`, `YES`, `TRUE` and `Y`. That was tried with a server of our own.
- `CMAKE_CONFIG_DIR` counts because CMake 4.3 and later start the callbacks of a query in `instrumentation/v1/query` there. In 4.1 that needed another setting.
- `${presetName}` has the names of all presets of the file, whatever they inherit from. Only commands with it in their text have one more value then.
- What a preset waits for is the condition of its commands. `false` is written as `switched off`.
- `-e` for rsync can be the last letter of `-ave`, and the shell is the next word.
- One more target in a list of targets is a setting when the list only goes into the arguments of a program. As the program itself it counts. Targets are those of `add_executable` and `add_library`, not those that a function of the project adds.
- A second `cmake_parse_arguments` with the same prefix is understood when it only looks for options in `<prefix>_UNPARSED_ARGUMENTS`. What it finds is treated as left over, because the same word can stand in a list that the first one took.
- A text over 2,000 characters is not filled in any further, but it is still looked at as it is. Before 0.13.0 it was dropped, and a path from outside behind a long one went unseen.
- `E.url` in `Package.swift` is filled in when a type of the manifest has a `url`, whichever type it is.
- More than 100 nested texts in `Package.swift` make it a file that could not be read. Before 0.13.0 the rest was left out without a word.
- `DSTROOT`, `SYMROOT`, `SDKROOT` and the folder of a copy phase are looked at once more with their variables filled in, that is what `Need::place` is for.
- `DEPLOYMENT_LOCATION = YES` counts by itself, since `INSTALL_PATH` alone does nothing in a plain build.
- A call of a function does not count when its arguments only pick the name of a script that the same function writes with `file(GENERATE)` or `file(WRITE)`. The commands in that text are read as commands of the function, so an argument that ends up in one of them counts. When something else writes to the same path, the exception is off, and what a file is made from counts like the script itself.
- The same goes for the name of a `.cmake` file in the build folder. Whatever puts such a file there is looked at where it happens. That is why `cmake -E copy a.txt b.cmake` is a finding now. A name with a slash or two dots in it still counts.
- `runsThere()` has the places where something else runs what lies there: the home folder and the hooks of git, without regard to capital letters. With a variable in the path it is asked once more when all files are known, `Need::place`. The variables of CMake itself are left out there, because nearly every `install()` has one.
- `$ENV{DESTDIR}` and what `find_file` gives back are paths, so `cmake -E copy` with one of them stays file work.
- `set(CACHE{x} VALUE y)` of CMake 4.2 is turned into the old form before anything looks at it.
- `<MSBuild Projects="b.proj" Targets="T"/>` and `Targets` of a `ProjectReference` name a target of another project. That is kept in `Link::targets`, and only the commands of that target hear about it.
- Packages in `packages.lock.json` are compared with the lock files of the version before, and only those that no project names are listed. A new lock file would list everything.
- Of `BuildConfiguration.xml` the settings with a path in them count, and those whose name ends like one. The file is in few repositories.
- `cmake_language(CALL x ...)`, `vcpkg_host_path_list` and the macros of CMakeForceCompiler are turned into the plain form before anything looks at them. The same goes for `<Microsoft.Build.Tasks.Exec>`, since MSBuild takes the last part of a name for the task.
- `INPUT_FILE` of `execute_process` is the script when the program is an interpreter and nothing else names one. `OUTPUT_FILE` is only mentioned when something runs what is written there.
- `gitFolder()` is for something that is put into `.git` itself, where a folder `hooks` or a file `config` would land. `Need::place` marks such a path with a `/` at its end.
- Of `/etc` only what a login or the start of the system runs counts. An `install()` into `/etc/systemd` does, although it is what a daemon is for.
- A setting of CPack counts when rpmbuild, NSIS or WiX run or load something while the package is made. `%(...)` is run by rpmbuild in whatever text it stands, `!system` by NSIS. What the package does when it is installed is not part of the build.
- `CPACK_INSTALL_CMAKE_PROJECTS` with the build folder in front is what everybody writes. Another folder counts, `cmake --build` and `cmake_install.cmake` run there. That one was read in the source of CPack and not seen to run.
- `CMAKE_SYSROOT` and `CMAKE_OSX_SYSROOT` are treated like a folder for packages: outside counts, `macosx` is no folder.
- `Link`, `TargetPath` and `RelativePath` of an item count with `../` in them when the file is copied beside the product. Without a copy they are only a name in Visual Studio.
- The targets that MSBuild starts by itself, `Build`, `AfterBuild` and the like, are kept as named by `MSBuild itself`, so that a command in a target that gets such a name is listed.
- `MSBuild.rsp` counts beside a project. `dotnet build` was seen to read it from there.
- An environment variable was only added when the program it is for was seen to follow it, or when its documents say so. `GIT_PAGER` and `PYTHONSTARTUP` need a terminal and are left out.
- `SOURCE_SUBDIR` belongs to a download, because it picks the CMakeLists.txt that runs.
- A `~` only means the home folder at the start of a word.
- `given()` in `cmake.cpp` takes the values that do not come from `set()`, and `filledIn()` looks at them like `assigned()` does. Before 0.16.0 only `set`, `list` and a few forms of `string` were looked at, so `string(JOIN "" CMAKE_C_COMPILER_LAUNCHER a b)` went unseen. `find_program` is left to `look()`.
- `replaced()` in `project.cpp` works out `string(REPLACE)`, `string(REGEX REPLACE)` without anything special in the pattern, and `JOIN`. That is an exception to "nothing is calculated", for folders only. `withoutPatterns()` is for the opposite: a pattern is no part of a value, so `|` in it does not turn `cmake -E copy` into a command for a shell.
- `set(D ${D}/hooks)` is filled in with what was in `D` before, and `string(APPEND)` glues its pieces together. What `filled()` gave back is kept in `known`, since many commands ask about the same folder. Inside of itself it stops after a few steps. Without that limit one commit took minutes.
- `Command::from` is what a file is made from when its name is in a variable. It counts when the name turns out to be one of build code and what it is made from is not read.
- A function that puts something into a folder it is given is kept in `putsFiles` with that folder, and each call is filled in.
- `CMAKE_INSTALL_*DIR` and the like are still left out where something is put into a folder, because they are looked at where they get their value. Other names that start with `CMAKE_` or `PROJECT_` are followed.
- `.husky` and `.githooks` count like the hooks of git, and so does `${X}/hooks/pre-commit` when `X` is no folder of the project. `git rev-parse --git-dir` gives such a folder.
- In a chain of commands in one `execute_process`, the text of `cmake -E echo` or `cat` is what the next one reads, so it counts there.
- `CPACK_RPM_*_SCRIPT_FILE` and `CPACK_RPM_CHANGELOG_FILE` count, because rpmbuild fills in `%(...)` in them. That was tried. `CPACK_PACKAGE_DESCRIPTION_FILE` does the same but nearly every project sets it to its README, so it is left out and the README says so.
- `cmake --build` was seen to run in the second folder of `CPACK_INSTALL_CMAKE_PROJECTS`.
- `CppLinker`, `ObjCopyName`, `IlcToolsPath` and the others for native AOT were found by giving each one a program of our own and publishing. `CustomLinkerArg` and `IlcPath` did nothing.
- `string(STRIP "${X} evil" X)` counts for `X`, because something new stands beside the old value. `list(SORT X)` does not.
- `Value::worked` marks a value that a command made of something. Only there does " with FILTER" and the like in the text mean what the command did. Before 0.17.0 `set(X a with FILTER "&&" evil)` hid the rest behind it.
- `landings()` in `project.cpp` has the places where a call of a function puts files, with the arguments filled in from left to right, by position, by keyword and by `ARGN`. `passOn()` does the same for a function that calls such a function, four levels deep.
- `withoutExpressions()` takes the condition in `$<...>` to hold and knows `IF`, `JOIN`, `LIST:JOIN`, `PATH` and a few more. It is only asked about places, not about commands. `$<TARGET_PROPERTY:a,X>` is filled in like a variable.
- `workedOut()` in `project.cpp` does `SUBSTRING`, `REVERSE`, `GET` and others for a value without variables in it. `propertyFunctions()` and `worksOut()` in `msbuild.cpp` do the same for MSBuild. The text before that stays in the result of `filled()`, so that an import under such a name still counts.
- `CPACK_RPM_SPEC_MORE_DEFINE` counts when it defines a macro that starts with `__`, or `_buildshell`. Of 41 lines that were tried, most of these ran a program of our own. `%{nil}`, `/bin/true` and numbers as the value do not count, nor do the names with `exclude` in them.
- `load_cache()` in its short form counts wherever it leads: it was seen to bring `CMAKE_CXX_COMPILER_LAUNCHER` from the other cache.
- `Z_VCPKG_ROOT_DIR` was seen to start another `vcpkg`, and `PKG_CONFIG_ARGN` with `--with-path` to bring a plug-in for the compiler. `--define-variable` does not count, a project of the comparison sets it for its own folders all the time.
- `VCPKG_MANIFEST_DIR`, `CPM_SOURCE_CACHE` and `HUNTER_ROOT` are treated like `FETCHCONTENT_BASE_DIR`. `$ENV{CPM_SOURCE_CACHE}` for the variable of that name does not count.
- The environment of a preset is one more value for `$ENV{X}` in the CMake files, and folders in a preset are asked once more when it is known, `Need::place`.
- The hash of a port is part of its text since 0.17.0, 16 digits of it. The version of a port often stands in its `vcpkg.json`, so the hash was the only thing in the portfile that changed.
- `vcpkg_replace_string` counts for files with build code, for the same reason as a patch.
- nuget.org is only left out under its exact address. Before 0.17.0 any address with `://api.nuget.org/v3/` somewhere in it was.
- An entry in `disabledPackageSources` switches a source off whatever its value is. `dotnet nuget list source` was asked.
- `-flp:logfile=`, `-pp:`, `-getResultOutputFile:` and `-orc:` were seen to write into `.git/hooks`. `-bl:` insists on its own ending.
- For a package of Swift in a folder from the environment, the text is only the name in the manifest. With everything that gives it a value, each new version of another package was a finding.
- `RUBYGEMS_GEMDEPS`, `GOTOOLDIR`, `PYTHONWARNINGS`, `DOTNET_MSBUILD_SDK_RESOLVER_SDKS_DIR` and `option(X "" value)` were tried and did nothing, so they are not in the lists.
- `string(REGEX)` with nothing behind it and `-p:MSBuildProjectExtensionsPath=` without a value made 0.16.0 read what is not there. Both were found by cutting the texts in `misses.cpp` to pieces at random, with `-fsanitize=address,undefined -D_GLIBCXX_ASSERTIONS`. That is worth doing again after a larger change.
- A carriage return alone ends a line for .NET, in a solution, a response file and a comment in `global.json`. That was seen with the SDK 10. Apple's reader and the one of Swift do the same in a comment, according to their source.
- `MSBuild.rsp` with the name of a project in it was seen to build that project, with `dotnet build` as well.
- `global.json` with single quotes makes `dotnet` 10 stop. The resolver for NuGet may read it all the same, so it is reported as a file that could not be read.
- `-profileEvaluation:` was seen to write into `.git/hooks`.
- `%{define __strip x}`, `%{define:__strip x}` and a tab behind `%define` do the same as the plain form. That was tried with rpm.
- An expression for `$<...>` with more than 4,000 choices counts like a path that leads to the hooks. Before 0.18.0 the search stopped after 200 and the rest went unseen.
- An expression that cannot be worked out counts when `.git` and `hook` are both in it.
- In `filledIn()` the last ` with ` is the one from the program itself. A ` with ` further in front can be a word of the file.
- `CHOWN`, `CHMOD` and `DIFF` are settings that the build system of Xcode starts as programs. That is from its source, like `ALTERNATE_LINKER_PATH`.
- A task of VS Code is one finding with a line for each system that does it another way. A task that starts with the folder is a second one, because nobody has to ask for it.
- `isDefault` and `dependsOn` name a task the way `add_dependencies` names a target.
- `.vscode/settings.json` goes through `extractPresets()`, since the CMake extension hands cache variables to CMake like a preset. Without a `cmake.` in it the file is ignored.
- Of the commands a breakpoint gives to the debugger, `po` and the like do not count, only those that start something or load code.
- Any `.xml` file below a folder `build` is opened to look for `<BuildGraph>`. Others are ignored.
- The name of a triplet leads to a file of that name when `triplet` is in its path. It is listed like a project that a solution did not have.
- A file is remembered by its content and its path. Until 0.18.0 it was the content and the last part of the path, so the same text in `presets/settings.json` hid what was in `.vscode/settings.json`.
- A task of a kind that an extension brings is shown with every field that is not only for display, because nobody can say from here what the extension does with it.
- `config:my.tool` is kept as a cache variable of that name, so a task that says `${config:my.tool}` finds it. The settings of VS Code in a file without anything for a build are only kept for that.
- `ownProgram()` is for the debugger, the shell and the compiler that VS Code starts: a bare name or a path of the system is what everybody has.
- `yaml.hpp` reads what people write by hand. Anchors, tags and a second document are errors, so that nothing behind them goes unseen.
- Project files of other environments have the type `msbuild`, and `olderProject()` tells them apart. CodeLite and Eclipse share the ending `.project`, the outermost element decides.
- Eclipse prints the text that announces a step with `echo '...'`, so a quote in it ends the text and a command can follow.
- Code::Blocks runs what stands in backticks in an option to get more options.
- For 0.20.0 the lists were made by looking instead of by thinking: every variable that a module of CMake 4.5 uses as a program, and every property of the SDK 10 that stands in an `Import`, a `UsingTask` or a tool and is only set when it is empty, was handed to the program, and what it did not know was tried for real. About 25 programs and 30 properties came out of that. It is quick and worth doing again with a new CMake or SDK.
- `ProjectAssetsFile` counts because the restored packages, their targets and their analyzers are taken from it.
- `NetCoreRoot` and `NetCoreTargetingPackRoot` were seen to bring the analyzers of another folder into the compiler.
- `RPMBUILD_EXECUTABLE` and the like do nothing in a CMakeLists.txt, since CPack only gets variables that start with `CPACK_`. They work in a preset for a package and in `CPACK_PROJECT_CONFIG_FILE`. They count everywhere, because the file does not say what it is for.
- `PYTHON3`, `NINJA` and the other names in `portProgram()` only count in files for vcpkg, `forPorts()`. Elsewhere they are ordinary variables.
- `Need::handed` for CMake is a list that goes to another project. Only what is written in the list or a list inside of it counts, because the own compiler is mostly passed on, and the text of the finding is the setting itself. So another setting in the same list is no news.
- `vcpkg_list` is turned into `list` or `set` before anything looks at it.
- A command in a hidden preset belongs to a target called `preset <name>`, and `inherits` names it. That is how a preset that takes it up later gets listed.
- `Debugger` in `tasks.cpp` reads one configuration of `launch.json`, `launch.vs.json` or `cmake.debugConfig`. The connection counts whatever its program is, since `bash -c` is as good as a program of the project.
- gdb takes one dash for two and the beginning of an option for the whole, and `with`, `eval`, `alias`, `thread apply`, `faas` and `$_shell()` start a shell as well. All of that was tried with gdb 15.
- Names like `interface/stlink.cfg` come with OpenOCD and do not count.
- An option of Eclipse can hold a list such as `10 || Debug || true`, so `|` and `;` are only looked at when the text starts like an option.
- Cutting the texts in `misses.cpp` to pieces found one more thing in this version: a name in `Package.swift` that stands in its own value twice was followed 2^50 times. Each name is followed once now. Older versions hang on such a file.
- A call with `COMMAND` in it counts when the function puts a list of its own where the command could stand. Projects that were turned into CMake by a converter have such a function, `add_custom_command_if`, and up to 0.19.0 nothing in its calls was seen.
- `.prefs` is read the way Java reads it, with `:` or a blank in place of `=`, `\` at the end of a line and `\u0041`.
- A `.mac` or `.workspace` file is left alone unless it has something of IAR, CodeLite or Code::Blocks in it, even when it is no text.
- The debug commands that Keil documents for its `.ini` files start no program, so those are not read.
- `PlatformToolset` and `ApplicationType` are parts of a path that Visual Studio imports from. They count with `..` in them.
- In a response file, `-p:A="b;c"` is one property and `"-p:A=b;C=d"` are two. That was tried. Until 0.18.0 the part behind the `;` was lost.
- A DOCTYPE that defines nothing is read over, since `.emProject` and `.xcsettings` start with one. Any other still makes a file unreadable.
- `makefile.targets` is a makefile of Eclipse unless it starts with `<`.
- What a file is replaced with, in `string(REPLACE)`, is kept by its place in `Got`, because the text of the file can have ` with ` and ` -> ` in it.
- `csharp.cpp` turns the `#:` lines of a `.cs` file into a project with the same line numbers and hands it to `extractMsbuild()`. Which forms work was tried with the SDK 10.0.116: blanks behind `#:`, a line behind comments, in a `#region` or in an `#if` that does not hold, and a carriage return as the end of a line. `#:include` and `#:import` are errors there, and so is `#:Property`.
- `fileType()` says msbuild for a `.cs` file, but `buildFile()` says no, because only `check.cpp` can tell which ones changed. It opens those with one `git cat-file`, and all others stay closed. In a partial clone without them the report says that they were not looked for.
- Settings of extensions go by their name in `anyExtension()` in `presets.cpp`. The names came from the `package.json` of 26 extensions: each setting that can be a text, a list or an object was handed to the program with a value that should count. Of 304 settings 0.20.0 saw 34 and this version 158. Another part counts with other values, such as options for Go. What is left are folders for output, lists for tests and names of files. The same was done with the fields of their debuggers.
- A bare `command` counts when it has no dot in it, because commands of the editor do, `workbench.action.reload`.
- Names with `allowed`, `trusted` or `ignore` in them are lists of what may run, and nothing runs because of them.
- `miDebuggerServerAddress`, `gdbTarget` and `target` end up in `target remote` of gdb, where `| x` starts a program. That was tried with gdb 15.
- `set auto-load safe-path /` and `set sysroot` were in the list since 0.19.0 but never reached: `set` is also the beginning of `settings`, and that line came first. `-wrapper` had the same fate since it was added, the quick look in front of `loadingOptions()` did not know it. A test with only one of these in it would have shown both, so new ways are written with nothing else beside them.
- `-ccc-install-dir`, `--ptxas-path`, `--nvptx-arch-tool`, `--amdgpu-arch-tool` and `-wrapper` were seen to start a program of our own, with clang 18 and gcc 13. Those of nvcc, of ThinLTO in LLVM 21 and of Intel are from their documents. `-ccbin ${CMAKE_CXX_COMPILER}` is what everybody writes and does not count.
- `-ldflags`, `-vettool`, `-exec` and a second `-o` for `go build` were tried with Go.
- `LD_arm64` and `PER_ARCH_LD` are from the source of Apple's build system, which asks for them before `LD`.
- A decoder of Cortex-Debug is JavaScript that the extension loads with `require`. That is in its source.
- `Flash3` of Keil is the program behind "Use External Tool for Flash Programming". Nobody has tried it here.
- `Project::connect()` looks files up by their folder and name, `byPlace` and `byTwo`. Up to 0.21.0 it went through all files of that name for every file, which took three seconds for each commit of a project with some thousand `CMakeLists.txt`. Now it is 0.8. The note that was here before said it was the variables, and a profile showed that it was not.
- `Project::seeing()` asks once which files can see a changed one. `seen()` answers the same for one file, and is only needed for those with a variable to look up.
- For flags there is no quick look in front of `loadingOptions()` any more, since twice an option was missing in it.
- To find names that no check ever reaches, each text in quotes in the sources was switched off, one at a time, and the tests were run again. Of 5,817 texts 2,757 changed nothing. Those in the lists of presets, tasks, older projects and settings of CMake were then tried alone, with nothing beside them. All were reached, apart from `${HOME}` in the folder of a product of Eclipse. A few rows for extensions said what `anyExtension()` says anyway, and are gone.
- `--error-handling-script` of ld and lld was seen to start a program, `--for-linker=` to be another name of `-Xlinker`, `--hipspv-pass-plugin` to load a library into clang 18. The options came from the lists of clang, gcc, ld and lld in their sources, 2,714 of them.
- `-MF ~/.bashrc -MT 'evil;'` writes a line that a shell runs, and so does `DEPENDENCIES_OUTPUT`. That is why files the compiler writes beside its output count in such a place.
- 850 environment variables were given to the program, from the documents of git, CMake and make and from what else is known. Those in the first new list of `environmentSetting()` were tried with the real programs, as were `ANT_ARGS`, `GOWORK`, `CXX_MODULE_MAPPER`, `UV_PYTHON`, `COMPlus_GCPath`, `CARGO_ALIAS_x` and `PYTHONPLATLIBDIR`. Maven was seen to read the file of `MAVEN_ARGS`. Those in the second list, `CARGO_REGISTRIES_x`, `SWIFT_DRIVER_x_EXEC` and `BUNDLE_MIRROR__x` are from documents.
- `DOTNET_JitName`, `RAKELIB`, `GETCONF_DIR` and `--sysroot` with a linker in it were tried and started nothing of ours, so they are not in the lists.
- `.env` counts for whoever reads it: Python in VS Code, uv, docker compose. Files with another name are not read, because their name is only in a setting. That setting counts instead, for Python, Deno and Go, and the file is listed when it changes.
- `CVS_EXECUTABLE` and `Java_JAVADOC_EXECUTABLE` were seen to run with `ExternalProject_Add` and `create_javadoc`. The modules of CMake 4.5, the SDK 10.0.116 and the scripts of vcpkg were gone through again for that.
- `readAgain()` in `vars.cpp` reads a CMake or MSBuild file up to six times more, with what the file gives to its variables in their place. `file(${how} a DESTINATION b)`, `set(${name} x)` and `<Copy SourceFiles="$(P)">` are only understood like that. In the first turn just plain words are put in, then the first value of each variable, then the second. What it finds has `again` set, and a finding of the plain reading for the same line wins, since that one names the variable. For the 27 projects of 0.23.0 it brought eleven more findings, all of them right, such as a list with `COMMAND` in it.
- `straight()` in `text.cpp` is the one place that makes `a/b` of `a/x/../b`, `a/./b` and `a//b`. Before 0.23.0 only the folders for hooks were looked at like that, so an `include(x/../a.cmake)` led nowhere and a variable in `a.cmake` could change unseen.
- MSBuild takes `%65vil` for `evil` in every value and even in the name of a target. That was tried. `withoutEscapes()` puts letters, digits and what paths have back when a project is read. `%3B` and `%24` stay, they would mean something else.
- `.env` is read the way python-dotenv, dotenv for Node and docker compose read it, all three were asked: a name in quotes, `NAME: value`, a value over several lines, `${OTHER}`.
- `--dynamic-linker` names the program that the system starts in front of a finished one, and `--audit` a library that is loaded into it. Both were seen to run something of ours when a program linked like that was started, as a generator in a build is.
- `git ls-tree` runs once now. `earlier()` in `check.cpp` makes the list of the version before from that and from the changes. `Git::take()` reads what `git cat-file` says in larger pieces, before it was one call of the system for each letter of a header.
- `misses spell dot` and `up`, `two`, `escape`, `variable` try every way of the list once more with one path, letter or word in it written differently, and print what counts less then. That is how most of 0.23.0 was found: with `variable`, 765 of 3,377 places counted less before `readAgain()`. What it still prints are paths in files that have no paths there, values that are cut by letters, words handed to a function of the project, and older project files where `$(X)` is something else.
- The rest of the texts in the sources was gone through for 0.23.0, those of CMake, MSBuild, Xcode, Swift and Unreal, again with nothing beside them. Every one is reached.
- The lists of extensions for VS Code were made again with 52 more. Programs that are called script, shell, launcher or editor were not seen before.
- Of the variables that were in the program from documents only, 19 were tried for 0.23.0 and work: `HGRCPATH`, `GEMRC`, `BUNDLE_APP_CONFIG`, `BUNDLE_USER_CONFIG`, `BUNDLE_MIRROR__x`, `PERL_CPANM_OPT`, `GUILE_LOAD_PATH`, `TEXMFCNF`, `ZIG_LIB_DIR`, `XMAKE_RCFILES`, `XMAKE_PROGRAM_DIR`, `HIP_CLANG_PATH`, `ESBUILD_BINARY_PATH`, `BUN_CONFIG_REGISTRY`, `DOCKER_CONFIG`, `UV_OVERRIDE`, `UV_CONSTRAINT`, `RUSTUP_UPDATE_ROOT` and `CARGO_REGISTRIES_x_INDEX`. `XMAKE_GLOBALDIR` did nothing in two tries and is still in the list.
- What runs from `/etc` is a longer list since 0.23.0. It comes from the documents of the programs, nothing was put there to try it.
- `"$<$<BOOL:x>:${CMAKE_COMMAND};-E;copy;a;b>"` is file work like the plain form.
- A symbolic link is followed inside of the repository since 0.24.0, `follow()` in `check.cpp`. When a link takes the place of a folder or a file, or leads somewhere else than before, the files behind it are compared under the names the link gives them. A new link where nothing was before is only named, because its files are read under their own names anyway. One that leads out of the repository gives exit code 2, whatever its name is. Before, a folder with an included file could be exchanged for a link to `/tmp/x` and nothing was said.
- A submodule called `x.cmake` was taken for a build file and never named. The mode is looked at first now.
- `set(X a CACHE STRING "" b)` has the value `a;CACHE;STRING;;b`. CMake 3.28 only knows `CACHE` as the third word from the end, or the fourth with `FORCE`, and `PARENT_SCOPE` as the last. `valueEnd()` does the same. Before 0.24.0 all behind the first `CACHE` was dropped.
- `readAgain()` takes the first five different values of a variable and the last two. Up to 0.23.0 the same value six times in front hid the seventh.
- `Project::readWithOthers()` reads a CMake or MSBuild file once more with words that only other files or a preset give to its variables. `asks` has the names that the file uses and does not set, `wordOfCmake()` and `wordOfMsbuild()` say which values are worth it: a keyword or the name of a setting for CMake, nearly everything but numbers and yes or no for MSBuild. What came out is kept beside the file by those values, so that it is done once for many commits. When only commands or variables came out of it, the tables of the project are extended and not made again. In a project with some thousand CMake files this version takes a quarter longer than 0.23.0, and nearly half longer without that.
- `opened()` does the same for the parameters of a function: `file(${how} ...)` in a function that somebody calls with `DOWNLOAD`. Only statements that `open()` in `cmake.cpp` keeps are looked at, those where a word in the right place makes another command of it. `ARGN`, `ARGV1` and the names of `cmake_parse_arguments` are known, and a call inside of another function is followed three levels up.
- A call such as `put(${zz} x)` is kept a second time with the keyword in it, `Call::again`. A finding of the plain call wins.
- `$env{X}` in a preset is filled in before a value is looked at, so `"CMAKE_VS_GLOBALS": "$env{X}"` counts. CMake 3.28 was seen to put the text of `X` there.
- `misses spell elsewhere` puts the word into another file. 664 of 3,675 places counted less before `readWithOthers()`, and 216 of 3,834 after it, with the new ways in the list. What is left are mostly words that are no keyword, such as the name of a target or a path, and names that take two steps through another file. `escape` and `comment` try JSON as well now, and `variable` presets, `.xcconfig` and projects of Xcode.
- What `${command:cmake.activeConfigurePresetName}` and `${command:cmake.buildKit}` give to a task or the debugger only counts when the name of the preset or kit has a `/` or something for a shell in it. A plain new preset would be a finding for every task that names it.
- `#:include` and `#:ref` need the SDK 10.0.300, and 10.0.116 was the one here, so both are from its documents. They are read like an `Import`: a file outside or with an unusual ending counts, and properties go from one file to the other. `.json`, `.resx`, `.razor` and `.cshtml` are data. Patterns are not followed.
- `sorted()` in `compare.cpp`: a call of a function with the same words behind `DEPENDS`, `LIBRARIES` and the like in another order is listed and not counted. Formatters for CMake sort such lists. Options, paths and any other keyword still count.
- `file(COPY a DESTINATION ${D})` counts when all of `D` comes out of a file that `file(READ)` or `file(STRINGS)` opens, since the folder can be any.
- What reaches a shell unquoted from a CMake file was tried with CMake 3.28, Ninja and make: flags as they are, of a definition the part in front of `=`, every library that is no path, and an option only when it is `|`, `||` or `&&` by itself, because CMake takes those for operators. `;` and `&` as an option are put into quotes, and so are folders for headers. `inCommandLine()` has the four kinds. In `target_compile_definitions(a PRIVATE "A && x")` the second command does not run, since the compiler fails first, so `|` and `\;` are the ones to try.
- When a value was filled in by `readAgain()`, a pattern such as `/W(3|4)` can stand in it. `shell()` leaves patterns out then, and only then.
- ld takes a short form of a long option when no other option begins like it. gcc and clang do not.
- Text from a pull request is printed between `::stop-commands::` lines, with control and invisible characters written out.

## Files that are made to hurt

`tests/hostile.cpp` has one small file for each way to use up memory, time or stack that was found by reading the code. Each runs by itself, on Linux with 1.5 GB of memory.

- What a file can grow to is limited where it grows: `replaceIn()` for a text, `KnownValues::over` for the values of a file, `Extracted::room()` for the conditions around commands, `Project::cut()` for the values behind them. The limits are far above what LLVM, the .NET runtime and OpenCV need: all three gave the same report with and without them.
- `limits.cpp` is for all that the others do not catch: a thread looks at the clock and the memory every 50 milliseconds and ends the program with exit code 2. Known to end there: thousands of functions with the same name that are called thousands of times, an `include` that thousands of files answer to, written thousands of times, and a variable with thousands of values in a thousand files.
- `behind()` in `check.cpp` gets the files as git has them, never with the names that other links gave. Otherwise each link to the top doubles them.
- `mostNames` in `project.cpp` is for the variables behind a command and for what the calls of a function hand to a parameter. It used to be 400 and 200, and what came later was left out without a word. A search that stops has to say so. `spell()` in `cmake.cpp` still stops after 200 names without a word, which the README says: with 20,000 one commit of OpenCV took more than 4 GB.
- Whoever reaches a limit sets `Extracted::cut`. The commands that were found stay findings, and the file is listed as not read.
- Follow a chain with a list, not with a function that calls itself. A file can have a chain of 100,000 variables, and the stack of Windows is small.
- `leads()` in `check.cpp` resolves a symbolic link step by step, because `..` behind a link goes up from where the link leads. A link that did not change counts as changed when it goes through one that did.

## Ready-made programs

`tools/package.sh` packs a program, `tools/fetch.sh` gets one for the action. `downloads.txt` holds the SHA-256 of each file and one number for `CMakeLists.txt` and `src/`. When the sources no longer match that number, `fetch.sh` fails and the action compiles, so an old program is never used for newer sources.

For a new version:

1. Finish the sources and the version number, then run the CI workflow by hand with `all`. It tests on three systems and keeps the packed programs as artifacts.
2. Put the lines of the three `.txt` files into `downloads.txt`, `source` and `version` once. They have to be the same in all three.
3. Tag that commit and publish the release.
4. Start the workflow "Attach packages" with the tag and the number of that CI run, which stands in its address. It stops when a file is not the one in `downloads.txt`. The artifacts are gone after seven days.

## Measuring

`history` in `tests/` runs the program over many commits:

    cmake --build build --target history
    git -C <clone> log --first-parent --min-parents=1 --format=%H | build/tests/history <clone> > findings.tsv

Commits that touch no build file only cost time. `git log` with the file names after `--` leaves them out, and the counts stay the same.

Use a full clone, or fetch the build files first (`git clone --filter=blob:none --shallow-since=...`, then `git fetch --stdin` with their ids, and those of `.gitattributes` in a bare clone). Without them every commit fails, which is intended. `git fetch --stdin` needs `-c fetch.negotiationAlgorithm=noop` and `--filter=blob:none` for that, otherwise git thinks it has them. `history` is not part of the normal build, so build that target again after every change.

What it finds in other people's projects stays out of this repository until they have been told.

`docs/MEASURED.md` has the numbers of every version, the README only the last ones. `tests/measured.txt` lists the projects that were used, as hashes. A project is good for a fair measurement once. After that it can still show what a change to the program does.

For what is missed there is `misses`. Without arguments it runs with the tests: a list of ways to bring in a command unseen. `misses spell <how>` writes the ways in another form. With a clone it makes single changes to that project's build files in memory, and every one that is not found is printed:

    build/tests/misses <clone> 8 > result.tsv

A new way for that list should be tried with CMake or `dotnet build` first. Several ideas for the fifth one ran nothing and were left out.

## Ideas that are left

- `repositoryPath` in `nuget.config` is read since 0.15.0, but `nuget.exe` was not here to try it.
- `include_external_msproject`, `VS_SETTINGS`, `VS_PACKAGE_REFERENCES` and the files of Unreal are read since 0.14.0, but nobody has tried them with Visual Studio or Unreal.
- `PRODUCT_NAME` and `WRAPPER_NAME` of Xcode count with `../` in them since 0.15.0. Nobody has seen yet where such a product lands.
- Text templates (`.tt`) are programs. Only `TransformOnBuild` is read, not the templates.
- What the new calls in `Package.swift` do was not tried, there was no Swift here this time.
- `/B1`, `/B2` and `/Bx` of the compiler of Visual Studio, and `cuda=` with a folder, were not tried either.
- The settings of CPack for Android, new in CMake 4.5, and those for Inno Setup were not tried.
- What CMake 4.3 and later read from `instrumentation` in a preset or a script is only found where its name is written.
- A word that reaches its place through two variables, the first of them in another file, is not seen. Neither is one for CMake that is no keyword and no setting, such as the name of a target.
- `#:include` and `#:ref` were not tried, that needs the SDK 10.0.300 or later.
- What a file sets for itself hides the value of other files, also when that line sits behind an `if` that never holds.
- `envFile` in `launch.json` goes to the program that is debugged and is left out, except for Go.
- The lists of extensions can be made again with newer ones, and with more than 78.
- `eslint.config.js` and other settings that are programs count when a setting of VS Code names them, not when they just lie there.
- `additional_shell_cmds_before` of Code::Blocks, the macros of IAR and `MSDeployPath` were not tried.
- Nobody has opened a project with the new kinds in Xcode, Eclipse, Keil, IAR, Embedded Studio, MPLAB X, Code::Blocks, CodeLite or an old Visual Studio to see that the commands run.
- A comment on the pull request is not planned, the annotations do the job without a token.
- A project with some thousand CMake files takes about a second for each commit when many are compared. A quarter is `commands()` for files that did not change, which is only needed to see whether they name a changed script. Leaving files out by the names in them would miss names that are put together, so it was not done.
