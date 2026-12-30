# The 3D view

How the game draws, and what an OpenGL renderer needs. Addresses are those as
linked. `docs/assets.md` describes the files.

## A frame

`2de48` draws a frame. `6a700` draws the 3D view into the canvas `[2361a0]`:
it sets the camera, then `6a2d8` draws the scene.

| Function | Draws |
| --- | --- |
| `76398` | Nothing. Collects the visible cells and objects |
| `776c4` | Terrain, front to back, 85 % of the calls |
| `73a6c` | Clouds |
| `77750` | Objects |
| `74658` | Reflections on distant water |
| `7ddcc`, `7df24` | Things close to the camera |

At `6a804` the scene is finished. Then the game draws the interface over it.
The first rectangle in chunk `02fb` of each helmet file gives the main
view within the 320 × 200 picture.

| Suit | File | Top left | View in pixels |
| --- | --- | --- | --- |
| Standard | `RESHELMN.RES` | 12, 21 | 296 × 99 |
| Scout | `RESHELMS.RES` | 3, 20 | 314 × 98 |
| Heavy | `RESHELMH.RES` | 15, 21 | 292 × 99 |

## Camera

| Address | |
| --- | --- |
| `209b68`, `209b6c`, `209b70` | Column, row and height, fix, in cells |
| `209b74`–`209b7e` | Angles, u16. The first is the heading |
| `209bc8` | Zoom |
| `14d2b2`, `14d28e` | Position and matrix in the 3D library |

The library has x = row, y = −height, z = column. Its matrix contains the
field of view. Without zoom the focal length across is 1.1 times half
the view width. In the Standard suit that gives 162.8 pixels across and
135.7 down, as pixels are 1.2 times as high as wide.

## Color

All pixels are numbers of colors, and light and haze are tables from color to
color:

    color = palette[haze[line by distance][light[line by shade][texel]]]

- Light, chunk 35: line 2 × shade. In memory (`207228`) the lines are in the
  opposite order, and the last one is the brightest. Along a line of the
  screen, `7819c` fades from the light of the previous cell (`14793c`) to that
  of the next. OpenGL fades between the centers of cells.
- Haze, chunk 96: by the distance to the camera, not by depth.

| Cells | 28 | 36 | 44 | 60 | 84 | 100 | 140 | 200 | 240 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Line | 0.7 | 1.8 | 2.7 | 4.4 | 7.3 | 8 | 10.8 | 12.6 | 13.4 |

These lines are measured in two views, not read from the program, and are good
to about one line.

## Clouds

A plane (128 − height) / 3 cells above the camera, slightly less (× 0.989). A
texel is as wide as a cell, and the texture is read at [column][row]. The haze
in chunk 97 starts about 150 cells away with line 1 and reaches line 7 at 620.
Further away is plain color A2. Wind (`212dbc`, `212dc0`) moves the texture; it
was 0 in the views examined.

## Water

On planets with reflections, `744a4` finds the horizon row (`212d84`) and
the end of the reflection (`212d80`). For each water color A2–AF it picks
an offset of up to one pixel in either direction (`20ed40`, in bytes).
`74658` mirrors the view about the horizon, displaces the source pixel
by that offset and tints it with one of 16 tables at `20f940`. The table
depends on the row below the horizon. Beyond the reflection the last table
tints the water texel itself. Nearby tiles use `7e19c` and `c73a0` to do
this as they draw, except in infrared and other views with a color table.

OpenGL samples the upper part of the finished view of the game, before
the interface. By then the nearby hills, people and explosions are there
too. Each water texel uses its own offset, even on a tile shared with sand.
The reflection has the resolution of the original camera. The shader
filters it after the palette lookup.

Shots throw up dots in the water colors. The game can still draw them
when their positions sink below the surface. For those dots the port
checks the tile material (`208d58`) against the water mask (`208d84`) and
moves them along the viewing ray to the surface for the depth test. The
finished view tells which dots nearer water covered again.

## Objects

`66f98` draws one object. Images face the camera. Models go through `6754c`,
which sets the light: `14d435` is the mode, `14d43f` and `14d443` its values.
Many models have a second program for darkness.

