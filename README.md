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

Before you build a project for the first time, `rsbuildruns --folder` lists everything its build files would run, and when.

rsBuildRuns tells you that a command is there. It does not tell you whether the command is safe. You still have to read it, but there is less to read.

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
      - uses: Revengesuzuki/rsBuildRuns@v3.1.0
```

New commands show up in the job summary and on the changed lines, and the step fails so that somebody looks. GitHub shows no more than ten errors for each step on the lines. With `report-only: true` it lists them and passes, unless a file could not be read. On events other than `pull_request`, set `base` and `head` yourself.

The step reads git objects. It does not check out, configure or build the pull request, and it needs no token. On x64 Linux, x64 Windows and macOS it can download a finished program and check it against the SHA-256 in `downloads.txt`. When it cannot be fetched or is another file, the action compiles the program, which takes up to a minute on Ubuntu. Another job that builds the same pull request will not wait for it, so give that job `needs: look` if it should.

## When the command is fine

A command that you have read and want to keep does not have to leave the check red until the merge. Every entry below the report, under "These commands are fine, and the check should pass", is one command:

```text
accept 0be677a3068a3543c0dc5b6410c2aefeee5be648a59022fab32670d0327162fc
  CMakeLists.txt  execute_process
  | sh tools/gen.sh ${ARGS}
  with ARGS: --fast
  together with tools/gen.sh as in 587be6b4c3f9
```

Put it into `.github/rsbuildruns-accepted.txt` on the branch that the pull request goes to, and run the failed job again. In a private repository, close the pull request and open it again instead. The action still needs no token.

The list is only read from the target branch. What a pull request writes into that file counts for nothing until it is merged, so its author cannot accept the commands in it. If the file changes together with anything else, the new entries are findings that nothing can accept. A pull request that changes only this file passes with a warning and shows what merging it would accept.

The yes is for that command in that file, with the same arguments, folder, condition and variables. The check is red again when one of these changes, when another command comes in, or when the pull request changes a script or any other file that the command may use. Sources count if the command names them or starts a program that the build makes. Pictures and `.md` files count only when it names them. The text of an entry has to be the one the program wrote, so nobody can describe a command as something else.

Whoever can write to the target branch can accept. If that should take a second person, protect the branch or give the file an owner in `CODEOWNERS`. A file that could not be read still gives exit code 2, whatever is accepted.

On your computer, `rsbuildruns --format accept main...their-branch` prints the entries.

## When a dependency gets a new version

A pull request that moves a submodule or a `GIT_TAG` is often one line long. What the build of that dependency runs is somewhere else. With `dependencies: true` in the action, or `--dependencies` on your computer, rsBuildRuns fetches the old and the new version and compares the two:

```console
$ rsbuildruns --dependencies main...update-ssl
CMakeLists.txt:4  FetchContent_Declare, changed
    GIT_REPOSITORY https://github.com/example/ssl.git GIT_TAG v3.4.1
  before: GIT_REPOSITORY https://github.com/example/ssl.git GIT_TAG v3.4.0

Inside of ssl  v3.4.0  ->  v3.4.1, from https://github.com/example/ssl:
  cmake/tables.cmake:12  execute_process, new
      python3 tools/tables.py --fetch

  1 new or changed command, in 2 build files that changed.

1 new or changed command, 1 of them a download, in 1 build file that changed. 1 new or changed command inside of 1 dependency in another version.
```

It knows submodules, `GIT_REPOSITORY` with `GIT_TAG` in `FetchContent` and `ExternalProject`, CPM, and archives that GitHub or GitLab makes of a tag or a commit. Commands in there turn the check red like those of the project, and can be accepted in the same way. An entry names the dependency and its address, and counts for the files of that version only.

This is the only part of the program that uses the network, and it is off unless you ask for it. The address and the version come from the pull request, so they are not trusted:

- It only goes to `github.com`, `gitlab.com`, `bitbucket.org` and `codeberg.org`, over `https`, and follows no redirection. So a repository that was renamed is not looked into.
- Git gets no password, no settings of yours and no way to ask, so private repositories are not looked into either.
- Nothing that was fetched is checked out or started. It lies in a folder of its own in the temporary folder, which is deleted at the end, also after Ctrl+C. Only when the program is killed the hard way can it stay there.
- Each dependency may take 150 MB and one minute, all together four minutes, and no more than 20 are looked into.

Your repository and your settings of git stay as they are. A dependency that could not be looked into is listed with the reason, also when `.gitmodules` or CMake is told two addresses or versions for it. It does not fail the check, so read that list. One that is new has nothing to be compared with. Unpack it and use `--folder`.

## Before the first build

A project you downloaded can start a program when you build it, and sometimes as soon as you open it. `--folder` reads the files as they lie there, so an unpacked ZIP is enough, and it starts nothing. Look before you open the folder in an editor.

```console
$ rsbuildruns --folder scanner-main
Can run as soon as an editor opens the project, or git looks at it, before any build:

