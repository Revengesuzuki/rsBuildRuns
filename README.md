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
      - uses: Revengesuzuki/rsBuildRuns@v0.1.0
```

New commands show up on the changed lines and in the job summary, and the step fails so that somebody looks. With `report-only: true` it lists them and passes. On events other than `pull_request`, set `base` and `head` yourself.

The step reads git objects. It does not check out, configure or build the pull request, and it needs no token. Another job that builds the same pull request will not wait for it, so give that job `needs: look` if it should.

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

**MSBuild** (`.vcxproj`, `.csproj`, `.vbproj`, `.fsproj`, `.props`, `.targets`, `.proj`, `.vcxitems`, `.projitems`, `.shproj`): build events, `Exec`, custom build steps, NMake command lines, `DownloadFile`, inline tasks, task assemblies, SDK packages that are not Microsoft's, and properties that swap the compiler or another tool.

**CMake** (`CMakeLists.txt`, `.cmake`, `.cmake.in`): `execute_process`, `add_custom_command`, `add_custom_target`, `try_run`, `file(DOWNLOAD)`, `FetchContent`, `ExternalProject`, CPM, `install(CODE)`, `cmake_language`, CMake code written with `file(WRITE)`, and compiler launchers. It says so when a download has no hash or follows a branch.

**Unreal** (`.uproject`, `.uplugin`): `PreBuildSteps` and `PostBuildSteps`.

Three things are listed below the findings and do not fail the check: file work such as `cmake -E copy`, commands that moved without a change, and things it saw but did not look into, such as an updated submodule.

## Where it does not

CMake is a whole programming language, and MSBuild is close to one. rsBuildRuns reads the files and does not run them, so some of it stays out of sight.

- Variables are followed inside one file. When the program or address comes from a variable set in another file, a new command is marked `cannot tell`. A change made only in that other file is not connected to the command.
- A command behind your own CMake function or macro shows up where the function is written, not where it is called.
- If the command stays the same and the script it runs changes, nothing is reported.
- A command that was there before is not reported when only the condition around it changes.
- Commands that come with a NuGet package, a fetched project or a submodule are not read.
- Shell or Python scripts that the build writes and then runs are not read. The command that runs them is.
- `Build.cs` and `Target.cs` are named when they change, not analysed. Makefiles, Gradle, Meson, Bazel and package manager scripts are not read at all.
- `add_test` is left out. It runs with the tests, not with the build.

## Tried on

The numbers are from December 2026, on about one year of history of 27 public C++ and C# projects. Nothing was built, only read.

| | |
|---|---|
| Commits that touch a build file | 4,381 |
| Of those, commits with a new or changed command | 237 (5.4%) |
| Findings | 516, one per commit at the median |
| Downloads among them | 95 |
| Downloads where only a variable changed | 42 |
| Marked `cannot tell` | 35 |
| Files that did not parse | 2, and CMake rejects both too |

A second script compared each of the 516 with the raw diff. Every one had a changed line behind it, either in the command or in a variable it uses. So the commands did change. That says nothing about whether anyone would have minded.

The tests pass on Linux, Windows and macOS. The numbers above come from Linux, and the action has only been tried on an Ubuntu runner. That is enough for Windows projects too, because the files are read and never built.

## Why build files

In June 2025 Trend Micro described [a campaign it links to at least 76 GitHub accounts](https://www.trendaisecurity.com/en/resources-insights/trendai-security-blog/water-curse). The repositories looked like useful tools, and the harmful command sat in the `PreBuildEvent` of a Visual Studio project. Sophos counted [111 repositories using the same trick](https://www.sophos.com/en-us/blog/the-strange-tale-of-ischhfd83-when-cybercriminals-eat-their-own) that month. Those were whole repositories built to deceive, not pull requests. A pull request can put the same line into a project you already trust, and that is the case rsBuildRuns is for.

## License

Copyright (C) 2026 Revengesuzuki. GPL-3.0-or-later, with the terms in [NOTICE](NOTICE): keep the author's name and the project link, and do not present a changed version as the original.
