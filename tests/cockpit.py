#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
"""Check stereo separation and the live instruments on Coastline without a headset."""
import argparse
import pathlib
import subprocess
import tempfile

import numpy as np
from PIL import Image


script = """2000 key 1
6000 key 1
9000 key 1
11000 key 1
14000 move -640 -480
14500 move 460 375
15600 click 0
16900 move -167 -306
17200 click 0
18900 move 27 388
19400 click 0
24000 move 0 -15
24500 click 0
26100 view 1
26200 look 0 0
28000 left {work}/left.png
28000 right {work}/right.png
28100 look 0 -29
28900 left {work}/instruments.png
29000 key 0x30
30000 left {work}/cameras.png
30100 look 0 -18
30900 left {work}/ground-left.png
30900 right {work}/ground-right.png
31000 quit
"""


def check(work):
    def read(name):
        with Image.open(work / (name + ".png")) as image:
            return np.array(image.convert("RGB"), float)

    # At 1280 pixels across and 64 mm between the eyes, the sight at
    # 10 m shifts by 3.4 pixels and a display at 1 m by 34 pixels.
    def separation(left, right, name, x, y, w, h, near, far):
        patch = left[y:y+h, x:x+w]
        errors = [np.abs(patch - right[y:y+h, x-d:x+w-d]).mean() for d in range(60)]
        shift = np.argmin(errors)
        if not near <= shift <= far or errors[shift] > errors[0] * 0.7:
            raise SystemExit(f"Unexpected stereo separation for {name} ({shift} pixels)")

    left, right = read("left"), read("right")
    for patch in [
        ("sight", 600, 465, 80, 70, 2, 5),
        ("compass", 480, 160, 355, 86, 30, 38),
        ("map", 570, 740, 170, 145, 31, 41),
        ("crew", 250, 760, 185, 155, 34, 49),
        ("weapon", 860, 746, 180, 168, 34, 49),
    ]:
        separation(left, right, *patch)

    # After landing, the ground here is about one 6 m cell away.
    separation(read("ground-left"), read("ground-right"), "terrain",
               260, 425, 145, 25, 5, 7)

    # Look down at the three screens and switch them to the cameras with B.
    change = np.abs(read("instruments") - read("cameras"))
    for center in (404, 656, 906):
        if change[470:530, center-50:center+50].mean() < 30:
            raise SystemExit(f"Camera missing at x={center}")
    print("ok: terrain, distant sight, stereo instruments and three live cameras")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program")
    parser.add_argument("game")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        path = pathlib.Path(work) / "cockpit.txt"
        path.write_text(script.format(work=work))
        subprocess.run([args.program, "--headless", "--saves", work, "--script", path,
                        args.game], check=True, timeout=180)
        check(path.parent)


if __name__ == "__main__":
    main()