.vscode/tasks.json:7  task that starts when the folder is opened
    node .vscode/prepare.js

Runs when CMake configures the project or its packages are fetched. Many editors do that by themselves once it is open:

CMakeLists.txt:3  FetchContent_Declare
    URL https://example.com/json.tar.xz
  note: no hash to check it against

Runs when the project is built:

app/Scanner.vcxproj:4  PreBuildEvent
    powershell -File tools\stamp.ps1

Runs only when somebody asks for it, such as a target, a function or a script that nothing else here names, a task, or an installation:

CMakeLists.txt:5  add_custom_target
    clang-format -i src/main.cpp

4 commands and settings, 1 of them a download, in 3 build files.
```

Settings that pick a compiler, a launcher or a folder come last. The settings and hooks of git in the folder are listed as well, because an archive can bring a `.git` of its own, and so are the names of the packages it asks for.

Most projects run something, so a list is no bad sign. In 41 projects that were tried it had between none and 257 entries, in half of them no more than 16. The first part was empty in 33.

For C# it knows which targets an editor starts by itself. That was compared with what the .NET SDK 10 ran in 25 projects made at random, with 900 targets: all 255 that ran were listed as such, and so were 50 that did not run. For C++ projects of Visual Studio nobody has tried that, so there only `InitialTargets` counts. For CMake, 30 projects were configured and what they started then was compared with the list. Of 54 commands, 52 were on it and two only copied or linked a file, which is counted below the list.

## On your computer

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/install-light.webp"><img align="right" width="110" src="docs/images/art/install-dark.webp" alt=""></picture>

You need git, CMake 3.20 and a C++20 compiler.

```sh
cmake -S . -B build
cmake --build build
build/rsbuildruns main...their-branch
```

With Visual Studio the program is `build\Release\rsbuildruns.exe`, after `cmake --build build --config Release`. Git is only looked for in the folders of `PATH`.

`main...their-branch` starts from the commit where the two went apart, as a pull request does. `rsbuildruns old new` compares two commits as they are. `-C` picks another folder, and `--format json` is for scripts. `--accepted` names a list of accepted commands to use instead of the one in the older commit. `--dependencies` looks into new versions of dependencies and needs git 2.29. With `--folder` git is not needed.

| Exit code | Meaning |
|---|---|
| 0 | No new command in the build files that changed, or only accepted ones, or none at all with `--folder` |
| 1 | There are new or changed commands, or any with `--folder`, also when a file could not be read as well |
| 2 | Something could not be checked: a file that does not parse, a commit this clone does not have |

A build file that cannot be read never counts as clean. Neither does a symbolic link that leads out of the repository. Behind one that leads to another place in it, the build files and scripts are compared like those that were there before. Templates that are no scripts are only named.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## Where it looks

**MSBuild** (`.vcxproj`, `.csproj`, `.vbproj`, `.fsproj`, `.proj` and any other ending with `proj` when the file is a `<Project>`, `.props`, `.targets`, `.vcxitems`, `.projitems`, `packages.config`, `nuget.config`, `global.json`, `dotnet-tools.json`, `packages.lock.json`, `Directory.Build.rsp`, `MSBuild.rsp`, publish profiles, the `.user` file next to a project, a changed `.cs` file with `#:` lines in front of its code, and the older `.vcproj`, `.vsprops` and `.vdproj`): build events, `Exec`, custom build steps, NMake command lines, `DownloadFile`, inline tasks, task assemblies, loggers, type libraries in a `COMFileReference`, analyzers, also those that the build makes itself, package sources and the packages that have to come from each of them, imports from the network or from a path outside the repository, a `ProjectReference` that leads outside, folders that packages are taken from, and properties that swap the compiler or another tool or name a file that the SDK imports, also when a task sets them or another project is built with them, straight, through a property of their own or through a list. A folder or a name that `Replace`, `Substring`, `Combine` or another property function puts together is worked out where that is possible. Logs and results of MSBuild that an option writes to such a place. A project that `MSBuild.rsp` names, because it is built when the command line names none. An assembly that the .NET SDK loads for its own tasks, or the folder in front of every import from a package, when a property names another one. Packages that take the place of parts of the SDK, such as its compiler for native code. A project that a task rewrites before it is built, and an assembly beside the code of an inline task or for a check of the build. A package source whose certificate is not checked, one without encryption that is allowed, a proxy, a signature that is trusted or the place packages are sent to in `nuget.config`. Files that a target writes, copies or unpacks into the home folder or among the hooks of git, and project files that it writes under a name from a property. A product, its documentation or a file that is copied beside it, when the folder or the name leads to such a place, and a target that deletes something in the home folder. The same goes for files that other tasks write, such as `Csc`, and for `CopyFileToFolders` of a C++ project. The compiler, the linker and other tools that the .NET SDK starts to make native code, options for them that a shell would run, steps for the trimmer, and a startup hook in a `RuntimeHostConfigurationOption`. A library that the build starts to register it, text templates that run in every build, command lines of NASM and other build customizations, tools in the folders of the compiler or the SDK for Windows when a property names another one, events on another computer, the commands of a project for JavaScript, and extensions and tools of WiX. The program that the .NET SDK copies under the name of the project, when a property names another one. A file or folder that takes the place of a part of the .NET SDK, such as the targets for Razor, WebAssembly, F# or publishing, the analyzers that come with .NET, or another name for `Directory.Build.targets`. SDK packages that are not Microsoft's, also when only `global.json` gives them another version, and an SDK that `global.json` takes from a folder. A .NET tool in `dotnet-tools.json` that is new or has another version, when a build file starts it. The `#:property`, `#:sdk`, `#:package` and `#:project` lines of a C# file that .NET 10 builds without a project mean the same as in a project.

