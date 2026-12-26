# How the port works

`TNOVA/__FF.EXE` is a 32-bit program for DOS/4GW. `exe.c` loads it, Unicorn
runs it, and the host answers its calls. Addresses here are those as linked.
In memory they are `IMAGE_DELTA` higher.

| File | Replaces |
| --- | --- |
| `guest.c` | CPU loop, interrupts, timer, keyboard, game port |
| `dos.c`, `cd.c` | Files on C: and D:, from the installation and the ISO image |
| `dpmi.c` | Memory, selectors, exceptions, real-mode calls |
| `video.c` | VESA 2.0 with a linear framebuffer |
| `capture.c`, `scene.h` | Records the 3D view while the game draws it |
| `render.c`, `glutil.c` | Draws the picture and the 3D view with OpenGL |
| `vr.c`, `stereo.c` | The headset: OpenXR and its controllers, and the picture for each eye |
| `mouse.c` | Mouse driver |
| `sound.c` | The drivers of the Audio Interface Library |
| `input.c`, `gamepad.c` | Keyboard, mouse and gamepad through SDL |
| `menu.c`, `menu_draw.c`, `settings.c` | Port menu, controls reference and preferences |
| `script.c` | Input at given times, for tests |

## Time

The guest has its own clock, which advances with the size of the code it runs.
Once per frame it waits for the wall clock. With `--headless` it never waits.

The port menu stops the guest at a frame boundary. Only the host and the
script clock advance until the closing button comes up. This lets a replay
navigate the menu and take pictures without advancing the simulation.

## Speed

- `nix/unicorn-fast-writes.patch`: a write next to code costs little.
- `nix/unicorn-patched-operands.patch`: the renderer writes operands into its
  own inner loops, up to a million times per second (`7eb02`). Unicorn would
  translate them again each time. The program marks the places with `deadbeef`
  and `babebeac`, and `find_operands()` tells Unicorn about them. The code then
  loads these operands from memory. The visibility test switches the target
  of the jump at `e3f9e` after the first hit. The polygon rasterizer changes
  another jump at `fa9b0` and edge increments at `fb804` and `fb80d`. These
  operands have no such marker. Record their widths explicitly so a write
  can bypass invalidation only when the translated load covers it exactly.
  Repeated stores of identical bytes also keep their translations.
- A hook for memory writes makes every write slow, so there is none.

## Exceptions

The renderer divides without a check. At an overflow the function set with
DPMI 0203h (`ab910`) continues at the address in `14a460`. So exceptions are a
part of normal play. The number is in BL, and BH holds garbage.

## Input

The game times the joystick with channel 2 of the timer (`e08df`) and takes the
position at the start for the middle. Its axes turn and walk. Shift for running
acts only on the keys W, X, Z and C. S walks forward.

In a stationary suit on Coastline, turn input of 19% gave no change
of heading and 23% gave a small turn. Walking started between 35% and
40%. `gamepad.c` skips those dead zones after removing drift at the
centre of the physical stick. Without this, squaring the turn input
left over half the stick travel with almost no effect.

`27f04` runs once per frame of a mission, and in some menus. Missions have 320
pixels per line and menus 640. Together this tells whether the player controls
the suit, which selects the functions of the gamepad.

## Settings

The first start copies `TN.CFG` with `midi_num 12` (General MIDI), `digi_num 3`
(Sound Blaster 16) and `joystick 0` (standard joystick). Versions before
gamepad support copied `joystick 3` from the installation. That setting
disables walking and turning with the sticks. On startup the port changes
that digit to `0` in the saved copy and leaves the other settings alone.
