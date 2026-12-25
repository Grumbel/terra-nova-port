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
| `74658` | The rest of the sky |
| `7ddcc`, `7df24` | Things close to the camera |

At `6a804` the scene is finished. Then the game draws the interface over it.
In the cockpit the view has 296 × 99 pixels.

## Camera

| Address | |
| --- | --- |
| `209b68`, `209b6c`, `209b70` | Column, row and height, fix, in cells |
| `209b74`–`209b7e` | Angles, u16. The first is the heading |
| `209bc8` | Zoom |
| `14d2b2`, `14d28e` | Position and matrix in the 3D library |

The library has x = row, y = −height, z = column. Its matrix contains the
field of view. The focal length is 162.8 pixels across and 135.7 down, as
pixels are 1.2 times as high as wide.

## Color

All pixels are numbers of colors, and light and haze are tables from color to
color:

    color = palette[haze[line by distance][light[line by shade][texel]]]

- Light, chunk 35: about line 2 × shade, dithered between lines. With line 2,
  79 % of the near pixels of a view are exactly those of the game.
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

## Objects

`66f98` draws one object. Images face the camera. Models go through `6754c`,
which sets the light: `14d435` is the mode, `14d43f` and `14d443` its values.
Many models have a second program for darkness.

## Checked

`tools/terrain.py` draws terrain and clouds from the files alone. Compared with
pictures of the game from the same place, hills, tiles, shades and clouds lie
in the same positions. Exact clouds: 76–94 % of the pixels, away from the horizon, in
six views.

Not checked against the game: models, whose shapes and textures look right on
their own, but were not in any view examined.

## Plan for OpenGL

1. Run the game as now. At `6a700` take the camera and copy the object table.
2. Draw the terrain as a mesh of the two grids, with the tiles as an array
   texture. Keep color numbers in the textures, and do light, haze and palette
   in the shader. Then the result has the look of the game, and filtering
   happens after the palette.
3. Draw clouds, images of objects and models with a depth buffer.
4. Fill the view with an unused color at `6a804`. What has another color
   afterwards is the interface. It goes on top, scaled.

The scene function must still run at first, because the game may use its lists
of visible objects, for example for targeting. Once that is known, the drawing
itself can be skipped, which also frees most of the time.

## Not known yet

- The exact rule for the line of light and haze, and its dithering
- Mountains and planets on the horizon, weather, smoke, explosions and beams
- How people in armor are put together
- Craters or other changes to the terrain: whether the mesh must follow them
- Views with a higher zoom, night vision, and cameras of other squad members
