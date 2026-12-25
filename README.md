# Terra Nova: Strike Force Centauri for Linux

Runs the DOS game from 1996 on Linux with SDL3, and draws its 3D view with
OpenGL in the resolution of the window. The original program runs in an
emulated CPU, and this port replaces DOS, the graphics card, the sound card,
the mouse and the joystick. You need the game, version 1.09, for example from
Steam. This repository holds none of its files.

## Start

    nix run . -- "/path/to/Terra Nova Strike Force Centauri"

The directory is the one that has `TNOVA` and `_ISO` in it. Without it, the
port looks in the default Steam library, or in `$TERRANOVA_DATA`. For work on
the code, use `nix develop` and `make -C src`.

Saved games and settings are in `~/.local/state/terranova`. The installation
does not change. To save, click on the locker at the top left of your
quarters. The description may stay empty.

- `--fullscreen` starts in full screen. Alt+Enter switches.
- `--original` starts with the 3D view as the game draws it. Alt+O switches.
- `--saves DIR`, `--cd FILE` and `--soundfont FILE` choose other files.
- `--help` lists the rest. Arguments after `--` go to the game.

The first click captures the mouse, and Ctrl+F10 releases it. The options (O)
have a resolution of 320×400.

## Gamepad

Plug it in at any time. Names are those of an Xbox controller.

| Input | Mission | With LB held |
| --- | --- | --- |
| Left stick | Walk and sidestep | |
| Right stick | Turn, look up and down | |
| LT, held | The right stick moves the cursor, also to the panels | |
| RT | Fire at the cursor | Quick orders at the cursor |
| RB | Lock on to the target | Attack this |
| A | Jump jets | Follow me |
| B | Crouch | Hold fire |
| X | Use the special equipment | Attack |
| Y | Next target | Attack my target |
| D-pad up, left, down, right | Weapon 1, 2, 3, 4 | Entire squad, member 1, 2, 3 |
| Left stick click | Run until you let go of the stick | Infrared |
| Right stick click | Center the view | Full view |
| Start | Pause | Options |
| Back | Map on the display | Objectives |

In menus both sticks move the cursor. A clicks, X is the right mouse button,
Y is Enter, B is Escape and skips videos, and Start opens and closes the
options.

`docs/keys.md` lists the keyboard.

## Limits

- OpenGL 3.3 is required, also for the original view.
- The far ground is visible further away than in the game.
- The game's VR headsets are not supported.
- Only the first two axes of the joystick exist for the game. The gamepad
  uses keys for the rest.

`docs/emulation.md` tells how the port works. `docs/assets.md` describes the
files of the game and `docs/renderer.md` its 3D view, and how OpenGL draws it.
`tests/play.sh` plays parts of the game without a window.
