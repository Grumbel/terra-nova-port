#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare Coastline before and during a laser burst with the game's own view."""
import argparse
import pathlib
import subprocess
import tempfile

import numpy as np
from PIL import Image


# Random Scenario Builder, Coastline. Turn right and walk into the bay.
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
27700 key 0x22
27900 down 0x20
28850 up 0x20
29400 down 0x11
36900 up 0x11
37000 move 0 62
37500 drawn {work}/bay.png
37500 shot {work}/gl-bay.png
37600 press 0
38300 drawn {work}/impact.png
38300 shot {work}/gl-impact.png
38400 quit
"""


def compare(work):
    def read(name):
        with Image.open(work / name) as image:
            return np.array(image.convert("RGB").resize((320, 200), Image.Resampling.BOX), float)

    # Reflected clouds between the shore and cockpit, away from the crosshair.
    bay = np.s_[120:176, 15:120]
    error = np.abs(read("bay.png")[bay] - read("gl-bay.png")[bay]).mean()
    if error > 9:
        raise SystemExit(f"Reflection differs by {error:.1f} per channel")

    # The pale droplets below the beam can fall behind the water in 3D.
    impact = np.s_[143:176, 125:180]
    original = read("impact.png")[impact]
    rendered = read("gl-impact.png")[impact]
    spray = original.min(axis=2) > 145
    if spray.sum() < 5:
        raise SystemExit("No clear spray in the original view")
    visible = rendered.min(axis=2) > 145
    # Allow for a few pixels softened by antialiasing.
    if (visible ^ spray).sum() > spray.sum() / 3:
        raise SystemExit(f"Spray differs at {(visible ^ spray).sum()} pixels")
    print("ok: water reflects the sky and shows the spray")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program")
    parser.add_argument("game")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        path = pathlib.Path(work) / "coastline.txt"
        path.write_text(script.format(work=work))
        subprocess.run([args.program, "--headless", "--state-dir", work, "--script", path,
                        args.game], check=True, timeout=180)
        compare(path.parent)


if __name__ == "__main__":
    main()
