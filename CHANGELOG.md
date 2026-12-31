# Changelog

Older versions are described on the [release page](https://github.com/Revengesuzuki/rsBuildRuns/releases).

## 0.24.1, 31 December 2026

- On Windows, a `git.exe` in the top folder of the checked out repository could be started instead of the installed git. So could one next to the program, and on every system one in a folder that `PATH` names as `.` or leaves empty. Git is now looked for in the whole folders of `PATH` only and started by its full path. Everybody who uses rsBuildRuns on Windows should update.
- When no folder in `PATH` has git, the program says so and exits with 2, as before.
