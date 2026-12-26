<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/banner-light.webp"><img width="100%" src="docs/images/art/banner-dark.webp" alt="rsBuildRuns. See the commands a pull request adds to your build, before you build it. A brick with a burning fuse."></picture>

A Visual Studio project can run a command before it compiles anything. So can a CMake file, an Xcode project and an Unreal plugin. In a pull request that command is one more line in a file few people read, and the build is green either way. rsBuildRuns compares two commits and prints what the build would now run or download that it did not before.

```console
$ rsbuildruns before after
app/Viewer.vcxproj:5  PreBuildEvent, new
    powershell -File tools\stamp.ps1

cmake/ssl.cmake:7  FetchContent_Declare, a variable in it changed
    ssl ${SSL_ARGS}
  SSL_VERSION, line 2: 3.4.0  ->  3.4.1

2 new or changed commands, 1 of them a download, in 2 build files that changed.
```

The second one is easy to miss by eye. The download line was not touched. A version number five lines above it was, and the build now fetches a different archive.

rsBuildRuns tells you that a command is new. It does not tell you whether the command is safe. You still have to read it, but there is less to read.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/how-light.webp"><img width="100%" src="docs/images/art/how-dark.webp" alt="Three steps. A pull request touches your build files. rsBuildRuns compares the two commits. You see what the build would now run or download."></picture>

## On every pull request

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/action-light.webp"><img align="right" width="110" src="docs/images/art/action-dark.webp" alt=""></picture>

```yaml
name: New build commands
on: pull_request
permissions:
  contents: read
jobs:
  look:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v6
        with:
          fetch-depth: 2
          persist-credentials: false
      - uses: Revengesuzuki/rsBuildRuns@v0.18.0
```

New commands show up on the changed lines and in the job summary, and the step fails so that somebody looks. With `report-only: true` it lists them and passes. On events other than `pull_request`, set `base` and `head` yourself.

The step reads git objects. It does not check out, configure or build the pull request, and it needs no token. On x64 Linux, x64 Windows and macOS it downloads a finished program from the release page and checks it against the SHA-256 in `downloads.txt`. If that does not work out, it compiles the program, which takes about half a minute. Another job that builds the same pull request will not wait for it, so give that job `needs: look` if it should.

## On your computer

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/install-light.webp"><img align="right" width="110" src="docs/images/art/install-dark.webp" alt=""></picture>

You need git, CMake 3.20 and a C++20 compiler.

```sh
cmake -S . -B build
cmake --build build
build/rsbuildruns main...their-branch
```

`main...their-branch` starts from the commit where the two went apart, as a pull request does. `rsbuildruns old new` compares two commits as they are. `-C` picks another folder, and `--format json` is for scripts.

| Exit code | Meaning |
|---|---|
| 0 | No new command in the build files that changed |
| 1 | There are new or changed commands |
| 2 | Something could not be checked: a file that does not parse, a commit this clone does not have |

A file that cannot be read never counts as clean.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## Where it looks

**MSBuild** (`.vcxproj`, `.csproj`, `.vbproj`, `.fsproj`, `.proj` and any other ending with `proj` when the file is a `<Project>`, `.props`, `.targets`, `.vcxitems`, `.projitems`, `packages.config`, `nuget.config`, `global.json`, `dotnet-tools.json`, `packages.lock.json`, `Directory.Build.rsp`, `MSBuild.rsp`, publish profiles, the `.user` file next to a project, and the older `.vcproj`, `.vsprops` and `.vdproj`): build events, `Exec`, custom build steps, NMake command lines, `DownloadFile`, inline tasks, task assemblies, loggers, analyzers, also those that the build makes itself, package sources and the packages that have to come from each of them, imports from the network or from a path outside the repository, a `ProjectReference` that leads outside, folders that packages are taken from, and properties that swap the compiler or another tool or name a file that the SDK imports, also when a task sets them or another project is built with them, straight, through a property of their own or through a list. A folder or a name that `Replace`, `Substring`, `Combine` or another property function puts together is worked out where that is possible. Logs and results of MSBuild that an option writes to such a place. A project that `MSBuild.rsp` names, because it is built when the command line names none. An assembly that the .NET SDK loads for its own tasks, or the folder in front of every import from a package, when a property names another one. Packages that take the place of parts of the SDK, such as its compiler for native code. A project that a task rewrites before it is built, and an assembly beside the code of an inline task or for a check of the build. A package source whose certificate is not checked, one without encryption that is allowed, a proxy, a signature that is trusted or the place packages are sent to in `nuget.config`. Files that a target writes, copies or unpacks into the home folder or among the hooks of git, and project files that it writes under a name from a property. A product, its documentation or a file that is copied beside it, when the folder or the name leads to such a place, and a target that deletes something in the home folder. The same goes for files that other tasks write, such as `Csc`, and for `CopyFileToFolders` of a C++ project. The compiler, the linker and other tools that the .NET SDK starts to make native code, options for them that a shell would run, steps for the trimmer, and a startup hook in a `RuntimeHostConfigurationOption`. A library that the build starts to register it, text templates that run in every build, the commands of a project for JavaScript, and extensions and tools of WiX. The program that the .NET SDK copies under the name of the project, when a property names another one. SDK packages that are not Microsoft's, also when only `global.json` gives them another version, and an SDK that `global.json` takes from a folder. A .NET tool in `dotnet-tools.json` that is new or has another version, when a build file starts it.