**Solutions** (`.sln`, `.slnx`, `.slnf`): projects outside the repository, projects in a file whose name does not say that it is one, and a filter for a solution that is outside.

**CMake** (`CMakeLists.txt`, `.cmake`, `.cmake.in`): `execute_process`, `add_custom_command`, `add_custom_target`, `try_run`, `check_c_source_runs` and its relatives, `file(DOWNLOAD)`, `FetchContent`, `ExternalProject`, CPM, `install(CODE)`, `cmake_language`, CMake code written with `file(WRITE)` or `file(GENERATE)` or copied from a file with another ending, git hooks, files and finished programs that are put into the home folder, into the settings of the clone or where a login or the start of the system runs them, also by `install`, by a variable, by the name of a target, out of an archive, by a download, as the output of a command, by `cmake -E copy`, or by a function of the project that is given the folder, also when the path is put together with `$<...>`, files that `file(UPLOAD)` sends away, files that MSBuild, make or CMake look for by themselves such as `Directory.Build.targets` or a query for the instrumentation of CMake, `add_subdirectory` and `include` with a path that leads out of the repository or into the build folder, `include` of a file that does not look like CMake code, folders outside the repository in `CMAKE_MODULE_PATH`, `CMAKE_PREFIX_PATH`, `<package>_DIR`, `FETCHCONTENT_BASE_DIR` or `find_package` itself, a folder inside it when `find_program` finds something there, and settings that swap the compiler, a launcher, the linker or the toolchain file, whichever command gives them their value: `set()`, `string(JOIN)`, `file(READ)`, a loop, or a function that is given the name. The programs that Doxygen starts, the program in front of the tests, the addresses of `ExternalData`, `load_command`, `load_cache`, the plug-ins for `protobuf_generate` and the commands of a script for `ctest -S` count as well. So do the settings of CPack that rpmbuild, NSIS or WiX run while a package is made, such as `CPACK_RPM_SPEC_INSTALL_POST` or a macro that replaces a tool or a step of rpmbuild, a `!system` in a text for NSIS or a script for Inno Setup, and the programs it uses. So do another folder for the modules of CMake itself, and `.pc` files from outside for `cmake_pkg_config`. Settings for an external project count also when they stand in a list or go through a function of yours, and so do the programs that the modules of CMake start, such as `GDAL_CONFIG` or `CMAKE_UNAME`. It says so when a download has no hash or follows a branch.

