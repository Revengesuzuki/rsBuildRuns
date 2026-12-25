#!/usr/bin/env bash
# Copyright (C) 2026 Revengesuzuki
# SPDX-License-Identifier: GPL-3.0-or-later
# Additional terms: see NOTICE

# Used by package.sh and fetch.sh

top=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

sha256() {
  if command -v sha256sum > /dev/null; then sha256sum; else shasum -a 256; fi | cut -d ' ' -f 1
}

# One number for everything that goes into the program
source_id() {
  (cd "$top" && export LC_ALL=C && for f in CMakeLists.txt src/*; do echo "$f"; cat "$f"; done) | sha256
}

system() {
  case "$(uname -s) $(uname -m)" in
    "Linux x86_64") echo linux-x64 ;;
    Darwin*) echo macos ;;
    MINGW*x86_64 | MSYS*x86_64) echo windows-x64 ;;
    *) return 1 ;;
  esac
}
