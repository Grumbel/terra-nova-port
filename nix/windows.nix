# SPDX-FileCopyrightText: Ingo Ruhnke
#
# 64-bit Windows, cross-compiled with MinGW. The libraries that nixpkgs does
# not offer for Windows are built here from the same sources.
{ pkgs, unicornPatches, source, version }:
let
  lib = pkgs.lib;
  cross = pkgs.pkgsCross.mingwW64;
  # The DLLs must not need libgcc or libstdc++ next to them.
  static = "-static-libgcc -static-libstdc++";

  # nixpkgs turns OpenGL off for MinGW, which leaves SDL without WGL.
  sdl3 = cross.sdl3.overrideAttrs (old: {
    cmakeFlags = map (flag:
      if lib.hasPrefix "-DSDL_OPENGL" flag then lib.cmakeBool "SDL_OPENGL" true else flag
    ) old.cmakeFlags;
  });

  unicorn = cross.stdenv.mkDerivation {
    pname = "unicorn-win64";
    inherit (pkgs.unicorn) version src;
    patches = unicornPatches;
    nativeBuildInputs = [ pkgs.cmake pkgs.pkg-config pkgs.python3 ];
    buildInputs = [ cross.windows.pthreads ];
    env.LDFLAGS = static;
    cmakeFlags = [
      "-DUNICORN_ARCH=x86;aarch64"
      "-DUNICORN_BUILD_TESTS=OFF"
      "-DBUILD_SHARED_LIBS=ON"
    ];
  };

  fluidsynth = cross.stdenv.mkDerivation {
    pname = "fluidsynth-win64";
    inherit (pkgs.fluidsynth) version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.pkg-config pkgs.buildPackages.stdenv.cc ];
    env.LDFLAGS = static;
    # The port renders samples itself: no audio drivers, and no GLib.
    cmakeFlags = [
      "-Dosal=cpp11"
      "-DBUILD_SHARED_LIBS=ON"
    ] ++ map (option: "-Denable-${option}=OFF") [
      "aufile" "dbus" "dsound" "jack" "ladspa" "libinstpatch" "libsndfile"
      "midishare" "network" "openmp" "oss" "pipewire" "pulseaudio" "readline"
      "sdl3" "waveout" "wasapi" "winmidi"
    ];
  };

  libepoxy = cross.stdenv.mkDerivation {
    pname = "libepoxy-win64";
    inherit (pkgs.libepoxy) version src;
    nativeBuildInputs = [ pkgs.meson pkgs.ninja pkgs.pkg-config pkgs.python3 ];
    env.LDFLAGS = static;
    postPatch = "patchShebangs src";
    mesonFlags = [ "-Dtests=false" "-Degl=no" "-Dglx=no" "-Dx11=false" ];
  };

  openxrLoader = cross.stdenv.mkDerivation {
    pname = "openxr-loader-win64";
    inherit (pkgs.openxr-loader) version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.pkg-config pkgs.python3 ];
    # MinGW's headers omit this, which trips OpenXR's -Werror=undef.
    env.NIX_CFLAGS_COMPILE = "-DWINAPI_PARTITION_SYSTEM=0";
    env.LDFLAGS = static;
    postPatch = ''
      substituteInPlace src/loader/openxr.pc.in \
        --replace-fail '$'{exec_prefix}/@CMAKE_INSTALL_LIBDIR@ @CMAKE_INSTALL_FULL_LIBDIR@
    '';
    cmakeFlags = [
      "-DBUILD_TESTS=OFF"
      "-DBUILD_API_LAYERS=OFF"
      "-DDYNAMIC_LOADER=ON"
    ];
  };
  libraries = [ sdl3 unicorn fluidsynth libepoxy openxrLoader cross.zlib cross.zstd ];
  cc = cross.stdenv.cc;

  program = cross.stdenv.mkDerivation {
    pname = "terranova-win64-program";
    inherit version;
    src = source;
    nativeBuildInputs = [ pkgs.pkg-config ];
    buildInputs = libraries ++ [ cross.windows.pthreads ];
    env.LDFLAGS = static;
    makeFlags = [ "PREFIX=$(out)" ];
    enableParallelBuilding = true;
    # UTF-8 file names and arguments, as SDL has them.
    preBuild = ''
      echo '1 24 "utf8.manifest"' > utf8.rc
      cp ${./utf8.manifest} utf8.manifest
      $WINDRES utf8.rc utf8.o
      makeFlagsArray+=("LDFLAGS=$LDFLAGS $PWD/utf8.o")
    '';
    installPhase = ''
      install -Dm755 build/terranova.exe $out/bin/terranova.exe
    '';
  };

  # The folder to ship: the program, the DLLs it needs and the SoundFont.
  folder = pkgs.runCommand "terranova-win64-${version}" { } ''
    mkdir -p $out
    cp ${program}/bin/terranova.exe $out/
    # Copy what is imported and not part of Windows, found by name below the
    # build's inputs.
    roots="${lib.concatMapStringsSep " " (p: toString (map (o: p.${o}) p.outputs)) (libraries ++ [ cross.windows.pthreads cross.windows.mcfgthreads cc.cc ])}"
    copy_imports() {
      local dll path
      for dll in $(${cc.targetPrefix}objdump -p "$1" | awk '/DLL Name/{print $3}'); do
        [ -e "$out/$dll" ] && continue
        path=$(find $roots -iname "$dll" -print -quit)
        if [ -n "$path" ]; then
          install -m644 "$(readlink -f "$path")" "$out/$dll"
          copy_imports "$out/$dll"
        else
          case "''${dll,,}" in
            advapi32.dll|bcrypt.dll|cfgmgr32.dll|gdi32.dll|hid.dll|imm32.dll|kernel32.dll|msvcrt.dll|ntdll.dll|ole32.dll|oleaut32.dll|opengl32.dll|setupapi.dll|shell32.dll|shlwapi.dll|user32.dll|version.dll|winmm.dll|ws2_32.dll|api-ms-*) ;;
            *) echo "no DLL $dll, imported by $1" >&2; exit 1 ;;
          esac
        fi
      done
    }
    PATH=${cc}/bin:$PATH
    copy_imports $out/terranova.exe
    cp ${pkgs.soundfont-generaluser-gs}/share/soundfonts/GeneralUser-GS.sf2 $out/
    cp ${./windows-README.txt} $out/README.txt
    mkdir $out/licenses
    ${lib.concatStrings (lib.mapAttrsToList (name: src: ''
      mkdir unpack && tar -C unpack -xf ${src} 2>/dev/null || cp -r ${src}/. unpack/
      find unpack -maxdepth 2 -type f \( -name 'COPYING*' -o -name 'LICENSE*' \) \
        -exec sh -c 'for f; do install -m644 "$f" "$0/${name}-$(basename "$f")"; done' $out/licenses {} +
      chmod -R u+w unpack && rm -rf unpack
    '') {
      sdl3 = sdl3.src;
      unicorn = pkgs.unicorn.src;
      fluidsynth = pkgs.fluidsynth.src;
      libepoxy = pkgs.libepoxy.src;
      openxr = pkgs.openxr-loader.src;
      zlib = cross.zlib.src;
      zstd = cross.zstd.src;
      mcfgthread = cross.windows.mcfgthreads.src;
      winpthreads = cross.windows.pthreads.src;
    })}
    sed 's/$/\r/' ${./terranova.bat} > $out/terranova.bat
    sed -i 's/$/\r/' $out/README.txt
  '';

  # Run the folder under Wine in a temporary prefix.
  wineApp = pkgs.writeShellApplication {
    name = "terranova-win64";
    runtimeInputs = [ pkgs.wineWow64Packages.stable pkgs.coreutils ];
    text = ''
      WINEPREFIX=$(mktemp -d)
      export WINEPREFIX WINEDEBUG="''${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
      trap 'wineserver -k || true; rm -rf "$WINEPREFIX"' EXIT
      args=()
      for a in "$@"; do
        if [ -e "$a" ]; then a=$(winepath -w "$a"); fi
        args+=("$a")
      done
      wine ${folder}/terranova.exe "''${args[@]}"
    '';
  };
in {
  inherit program folder wineApp;
}