People in armor (`68864`, `68a48`) are bones, drawn by `c34f0`. Each limb is an
image between two joints (`c2c50`). The game sorts them by distance.

## More tables

- A canvas can have one table for everything: type 1
  at +20h, table at +24h. Infrared uses `202328` for the ground after the haze
  and without light, `202428` for clouds, `202628` for people and particles.
- `20e230` has a pointer for each color. If it is set, particles of that color
  are translucent, and the table gives the new color for each one behind.
- Ground has two sets of tiles. The nearest cells use those of 64 × 64 pixels
  (`208c40`), all others 16 × 16 (list at `208d50`). Lakes have different
  colors in them.

## With OpenGL

The game runs as before and draws its small view. `capture.c` stops it at the
functions below and records what they get. At the end of the scene it fills
the view in the buffer of the game with color FE. What has another color
afterwards is the interface, and `render.c` puts it over its own picture. The
three small cameras (B) work alike with colors FD to FB.

| Address | What is recorded |
| --- | --- |
| `6a700` | Time of the last mission view, for gamepad controls |
| `6a2d8`, `6a804` | Start and end of a view: camera, tables, ground, clouds |
| `74658` | Reflection rows, offsets and tint tables |
| `aaaa0` | The frame is on the screen |
| `67ef1`, `68022` | Place and table of an image |
| `c4f89`, `c55f5`, `c57f4`, `c574d` | Textured and plain polygon, line, point |
| `c34f0`, `c3266`, `c32d3`, `c3311` | Person, and limb by kind of light |
| `692b0`, `68fc4` | Wide and thin beam, with both ends in cells |
| `72af8`, `72b44`, `72478` | Particle as disc or dot |
| `71833`, `718ff`, `71b74`, `71ba4`, `71c80` | Other dots and streaks |
| `7ba5c`, `7bb47`, `7bb6a`, `7bb82`, `7bbad` | Rain and snow |

- Textures and tables hold color numbers. The shaders look up light, haze and
  palette for each texel and filter afterwards.
- Haze changes smoothly between the lines. The distances are in `haze_stops`.
- Ground is drawn from the grids without buffers. Walls close the gap between
  the grids, whose heights differ in the arena.
- Images are projected again from the position of the object. `69a60` puts them
  up to a pixel too high, more towards the bottom of the view, so that trees
  float and shake against the ground when the camera moves. The game hides
  this with whole pixels and by drawing one row lower. Empty rows below plants
  and rocks go into the ground.
- All parts of a person get one distance, so that the order of the game stays.
- Lines and dots are as thick as a pixel of the game.
- A blend table becomes the color and opacity that come closest.

## With a headset

The game only collects objects in its narrow view. So `capture.c` stops it at
`6adb4`, which draws a view from a camera (eax) and a lens (edx), and replaces
the direction with that of the head and the lens with a wide one. At `6ae6b` the
scene is recorded. Then `6adb4` starts again with the values of the game, but
without the scene (`6a2d8`), so that aim, markers and interface are as always.
`Scene.matrix` is the camera of the recording and `Scene.camera` that of the
game. Any camera can draw the scene, so the headset has its own frame rate.

| Lens | |
| --- | --- |
| `0`, `4` | Zoom across and down |
| `8`, `C` | The same times half the size in pixels |
| `10`, `14` | Half the size |
| `18`, `1A` | Half the angles, u16 |
| `1C` | Canvas |
| `40` | Memory for the view. The game allocates it while it draws |
| `A9` | Cursor: flag, column, row, a color, address of the pixel, object found |

- `76398` lists the cells near the camera and `7a004` their corners. Both
  cover only three octants, so they disagree if a view reaches more than
  45° to a side. Cells then have corners with a stale slot, which crashed
  the game at `7d454`, and other cells are missing with their objects.
  So `nearby.c` makes these lists again at `6a305` for the head.
- The game finds the object under the cursor by watching one pixel. That pixel
  moves to where the wide view has the same direction.
- The library takes one zoom, and the other one follows from the height of a
  pixel (`[14a8cc]`), which changes meanwhile.
