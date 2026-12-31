# Changelog

Older versions are described on the [release page](https://github.com/Revengesuzuki/rsBuildRuns/releases).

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
