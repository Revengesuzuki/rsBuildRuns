# rsBuildRuns

See the commands a pull request adds to your build, before you build it.

A Visual Studio project can run a command before it compiles anything. So can a CMake file, and an Unreal plugin. In a pull request that command is one more line in a file few people read, and the build is green either way. rsBuildRuns compares two commits and prints what the build would now run or download that it did not before.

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

## On every pull request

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
      - uses: Revengesuzuki/rsBuildRuns@v0.4.0
```

New commands show up on the changed lines and in the job summary, and the step fails so that somebody looks. With `report-only: true` it lists them and passes. On events other than `pull_request`, set `base` and `head` yourself.

The step reads git objects. It does not check out, configure or build the pull request, and it needs no token. On x64 Linux, x64 Windows and macOS it downloads a finished program from the release page and checks it against the SHA-256 in `downloads.txt`. If that does not work out, it compiles the program, which takes about 15 seconds. Another job that builds the same pull request will not wait for it, so give that job `needs: look` if it should.

## On your computer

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

## Where it looks

**MSBuild** (`.vcxproj`, `.csproj`, `.vbproj`, `.fsproj`, `.props`, `.targets`, `.proj`, `.vcxitems`, `.projitems`, `.shproj`, `packages.config`, `nuget.config`): build events, `Exec`, custom build steps, NMake command lines, `DownloadFile`, inline tasks, task assemblies, analyzers, SDK packages that are not Microsoft's, package sources, imports from the network, and properties that swap the compiler or another tool.

**CMake** (`CMakeLists.txt`, `.cmake`, `.cmake.in`): `execute_process`, `add_custom_command`, `add_custom_target`, `try_run`, `file(DOWNLOAD)`, `FetchContent`, `ExternalProject`, CPM, `install(CODE)`, `cmake_language`, CMake code written with `file(WRITE)` or `file(GENERATE)`, and settings that swap the compiler, a launcher, the linker or the toolchain file. It says so when a download has no hash or follows a branch.

**CMake presets** (`CMakePresets.json`, `CMakeUserPresets.json` and other `.json` files with `preset` in their path): toolchain files, and the cache and environment variables that pick a compiler, a launcher or another tool, or bring in more CMake code. A value it gives to a variable of your CMake files is followed there.

In all of them, options that load a plugin into the compiler or pick another linker.

**Unreal** (`.uproject`, `.uplugin`): `PreBuildSteps` and `PostBuildSteps`.

To follow a variable it reads the other build files too: parent folders, included files, `Directory.Build.props` and the projects that import a `.targets` file. When your project wraps `execute_process` or a download in its own CMake function, a call of that function is reported when its arguments decide what runs, where it runs or which options it gets.

The same command in another folder counts too. `npm install` runs whatever the `package.json` next to it says, so a new `WORKING_DIRECTORY`, or `WorkingDirectory` of an `Exec`, can be a new command.

Some things are listed below the findings and do not fail the check:

- a NuGet package that no build file named before, because it can bring build commands of its own
- a changed script that an unchanged command names
- the same command under a different condition
- a version number, an on/off value or one more source file handed to a program
- file work such as `cmake -E copy`, and commands that only moved
- what it saw but did not look into, such as an updated submodule

## Where it does not

CMake is a whole programming language, and MSBuild is close to one. rsBuildRuns reads the files and does not run them, so some of it stays out of sight.

- When the program or address depends on something only known while the build runs, the command is marked `cannot tell`.
- It does not work out which branch of an `if` is taken. A variable set in three places has three possible values, and a change to any of them is reported.
- A second copy of a command that is already in the same file is not reported.
- A changed script is only noticed when the command names it. What the script itself starts is not followed.
- Commands that come with a NuGet package, a fetched project or a submodule are not read. A new version of a known package is not mentioned either.
- A property or an option that switches a command on is not reported. The command was there before, only its condition has another value.
- `find_package`, and `add_subdirectory` for a folder outside the repository, can run CMake code that is not here to be read.
- `RunCommand` and other settings for `dotnet run` are left out, they do not build anything.
- Shell or Python scripts that the build writes and then runs are not read. The command that runs them is.
- `Build.cs` and `Target.cs` are named when they change, not analysed. Makefiles, Gradle, Meson, Bazel and package manager scripts are not read at all.
- `add_test` is left out. It runs with the tests, not with the build.

## Tried on

The numbers are from December 2026, on about one year of history of 108 public C++ and C# projects. Nothing was built, only read. All groups but the first were set aside and only used once that version was finished.

| | First 27 (0.2.0) | Second 27 (0.2.0) | Third 27 (0.3.0) | Fourth 27 (0.4.0) |
|---|---|---|---|---|
| Commits that touch a build file | 4,381 | 2,583 | 1,853 | 2,912 |
| Of those, commits with a new or changed command | 397 (9.1%) | 151 (5.8%) | 161 (8.7%) | 204 (7.0%) |
| Findings | 879 | 375 | 386 | 560 |
| Downloads among them | 423 | 90 | 49 | 122 |
| Findings where only a variable changed | 126 | 55 | 39 | 166 |
| Marked `cannot tell` | 62 | 64 | 81 | 51 |

One project in the first group updates its extensions through its own download function and makes up a third of those findings. In the fourth, one commit that brought in a copy of another project makes up 163.

From each group that was set aside, 50 findings were picked at random and read one by one:

- In the second, 49 were commands or downloads that had changed. One was wrong, a target name taken for a command, and that is fixed.
- In the third, 39 were. Seven were calls of a function that adds a sample program and lists its files, and four were a longer list of `.proto` files. Neither counts any more.
- In the fourth, 48 were. One came from a `find_program` that lost its `REQUIRED`, which is fixed. One came from compiler flags that another file saves and puts back.

That says nothing about whether anyone would have minded.

## What it misses

To see what gets past it, `tests/misses.cpp` puts a new or changed command into the build files of a real project, one at a time and in memory only. On the fourth group that made 1,637 changes of 22 kinds, such as a new `Exec`, another program in a variable or another download address. 1,541 were findings, 89 were new packages listed by name, and 7 were `cmake -E` file work listed below the findings. None went unseen.

Those are plain changes. The same file has a list of 88 ways to hide a command. Version 0.3.0 found 32 of the first 59. After it had been changed for those, it found 17 of 29 new ones. Now it finds 82 of all 88. Two more are listed without failing the check, and four are missed. They are among the points above. Somebody who looks for an 89th way will probably find one.

The tests pass on Linux, Windows and macOS. The numbers above come from Linux, and the action has only been tried on an Ubuntu runner, where it compiled the program. The finished programs were fetched from a local folder and started on all three systems. Fetching them from the release page has not been tried yet. That is enough for Windows projects too, because the files are read and never built.

## Why build files

In June 2025 Trend Micro described [a campaign it links to at least 76 GitHub accounts](https://www.trendaisecurity.com/en/resources-insights/trendai-security-blog/water-curse). The repositories looked like useful tools, and the harmful command sat in the `PreBuildEvent` of a Visual Studio project. Sophos counted [111 repositories using the same trick](https://www.sophos.com/en-us/blog/the-strange-tale-of-ischhfd83-when-cybercriminals-eat-their-own) that month. Those were whole repositories built to deceive, not pull requests. A pull request can put the same line into a project you already trust, and that is the case rsBuildRuns is for.

## License

Copyright (C) 2026 Revengesuzuki. GPL-3.0-or-later, with the terms in [NOTICE](NOTICE): keep the author's name and the project link, and do not present a changed version as the original.