- A camera has its heading at C and the pitch at 16. Positive looks down.
- OpenXR gives eye positions in metres. One fine terrain cell spans 6 m
  (see `assets.md`). Convert both head motion and eye separation to cells
  for the world. The helmet and flat screen already use metres.
- Between two frames of the game, the suit moves on evenly.

SteamVR's runtime finds `libuuid`, `libGL`, `libEGL` and `libvulkan` only by
name, which fails on NixOS. `vr.c` loads them first, from the RUNPATH that
`flake.nix` gives the package, or from `LD_LIBRARY_PATH` in the development
shell. The runtime also takes an old OpenGL error for its own, so none is left
when it is called. It writes its reasons to `logs/xrclient_terranova.txt` of
Steam. While the headset is in standby, it asks for no pictures.

The menu only notes the mode it wants, as a button of the controllers can
arrive in the middle of a frame. `vr_switch` opens or closes the session
between frames. In auto mode the session stays, and `vr_frame` goes on
waiting for the headset and submits no picture while nobody wears it.
`worn` takes the first of these that is known:

1. On SteamVR, the proximity sensor through OpenVR, or standby for a headset
   without one. A second client in the process of the session would make
   SteamVR drop it, so `wear.c` starts the program again with
   `--openvr-wear`, which reports through a pipe. The sensor counts once it
   has been covered. The Windows build does not have this.
2. The extension `XR_EXT_user_presence`.
3. Whether the session is visible.

The window and the headset each keep their own choice between the enhanced
and the original 3D view.

### Cells near the camera

| Address | |
| --- | --- |
| `212de0` | Pointer to the cells, near to far, with room for 500 |
| `212de4` | Their number, u16 |
| `223c34` | Pointer to 64 × 64 slots of u32: the number of the corner at (row & 63) << 6 \| (column & 63). Not cleared |
| `223c38` | Pointer to the corners, with room for 750 |

A cell has 32 bytes: column and row at 10h, the slots of its corners at
14h (clockwise from its own), flags at 1Ch and the level of detail at 1Fh.
A corner has 27h bytes: the pixel at 0, its color at 8 in views with
`209c20` = 3, light at 14h, the position from the camera at 18h, the sides of the
view that it is beyond at 24h, and two bits of the map at 26h. The game
checks neither limit. A lens has the number of levels at 58h and the
last ring of each at 5Fh, 12 bytes apart.

### Inside the suit

