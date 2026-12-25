# Working notes

For whoever picks this up next. The README says what the program does, this says why it is built that way and what is left.

## State

0.2.0, 25 December 2026. The repository is private and its owner decides when that changes. New features until 20 January 2027, only checks and fixes from the 21st, last version on the 23rd, end on the 25th.

## How it goes together

1. `git.cpp` lists what changed and reads files as git objects. Nothing is checked out.
2. `xml.cpp` with `msbuild.cpp`, `cmake.cpp` and `unreal.cpp` read one file each and know nothing about other files.
3. `project.cpp` holds all build files of one version. It follows variables across files and finds the CMake functions that hand their arguments to a command.
4. `compare.cpp` compares two such versions, `report.cpp` prints the result, `check.cpp` ties it to git.

## Decisions

- A finding needs a new text or a new value. Whether a command looks harmful is never judged.
- `add_test` is left out because it does not run in the build.
- A plain number or on/off value that changes in an argument is not counted. In the program, the address or a script name it is. Without this rule, one project with a daily version number had a finding in every commit.
- Variables set in a CMake function or loop are not visible to other files.
- For a function that takes named arguments, all arguments count. For positional ones only those that reach the command.
- A file that does not parse gives exit code 2. `config.h.cmake` and its kind are listed but do not, since CMake could not run them either.
- The action needs the merge commit with both parents. It stops when it does not have it, because a wrong base would hide commits.
- Text from a pull request is printed between `::stop-commands::` lines, with control and invisible characters written out.

## Measuring

`history` in `tests/` runs the program over many commits:

    cmake --build build --target history
    git -C <clone> log --first-parent --min-parents=1 --format=%H | build/tests/history <clone> > findings.tsv

Use a full clone, or fetch the build files first. Without them every commit fails, which is intended.

What it finds in other people's projects stays out of this repository until they have been told.

Used while developing, so no good for a fair measurement any more: PowerToys, terminal, winget-cli, notepad-plus-plus, dolphin, mgba, mpc-hc, rainmeter, ShareX, wpf, msbuild, cesium-unreal, sentry-unreal, PixelStreamingInfrastructure, imgui, SDL, curl, obs-studio, duckdb, opencv, grpc, fmt, VTK, carla, GameNetworkingSockets, opentelemetry-cpp, llama.cpp.

Used once for 0.2.0: winmerge, Files, PowerShell, ScreenToGif, x64dbg, Cemu, pcsx2, rpcs3, ppsspp, duckstation, assimp, googletest, benchmark, abseil-cpp, spdlog, libzmq, Sunshine, qBittorrent, arrow, folly, rive-unreal, SocketIOClient-Unreal, jellyfin, Vulkan-ValidationLayers, TortoiseGit, Pixelorama, bitwarden server.

## Ideas that are left

- Ready-made downloads, so the action does not have to compile for 15 seconds.
- `WORKING_DIRECTORY` of a command, which is not compared.
- NuGet packages that bring their own `.targets`. A new package reference could at least be named.
- `CMakePresets.json`, which can set a compiler launcher.
- A comment on the pull request is not planned, the annotations do the job without a token.
