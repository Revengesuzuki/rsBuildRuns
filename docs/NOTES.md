# Working notes

For whoever picks this up next. The README says what the program does, this says why it is built that way and what is left.

## State

0.3.0, 25 December 2026. The repository is private and its owner decides when that changes. New features until 20 January 2027, only checks and fixes from the 21st, last version on the 23rd, end on the 25th.

## How it goes together

1. `git.cpp` lists what changed and reads files as git objects. Nothing is checked out.
2. `xml.cpp` with `msbuild.cpp`, `cmake.cpp`, `presets.cpp` and `unreal.cpp` read one file each and know nothing about other files.
3. `project.cpp` holds all build files of one version. It follows variables across files and finds the CMake functions that hand their arguments to a command.
4. `compare.cpp` compares two such versions, `report.cpp` prints the result, `check.cpp` ties it to git.

## Decisions

- A finding needs a new text or a new value. Whether a command looks harmful is never judged.
- `add_test` is left out because it does not run in the build.
- A plain number or on/off value that changes in an argument is not counted. In the program, the address or a script name it is. Without this rule, one project with a daily version number had a finding in every commit. The same goes for names of source files, since a project that runs clang-format over a list of its sources had one in half of its commits.
- A changed working directory is a finding, whatever the program is. In a year of the first 27 projects that happened twice, both times for npm, where it decides what runs.
- A new NuGet package is listed but not counted. Most of them bring nothing, and the package itself is not read. `Update` and `PackageVersion` lines are left out, they add no package.
- Any `.json` file with "preset" in its path is opened, because `CMakePresets.json` can include files of any name. Those that hold no CMake presets are ignored, even when they are broken.
- Environment variables of test presets are left out, like `add_test`.
- Variables set in a CMake function or loop are not visible to other files.
- For a function that takes named arguments, all arguments count. For positional ones only those that reach the command.
- A file that does not parse gives exit code 2. `config.h.cmake` and its kind are listed but do not, since CMake could not run them either.
- The action needs the merge commit with both parents. It stops when it does not have it, because a wrong base would hide commits.
- Text from a pull request is printed between `::stop-commands::` lines, with control and invisible characters written out.

## Ready-made programs

`tools/package.sh` packs a program, `tools/fetch.sh` gets one for the action. `downloads.txt` holds the SHA-256 of each file and one number for `CMakeLists.txt` and `src/`. When the sources no longer match that number, `fetch.sh` fails and the action compiles, so an old program is never used for newer sources.

For a new version:

1. Finish the sources and the version number, then run the CI workflow by hand with `all`. It tests on three systems and keeps the packed programs as artifacts.
2. Put the lines of the three `.txt` files into `downloads.txt`, `source` and `version` once. They have to be the same in all three.
3. Tag that commit and attach the three `.tar.gz` files to the release.

While the repository is private, the release page answers 404 without a token and the action compiles. The download from there has to be tried once the repository is public.

## Measuring

`history` in `tests/` runs the program over many commits:

    cmake --build build --target history
    git -C <clone> log --first-parent --min-parents=1 --format=%H | build/tests/history <clone> > findings.tsv

Use a full clone, or fetch the build files first. Without them every commit fails, which is intended.

What it finds in other people's projects stays out of this repository until they have been told.

Used while developing, so no good for a fair measurement any more: PowerToys, terminal, winget-cli, notepad-plus-plus, dolphin, mgba, mpc-hc, rainmeter, ShareX, wpf, msbuild, cesium-unreal, sentry-unreal, PixelStreamingInfrastructure, imgui, SDL, curl, obs-studio, duckdb, opencv, grpc, fmt, VTK, carla, GameNetworkingSockets, opentelemetry-cpp, llama.cpp.

Used once for 0.2.0: winmerge, Files, PowerShell, ScreenToGif, x64dbg, Cemu, pcsx2, rpcs3, ppsspp, duckstation, assimp, googletest, benchmark, abseil-cpp, spdlog, libzmq, Sunshine, qBittorrent, arrow, folly, rive-unreal, SocketIOClient-Unreal, jellyfin, Vulkan-ValidationLayers, TortoiseGit, Pixelorama, bitwarden server.

Read for 0.3.0 before its last rules were written, so no good any more either: ladybird, azerothcore-wotlk, tdesktop, keepassxc, audacity, MuseScore, OpenRCT2, shadPS4, azahar, json, Catch2, raylib, JoltPhysics, ITK, onnxruntime, whisper.cpp, Cataclysm-DDA, PrismLauncher, slang, STL, DirectXTex, sumatrapdf, Avalonia, Flow.Launcher, LibreHardwareMonitor, MonoGame, Radarr.

Used once for 0.3.0: wxWidgets, glfw, bullet3, simdjson, faiss, stable-diffusion.cpp, fish-shell, openmw, entt, flecs, flameshot, mumble, Vita3K, thrift, protobuf, Vulkan-Samples, glslang, vcpkg-tool, DirectXTK, WindowsAppSDK, HandyControl, mRemoteNG, efcore, ImageSharp, Sonarr, DirectX-Graphics-Samples, openvr.

## Ideas that are left

- Calls of a CMake function with named arguments count with all their arguments. That is the largest group of findings nobody needs, for example functions that add a sample and list its files.
- Values that a preset gives to variables of the CMake files.
- A CMake function that takes the working directory as an argument.
- A comment on the pull request is not planned, the annotations do the job without a token.