**Solutions** (`.sln`, `.slnx`, `.slnf`): projects outside the repository, projects in a file whose name does not say that it is one, and a filter for a solution that is outside.

**CMake** (`CMakeLists.txt`, `.cmake`, `.cmake.in`): `execute_process`, `add_custom_command`, `add_custom_target`, `try_run`, `check_c_source_runs` and its relatives, `file(DOWNLOAD)`, `FetchContent`, `ExternalProject`, CPM, `install(CODE)`, `cmake_language`, CMake code written with `file(WRITE)` or `file(GENERATE)` or copied from a file with another ending, git hooks, files and finished programs that are put into the home folder, into the settings of the clone or where a login or the start of the system runs them, also by `install`, by a variable, by the name of a target, out of an archive, by a download, as the output of a command, by `cmake -E copy`, or by a function of the project that is given the folder, also when the path is put together with `$<...>`, files that `file(UPLOAD)` sends away, files that MSBuild, make or CMake look for by themselves such as `Directory.Build.targets` or a query for the instrumentation of CMake, `add_subdirectory` and `include` with a path that leads out of the repository or into the build folder, `include` of a file that does not look like CMake code, folders outside the repository in `CMAKE_MODULE_PATH`, `CMAKE_PREFIX_PATH`, `<package>_DIR`, `FETCHCONTENT_BASE_DIR` or `find_package` itself, a folder inside it when `find_program` finds something there, and settings that swap the compiler, a launcher, the linker or the toolchain file, whichever command gives them their value: `set()`, `string(JOIN)`, `file(READ)`, a loop, or a function that is given the name. The programs that Doxygen starts, the program in front of the tests, the addresses of `ExternalData`, `load_command`, `load_cache`, the plug-ins for `protobuf_generate` and the commands of a script for `ctest -S` count as well. So do the settings of CPack that rpmbuild, NSIS or WiX run while a package is made, such as `CPACK_RPM_SPEC_INSTALL_POST` or a macro that replaces a tool or a step of rpmbuild, a `!system` in a text for NSIS or a script for Inno Setup, and the programs it uses. So do another folder for the modules of CMake itself, and `.pc` files from outside for `cmake_pkg_config`. It says so when a download has no hash or follows a branch.

**CMake presets** (`CMakePresets.json`, `CMakeUserPresets.json`, other `.json` files with `preset` in their path, and `CMakeSettings.json`): toolchain files, and the cache and environment variables that pick a compiler, a launcher or another tool, or bring in more CMake code, folders outside the repository where packages are looked up, and options for make or MSBuild such as `-C` or `MAKE=`. The commands and the shell for rsync that Visual Studio takes from both. `${presetName}` is followed to the presets of the file, and `$env{X}` to the environment they set, also from the CMake files. A value it gives to a variable of your CMake files is followed there.

In all of them, options that load a plugin into the compiler, pick another linker or name a folder or file from which the compiler takes its own parts. Flags with a `;` or a backtick in them count too when CMake hands them to a shell. So do environment variables that make a compiler, a shell, an interpreter or a package manager start something else or take its settings, packages or parts from another place, such as `PATH`, `TAR_OPTIONS`, `CONFIG_SITE`, `OPENSSL_CONF`, `CMAKE_CONFIG_DIR`, `EM_CONFIG`, `PIP_INDEX_URL`, `HTTPS_PROXY` or a linker in `RUSTFLAGS`. The same goes for settings that turn off the check of certificates or name others to believe, such as `CMAKE_TLS_VERIFY`, `GIT_SSL_NO_VERIFY` or `SSL_CERT_FILE`.

