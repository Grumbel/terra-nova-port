# Terra Nova: Strike Force Centauri for Linux and Windows

Runs the DOS game from 1996 on Linux and Windows with SDL3, and draws its 3D view with
OpenGL in the resolution of the window. The original program runs in an
emulated CPU, and this port replaces DOS, the graphics card, the sound card,
the mouse and the joystick. You need the game, version 1.09, for example from
Steam. This repository holds none of its files.

## Windows

Download the ZIP from <https://terraredux.github.io>. Extract it and drag the
game's directory onto `terranova.bat`. Saves are kept in
`%APPDATA%\terranova\state` and settings in `%APPDATA%\terranova\config`.

It is cross-compiled on Linux: `nix build .#terranova-win64`, and
`nix run .#terranova-win64 -- DIRECTORY` runs it under Wine. `website/` holds
the page, and `nix/site.nix` builds it and the download.

## Start

    nix run . -- "/path/to/Terra Nova Strike Force Centauri"

The directory is the one that has `TNOVA` and `_ISO` in it. Without it, the
port looks in `$TERRANOVA_DATA` and the default Steam library, or asks for it in
a window and remembers it. For work on
the code, use `nix develop`: `terranova-build` builds, `terranova-run` builds and starts it and `terranova-run-gdb` does so in
the debugger; the files go to `/tmp/terranova-build` or `$TERRANOVA_BUILD_DIR`.

The startup log lists the paths in use, the display and audio drivers and
connected gamepads. By default, saves and the game's own `TNOVA/TN.CFG`
live in `~/.local/state/terranova`. The port writes menu settings to
`~/.config/terranova/settings.conf` on the first change. These directories
follow `XDG_STATE_HOME` and `XDG_CONFIG_HOME`. The installation stays intact.

To save a game, click on the locker at the top left of your quarters.
The description may stay empty.

- `--fullscreen` starts in full screen. Alt+Enter switches.
- `--vr` starts with a headset, see below. The port menu can switch it, too.
- `--original` starts with the 3D view as the game draws it. Alt+G switches.
- `--state-dir DIR`, `--cd FILE` and `--soundfont FILE` choose other files.
- `--load-state FILE` resumes a savestate at startup.
- `--config-dir DIR` chooses the directory for port settings.
- `--show-paths` prints the startup paths and their sources without starting the game.
- `--help` lists the rest. Arguments after `--` go to the game.

The first click captures the mouse, and Ctrl+F10 releases it. The options (O)
have a resolution of 320×400.

## Gamepad

Plug it in at any time. Names are those of an Xbox controller.

| Input | Mission | With RB held |
| --- | --- | --- |
| Left stick | Walk and sidestep | |
| Right stick | Turn, look up and down | |
| LT, held | The right stick moves the cursor, also to the panels | |
| RT | Fire at the cursor | Quick orders at the cursor |
| LB | Lock on to the target | Attack this |
| A | Jump jets | Follow me |
| B | Crouch | Hold fire |
| X | Use the special equipment | Attack |
| Y | Next target | Attack my target |
| D-pad up, left, down, right | Weapon 1, 2, 3, 4 | Entire squad, member 1, 2, 3 |
| Left stick click | Run until you let go of the stick | Infrared |
| Right stick click | Center the view | Full view |
| Start or Guide | Port menu | Port menu |
| Back | Map on the display | Objectives |

In the original game's menus both sticks move the cursor. A clicks, X is
the right mouse button, Y is Enter and B is Escape and skips videos.
Choose **Game options** in the port menu to send O to the game.

`docs/keys.md` lists the keyboard.

## Headset

Start the OpenXR runtime, such as SteamVR or Monado, and then the port with
`--vr`, or choose **VR headset** under **Graphics** in the port menu at any
time.

- **Off** plays in the window.
- **On** plays in the headset.
- **Auto** follows the headset. Take it off and the game goes on in the
  window. Put it back on and the picture returns to it.

The choice is for this run and is not kept. If the headset does not start,
the menu shows the reason.

Each suit has its own cockpit. The Standard suit has a ribbed
visor, the Scout has a wide silver frame and the Heavy has a reinforced
green shell. Look up for the compass and gauges, or down for squad
communications, the map and weapon status. Press B on the keyboard to put
the three camera feeds on those displays. G switches between the helmet
and the game's full view. Menus and the large map appear on a screen.
The window shows the left eye.

