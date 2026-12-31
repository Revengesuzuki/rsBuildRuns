#!/usr/bin/env bash
# Copyright (C) 2026 Revengesuzuki
# SPDX-License-Identifier: GPL-3.0-or-later
# Additional terms: see NOTICE

# fetch.sh <folder> [<list> <address>]
# Puts the ready-made program for these sources into <folder>. When there is none,
# or it is not the file downloads.txt describes, it fails and the action compiles instead.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

none() { echo "No ready-made program: $1"; exit 1; }

folder=$1
list=${2:-$top/downloads.txt}
[ -f "$list" ] || none "there is no $list"
where=$(system) || none "nothing is built for $(uname -s) $(uname -m)"
grep -qx "source $(source_id)" "$list" || none "the sources have changed since the last one"
version=$(sed -n 's/^version //p' "$list")
from=${3:-https://github.com/Revengesuzuki/rsBuildRuns/releases/download/v$version}
name=rsbuildruns-$version-$where.tar.gz
want=$(sed -n "s/ $name\$//p" "$list")
[ -n "$want" ] || none "$name is not in the list"

mkdir -p "$folder"
file=$folder/$name
curl --fail --silent --show-error --location --proto '=https,file' --proto-redir '=https' --retry 2 --max-time 60 --output "$file" "$from/$name" || none "$name could not be downloaded"
[ "$(sha256 < "$file")" = "$want" ] || { rm "$file"; none "$name is not the file that was published"; }
(cd "$folder" && tar -xzf "$name")  # tar takes the D: of a Windows path for a host name
# nor may it stay there, where the action would take it for the one it compiles
"$folder/rsbuildruns" --version || { rm -f "$folder/rsbuildruns" "$folder/rsbuildruns.exe"; none "$name does not run here"; }