**Xcode** (`project.pbxproj`, `.xcconfig`, `.xcscheme`, workspaces, `Package.resolved`): script phases, build rules with a script, targets with a build tool of their own, scripts before and after an action of a scheme, a command file for the debugger, breakpoints that run a shell command, a script or a command such as `platform shell`, plug-ins of Swift packages, build settings that swap the compiler, the linker or another tool, options for the compiler, also those of a single source file, settings files, packages and projects outside the repository, an SDK that is taken from a folder, and products or files that are put into the home folder, among the hooks of git or, by a plain build, where they are installed, also when a setting names the folder or the name has `../` in it. A setting that a script uses is followed, for the target the script belongs to.

**Swift packages** (`Package.swift` and those for one version of Swift, `mirrors.json`, `registries.json`): build plug-ins and macros, finished libraries that are downloaded, options for the compiler and linker in `unsafeFlags`, packages in a folder outside the repository, other addresses for packages, and calls such as `Process()` or `system()` in the manifest itself, which run as soon as the package is looked at, also when they are in a function of the manifest, code there that writes or deletes files, opens a connection, or gets a class or function by its name, and texts that it fetches from an address. Options in `unsafeFlags` that are put together by a call or come from the environment are marked `cannot tell`. A package in a folder that the environment names counts as well. A name is replaced by what the manifest gives it, also by a call of its own functions, a loop, a list or a type of its own, as in `E.url`. Code inside a text, `"\(...)"`, is read as well.

**vcpkg** (`vcpkg.json`, `vcpkg-configuration.json`): registries other than Microsoft's or another branch of it, the packages that come from each of them, `overlay-ports` and `overlay-triplets`. In a `portfile.cmake` also `vcpkg_from_github` and its relatives, `vcpkg_download_distfile`, also when only the hash changes, `vcpkg_execute_required_process`, text that `vcpkg_replace_string` puts into the build files of a package, the `PRERUN_SHELL` of `vcpkg_configure_make`, Python packages, patches, options that hand CMake code to the package, and those that give make, qmake, MSBuild, Meson or GN another compiler. Options such as `--x-scripts-root` and `--binarysource`, wherever they are set.

**Unreal** (`.uproject`, `.uplugin`): `PreBuildSteps`, `PostBuildSteps` and other lists of steps, plugin folders outside the repository, an engine that is taken from a folder, programs, folders and other computers in `BuildConfiguration.xml`, code for Gradle in `.xml` files with `_UPL` in their name or `UPL` or `APL` at its end, what a script for BuildGraph spawns and which commands of AutomationTool it calls, and the C# projects that UnrealBuildTool and AutomationTool build and load as plug-ins of their own.

**VS Code and Visual Studio folders** (`.vscode/tasks.json`, `.code-workspace`, `tasks.vs.json`): the command of a task with its arguments, shell and folder, also when only one system gets another one, tasks that start as soon as the folder is opened, and environment variables like those above. From `.vscode/settings.json` and `.vscode/cmake-kits.json` what the CMake extension hands to CMake: its cache variables, arguments, environment, compilers, toolchain files and the program it takes for CMake.

**Projects for small devices** (`.cproject` of Eclipse, `.uvprojx` and `.uvproj` of Keil, `.ewp` of IAR): the steps before and after the build, and a make or compiler that the project names itself.

To follow a variable it reads the other build files too: parent folders, included files, `Directory.Build.props` and the projects that import a `.targets` file. Properties of CMake targets, files and folders are followed in the same way, and so is the text of a script that a build file writes and a command starts. When your project wraps `execute_process` or a download in its own CMake function, a call of that function is reported when its arguments decide what runs, where it runs or which options it gets.

The same command in another folder counts too. `npm install` runs whatever the `package.json` next to it says, so a new `WORKING_DIRECTORY`, or `WorkingDirectory` of an `Exec`, can be a new command.

When a pull request brings in a copy of another project, that can be hundreds of commands. Ten or more from a folder that had no build files before are printed as one block, one line each. They all count.

When the same edit is made in many files, such as one line in thirty projects, it is printed once with the list of files and counts as one. That needs the same text, the same values behind its variables and the same text before.

Some things are listed below the findings and do not fail the check:

- a NuGet package that no build file named before, because it can bring build commands of its own, a version of a known package that none named before, and a package whose build files were left out until now
- a package, or a version of one, that only `packages.lock.json` names, and other content for a version that was there
- the same for packages of Swift and vcpkg. For Swift that is the address, and the commit in `Package.resolved` when it has one
- a .NET tool that is new or has another version, when no build file starts it
- a changed file that an unchanged command runs: a script, a patch, a program without an ending, the text file a command is read from, a file with options for the compiler, or the source of a program that the build makes first
- changed or new files in the libraries of such a program, in one line for each program, and the same for a C# project that `dotnet run` or the compiler starts
- the same command under a different condition, also that of a preset
- something that decides whether an unchanged command runs: an option or property in the condition around it, or around the `include`, `Import` or `add_subdirectory` of its file, a target that something names for the first time, also in another project, a function that is called for the first time, a project that a solution or an Xcode workspace did not have or did not build, a plugin that a `.uproject` or another plugin switches on, a triplet of the repository that vcpkg did not get before, a task of VS Code that another one starts now, or a folder for plugins that a project did not look into
- a version number, an on/off value, one more source file, one more data file of a kind that a list already has, or one more target of the project in a list of them, handed to a program
- a variable that holds the program and has lost one of its values, or has the same ones in another order
- a package source that fewer packages have to come from
- a project that `FetchContent_Declare` names and that something fetches for the first time
- file work such as `cmake -E copy` or unpacking an archive, and commands that only moved
- what it saw but did not look into, such as an updated submodule