**CMake presets** (`CMakePresets.json`, `CMakeUserPresets.json`, other `.json` files with `preset` in their path, and `CMakeSettings.json`): toolchain files, and the cache and environment variables that pick a compiler, a launcher or another tool, or bring in more CMake code, folders outside the repository where packages are looked up, and options for make or MSBuild such as `-C` or `MAKE=`. The commands and the shell for rsync that Visual Studio takes from both. Programs that CPack starts for a package, such as `RPMBUILD_EXECUTABLE`. `${presetName}` is followed to the presets of the file, and `$env{X}` to the environment they set, also from the CMake files. A value it gives to a variable of your CMake files is followed there.

In all of them, options that load a plugin into the compiler or the linker, start a program in front of its parts or when the linker has an error, name the program that the system puts in front of the finished one or a library that is loaded into it, write a list of files or a map into the settings of a shell, pick another linker, assembler or host compiler, or name a folder or file from which the compiler takes its own parts. Flags, definitions, libraries and options with a `;`, a `|`, a `&` or a backtick in them count too when CMake hands them to a shell. So do environment variables that make a compiler, a shell, an interpreter or a package manager start something else or take its settings, packages or parts from another place, such as `PATH`, `MAKE`, `TAR_OPTIONS`, `CONFIG_SITE`, `OPENSSL_CONF`, `CMAKE_CONFIG_DIR`, `EM_CONFIG`, `PIP_INDEX_URL`, `HTTPS_PROXY` or a linker in `RUSTFLAGS`. The same goes for settings that turn off the check of certificates or name others to believe, such as `CMAKE_TLS_VERIFY`, `GIT_SSL_NO_VERIFY` or `SSL_CERT_FILE`.

**Xcode** (`project.pbxproj`, `.xcconfig`, `.xcscheme`, workspaces, `Package.resolved`): script phases, build rules with a script, targets with a build tool of their own, scripts before and after an action of a scheme, a command file for the debugger, breakpoints that run a shell command, a script or a command such as `platform shell`, plug-ins of Swift packages, build settings that swap the compiler, the linker or another tool or name a list of tools for Swift, options for the compiler, also those of a single source file, settings files, packages and projects outside the repository, an SDK that is taken from a folder, a folder for everything that is built in `WorkspaceSettings.xcsettings`, and products or files that are put into the home folder, among the hooks of git or, by a plain build, where they are installed, also when a setting names the folder or the name has `../` in it. A setting that a script uses is followed, for the target the script belongs to.

**Swift packages** (`Package.swift` and those for one version of Swift, `mirrors.json`, `registries.json`): build plug-ins and macros, finished libraries that are downloaded, options for the compiler and linker in `unsafeFlags`, packages in a folder outside the repository, other addresses for packages, and calls such as `Process()` or `system()` in the manifest itself, which run as soon as the package is looked at, also when they are in a function of the manifest, code there that writes or deletes files, opens a connection, or gets a class or function by its name, and texts that it fetches from an address. Options in `unsafeFlags` that are put together by a call or come from the environment are marked `cannot tell`. A package in a folder that the environment names counts as well. A name is replaced by what the manifest gives it, also by a call of its own functions, a loop, a list or a type of its own, as in `E.url`. Code inside a text, `"\(...)"`, is read as well.

**vcpkg** (`vcpkg.json`, `vcpkg-configuration.json`): registries other than Microsoft's or another branch of it, the packages that come from each of them, `overlay-ports` and `overlay-triplets`. In a `portfile.cmake` also `vcpkg_from_github` and its relatives, `vcpkg_download_distfile`, also when only the hash changes, `vcpkg_execute_required_process`, text that `vcpkg_replace_string` puts into the build files of a package, the `PRERUN_SHELL` of `vcpkg_configure_make`, Python packages, patches, options that hand CMake code to the package, and those that give make, qmake, MSBuild, Meson or GN another compiler, also in a list. A program that a portfile or a triplet puts in the place of Python, ninja, git and others that the helpers for ports start, and a shell or a function of the port that `vcpkg_make_configure` and its relatives run. Options such as `--x-scripts-root` and `--binarysource`, wherever they are set.

**Unreal** (`.uproject`, `.uplugin`): `PreBuildSteps`, `PostBuildSteps` and other lists of steps, plugin folders outside the repository, an engine that is taken from a folder, programs, folders and other computers in `BuildConfiguration.xml`, code for Gradle in `.xml` files with `_UPL` in their name or `UPL` or `APL` at its end, what a script for BuildGraph spawns, which commands of AutomationTool it calls and which other scripts it includes, and the C# projects that UnrealBuildTool and AutomationTool build and load as plug-ins of their own.

