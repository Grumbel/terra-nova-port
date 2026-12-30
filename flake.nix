# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

{
  description = "Terra Nova: Strike Force Centauri for Linux";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs, ... }:
    let
      # SteamVR's OpenXR runtime needs these, see load_libraries() in src/vr.c.
      vrLibraries = pkgs:
        nixpkgs.lib.makeLibraryPath [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ];
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
      unicornPatches = [
        ./nix/unicorn-x86-interrupt.patch
        ./nix/unicorn-fast-writes.patch
        ./nix/unicorn-patched-operands.patch
        ./nix/unicorn-block-clock.patch
      ];

      # The Windows build and the website are made on x86_64 Linux.
      hostPkgs = nixpkgs.legacyPackages.x86_64-linux;
      version = "0.1.0.${toString (self.revCount or 0)}+g${
        self.shortRev or self.dirtyShortRev or "dirty"}";
      windows =
        let build = import ./nix/windows.nix {
          pkgs = hostPkgs;
          source = ./src;
          inherit unicornPatches version;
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
        let pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.terranova ];
            shellHook = ''
              export LD_LIBRARY_PATH=${vrLibraries pkgs}''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
            '';
            packages = [
              pkgs.gdb
              pkgs.imagemagick
              (pkgs.python3.withPackages (p: [ p.capstone p.numpy p.pillow ]))
            ];
          };
        });

      checks = forLinux (system: {
        inherit (self.packages.${system}) terranova;
      });

      packages = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          unicorn = pkgs.unicorn.overrideAttrs (old: {
            patches = (old.patches or [ ]) ++ unicornPatches;
            # Unicorn’s memory test opens an ARM64 engine.
            cmakeFlags = old.cmakeFlags ++ [ "-DUNICORN_ARCH=x86;aarch64" ];
          });
        in rec {
          terranova = pkgs.stdenv.mkDerivation {
            pname = "terranova";
            version = "0.1.0";
            src = ./src;
            strictDeps = true;
            nativeBuildInputs = [ pkgs.pkg-config ];
            buildInputs = [
              pkgs.sdl3
              pkgs.libepoxy
              pkgs.libx11
              pkgs.openxr-loader
              pkgs.fluidsynth
              pkgs.zstd
              pkgs.zlib
              unicorn
            ];
            makeFlags = [ "PREFIX=$(out)" ];
            env.NIX_CFLAGS_COMPILE =
              "-DSOUNDFONT_PATH=\"${pkgs.soundfont-generaluser-gs}/share/soundfonts/GeneralUser-GS.sf2\"";
            enableParallelBuilding = true;
            doCheck = true;
            postFixup = ''
              patchelf --add-rpath ${vrLibraries pkgs} "$out/bin/terranova"
            '';
            meta.mainProgram = "terranova";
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