## Where it does not

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/limits-light.webp"><img align="right" width="110" src="docs/images/art/limits-dark.webp" alt=""></picture>

CMake is a whole programming language, and MSBuild is close to one. rsBuildRuns reads the files and does not run them, so some of it stays out of sight.

- When the program or address depends on something only known while the build runs, the command is marked `cannot tell`.
- It does not work out which branch of an `if` is taken. A variable set in three places has three possible values, and a change to any of them is reported.
- A second copy of a command that is already in the same file is not reported.
- A changed script is only noticed when the command names it. What the script itself starts is not followed. Of a program that the build makes and runs, its own source files and those of the libraries in it are listed. What `file(GLOB)` puts into a library is not known here. For a C# project, the files in its folder are taken to be its sources.
- Commands that come with a NuGet package, a fetched project or a submodule are not read. A `packages.lock.json` that is new is compared with nothing. Another version of the .NET SDK in `global.json` is not mentioned.
- A .NET tool that only a script starts is listed, not counted, because the script is not read.
- For a command that was there before, only on/off values, numbers and single words are looked at in its condition. If it waits for a file to exist or for a version such as `3.20`, nothing says that it can run now.
- `find_package`, and `include` of a name that CMake looks up, can run code that is installed on your computer. Only a new folder to look in is reported, and not when it is below `/usr`, `/opt/homebrew` or `/opt/local`. A path that starts with a variable nothing here sets is not reported either.
- `RunCommand` and other settings for `dotnet run` are left out, they do not build anything.
- Which target or scheme of Xcode somebody builds is not known, so a script phase counts in all of them. What Xcode only does when it starts or tests the finished program is left out, apart from the scripts and the debugger file of a scheme. Test plans are not read for the same reason. `Package.swift` is a program, and only the calls named above are read in it. Names are filled in with everything the manifest gives them, whatever the order. What a call does to a text is not worked out. The sources of plug-ins and macros are not read.
- Shell or Python scripts are not read. When a build file writes one, its text is compared like the value of a variable.
- `.ini` files of Unreal are not read. `BuildConfiguration.xml` is only seen when it is in the repository, and most people have theirs elsewhere.
- In VS Code, `launch.json` and `cmake-variants.yaml` are not read, and neither are the settings of other extensions. A `.rules` file of an old Visual Studio project is named when the project starts to use it, not read.
- `Build.cs` and `Target.cs` are named when they change, not analysed. Makefiles, Gradle, Meson, Bazel, text templates (`.tt`) and package manager scripts are not read at all.
- `CPACK_PACKAGE_DESCRIPTION_FILE` is not mentioned, although rpmbuild runs what stands in `%(...)` in that file.
- `add_test` is left out. It runs with the tests, not with the build. `gtest_discover_tests` does run the test program during the build, and is not mentioned either.
- What a finished package does when somebody installs it is left out, such as a `postinst` for Debian or the commands of an installer.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## Tried on

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

The numbers are from December 2026, on about one year of history of 486 public projects, most of them in C++ or C#, in the ninth, tenth, seventeenth and eighteenth group also Swift and Objective-C. Nothing was built, only read. All groups but the first were set aside and only used once that version was finished.