**VS Code and Visual Studio folders** (`.vscode/tasks.json`, `launch.json`, `.code-workspace`, `tasks.vs.json`, `launch.vs.json`): the command of a task with its arguments, shell and folder, also when only one system gets another one, what an extension is told by a task of its own kind, tasks that start as soon as the folder is opened, commands that a task asks for its input, and environment variables like those above. A setting that a task uses, `${config:my.tool}`, is followed, and so are `${env.X}`, `${cmake.X}` and other namespaces of Visual Studio. The same goes for the answers that `inputs` in `launch.json` offers. From `launch.json` and `launch.vs.json` the debugger, its arguments and scripts, the program for its connection, what it runs before the program, code that it loads, a script for OpenOCD, a build with Go or cargo in front of it, commands for an input, and commands in a terminal. From `settings.json`, `cmake-kits.json` and `cmake-variants.yaml` in `.vscode` what the CMake extension hands to CMake: its cache variables, arguments, environment, compilers, toolchain files and the program it takes for CMake. Also the shell and the environment that every task gets, the scripts and the `make` of the Makefile extension, and a compiler in the repository that the C++ extension starts to ask for its folders. Of all other extensions the settings whose name says that they hold a program, a command, options or the environment, when the value is a program of the project, an option that starts something or a variable like those above. The names were compared with 78 extensions for C++, C#, Rust, Go, Swift, Java, Python and other languages. In a file `.env`, in any folder, the variables that start a program or load code, and a setting that names another file of that kind.

**Projects of other environments** (`.cproject`, `.project`, `.externalToolBuilders`, `language.settings.xml` and the environment in `.settings` of Eclipse, `.uvprojx`, `.uvproj`, `.uvoptx`, `.uvopt` and `.uvmpw` of Keil, `.ewp`, `.ewd`, `.eww`, `.custom_argvars` and `.mac` of IAR, `.emProject` of Embedded Studio, `nbproject/configurations.xml` of MPLAB X and NetBeans, `.cbp` of Code::Blocks, `.project` of CodeLite, and the `.workspace` of both): the steps before and after the build, a make, compiler or command line that the project names itself, options that load a plugin into the compiler or have a command in them, commands that start a program from the debugger, a library that the debugger loads or a program that writes to the board, a program that Eclipse asks for the folders of the compiler, and the variables such a step uses.

A word that decides what a command does can stand in a variable, as in `file(${how} a DESTINATION b)` or `<Import Project="$(P)"/>`. That variable can get its value in the same file, in another one, in a preset, or from the call of a function. Paths such as `a/x/../b` and letters written as `%65` in a project are read like the plain ones.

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
- something that decides whether an unchanged command runs: an option or property in the condition around it, or around the `include`, `Import` or `add_subdirectory` of its file, a target that something names for the first time, also in another project, a function that is called for the first time, a project that a solution or an Xcode workspace did not have or did not build, a plugin that a `.uproject` or another plugin switches on, a triplet of the repository that vcpkg did not get before, a task of VS Code that another one starts now, a hidden preset that another one inherits from now, or a folder for plugins that a project did not look into
- a version number, an on/off value, one more source file, one more data file of a kind that a list already has, or one more target of the project in a list of them, handed to a program
- a variable that holds the program and has lost one of its values, or has the same ones in another order
- a package source that fewer packages have to come from
- a project that `FetchContent_Declare` names and that something fetches for the first time
- file work such as `cmake -E copy` or unpacking an archive, and commands that only moved
- what it saw but did not look into, such as an updated submodule without `--dependencies`

## Where it does not

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/limits-light.webp"><img align="right" width="110" src="docs/images/art/limits-dark.webp" alt=""></picture>

CMake is a whole programming language, and MSBuild is close to one. rsBuildRuns reads the files and does not run them, so some of it stays out of sight.

