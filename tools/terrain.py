#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

"""Draw the terrain of a map at any resolution, see docs/renderer.md

usage: terrain.py DATADIR MAP.RES SKY OUT.png COL ROW HEIGHT HEADING UP [WIDTH]

DATADIR has RESPLNT*.RES; SKY is the name of a file in it, like SKY0.RES.
COL and ROW count cells of 6 m, HEIGHT is in the same unit, angles are degrees.
Needs numpy. This is a slow reference, not the renderer of the port.
"""

import struct
import sys
import zlib
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
from res import ResFile  # noqa: E402

FOCAL = 162.8 / 160  # Of half the width of the screen, without zoom
FAR = 512
# Line of the haze table by distance in cells, measured in pictures of the game
HAZE = ((20, 28, 36, 44, 52, 60, 68, 84, 100, 140, 180, 200, 240, 400),
        (0, .7, 1.8, 2.7, 3.8, 4.4, 5.5, 7.3, 8, 10.8, 12, 12.6, 13.4, 15))

# The same for the clouds: line of their table from this distance on
CLOUD_HAZE = (0, 150, 224, 268, 340, 440, 520, 620)
CLOUD_END, HORIZON = 900, 0xA2


def table(archive, number, *shape):
    return np.frombuffer(archive.read(number), np.uint8).reshape(*shape)