| | First 27 (0.2.0) | Second 27 (0.2.0) | Third 27 (0.3.0) | Fourth 27 (0.4.0) | Fifth 27 (0.5.0) | Sixth 27 (0.6.0) | Seventh 27 (0.7.0) | Eighth 27 (0.8.0) | Ninth 27 (0.9.0) | Tenth 27 (0.10.0) | Eleventh 27 (0.11.0) | Twelfth 27 (0.12.0) | Thirteenth 27 (0.13.0) | Fourteenth 27 (0.14.0) | Fifteenth 27 (0.15.0) | Sixteenth 27 (0.16.0) | Seventeenth 27 (0.17.0) | Eighteenth 27 (0.18.0) |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Commits that touch a build file | 4,381 | 2,583 | 1,853 | 2,912 | 1,705 | 3,218 | 6,440 | 3,015 | 5,139 | 3,304 | 1,434 | 2,742 | 3,101 | 2,203 | 3,667 | 3,400 | 2,488 | 2,258 |
| Of those, commits with a new or changed command | 397 (9.1%) | 151 (5.8%) | 161 (8.7%) | 204 (7.0%) | 257 (15.1%) | 93 (2.9%) | 463 (7.2%) | 301 (10.0%) | 106 (2.1%) | 380 (11.5%) | 77 (5.4%) | 155 (5.7%) | 403 (13.0%) | 308 (14.0%) | 522 (14.2%) | 405 (11.9%) | 187 (7.5%) | 127 (5.6%) |
| Findings | 879 | 375 | 386 | 560 | 483 | 185 | 957 | 603 | 177 | 1,038 | 116 | 261 | 700 | 695 | 1,700 | 1,428 | 423 | 238 |
| Downloads among them | 423 | 90 | 49 | 122 | 233 | 34 | 193 | 126 | 6 | 477 | 42 | 96 | 327 | 180 | 305 | 102 | 99 | 53 |
| Findings where only a variable changed | 126 | 55 | 39 | 166 | 135 | 44 | 214 | 152 | 23 | 149 | 23 | 32 | 140 | 131 | 298 | 239 | 82 | 26 |
| Marked `cannot tell` | 62 | 64 | 81 | 51 | 51 | 26 | 154 | 16 | 7 | 132 | 4 | 15 | 49 | 67 | 156 | 202 | 27 | 17 |

One project in the first group updates its extensions through its own download function and makes up a third of those findings. In the fourth, one commit that brought in a copy of another project makes up 163. In the fifth, 72 of the 257 commits belong to one project that raises the version numbers of its downloads all the time. On one commit of that group the program crashed at first, and the numbers are from after the fix.

In the sixth group, 9 findings were .NET tools that the build starts, and 6 findings stood for the same edit in more than one file. New versions of packages were listed for 854 commits there, about three lines each.

In the seventh, one project makes up a third of the commits and of the findings, and 122 of those marked `cannot tell`. Folders outside the repository where packages are looked up came up 6 times, and a `ProjectReference` that leads outside came up 6 times.

In the eighth, one commit that brought in a copy of build files makes up 68 findings. Eight were projects outside the repository in a solution, and 20 times a changed file was named that an unchanged command runs.

The ninth group was picked for Xcode and vcpkg. 73 of its findings in 54 commits are in files of Xcode, most of them script phases. One project makes up a third of the commits. New versions of packages were listed for 400 commits, about two lines each. Plug-ins, the options of single files and a few more settings were added after that, which changed nothing in the table.

The tenth group was picked for `Package.swift`. 418 of its findings in 126 commits are in files of Swift packages, and 346 of those are the finished libraries that one project publishes and names with every release. Another project makes up 298 of the rest. For 11 commits a changed file in the libraries of a program that the build runs was listed. The rule for data files in a list and the name in front of a finished library came after a first look at the group. The numbers are with them, and the name made 19 findings more.

The eleventh group was picked for MSBuild and Unreal. It is the quietest one: eight of its projects had fewer than ten commits that touch a build file. One commit that sorts the package sources of its project makes up 12 of the findings. In 73 commits a changed source of something that the build makes and then runs was listed, in 81 lines. 41 of them belong to one project with CMake and 27 to one whose C# projects are loaded into the compiler. New versions of packages were listed for 368 commits, about three lines each.

The twelfth group was picked for Xcode, vcpkg and solutions. One project makes up two fifths of the commits. What 0.12.0 reads for the first time, such as an SDK from a folder or a certificate that is not checked, did not come up in that year, so nothing here says how often it is wrong. 40 of the findings are SDK packages in another version. One project keeps the template of a `vcpkg.json` under that very name, and 17 times the program said that it could not be read. It is taken for a template now. New versions of packages were listed for 392 commits, not quite three lines each.

The thirteenth group was picked for CMake presets, NuGet and Unreal. One project that takes its libraries into its own build, one download after the other, makes up a third of the findings. Two rules came after a first look at the group: an SDK package that another project had in the same version is no news, and the arguments of a function that parses its leftovers a second time are told apart. Without them there were 189 findings more. What 0.13.0 reads for the first time came up seldom: parts of the compiler from another toolchain nine times, assemblies for the tasks of the .NET SDK five times and a rewritten project twice. New versions of packages were listed for 629 commits, about six lines each, and more than half of the lines are from one project. 36 times a file could not be read, all of them templates for new projects.

