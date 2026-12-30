# SPDX-FileCopyrightText: Ingo Ruhnke
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The website (https://terraredux.github.io, sources in website/) and the
# download it serves. terraredux/terraredux.github.io only deploys.
#
#   nix build .#terranova-win64  the Windows folder
#   nix run .#terranova-win64    the same under Wine
#   nix build .#release-win64    its zip and win64.json
#   nix build .#site             the whole site, with a build of this tree
#   nix run .#site-serve         serve .#site on 127.0.0.1:8765
#   nix run .#site-from-release -- OUT
#                                the deployed site, with the download from the
#                                `continuous` release
#   nix run .#publish-build -- TAG DIR
#                                CI: put DIR (= .#release-win64) on TAG
{ pkgs, self, version, terranova-win64 }:
let
  website = ../website;
  # `+` is not safe in the name of a GitHub asset.
  name = "terranova-${builtins.replaceStrings [ "+" ] [ "-" ] version}-windows-x86_64";
  meta = pkgs.writeText "win64.json" (builtins.toJSON {
    inherit version;
    revCount = self.revCount or 0;
    file = "${name}.zip";
    rev = self.rev or self.dirtyRev or "";
  });

  release-win64 = pkgs.runCommand "terranova-release-win64"
    { nativeBuildInputs = [ pkgs.zip ]; } ''
      mkdir $out
      cp -r --no-preserve=mode ${terranova-win64} ${name}
      zip -r -9 $out/${name}.zip ${name}
      cp ${meta} $out/win64.json
    '';

  site = pkgs.runCommand "terranova-site" { nativeBuildInputs = [ pkgs.jq ]; } ''
    bash ${website}/assemble.sh ${release-win64} $out
  '';

  app = name: runtimeInputs: text: {
    type = "app";
    program = pkgs.lib.getExe (pkgs.writeShellApplication { inherit name runtimeInputs text; });
  };
in {
  inherit release-win64 site;
  apps = {
    site-serve = app "terranova-site-serve" [ pkgs.python3 ] ''
      exec python3 -m http.server 8765 --bind 127.0.0.1 --directory "''${1:-${site}}"
    '';
    site-from-release = app "terranova-site-from-release"
      [ pkgs.curl pkgs.jq pkgs.coreutils pkgs.gnused ] ''
        exec bash ${website}/fetch-build.sh "$@"
      '';
    publish-build = app "terranova-publish-build"
      [ pkgs.gh pkgs.jq pkgs.coreutils ] ''
        exec bash ${website}/publish-build.sh "$@"
      '';
  };
}
