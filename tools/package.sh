#!/usr/bin/env bash
# Copyright (C) 2026 Revengesuzuki
# SPDX-License-Identifier: GPL-3.0-or-later
# Additional terms: see NOTICE

# package.sh <program> <folder>
# Packs a finished program for this system and writes the lines downloads.txt needs for it.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

program=$1
mkdir -p "$2"
out=$(cd "$2" && pwd)
version=$("$program" --version | tr -d '\r' | cut -d ' ' -f 2)
name=rsbuildruns-$version-$(system).tar.gz
box=$(mktemp -d)
cp "$program" "$top/LICENSE" "$top/NOTICE" "$box/"
(cd "$box" && tar -czf "$name" LICENSE NOTICE rsbuildruns*)
mv "$box/$name" "$out/$name"
rm -r "$box"
{
  echo "source $(source_id)"
  echo "version $version"
  echo "$(sha256 < "$out/$name") $name"
} > "$out/$name.txt"
cat "$out/$name.txt"