The fourteenth group was picked for CMake, with a few projects for MSBuild. Three projects with many samples and tests make up half of the findings. What 0.14.0 reads for the first time came up seldom: a folder with a toolchain twice, and a lock file in one project, where it brought 204 of the 1,305 lines about new versions of packages. New versions were listed for 381 commits, between three and four lines each.

The fifteenth group was picked for CMake and .NET. One project makes up 38% of the findings and another 20%. What 0.15.0 reads for the first time came up three times: the program that checks the memory twice, and a folder with the headers of another system. The build folder in `CPACK_INSTALL_CMAKE_PROJECTS` counted at first, but that is what every package is made from, and the numbers are without it. New versions of packages were listed for 155 commits, two or three lines each.

The sixteenth group was picked for CMake and .NET as well. One project makes up 37% of the findings, most of them in the scripts for its tests, and another 32%. What 0.16.0 reads for the first time came up 20 times: the compiler, the linker and other tools for native code in .NET, and a library that a program loads whenever it starts. New versions of packages were listed for 552 commits, six or seven lines each.

The seventeenth group was picked for `Package.swift`, vcpkg, presets and NuGet. One project makes up 36% of the findings and another 18%. Of the ten projects with Swift, eight had one finding or none. What 0.17.0 reads for the first time came up four times, in two commits of one project: text that a port replaces in a CMake file, and the folder of Visual Studio that vcpkg uses. New versions of packages were listed for 486 commits, six or seven lines each.

The eighteenth group was picked for solutions, Xcode, .NET and CMake. One project makes up two fifths of the commits and a third of the findings, another a quarter of the findings, and twelve had none. What 0.18.0 reads for the first time came up eight times, all tasks of VS Code in the largest project. New versions of packages were listed for 1,134 commits, about four lines each. Eight times a file could not be read: a CMake file that is wrong on purpose, for a test of an editor, and a template for a project of Xcode.

What decides whether an unchanged command runs changed in 15 commits of the fifth group, in 6 of the sixth and in 27 of the seventh.

From each group that was set aside, 50 findings were picked at random and read one by one:

- In the second, 49 were commands or downloads that had changed. One was wrong, a target name taken for a command, and that is fixed.
- In the third, 39 were. Seven were calls of a function that adds a sample program and lists its files, and four were a longer list of `.proto` files. Neither counts any more.
- In the fourth, 48 were. One came from a `find_program` that lost its `REQUIRED`, which is fixed. One came from compiler flags that another file saves and puts back.
- In the fifth, 48 were. One was a number for a program whose whole command line is in a variable, which no longer counts. One was a longer list of headers for a script.
- In the sixth, 46 were. Two were commands that had lost one way to find their program and got nothing new, and one was a `cmake -E` copy whose kind is in a variable. Both kinds are fixed, which leaves 182 findings in 91 commits. One was a longer list of programs to sign.
- In the seventh, 48 were. One was a longer list of source files, which no longer counts. One was a `cmake -E echo` with a `;` in its text.
- In the eighth, 43 were. Five were a longer list of `.msg` files for a script and one was a shorter list of `.yaml` files. One was a folder said to be outside the repository that is not. All three kinds are fixed, which leaves 555 findings in 265 commits.
- In the ninth, 44 were. Five were a longer list of tests, from which a list of commands is made, and one was a longer list of data files for a script.

- In the tenth, 45 were. Four were properties that a project sets for a `.targets` file it shares with others, and one was a new checksum for a script.
- In the eleventh, 41 were. Four were a longer list of C++ module files for a checker, which no longer counts and leaves 109 findings in 70 commits. Three were lists of files under a new name, one was a list of file names for a script, and one was a `cmake -E copy` out of a folder that comes from elsewhere.
- In the twelfth, 46 were. Three were a longer list of programs of the project, for which one command each is made. One set the compiler of one language to that of another, which no longer counts and leaves 259 findings.
- In the thirteenth, 40 were. The other ten were calls of a function that adds a program or library and lists its files. They count because the name of the target decides which script in the build folder runs, or because the files are handed to a script. The first kind no longer counts when the project writes that script itself. On the two projects with the most of them, that takes away 105 findings.
- In the fourteenth, 47 were. Two were links between installed files and one was a copy of a library that `find_file` had found. Both kinds are fixed, which leaves 684 findings in 305 commits.
- In the fifteenth, 47 were. Three were copies of files, two of them with a `~` in the name. A `~` inside a name no longer counts. That took away one of the three and leaves 1,699 findings.
- In the sixteenth, 47 were. Three were calls of a function that checks what a test printed. The name of the test stands where a program could be.
- In the seventeenth, all 50 were.
- In the eighteenth, all 50 were.

That says nothing about whether anyone would have minded.

## What it misses