class Terrain:
    def __init__(self, datadir, path, sky):
        archive = ResFile(path)
        planet = archive.read(0x50)[20:].split(b"\0")[0].decode("ascii").upper()
        planet = ResFile(Path(datadir) / planet)
        self.grids = []
        for number, size in ((0x56, 513), (0x55, 257)):
            raw = table(archive, number, size, size, 3).astype(np.int32)
            word = raw[..., 1] | raw[..., 2] << 8
            height = word.astype(np.uint16).astype(np.int16) >> 4
            self.grids.append({"size": size - 1, "height": height / 24.0,
                               "tile": raw[..., 0] & 63, "turn": word >> 2 & 3,
                               "shade": (word & 3) << 1 | raw[..., 0] >> 7})
        self.tiles = table(planet, 0x30, -1, 64, 64)
        self.light = table(planet, 0x35, 16, 256)
        self.haze = table(ResFile(Path(datadir) / sky), 0x96, 16, 256)
        sky = ResFile(Path(datadir) / sky)
        self.clouds = np.frombuffer(sky.items(0x98)[0], np.uint8, 256 * 256, 28).reshape(256, 256)
        self.cloud_haze = np.vstack([np.arange(256, dtype=np.uint8)[None], table(sky, 0x97, 8, 256)])
        colors = bytes(17 * 3) + planet.read(0x32)
        self.palette = np.frombuffer(colors, np.uint8).reshape(256, 3).astype(float)

    def split(self, col, row):
        """The fine grid covers 0 to 512, the coarse one all with cells of 4"""
        fine = (col >= 0) & (col < 512) & (row >= 0) & (row < 512)
        for grid, mask, scale, start in ((self.grids[0], fine, 1, 0),
                                         (self.grids[1], ~fine, 4, 64)):
            c = np.clip(col[mask] / scale + start, 0, grid["size"] - 1e-3)
            r = np.clip(row[mask] / scale + start, 0, grid["size"] - 1e-3)
            ci, ri = c.astype(int), r.astype(int)
            yield grid, mask, ci, ri, c - ci, r - ri

    def height(self, col, row):
        out = np.zeros_like(col)
        for grid, mask, c, r, u, v in self.split(col, row):
            h = grid["height"]
            a, b, d, e = h[r, c], h[r, c + 1], h[r + 1, c], h[r + 1, c + 1]
            falling = np.where(u > v, a + u * (b - a) + v * (e - b), a + v * (d - a) + u * (e - d))
            rising = np.where(u + v < 1, a + u * (b - a) + v * (d - a),
                              e + (1 - u) * (d - e) + (1 - v) * (b - e))
            out[mask] = np.where((c + r) & 1, rising, falling)
        return out

    def color(self, col, row, distance):
        out = np.zeros((len(col), 3))
        for grid, mask, c, r, u, v in self.split(col, row):
            turn = grid["turn"][r, c]
            x = np.choose(turn, [u, v, 1 - u, 1 - v])
            y = np.choose(turn, [v, 1 - u, 1 - v, u])
            tile = np.minimum(grid["tile"][r, c], len(self.tiles) - 1)
            texel = self.tiles[tile, np.clip(y * 64, 0, 63).astype(int),
                               np.clip(x * 64, 0, 63).astype(int)]
            lit = self.light[2 * grid["shade"][r, c], texel]
            line = np.interp(distance[mask], *HAZE)
            low = np.minimum(line.astype(int), 14)
            part = (line - low)[:, None]
            out[mask] = (self.palette[self.haze[low, lit]] * (1 - part)
                         + self.palette[self.haze[low + 1, lit]] * part)
        return out

    def sky(self, position, rays):
        """A plane over the camera with one texel per cell"""
        up = np.maximum(rays[:, 2], 1e-6)
        away = (128 - position[2]) / 3 * .989
        col, row = (position[i] + rays[:, i] / up * away for i in (0, 1))
        distance = np.hypot(rays[:, 0], rays[:, 1]) / up * away
        far = distance > CLOUD_END
        texel = self.clouds[np.where(far, 0, col).astype(int) & 255,
                            np.where(far, 0, row).astype(int) & 255]
        line = np.searchsorted(CLOUD_HAZE, distance, "right") - 1
        # Line 0 of the stack is no haze, line n + 1 is line n of the table.
        color = self.cloud_haze[np.where(line > 0, line + 1, 0), texel]
        return self.palette[np.where(far, HORIZON, color)]

    def draw(self, position, heading, up, width, height, focal):
        """`position` is col, row, height; returns colors and a mask of the ground"""
        heading, up = np.radians(heading), np.radians(up)
        ahead = np.array([np.cos(heading) * np.cos(up), np.sin(heading) * np.cos(up), np.sin(up)])
        right = np.array([-np.sin(heading), np.cos(heading), 0])
        above = np.array([-np.cos(heading) * np.sin(up), -np.sin(heading) * np.sin(up), np.cos(up)])
        x, y = np.meshgrid(np.arange(width) + .5 - width / 2, height / 2 - np.arange(height) - .5)
        d = (ahead * focal + x[..., None] * right + y[..., None] * above).reshape(-1, 3)
        d /= np.linalg.norm(d, axis=1)[:, None]
        position = np.asarray(position, float)
        t = np.full(len(d), .02)
        before, hit = t.copy(), np.full(len(d), np.inf)
        live = np.arange(len(d))

        def under(rays, distance):
            p = position + d[rays] * distance[:, None]
            return p[:, 2] < self.height(p[:, 0], p[:, 1])

        while len(live):
            below = under(live, t[live])
            rays = live[below]
            low, high = before[rays], t[rays]
            for _ in range(12):
                middle = (low + high) / 2
                inside = under(rays, middle)
                low, high = np.where(inside, low, middle), np.where(inside, middle, high)
            hit[rays] = high
            live = live[~below]
            live = live[t[live] < FAR]
            before[live] = t[live]
            t[live] += np.maximum(.08, t[live] * .012)
        ground = np.isfinite(hit)
        colors = self.sky(position, d)
        p = position + d[ground] * hit[ground][:, None]
        colors[ground] = self.color(p[:, 0], p[:, 1], hit[ground])
        return colors.reshape(height, width, 3), ground.reshape(height, width)


def write_png(path, colors):
    def chunk(name, content):
        body = name + content
        return struct.pack(">I", len(content)) + body + struct.pack(">I", zlib.crc32(body))
    height, width, _ = colors.shape
    rows = b"".join(b"\0" + row.tobytes() for row in np.clip(colors, 0, 255).astype(np.uint8))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n"
                           + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main():
    if len(sys.argv) not in (10, 11):
        sys.exit(__doc__)
    terrain = Terrain(*sys.argv[1:4])
    col, row, height, heading, up = map(float, sys.argv[5:10])
    width = int(sys.argv[10]) if len(sys.argv) > 10 else 1280
    colors, _ = terrain.draw((col, row, height), heading, up, width, width * 9 // 16,
                             FOCAL * width / 2)
    write_png(sys.argv[4], colors)


if __name__ == "__main__":
    main()
