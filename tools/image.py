#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

"""Write the images of a resource file as PNG, see docs/assets.md

usage: image.py FILE.RES PALETTE OUTDIR [ID...]

PALETTE is a file of 768 bytes, or FILE.RES:ID for one in a resource file.
"""

import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from res import ResFile  # noqa: E402

FLAT, RLE, TRANSLUCENT = 2, 4, 5


class Image:
    """A frame: bitmap (16 bytes), hot spot or area (8), offset of a palette (4)"""

    def __init__(self, data):
        self.kind, self.align, self.flags, self.width, self.height, self.row, \
            self.width_log, self.height_log = struct.unpack_from("<BBHHHHBB", data, 4)
        self.area = struct.unpack_from("<4h", data, 16)
        self.palette_offset = struct.unpack_from("<I", data, 24)[0]
        if self.kind in (FLAT, TRANSLUCENT):
            rows = [data[28 + y * self.row:][:self.width] for y in range(self.height)]
            self.pixels = b"".join(rows)
            self.end = 28 + self.row * self.height
        elif self.kind == RLE:
            self.pixels, self.end = unpack(data, 28, self.width * self.height)
        else:
            raise ValueError(f"image type {self.kind}")
        if len(self.pixels) != self.width * self.height:
            raise ValueError("image too short")


def unpack(data, p, size):
    """Run lengths of the 2D library, as in System Shock"""
    out = bytearray()
    while True:
        code = data[p]
        p += 1
        if code == 0:
            out += data[p + 1:p + 2] * data[p]
            p += 2
        elif code < 0x80:
            out += data[p:p + code]
            p += code
        elif code > 0x80:
            out += bytes(code & 0x7F)
        else:
            code = struct.unpack_from("<H", data, p)[0]
            p += 2
            if code == 0:
                break
            if code < 0x8000:
                out += bytes(code)
            elif code < 0xC000:
                out += data[p:p + (code & 0x3FFF)]
                p += code & 0x3FFF
            else:
                out += data[p:p + 1] * (code & 0x3FFF)
                p += 1
    return bytes(out) + bytes(max(0, size - len(out))), p


def png(path, width, height, pixels, palette, clear=False):
    def chunk(name, content):
        body = name + content
        return struct.pack(">I", len(content)) + body + struct.pack(">I", zlib.crc32(body))
    rows = b"".join(b"\0" + pixels[y * width:(y + 1) * width] for y in range(height))
    Path(path).write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0))
        + chunk(b"PLTE", palette[:768])
        + (chunk(b"tRNS", b"\0") if clear else b"")
        + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def load_palette(name):
    if ":" in name:
        path, number = name.rsplit(":", 1)
        return ResFile(path).read(int(number, 16))[:768]
    return Path(name).read_bytes()[:768]


def main():
    archive = ResFile(sys.argv[1])
    palette = load_palette(sys.argv[2])
    target = Path(sys.argv[3])
    target.mkdir(parents=True, exist_ok=True)
    wanted = [int(x, 16) for x in sys.argv[4:]]
    for chunk in archive.chunks.values():
        if chunk.kind != 2 or (wanted and chunk.number not in wanted):
            continue
        for i, data in enumerate(archive.items(chunk.number)):
            if len(data) < 28:
                continue
            image = Image(data)
            png(target / f"{chunk.number:04x}-{i:02}.png", image.width, image.height,
                image.pixels, palette, image.flags & 1)


if __name__ == "__main__":
    main()