- Files over 16 MB are not read and give exit code 2. So does a small file that is made to take up gigabytes once its variables are filled in: what was found up to there is listed, and the file counts as not read. When comparing two commits takes more than ten minutes or 4 GB of memory, the program stops with exit code 2 and lists nothing.
- XML files are read as UTF-8 or UTF-16. When the first line names UTF-7, ISO 2022 or an encoding such as Shift JIS or GB 2312, and the same bytes could say something else in it, the file counts as not read. Projects of MSBuild are left out, because MSBuild does not look at that line.
- A path that starts with a variable nothing here sets, such as `include(${X}/a.cmake)`, is not reported, wherever it may lead.
- When the program or address depends on something only known while the build runs, the command is marked `cannot tell`.
- It does not work out which branch of an `if` is taken. A variable set in three places has three possible values, and a change to any of them is reported. Only a value that the file certainly replaces before it uses it, with one that stands outside of every condition, is left out.
- Values are followed through functions, loops, properties and item lists, but not through everything a task or a command can do with them. Where that ends, a new value in another file can go unseen.
- When the word for an operation or a part of a name comes from a variable with more than seven different values, the first five and the last two are tried. A path or the name of a setting that is put together from variables is tried in up to 200 ways.
- A second copy of a command that is already in the same file is not reported.
- A script that `configure_file()` makes from a template is not read with its variables filled in.
- Some tasks of MSBuild work out a new value from what they are given, and a project can hand values back to the `MSBuild` task of another one. Only the usual ones are followed.
- `--dependencies` needs the whole commit id, the tag or the branch. The start of an id, and a submodule that only gets another address, are named and not looked into.
- Each command needs an entry of its own in the list of accepted ones. Nothing says when an entry is no longer needed.
- `--folder` says when something runs as far as the files tell. Whether a condition holds is not worked out, and a command under "only when somebody asks" can still run when something asks for it in a way that is not read here. A `.cmake` script that no `include` names is listed with the command that starts it, or with the configuration when only a variable or a preset names it. The `.suo` file in which Visual Studio keeps the state of a solution can start code when the solution is opened. It is named and not read. When `.git` is a file that names a repository outside of the folder, as in a working tree or a submodule, the settings and hooks there are not read, and the report says so.
- An accepted command is tied to the files that the pull request changes. What it takes from the network, from a package or from the computer it runs on can change without a word. So can a script that did not change in the pull request and that the target branch changes later.
- When the target branch of an open pull request is changed to another one, GitHub keeps the last result and does not run the check again. Add `edited` to the `types` of `pull_request` if that matters to you.
- A changed script is only noticed when the command names it. What the script itself starts is not followed. Of a program that the build makes and runs, its own source files and those of the libraries in it are listed. What `file(GLOB)` puts into a library is not known here. For a C# project, the files in its folder are taken to be its sources.
- Commands that come with a NuGet package are not read, and those of a fetched project or a submodule only with `--dependencies`. That goes one level deep: a dependency of a dependency is named and not read. It lists everything that the build files there run, also for tests and documentation that your project may never build. Packages of vcpkg and Swift are not fetched. An archive is taken to hold what the tag has, although its author can leave files out of it. A `packages.lock.json` that is new is compared with nothing. Another version of the .NET SDK in `global.json` is not mentioned.
- A .NET tool that only a script starts is listed, not counted, because the script is not read.
- For a command that was there before, only on/off values, numbers and single words are looked at in its condition. If it waits for a file to exist or for a version such as `3.20`, nothing says that it can run now.
- `find_package`, and `include` of a name that CMake looks up, can run code that is installed on your computer. Only a new folder to look in is reported, and not when it is below `/usr`, `/opt/homebrew` or `/opt/local`. A path that starts with a variable nothing here sets is not reported either.
- What only runs when somebody starts the finished program is left out in every environment: `RunCommand` and other settings for `dotnet run`, the program for the debugger in a `.user` file, a host application in Code::Blocks or CodeLite, and `.launch` files of Eclipse outside of `.externalToolBuilders`.
- Of `.cs` files only the changed ones are opened, and only the lines that start with `#:` are read. A property that such a file takes from an unchanged one is not followed, and neither is a pattern such as `lib/**/*.cs` behind `#:include`.
- Which target or scheme of Xcode somebody builds is not known, so a script phase counts in all of them. What Xcode only does when it starts or tests the finished program is left out, apart from the scripts and the debugger file of a scheme. Test plans are not read for the same reason. `Package.swift` is a program, and only the calls named above are read in it. Names are filled in with everything the manifest gives them, whatever the order. What a call does to a text is not worked out. The sources of plug-ins and macros are not read.
- Shell or Python scripts are not read. When a build file writes one, its text is compared like the value of a variable. One that is made from a template in another file is not.
- `.ini` files of Unreal and Keil are not read. `BuildConfiguration.xml` is only seen when it is in the repository, and most people have theirs elsewhere.
- In VS Code, the program that `launch.json` debugs is left out, with its environment and arguments. Settings of an extension go by their name, so one with an unusual name is not seen, and of files with environment variables only those called `.env` are read. One with another name is listed when it changes, if a setting names it. A `cmake-variants.yaml` with anchors, tags or more than one document counts as a file that could not be read. A `.rules` file of an old Visual Studio project is named when the project starts to use it, not read.
- `Build.cs` and `Target.cs` are named when they change, not analysed. Makefiles, Gradle, Meson, Bazel, text templates (`.tt`) and package manager scripts are not read at all.
- `CPACK_PACKAGE_DESCRIPTION_FILE` is not mentioned, although rpmbuild runs what stands in `%(...)` in that file.
- `add_test` is left out. It runs with the tests, not with the build. `gtest_discover_tests` does run the test program during the build, and is not mentioned either.
- What a finished package does when somebody installs it is left out, such as a `postinst` for Debian or the commands of an installer.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## Tried on

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