The [manual](https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/368600/manuals/Manual.pdf#page=21)
describes the helmet displays. The installation's `_Extras/Armour Schematic.jpg`
shows the proportions of the powered armour and the `SFC_PBA` pictures in
`Image Collection` show its colours and optics. Each suit takes its
visor shape, colours and instrument arrangement from the corresponding
2D cockpit. The sides and backs extend those designs around the pilot.

| Suit | Visor and controls | Behind the pilot |
| --- | --- | --- |
| Standard | Slotted charcoal rim, brass latches and a green XR-5 brow | Split headrest on rails, vented shoulders and corrugated hoses |
| Scout | Wide silver rim, blue vanes, optical pods and slim display supports | An oval frame with two tapered pads and blue shoulder vents |
| Heavy | Squared green armour, brass seal and recessed displays | Thick bolsters, twin cooling fans and paired hoses |

The three `helmet_*.c` files define the shell, display housings and
instrument planes for each suit. They share the crown, collar, mesh
builder and shaders in `cockpit.c`. The spacing is a VR adaptation.
The instruments sit roughly a metre from the eyes so that both eyes
can focus on the text.

- The game still draws the instruments and the extra views. The faces of the
  helmet sample regions of the finished panel texture. Panel positions and
  angles also give the intersections for the head and right controller.
  The head ray starts midway between the predicted eye positions and
  follows their average forward direction. The port menu is fixed in
  the room at z = −1.5 m. Recentering moves the room and the menu
  together. The world size setting scales the metres per
  cell, leaving the headset poses and projection angles intact.
- The cockpit size setting scales the helmet around the origin of the room.
  From there every part keeps its angular size, but the stereo separation
  and the effect of leaning grow as the helmet shrinks. Drawing and
  pointing divide the eye or controller position by the size, so the mesh
  stays the same. The sight is drawn first with the true position.
- The game draws the mouse bitmap (`2320a8`) at `be5e0`, after saving
  the covered pixels in the record at `2320f4`. `be6e8` puts them back.
  Capture both with the frame. If the visible pixels match the sprite,
  restore the background in the headset panel and sample the cursor
  separately at the current head hit. Its position can then change
  between game frames on the sight, instrument faces and menu screen.
  The game still chooses the cursor shape and handles targeting.
- The two helmet styles draw other parts of the same mesh: a shell in real
  size (`worn` in each `helmet_*.c`) and the floating screens. The movies
  `SNNNA`, `SNNSA` and `SNNHA.SMK` show the helmets of the Standard, Scout
  and Heavy suit from outside: the first has a T-shaped sensor, the second
  goggles and a breathing mask, the third a cowl with a camera.
- The helmet that faces the front is locked in place like the cockpit.
  The other one follows the middle of the eyes and turns with the head.
  The screens are always locked in place, as a screen that turns with the
  head could not be looked at. Without a helmet only they are drawn.
- The cockpit size setting scales the helmets, too. The model is a real
  helmet at 30 % (`HELMET_SIZE`). As the scale does not change its angles,
  the opening has to be narrower than the view of a headset, or the rim
  is never seen. It reaches about 45° to the sides.
- The screens are 2.5 m away with the same angle for every pixel. `pieces`
  lists the parts of the panel that they show, without the painted metal.
  The opening of each helmet leaves all of them visible to both eyes from 30 % on, so
  check the lowest buttons after changing the first rings or the screens.
  Pointing works on the whole instrument, including the gaps, where only
  the cursor is drawn.
- The sight stays 10 m away at the angular size of the original view.
  Changing suits rebuilds the mesh for the new view centre and pixel
  size. The weapon indicator and upper controls sit higher in the
  Scout suit's source picture. The opening follows the inside of the
  painted visors, leaving the rim and the weapon indicator off the sight.
  Zoom draws a magnified view there.
- The suit turns with the game. Both eyes see the same mesh from their own
  positions, with its own depth buffer pass after the world. The full view
  and other layouts retain the complete panel.

With `--headless`, `look YAW PITCH` records for a head looking right and up by
those angles in degrees. Allow a frame for the game to collect the scene.
`left FILE` and `right FILE` save the eyes with 64 mm separation. `shot FILE`
still saves the desktop view. Adding `--vr` to a headless run points the
mouse on each eye capture. Two poses at the same script time exercise
cursor movement without advancing the game.
Run `python3 tests/cockpit.py PROGRAM GAME-DIRECTORY`
in the development shell to check separation in all three suits, cameras,
aim, the menu, both size settings and the helmet styles.

## Checked

For the same frame, scripts can save the view of the game (`drawn`) and that of
OpenGL (`shot`). Compared by eye in eight maps, with clear sky, rain, snow and
infrared, in the cockpit, the full view and the small cameras: ground, clouds,
trees, vehicles, people, beams, smoke and explosions lie in the same places
with nearly the same colors.

`tools/terrain.py` draws terrain and clouds from the files alone.

In the development shell, `python3 tests/water.py PROGRAM GAME-DIRECTORY`
compares the reflected sky and spray from a laser burst on Coastline
with the same frames in the game.

## Differences and gaps

- Hills are visible further away than in the game.
- Lit polygons of models are drawn without their light, so that some white
  ones are too bright.
- Craters, which the game puts over tiles with bit 6 set (`78128`), are missing.
- Trees in infrared are darker than in the game.
- Particles and flakes lie on whole pixels of the game.
- The game still draws its own view for targeting, reflections, spray
  visibility and switching to the original picture.
- With a headset, an object under the cursor is not found while the head looks
  elsewhere, and quick turns show objects at the edge a moment late.
- On Coastline the wide view can crash in the game's terrain code at
  `7d53c`. With the three cameras on, changing `look 0 -29` to `look 40 0`
  can leave a visible cell with an uninitialised corner index at `[223c34]`.
  This also happens without drawing the eyes.
- Images of people and trees face the camera of the recording, not each eye.
- Not examined: maps at night, planets on the horizon.