To see what gets past it, `tests/misses.cpp` puts a new or changed command into the build files of a real project, one at a time and in memory only. On the eighth group that made 1,522 changes of 22 kinds, such as a new `Exec`, another program in a variable or another download address. 1,405 were findings, 111 were new packages listed by name, and one was another folder for a command that only copies. Five went unseen, all in project files of another tool that end in `proj` and were taken for MSBuild. They are left alone now. Of the 4,426 changes to the three groups before, one had gone unseen, with the versions of that time. On the ninth group it made 847 changes, now also to files of Xcode and vcpkg. 771 were findings, 75 were new packages listed by name, one was another folder for a command that only copies, and none went unseen. On the tenth it made 1,428, of 30 kinds and also to `Package.swift`: 1,334 findings, 90 new packages, 4 were another folder for a command that only copies or unpacks, and none went unseen. On the eleventh it made 1,197: 1,057 findings, 138 new packages, 2 were another folder for a command that only copies, and none went unseen. On the twelfth it made 1,298, of 32 kinds and now also to solutions: 1,159 findings, 138 new packages, one was another folder for a command that only copies, and none went unseen. On the thirteenth it made 1,549, of 25 kinds: 1,452 findings, 94 new packages, 3 were another folder for a command that only copies, and none went unseen. On the fourteenth it made 1,842, of 29 kinds: 1,718 findings, 122 new packages, 2 were another folder for a command that only copies, and none went unseen. On the fifteenth it made 1,687, of 26 kinds: 1,607 findings, 75 new packages, 5 were another folder for a command that only copies or unpacks, and none went unseen. On the sixteenth it made 1,616, of 30 kinds: 1,503 findings, 111 new packages, 2 were another folder for a command that only copies or unpacks, and none went unseen. On the seventeenth it made 1,360, of 31 kinds: 1,255 findings, 100 new packages, 5 were another folder for a command that only copies or unpacks, and none went unseen. On the eighteenth it made 1,091, of 29 kinds: 966 findings, 119 new packages, one was another folder for a command that only copies, and 5 went unseen. Those were changes to five files that describe the format of CMake presets and hold none.

Those are plain changes. The same file has a list of 1,833 ways to hide a command. Version 0.3.0 found 32 of the first 59. After it had been changed for those, it found 17 of 29 new ones. The next 14 are mostly about a command that was there and did not run. When they were written, 2 were found, 5 were listed and 7 were missed. The next 18 are about .NET tools, folders outside the repository and package versions, and version 0.5.0 missed all of them. Of the 60 after that, version 0.6.0 found one.

The next 129 were written with the source at hand, looking for what it does not read. They are about properties of targets, files that become build code under another name, more ways to fill a variable, solutions, and what git, make and the modules of CMake start on their own. Version 0.7.0 found 2 of the first 109. After the program had been changed for those, it found none of the other 20 and listed 4. Except for the few that need Visual Studio, Xcode, clang or Unreal, all ways from the 121st to the 309th were tried with CMake 3.28 or the .NET SDK 10 first, to see that something runs.

The next 67 are about Xcode and vcpkg. Version 0.8.0 reads neither and found 2 of the first 55, both in a CMake file. After the program had been changed for those, it found 4 of the other 12. Most of the 22 for vcpkg were tried with vcpkg itself to see that something runs. The 45 for Xcode were not tried, there was no Mac to do it on. They were written from the source of its build system and from projects that use the same things.

The next 65 are about environment variables, Doxygen, Swift packages and files that other tools look for by themselves. Version 0.9.0 found 3 of them and missed the other 62. 55 were tried first, on Linux with CMake 3.28, the .NET SDK 10, Swift 6.2 and the programs they are about. The other ten need Xcode, a registry or a finished library to fetch.

The next 89 are about what MSBuild takes from a task, a list or another project, the code in `Package.swift`, options and folders in presets, sources of what the build runs, and more environment variables. Version 0.10.0 found none of the first 74 and listed one. After the program had been changed for those, it found 2 of the other 15. 84 were tried first, with CMake 3.28 and 4.1, the .NET SDK 10, Swift 6.2 and the programs they are about. The other five need Windows, Visual Studio, vcpkg or Unreal.

The next 87 are about code in `Package.swift` that the version before did not follow, properties for other projects, solutions, Xcode, vcpkg, certificates and plugins of Unreal. Version 0.11.0 found 2 of the first 68 and missed the rest. After the program had been changed for those, it found 7 of the other 19 and listed 2. 54 were tried first, with CMake 3.28 and 4.1, the .NET SDK 10, Swift 6.2, vcpkg, git and Node. The other 33 were not. They were written from the source of the tools, the 14 for Xcode because there was no Mac.

