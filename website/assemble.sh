#!/usr/bin/env bash
# SPDX-FileCopyrightText: Ingo Ruhnke
# SPDX-License-Identifier: GPL-3.0-or-later
#
# assemble.sh BUILD OUT
#
# Build the site in OUT from the pages next to this script and the download
# in BUILD: win64.json, and the file it names in "file".
set -euo pipefail

build=$1 out=$2
site=$(dirname "$(readlink -f "$0")")
file=$(jq -er .file "$build/win64.json")
version=$(jq -er .version "$build/win64.json")
test -s "$build/$file" || { echo "assemble: missing $build/$file" >&2; exit 1; }

mkdir -p "$out/downloads"
cp "$site/404.html" "$out/404.html"
cp "$build/$file" "$build/win64.json" "$out/downloads/"
sed -e "s|@version@|$version|g" -e "s|@file@|$file|g" "$site/index.html" > "$out/index.html"
if grep -q -E '@(version|file)@' "$out/index.html"; then
  echo "assemble: unreplaced placeholder in index.html" >&2
  exit 1
fi
chmod -R u+w "$out"