**Suit style** in the port menu under **Headset** has four choices.

- **Cockpit** has room to look around and solid instruments.
- **Helmet** fits closely around your head, like in the suit-up movies.
  Its neck does not turn: look aside and you see the lining. The
  instruments are translucent screens that float 2.5 metres in front of
  the suit.
- **On head** is the same helmet, but it turns with your head, so that you
  can look out in every direction. The screens stay in front of the suit.
- **No helmet** leaves only the sight and the floating screens.

By default the cursor follows the centre of your headset view. Look at a
target through the sight, at a cockpit display or at the menu screen. Use
the right trigger to fire or click. Looking outside these areas leaves the
cursor at the last hit. Turn the suit with the right stick to bring a target
into the sight. **Headset** in the port menu lets you switch to the right
controller or manual aim with the mouse or gamepad.

The controllers use these gamepad actions.

| Controller | Gamepad |
| --- | --- |
| Sticks | Sticks |
| Right trigger | RT |
| Left trigger, held | The right stick is the D-pad, and the menu button is Back |
| Left, right grip | RB, LB |
| A, B, X, Y (Index: right A, right B, left A, left B) | A, B, X, Y |
| Menu (Index: press the trackpad) | Start |

Keyboard, mouse and gamepad work, too. Vive and Windows Mixed Reality
controllers have fewer buttons and lack some functions.

## Port menu

Press **Start**, **Guide**, **F12** or **F7** to pause and open the menu.
Press the same button again to resume. In VR you can also hold the left
trigger and click the right stick. The menu stays on a screen 1.5 metres
in front of the room's centre. You can turn or lean to look around it.
P still toggles the game's own pause separately.

Use the D-pad, left stick or arrows to move up and down and adjust values
with left and right. A, Enter or Space selects. B, Escape or Backspace
goes back. With the mouse, click a row or its arrows and right-click to
go back. The columns at the edges of the window show the main suit
controls. Face buttons use the labels SDL reports for your controller,
with Xbox labels as the fallback. **Help** has more pages for the
keyboard, cockpit, squad orders and saving.

- **Save** and **Load** take you to the savestates below.
- **Graphics** switches full screen, the desktop 3D view and the VR
  headset.
- **Sound** adjusts effects, speech and MIDI music when available.
- **Controls** adjusts turning, vertical look, stick dead zone and cursor
  speed. At 100% the cursor can travel one screen width per second.
- **Headset**, while it is on or in auto mode, lets you recenter while facing forward, choose how to aim
  and the style of the suit, and set the sizes of the world and the
  cockpit. At 100% each terrain cell spans six metres and the displays
  sit about a metre away. Lower **Cockpit size** for a closer fit. A
  helmet has its real size at 30%, and the range is 10% to 150%. The
  sight, the floating screens and the menu stay the same size. **Suit
  style** is described above.

Menu changes are saved immediately, except for **VR headset**. Command-line overrides and window
shortcuts apply to the current run.

## Savestates

Press **F12** or **Start**, then choose **Save** and **New save**. You can
save during a mission. **Load** lists the newest states first and shows
a picture of the selected one. Select an existing state twice under
**Save** to replace it. Press **Delete** or the west face button (X on
Xbox) twice to remove one. F9 still controls the squad map layer.

States live in `savestates/state-001.sav`, `state-002.sav` and so on
under the save directory. A mission state on Coastline took about 2 MiB
with compression. Size varies with the assets in memory.

Loading restores the emulated machine. It leaves files the game wrote
on disk alone, including settings and games saved in the locker.
Keep the same game installation and save directory available. The port
checks the executable and state format before loading.

## Limits

- OpenGL 3.3 is required, also for the original view.
- The far ground is visible further away than in the game.
- The headsets of 1996, which the game knows, are not supported, only those
  of today.
- Only the first two axes of the joystick exist for the game. The gamepad
  uses keys for the rest.

`docs/emulation.md` tells how the port works. `docs/assets.md` describes the
files of the game and `docs/renderer.md` its 3D view, and how OpenGL draws it.
`tests/play.sh` plays parts of the game without a window.

## License

GPL-3.0-or-later, see [LICENSES](LICENSES/GPL-3.0-or-later.txt). The game is
not part of this project and belongs to its copyright holders.