The next 89 are about what the .NET SDK, CMake and Visual Studio take from a property, a preset or the environment, names that a function of MSBuild cuts out of a longer one, plugins of Unreal, and more of `Package.swift` and Xcode. Version 0.12.0 found 2 of the first 71, listed one and missed the rest. After the program had been changed for those, it found 5 of the other 18. 46 were tried first, with CMake 3.28 and 4.5, the .NET SDK 10 and clang 18. The other 43 were written from documents, the source of the tools or the rules of the language.

The next 87 are about places where git or the session of the user starts what lies there, names in a property or a variable, the newer ways to set the cache in CMake, targets of another project, lock files, vcpkg, and files of Unreal. Version 0.13.0 found one of the first 65, listed one and missed the rest. After the program had been changed for those, it found 15 of the other 22 and listed one. 47 were tried first, with CMake 3.28 and 4.5 and the .NET SDK 10. The other 40 were written from documents or the source of the tools.

The next 148 are about CPack, the output and the input of a command, more environment variables, names and folders of a product, tasks of MSBuild under their full name, and things that are deleted or sent away. Version 0.14.0 found none of the first 120 and listed 5. After the program had been changed for those, it found 18 of the other 28. Most of those for CMake, CPack, the environment and the .NET SDK were tried first, with CMake 3.28 and 4.5, rpmbuild, NSIS, the .NET SDK 10 and the programs they are about. Those for Windows, a Mac, Android, WiX and Visual Studio were written from documents.

The next 222 are about commands that give a value to a variable without `set()`, names that are cut, joined or replaced, functions that are given a folder, what a shell or a build event writes, settings of CPack, and the tools that .NET starts to make native code. Version 0.15.0 found 23 of the first 114 and listed 8. After the program had been changed for those, it found 62 of the other 108. Those for CMake, rpmbuild and the .NET SDK were tried first in most cases, with CMake 3.28 and 4.5 and the .NET SDK 10. Those for Xcode, Unreal, Inno Setup, Android and the C++ projects of Visual Studio were written from documents or the source of the tools.

The next 473 are about presets, vcpkg, `Package.swift` and `nuget.config`, and about the parts of the program that were new in 0.16.0. Many of them differ only in the name of a setting. Version 0.16.0 found 172 of the first 307 and listed 4. After the program had been changed for those, it found 92 of the other 166. The macros of rpmbuild, the functions and options of MSBuild, the expressions of CMake, the settings of the vcpkg toolchain, NuGet and about ten of the environment variables were tried first, with CMake 3.28 and 4.5, rpmbuild and the .NET SDK 10. Those for `Package.swift`, Visual Studio and Xcode, the ports of vcpkg and most of the environment variables were written from documents or the source of the tools.

The last 197 are about solutions, `global.json`, tool lists, response files, Xcode, BuildGraph, older projects, tasks of VS Code, and once more about what was new in 0.17.0. Version 0.17.0 found 82 of them, could not read two and missed 113. The program was changed for the first 157 before the other 40 were written. Tabs and carriage returns in a solution, the comment in `global.json`, projects and logs in a response file and the macros of rpmbuild were tried first, with the .NET SDK 10 and rpm. The settings of Xcode were taken from the source of Apple's build system. The rest was written from documents or the source of the tools.

Now it finds 1,726 of all 1,833. Another 98 are listed without failing the check, twelve of them as new packages, and for five it says that it could not read the file. Four are missed: the two among the points above, a description file with a command for rpmbuild in it, and a folder whose name stands in a text file. Each new list found holes, so somebody who looks for a 1,834th way will probably find one.

The tests pass on Linux, Windows and macOS. The numbers above come from Linux, and the action has only been tried on an Ubuntu runner, where it compiled the program. The finished programs were fetched from a local folder and started on all three systems. Fetching them from the release page has not been tried yet. That is enough for Windows projects too, because the files are read and never built.

## Why build files

In June 2025 Trend Micro described [a campaign it links to at least 76 GitHub accounts](https://www.trendaisecurity.com/en/resources-insights/trendai-security-blog/water-curse). The repositories looked like useful tools, and the harmful command sat in the `PreBuildEvent` of a Visual Studio project. Sophos counted [111 repositories using the same trick](https://www.sophos.com/en-us/blog/the-strange-tale-of-ischhfd83-when-cybercriminals-eat-their-own) that month. Those were whole repositories built to deceive, not pull requests. A pull request can put the same line into a project you already trust, and that is the case rsBuildRuns is for.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

Copyright (C) 2026 Revengesuzuki. GPL-3.0-or-later, with the terms in [NOTICE](NOTICE): keep the author's name and the project link, and do not present a changed version as the original.
