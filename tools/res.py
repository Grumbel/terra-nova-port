#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Lists and unpacks resource files of Looking Glass ("LG Res File v2")."""
import argparse
import pathlib
import struct

LZW, COMPOUND, RESERVED, LOAD_ON_OPEN = 1, 2, 4, 8
TYPES = {0: "palette", 1: "string", 2: "image", 3: "font", 4: "animation", 5: "pall",
         6: "shade", 7: "voc", 8: "bmhd", 15: "model", 16: "anim16", 17: "movie"}


class Chunk:
    def __init__(self, number, flags, kind, size, packed, offset):
        self.number, self.flags, self.kind = number, flags, kind
        self.size, self.packed, self.offset = size, packed, offset


def unpack_lzw(data, size):
    """14-bit codes, most significant bit first. 3FFF ends, 3FFE resets."""
    out, words = bytearray(), []
    value = bits = 0
    previous = None
    position = 0
    while len(out) < size:
        while bits < 14:
            value = value << 8 | (data[position] if position < len(data) else 0)
            position += 1
            bits += 8
        bits -= 14
        code = value >> bits
        value &= (1 << bits) - 1
        if code == 0x3FFF:
            break
        if code == 0x3FFE:
            words, previous = [], None
            continue
        if code < 256:
            word = bytes([code])
        elif code - 256 < len(words):
            word = words[code - 256]
        else:
            word = previous + previous[:1]
        if previous is not None:
            words.append(previous + word[:1])
        out += word
        previous = word
    return bytes(out[:size])


class ResFile:
    def __init__(self, path):
        self.data = pathlib.Path(path).read_bytes()
        if self.data[:16] != b"LG Res File v2\r\n":
            raise ValueError(f"{path}: not a resource file")
        directory, = struct.unpack_from("<I", self.data, 124)
        count, offset = struct.unpack_from("<HI", self.data, directory)
        self.chunks = {}
        for i in range(count):
            number, a, b = struct.unpack_from("<HII", self.data, directory + 6 + 10 * i)
            size, flags, packed, kind = a & 0xFFFFFF, a >> 24, b & 0xFFFFFF, b >> 24
            self.chunks[number] = Chunk(number, flags, kind, size, packed, offset)
            offset = (offset + packed + 3) & ~3

    def read(self, number):
        c = self.chunks[number]
        raw = self.data[c.offset:c.offset + c.packed]
        if not c.flags & LZW:
            return raw[:c.size]
        if not c.flags & COMPOUND:
            return unpack_lzw(raw, c.size)
        # The table of a compound chunk is not packed.
        table = 2 + 4 * (struct.unpack_from("<H", raw)[0] + 1)
        return raw[:table] + unpack_lzw(raw[table:], c.size - table)

    def items(self, number):
        """The parts of a compound chunk, or the whole chunk"""
        data = self.read(number)
        if not self.chunks[number].flags & COMPOUND:
            return [data]
        count, = struct.unpack_from("<H", data)
        offsets = struct.unpack_from(f"<{count + 1}I", data, 2)
        return [data[a:b] for a, b in zip(offsets, offsets[1:])]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", nargs="+")
    parser.add_argument("--extract", metavar="DIR", help="write each item to a file")
    args = parser.parse_args()
    for path in args.file:
        res = ResFile(path)
        print(path)
        for c in res.chunks.values():
            items = res.items(c.number)
            print(f"  {c.number:04x} {TYPES.get(c.kind, c.kind):>9} {'lzw' if c.flags & LZW else '   '}"
                  f" {len(items):4} items {c.size:8} bytes  {res.read(c.number)[:0 if len(items) > 1 else 24].hex(' ')}")
            for i, item in enumerate(items if args.extract else []):
                out = pathlib.Path(args.extract) / pathlib.Path(path).stem
                out.mkdir(parents=True, exist_ok=True)
                (out / f"{c.number:04x}-{i:03}.bin").write_bytes(item)


if __name__ == "__main__":
    main()
