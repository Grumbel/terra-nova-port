# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "Terra Nova: Strike Force Centauri for Linux";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs, ... }:
    let
      # SteamVR's OpenXR runtime needs these, see load_libraries() in src/vr.c.
      vrLibraries = pkgs:
        nixpkgs.lib.makeLibraryPath [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ];
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];

      # The Windows build and the website are made on x86_64 Linux.
      hostPkgs = nixpkgs.legacyPackages.x86_64-linux;
      versionBase = nixpkgs.lib.fileContents ./VERSION;
      version =
        if nixpkgs.lib.hasInfix "-dev" versionBase
        then "${versionBase}.${toString (self.revCount or 0)}+g${self.shortRev or self.dirtyShortRev or "dirty"}"
        else versionBase;
      windows =
        let build = import ./nix/windows.nix {
          pkgs = hostPkgs;
          source = ./src;
          inherit version;
        };
        in {
          terranova-win64 = build.folder;
          wine = build.wineApp;
        };
      site = import ./nix/site.nix {
        pkgs = hostPkgs;
        inherit self version;
        inherit (windows) terranova-win64;
      };
    in {
      devShells = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          dev = import ./nix/dev-commands.nix {
            inherit pkgs;
            game = "terranova";
            libraries = [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ];
            build = ''
              make -C "$source/src" BUILD="$build" -j"''${NIX_BUILD_CORES:-8}" "$@"
            '';
          };
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.terranova ];
            shellHook = dev.shellHook + ''
              export TERRANOVA_SOUNDFONT="''${TERRANOVA_SOUNDFONT-${pkgs.soundfont-generaluser-gs}/share/soundfonts/GeneralUser-GS.sf2}"
            '';
            packages = dev.packages ++ [
              pkgs.imagemagick
              (pkgs.python3.withPackages (p: [ p.capstone p.numpy p.pillow ]))
            ];
          };
        });

      checks = forLinux (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in self.packages.${system} // import ./nix/checks.nix {
          inherit pkgs self version;
          programs = { terranova = self.packages.${system}.terranova; };
        });

      packages = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in rec {
          terranova = pkgs.stdenv.mkDerivation {
            pname = "terranova";
            inherit version;
            src = ./src;
            strictDeps = true;
            nativeBuildInputs = [ pkgs.pkg-config ];
            buildInputs = [
              pkgs.sdl3
              pkgs.libepoxy
              pkgs.libx11
              pkgs.openxr-loader
              pkgs.openvr
              pkgs.fluidsynth
              pkgs.zstd
              pkgs.zlib
            ];
            makeFlags = [ "PREFIX=$(out)" "VERSION=${version}" ];
            env.NIX_CFLAGS_COMPILE =
              "-DSOUNDFONT_PATH=\"${pkgs.soundfont-generaluser-gs}/share/soundfonts/GeneralUser-GS.sf2\"";
            enableParallelBuilding = true;
            doCheck = true;
            postInstall = (import ./nix/launcher.nix { inherit pkgs; game = "terranova"; }).install;
            postFixup = ''
              patchelf --add-rpath ${vrLibraries pkgs} "$out/bin/terranova"
            '';
            meta = {
              mainProgram = "terranova";
              license = pkgs.lib.licenses.gpl3Plus;
            };
          };
          default = terranova;
        } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") {
          inherit (windows) terranova-win64;
          inherit (site) release-win64 site;
        });

      apps = nixpkgs.lib.genAttrs [ "x86_64-linux" ] (system: site.apps // {
        terranova-win64 = {
          type = "app";
          program = nixpkgs.lib.getExe windows.wine;
        };
      });
    };
}
