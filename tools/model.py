#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

"""Decode the models of Terra Nova, see docs/assets.md

usage: model.py DATADIR              list the models
       model.py DATADIR ID ITEM      print the program of a model
       model.py DATADIR ID ITEM OBJ  write it as a Wavefront OBJ file, whose
                                     materials are colorN and textureN
"""

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from res import ResFile  # noqa: E402

MODEL_CHUNKS = range(0x53F, 0x553)


def fix(data, offset, count=1):
    values = [v / 65536 for v in struct.unpack_from(f"<{count}i", data, offset)]
    return values if count > 1 else values[0]


def words(data, offset, count):
    return list(struct.unpack_from(f"<{count}H", data, offset))


class Model:
    """The header of a model, and its program as a list of instructions

    An instruction is (offset, name, arguments); branches are followed, each
    part once, so that `code` covers the whole program."""

    def __init__(self, data):
        self.data = data
        self.name = data[:8].split(b"\0")[0].decode("ascii", "replace")
        self.radius = fix(data, 0x10)
        self.bounds = fix(data, 0x14, 6)
        self.polygons, self.points, self.parameters = words(data, 0x40, 3)
        self.vtexts, self.has_lights, self.material_count = data[0x47:0x4A]
        self.dark_program, self.program = struct.unpack_from("<II", data, 0x4A)
        self.materials = {}
        for i in range(self.material_count):
            kind, slot, number = struct.unpack_from(
                "<BBI", data, 0x5E + 16 * self.vtexts + 10 * i)
            self.materials[slot] = (kind, number)
        self.code = {}
        self.follow(self.program)
        if self.dark_program:
            self.follow(self.dark_program)

    def follow(self, start):
        todo = [start]
        while todo:
            at = todo.pop()
            while at not in self.code:
                name, arguments, size, branches, stops = self.decode(at)
                self.code[at] = (name, arguments, size)
                todo.extend(branches)
                if stops:
                    break
                at += size

    def decode(self, p):
        d = self.data
        op = struct.unpack_from("<H", d, p)[0]
        rel = {0x0A: "x", 0x0B: "y", 0x0C: "z", 0x0D: "xy", 0x0E: "xz", 0x0F: "yz"}
        if op == 0x00:
            return "eof", {}, 2, [], True
        if op in (0x01, 0x32, 0x33):
            skip = struct.unpack_from("<h", d, p + 2)[0]
            a = {"normal": fix(d, p + 4, 3), "point": fix(d, p + 16, 3)}
            if op == 0x01:
                return "jnorm", dict(a, skip=skip), 0x1C, [p + skip], False
            if op == 0x32:
                return "lnorm", dict(a, skip=skip), 0x1C, [p + skip], False
            kind, count = words(d, p + 0x1C, 2)
            a["points"] = words(d, p + 0x20, count)
            a["kind"] = kind
            end = p + 0x20 + 2 * count
            if kind in (0, 1):
                a["color"] = words(d, end, 1)[0]
                end += 2
            else:
                a["uv"] = [fix(d, end + 2 + 8 * i, 2) for i in range(count)]
                a["slot"] = words(d, end, 1)[0]
                end += 2 + 8 * count
            if end != p + skip:
                a["size error"] = (hex(end - p), hex(skip))
            return "polygon", a, skip, [], False
        if op == 0x02:
            return "line", {"points": words(d, p + 2, 2)}, 6, [], False
        if op == 0x03:
            count, first = words(d, p + 2, 2)
            pts = [fix(d, p + 6 + 12 * i, 3) for i in range(count)]
            return "points", {"first": first, "points": pts}, 6 + 12 * count, [], False
        if op == 0x04:
            count = words(d, p + 2, 1)[0]
            return "fill", {"points": words(d, p + 4, count)}, 4 + 2 * count, [], False
        if op == 0x05:
            return "color", {"color": words(d, p + 2, 1)[0]}, 4, [], False
        if op == 0x06:
            a, b = struct.unpack_from("<ii", d, p + 0x1A)
            return "sort", {"normal": fix(d, p + 2, 3), "point": fix(d, p + 14, 3),
                            "back": a, "front": b}, 0x22, [p + a, p + b], False
        if op == 0x08:
            count = words(d, p + 2, 1)[0]
            return "shade", {"pairs": words(d, p + 4, 2 * count)}, 4 + 4 * count, [], False
        if op in (0x09, 0x19, 0x1A, 0x1E):
            return f"gouraud{op:02x}", {"value": words(d, p + 2, 1)[0]}, 4, [], False
        if op in rel:
            new, base = words(d, p + 2, 2)
            n = len(rel[op])
            v = [fix(d, p + 6 + 4 * i) for i in range(n)]
            return "relative", {"new": new, "base": base, "axes": rel[op], "by": v}, \
                6 + 4 * n, [], False
        if op in (0x10, 0x11, 0x12):
            return "call", {"axis": "xyz"[(0x10, 0x11, 0x12).index(op)],
                            "target": struct.unpack_from("<I", d, p + 2)[0],
                            "at": fix(d, p + 6, 3), "angle": words(d, p + 18, 1)[0]}, \
                0x14, [], False
        if op == 0x14:
            by = struct.unpack_from("<h", d, p + 2)[0]
            return "sub", {"by": by}, 4, [p + by], False
        if op in (0x15, 0x16):
            a = {"new": words(d, p + 2, 1)[0], "point": fix(d, p + 4, 3)}
            if op == 0x16:
                a["shade"] = words(d, p + 16, 1)[0]
            return "point", a, 0x10 if op == 0x15 else 0x12, [], False
        if op in (0x1B, 0x1F, 0x22, 0x23, 0x1C, 0x20):
            size = {0x1B: 4, 0x1F: 4, 0x22: 6, 0x23: 6, 0x1C: 6, 0x20: 6}[op]
            return f"get{op:02x}", {"args": words(d, p + 2, size // 2 - 1)}, size, [], False
        if op == 0x1D:
            count = words(d, p + 2, 1)[0]
            return "rgb", {"count": count}, 4 + 10 * count, [], False
        if op == 0x21:
            count, parameter, first = words(d, p + 2, 3)
            return "scaled", {"first": first, "parameter": parameter,
                              "points": [fix(d, p + 8 + 12 * i, 3) for i in range(count)]}, \
                8 + 12 * count, [], False
        if op == 0x24:
            return "uv", {"point": words(d, p + 2, 1)[0], "uv": fix(d, p + 4, 2)}, 12, [], False
        if op == 0x25:
            count = words(d, p + 2, 1)[0]
            return "uvs", {"list": [(words(d, p + 4 + 10 * i, 1)[0], fix(d, p + 6 + 10 * i, 2))
                                    for i in range(count)]}, 4 + 10 * count, [], False
        if op == 0x26:
            slot, count = words(d, p + 2, 2)
            return "texture", {"slot": slot, "points": words(d, p + 6, count)}, \
                6 + 2 * count, [], False
        if op == 0x27:
            return "debug", {}, 8, [], False
        if op in (0x28, 0x29):
            return "turn", {"part": words(d, p + 2, 1)[0], "at": fix(d, p + 4, 3),
                            "other": fix(d, p + 16, 9)}, 0x34, [], False
        if op == 0x2A:
            return "object", {"number": words(d, p + 2, 1)[0], "at": fix(d, p + 4, 3)}, \
                0x10, [], False
        if op == 0x2B:
            count = words(d, p + 2, 1)[0]
            return "lines", {"points": words(d, p + 4, count)}, 4 + 2 * count, [], False
        if op == 0x2C:
            return "mark", {"number": words(d, p + 2, 1)[0], "at": fix(d, p + 4, 3)}, \
                0x10, [], False
        if op == 0x2D:
            return "light", {"point": words(d, p + 2, 1)[0]}, 0x1C, [], False
        if op in (0x07, 0x2E, 0x2F):
            return "nop", {}, 2, [], False
        if op in (0x30, 0x31):
            return "lighting", {"mode": d[p + 2]}, 3, [], False
        if op == 0x34:
            q = p + 2
            lights = []
            while words(d, q, 1)[0] != 0xFFFF:
                lights.append((words(d, q, 1)[0], fix(d, q + 2, 3)))
                q += 26
            return "lights", {"list": lights}, q + 26 - p, [], False
        raise ValueError(f"opcode {op:04x} at {p:x}")


    def positions(self):
        """The points by number, as the program leaves them"""
        points = {}
        for at in sorted(self.code):
            name, a, _ = self.code[at]
            if name in ("points", "scaled"):
                for i, p in enumerate(a["points"]):
                    points[a["first"] + i] = p
            elif name == "point":
                points[a["new"]] = a["point"]
            elif name == "relative" and a["base"] in points:
                p = list(points[a["base"]])
                for axis, by in zip(a["axes"], a["by"]):
                    p["xyz".index(axis)] += by
                points[a["new"]] = p
        return points

    def write_obj(self, path):
        points = self.positions()
        order = {n: i + 1 for i, n in enumerate(points)}
        uvs = 0
        with open(path, "w", encoding="ascii") as out:
            print(f"o {self.name}", file=out)
            for x, y, z in points.values():
                print(f"v {x:.5f} {-y:.5f} {z:.5f}", file=out)
            for name, a, _ in self.code.values():
                if name != "polygon":
                    continue
                if "uv" in a:
                    number = self.materials.get(a["slot"], (0, 0))[1]
                    print(f"usemtl texture{number}", file=out)
                    for u, v in a["uv"]:
                        print(f"vt {u:.5f} {1 - v:.5f}", file=out)
                    corners = [f"{order[p]}/{uvs + i + 1}" for i, p in enumerate(a["points"])]
                    uvs += len(corners)
                else:
                    print(f"usemtl color{a['color'] & 0xFF}", file=out)
                    corners = [str(order[p]) for p in a["points"]]
                print("f", *corners, file=out)


def main():
    archive = ResFile(Path(sys.argv[1]) / "RESTNOBJ.RES")
    if len(sys.argv) > 2:
        model = Model(archive.items(int(sys.argv[2], 16))[int(sys.argv[3])])
        if len(sys.argv) > 4:
            model.write_obj(sys.argv[4])
            return
        print(model.name, model.radius, model.bounds, "materials", model.materials)
        for at in sorted(model.code):
            name, arguments, _ = model.code[at]
            print(f"{at:5x} {name:9}", *(f"{k}={v}" for k, v in arguments.items()))
        return
    for number in MODEL_CHUNKS:
        for i, data in enumerate(archive.items(number)):
            try:
                model = Model(data)
            except (ValueError, struct.error) as error:
                print(f"{number:04x} {i:2} {data[:8]} {error}")
                continue
            covered = sum(c[2] for c in model.code.values())
            polygons = sum(c[0] == "polygon" for c in model.code.values())
            print(f"{number:04x} {i:2} {model.name:8} {len(data):6} bytes, not reached "
                  f"{len(data) - 0x5e - 16 * model.vtexts - 10 * model.material_count - covered}, "
                  f"{polygons} polygons, header {model.polygons} {model.points}")


if __name__ == "__main__":
    main()
