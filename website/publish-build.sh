#!/usr/bin/env bash
# SPDX-FileCopyrightText: Ingo Ruhnke
# SPDX-License-Identifier: GPL-3.0-or-later
#
# publish-build.sh TAG DIR      (nix run .#publish-build -- TAG DIR)
#
# Replace the download on the rolling GitHub release TAG with the files in
# DIR, the output of `nix build .#release-win64`. win64.json names the current
# download, so it goes up after that file, and the old one is deleted last.
# A build of an older commit than the published one is skipped.
#
# Needs GH_TOKEN (contents: write) and GITHUB_REPOSITORY.
set -euo pipefail

tag=$1 dir=$2
repo=${GITHUB_REPOSITORY:?}
file=$(jq -er .file "$dir/win64.json")

if ! gh release view "$tag" -R "$repo" >/dev/null 2>&1; then
  gh release create "$tag" -R "$repo" --prerelease --target "${GITHUB_SHA:-master}" \
    --title "Latest build" --notes "The newest build from master."
fi

if old=$(gh release download "$tag" -R "$repo" -p win64.json -O - 2>/dev/null); then
  if [ "$(jq .revCount <<<"$old")" -gt "$(jq .revCount "$dir/win64.json")" ]; then
    echo "The release has a newer build: skipping."
    exit 0
  fi
fi

gh release upload "$tag" -R "$repo" --clobber "$dir/$file"
gh release upload "$tag" -R "$repo" --clobber "$dir/win64.json"
gh release view "$tag" -R "$repo" --json assets --jq '.assets[].name' |
  while read -r asset; do
    case $asset in
      "$file") ;;
      terranova-*-windows-x86_64.zip) gh release delete-asset "$tag" "$asset" -R "$repo" --yes ;;
    esac
  done
