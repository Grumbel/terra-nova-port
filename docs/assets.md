# Files of the game

Found by reading the program and by decoding the files. Numbers are little
endian, "fix" is a signed 16.16 number, chunk numbers are hexadecimal.

| Tool | Shows |
| --- | --- |
| `tools/res.py` | Chunks of a resource file |
| `tools/image.py` | Images as PNG |
| `tools/model.py` | Models as a listing or as Wavefront OBJ |
| `tools/terrain.py` | A map from any place at any resolution |

## Resource files (`*.RES`)

A header of 124 bytes starts with `LG Res File v2`. The offset of the directory
follows at 7Ch. The directory has a u16 count, a u32 offset of the first chunk
and one entry of 10 bytes per chunk: u16 number, u24 size, u8 flags, u24 packed
size, u8 type. The chunks follow each other, aligned to 4 bytes.

| Flag | Meaning |
| --- | --- |
| 1 | Packed with LZW, codes of 14 bits, 3FFE resets, 3FFF ends |
| 2 | Compound: u16 count, u32 offsets[count + 1], items. The table is not packed |
| 8 | Load when the file is opened |

The type is only a label. Type 0 holds models, maps and tables alike. The
program names an item with 32 bits: chunk << 16 | item.

## Images

A header of 28 bytes, then the pixels, 8 bits each.

| Offset | Type | |
| --- | --- | --- |
| 4 | u8 | 2 plain, 4 run length, 5 translucent (stored like 2) |
| 6 | u16 | 1: color 0 is transparent |
| 8, A, C | u16 | Width, height, bytes per row |
| E, F | u8 | Logarithm of width and height |
| 10 | 4 × s16 | Hot spot or area |
| 18 | u32 | Offset of a palette in the item, or 0 |

The palette is u16 first color, u16 count and three bytes per color.

Run length: `00 n c` repeats c, `01`–`7F` copies that many bytes, `81`–`FF`
skips n & 7F. `80` reads a u16: 0 ends, below 8000 skips, 8000–BFFF copies
n & 3FFF bytes, from C000 repeats the next byte n & 3FFF times.

## Planets (`RESPLNT0`–`4.RES`)

| Chunk | Content |
| --- | --- |
| 2B | Material of each tile |
| 2C | 64 tiles of 4 × 4, not checked |
| 30, 31 | Tiles of 64 × 64 and the same of 16 × 16 |
| 32 | 239 colors from color 17 on. Colors 0–16 come from the cockpit |
| 33 | Names of the materials, 16 bytes each |
| 35 | Light: 16 lines of 256 colors, 0 is the brightest |
| 36–38, 3A | More color tables. The sky file replaces 37 and 38 |
| 3B–41 | Color tables of 256 for translucent things and night vision |
| 42 | Image with the colors from B0 on |

## Skies (`SKY*.RES`)

| Chunk | Content |
| --- | --- |
| 96 | Haze of the ground: 16 lines of 256 colors, by distance |
| 97 | Haze of the clouds: 8 lines |
| 98 | Item 0 is the clouds, 256 × 256. The others are mountains and planets |
| 99 | Lists of where those stand on the horizon, not decoded |
| 9A | Only in SKY3 and SKY4, not decoded |

## Maps (CD, `MAPS/*.RES`)

| Chunk | Content |
| --- | --- |
| 50 | Header with the name of the planet file at 14h |
| 54 | 30 names of object sets, 16 bytes each |
| 55 | Coarse grid of 257 × 257 points |
| 56 | Fine grid of 513 × 513 points |
| 78–95 | Object sets |
| 51, 52, 53, 57, 5F | Not decoded |

A point has 3 bytes. It also describes the cell to its lower right.

| Bits | |
| --- | --- |
| Byte 0, 0–5 | Tile |
| Byte 0, 6 | Not flat, for finding hidden parts. Not needed for drawing |
| Byte 0, 7, then word 0–1 | Shade, 0 is the brightest |
| Word 2–3 | Quarter turns of the tile |
| Word 4–15 | Height, signed, 24 steps are the width of a cell |

A cell is 6 m wide. The fine grid covers 0–512. The coarse one covers
everything, with cells of 4 and point 64 at position 0. Each cell is two
triangles. The cut goes from (0,0) to (1,1) if column + row is even, otherwise
from (1,0) to (0,1).

With u along the columns and v along the rows, the tile is read at:

| Turns | x, y |
| --- | --- |
| 0 | u, v |
| 1 | v, 1 − u |
| 2 | 1 − u, 1 − v |
| 3 | 1 − v, u |

## Models (`RESTNOBJ.RES`, 53F–552)

122 models, each with a program for the 3D library that draws it.

| Offset | |
| --- | --- |
| 0 | Name |
| 10, 14 | Radius and bounds, fix |
| 40, 42, 44 | Number of polygons, points and parameters, u16 |
| 47, 49 | u8 number of texts (16 bytes each, from 5E on) and of materials |
| 4A, 4E | u32 offset of the program for darkness and of the normal one |
| after the texts | Materials, 10 bytes: u8 0 for a texture, u8 slot, u32 texture, u32 0 |

Chunk 5A0 of `RESMAP.RES` finds the texture: u16 count, then pairs of u32
number and u32 item. y points down.

The program is a list of u16 operations, which `tools/model.py` knows. These
matter:

| Operation | |
| --- | --- |
| 03, 0A–0F, 15, 21 | Define points: lists, or relative to others |
| 01, 06 | Hide or sort parts by a plane, needless with a depth buffer |
| 10–12, 28, 29 | Turn a part, such as a turret, by a parameter |
| 33 | Polygon: normal, point on it, kind, points, then a color or slot, u and v |
| 34 | Lights |

`model.py DATADIR ID ITEM OUT.obj` ignores the turns.

## Pictures of objects

An object has 25h bytes, in the table at `1ae240`: class at 1, type at 2,
position (column, row, height as fix) at F, angles from 1B on. `66ca8` chooses
its picture by the class:

| Class | Picture |
| --- | --- |
| 0 | List 55B, by type and state: plants, rocks |
| 1 | People in armor, put together from images (`68864`) |
| 2, 3, 4 | Lists 55C, 55D and 55E |
| 5 | Item 48C:0, or model 53F:1 for type 0A |
| 6 | Effects |

The type of the resource then decides: 2 is an image that faces the camera, 0
and 15 are models.