Nothing was built for this, only read. 73,020 commits from about one year of 648 public projects went through it, most of the projects in C++ or C#. 6,736 of the commits had a new or changed command, about one in 11.

The projects came in 24 groups of 27. All but the first group were set aside and only used once that version was finished:

| | Twenty-second 27 (0.22.0) | Twenty-third 27 (0.23.0) | Twenty-fourth 27 (0.24.0) |
|---|---|---|---|
| Commits that touch a build file | 4,711 | 3,666 | 1,932 |
| Of those, commits with a new or changed command | 592 (12.6%) | 403 (11.0%) | 358 (18.5%) |
| Findings | 3,227 | 985 | 843 |
| Of 50 findings picked at random, commands or downloads that had changed | 48 | 48 | 48 |

Two projects have three quarters of the findings in the twenty-second group and two have half of those in the twenty-fourth. In the twenty-second one, in one commit each, one changed the build of all its libraries and the other brought hundreds of test scripts that start its programs. In all groups, between 39 and 50 of 50 were right, and most of the kinds that were wrong are fixed. That says nothing about whether anyone would have minded.

Most of what 0.19.0 to 0.24.0 read for the first time, such as the projects of Code::Blocks, the settings of VS Code and the parts of the .NET SDK, brought two findings or none in that year. So nobody knows yet how often it is wrong there.

## What it misses

`tests/misses.cpp` puts a new or changed command into the build files of a real project, one at a time and in memory only. On the twenty-fourth group that made 1,354 changes of 25 kinds. 1,325 were findings, 26 were new packages listed by name, and two were another folder for a command that only works on files. One went unseen and does not change what the build runs, a folder that a second one further down replaces.

Those are plain changes. The same file has a list of 2,867 ways to hide a command. The program finds 2,725 of them, lists 130 without failing the check and says for nine that it could not read the file. Three are missed. They were written version by version, and each time the version before missed many of the new ones: 0.23.0 found none of the 73 that are new in 0.24.0. So somebody who looks for a 2,868th way will probably find one.

[docs/MEASURED.md](docs/MEASURED.md) has all groups, what was wrong in them, and which of the ways were tried with the real tools first.

The tests pass on Linux, Windows and macOS. The measurements were made on Linux. In [rsBuildRuns-example](https://github.com/Revengesuzuki/rsBuildRuns-example) the action runs on all three systems. With 0.25.1 it compiled the program there, and with 0.25.2 it fetched the finished one from the release page. That is enough for Windows projects too, because the files are read and never built.

## Why build files

In June 2025 Trend Micro described [a campaign it links to at least 76 GitHub accounts](https://www.trendaisecurity.com/en/resources-insights/trendai-security-blog/water-curse). The repositories looked like useful tools, and the harmful command sat in the `PreBuildEvent` of a Visual Studio project. Sophos counted [111 repositories using the same trick](https://www.sophos.com/en-us/blog/the-strange-tale-of-ischhfd83-when-cybercriminals-eat-their-own) that month. Those were whole repositories built to deceive, which is what `--folder` is for. A pull request can put the same line into a project you already trust, and there the comparison of two commits shows it.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

Copyright (C) 2026 Revengesuzuki. GPL-3.0-or-later, with the terms in [NOTICE](NOTICE): keep the author's name and the project link, and do not present a changed version as the original.
