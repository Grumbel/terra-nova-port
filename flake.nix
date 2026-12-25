# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

{
  description = "Terra Nova: Strike Force Centauri for Linux";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs, ... }:
    let
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
    in {
      devShells = forLinux (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.terranova ];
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
            patches = (old.patches or [ ]) ++ [
              ./nix/unicorn-x86-interrupt.patch
              ./nix/unicorn-fast-writes.patch
              ./nix/unicorn-patched-operands.patch
            ];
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
              unicorn
            ];
            makeFlags = [ "PREFIX=$(out)" ];
            env.NIX_CFLAGS_COMPILE =
              "-DSOUNDFONT_PATH=\"${pkgs.soundfont-generaluser-gs}/share/soundfonts/GeneralUser-GS.sf2\"";
            enableParallelBuilding = true;
            meta.mainProgram = "terranova";
          };
          default = terranova;
        });
    };
}
