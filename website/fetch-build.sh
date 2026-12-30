#!/usr/bin/env bash
# SPDX-FileCopyrightText: Ingo Ruhnke
# SPDX-License-Identifier: GPL-3.0-or-later
#
# fetch-build.sh OUT      (nix run .#site-from-release -- OUT)
#
# Assemble the site with the download from the rolling `continuous` release.
# If that fails, nothing is deployed and the site stays as it was.
set -euo pipefail

out=${1:?usage: fetch-build.sh OUT}
release=${TERRANOVA_RELEASE:-https://github.com/Grumbel/terra-nova-port/releases/download/continuous}
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT

get() { curl -fsSL --retry 3 --retry-delay 2 -o "$build/$1" "$release/$1"; }
get win64.json
get "$(jq -er .file "$build/win64.json")"
bash "$(dirname "$(readlink -f "$0")")/assemble.sh" "$build" "$out"
