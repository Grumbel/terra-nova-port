#!/usr/bin/env python3
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check stereo, head pointing and the port menu on Coastline without a headset."""
import argparse
import concurrent.futures
import pathlib
import subprocess
import tempfile

import numpy as np
from PIL import Image


mission = """2000 key 1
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
{outfit}
24500 click 0
26100 view 1
26200 look 0 0
28000 left {work}/left.png
28000 right {work}/right.png
"""

choose_suit = """22200 move -640 -480
22300 move 210 194
22600 click 0
23000 move 0 {offset}
23200 click 0
23700 move -640 -480
24000 move 514 444"""

displays = """28100 look 0 -29
28300 left {work}/down.png
28900 left {work}/instruments.png
29000 key 0x30
30000 left {work}/cameras.png
30000 look 180 0
30000 left {work}/back-left.png
30000 right {work}/back-right.png
"""

exercise = """30100 look 0 -18
30900 left {work}/ground-left.png
30900 right {work}/ground-right.png
31000 key 0x30
31100 look 18 5
31700 left {work}/turn.png
32300 left {work}/aim.png
32300 look -12 5
32300 left {work}/immediate.png
32300 look 18 5
32400 look 0 -29
33000 left {work}/map-aim.png
33600 left {work}/map.png
33700 pad 6
33850 pad 12
34000 pad 12
34150 pad 12
34300 pad 12
34450 pad 0
34600 pad 12
{increase}
36700 look 0 0
36700 left {work}/menu-left.png
36700 right {work}/menu-right.png
36900 look 180 0
36900 left {work}/menu-away.png
36900 pad 6
36900 left {work}/closed-away.png
37100 look 0 -18
37700 left {work}/large-left.png
37700 right {work}/large-right.png
37800 pad 6
37950 pad 12
38100 pad 12
38250 pad 12
38400 pad 12
38550 pad 0
38700 pad 12
38850 pad 12
38925 pad 12
{shrink}
40000 pad 6
40100 look 0 0
40900 left {work}/small-left.png
40900 right {work}/small-right.png
41000 look 0 -29
41600 left {work}/small-aim.png
42200 left {work}/small-map.png
42300 quit
"""

# Turn around in a helmet, then look at VIEW, one of the lowest buttons.
helmet = """28100 look -50 0
28400 left {work}/side.png
28500 look 180 0
28800 left {work}/back.png
28900 look 0 -29
29500 left {work}/down.png
29500 right {work}/down-right.png
29600 look {view}
30200 left {work}/view.png
30300 quit
"""


def read_from(work):
    def read(name):
        with Image.open(work / (name + ".png")) as image:
            return np.array(image.convert("RGB"), float)
    return read


# At 1280 pixels across and 64 mm between the eyes, the sight at
# 10 m shifts by 3.4 pixels and a display at 1 m by 34 pixels.
def separation(left, right, name, x, y, w, h, near, far):
    patch = left[y:y+h, x:x+w]
    errors = [np.abs(patch - right[y:y+h, x-d:x+w-d]).mean() for d in range(min(x + 1, 100))]
    shift = np.argmin(errors)
    if not near <= shift <= far or errors[shift] > errors[0] * 0.7:
        raise SystemExit(f"Unexpected stereo separation for {name} ({shift} pixels)")


def check_helmet(work, suit, style):
    read = read_from(work)
    name = f"{suit} {style}"
    left, right = read("left"), read("right")
    separation(left, right, f"{name} sight", 600, 465, 80, 70, 2, 5)
    # The screens are 2.5 m away, and the map is above the middle when looking down.
    separation(read("down"), read("down-right"), f"{name} map", 550, 430, 170, 110, 12, 16)
    # The brow stays in view if the helmet turns along, but not otherwise.
    brow = [read(pose)[:40, 200:1000] for pose in ("left", "side", "back")]
    moved = max(np.abs(brow[0] - other).mean() for other in brow[1:])
    if style == "no helmet":
        red, _, blue = brow[0].mean(axis=(0, 1))
        if blue < red + 40:
            raise SystemExit(f"{name}: something covers the sky")
    elif (moved < 1) != (style == "on head"):
        raise SystemExit(f"{name}: wrong movement of the helmet ({moved:.1f})")
    if style == "on head":
        # The brow is about 0.4 m away at 100 %. At 30 % it would shift by 200 pixels.
        separation(left, right, f"{name} brow", 330, 0, 560, 60, 65, 99)
    # Look at the lowest button. The cursor and the button have to be visible.
    patch = read("view")[455:505, 600:690]
    blue = (patch[:, :, 2] > 100) & (patch[:, :, 0] < 60) & (patch[:, :, 1] < 60)
    red = (patch[:, :, 0] > 150) & (patch[:, :, 1] < 90) & (patch[:, :, 2] < 90)
    # The arms of the crosshair reach beyond the button.
    height = np.ptp(np.where(red)[0]) if red.any() else 0
    if blue.sum() < 200 or height < 11:
        raise SystemExit(f"{name}: VIEW button {blue.sum()} pixels, cursor {height} high")
    print(f"ok: {name}, floating screens and pointer")


def check(work, suit, helmets):
    read = read_from(work)
    left, right = read("left"), read("right")
    for patch in [
        ("sight", 600, 465, 80, 70, 2, 5),
        ("visor rim", 70, 312, 80, 330, 28, 36),
        ("compass", 480, 160, 355, 86, 30, 38),
        ("map", 570, 740, 170, 145, 31, 41),
        ("crew", 250, 760, 185, 155, 34, 49),
        ("weapon", 860, 746, 180, 168, 34, 49),
    ]:
        name, *region = patch
        separation(left, right, f"{suit} {name}", *region)

    # Compare solid parts of the shell, away from the live instrument textures.
    back = read("back-left"), read("back-right")
    # The Standard suit has raised side pads on its headrest.
    near, far = (38, 43) if suit == "standard" else (34, 39)
    separation(*back, f"{suit} headrest", 495, 305, 118, 255, near, far)
    separation(*back, f"{suit} shoulder", 68, 300, 225, 230, 39, 48)
    visor = left[365:575, 68:150]
    seat = back[0][230:710:3, 150:1130:3]
    for other, (rim, pads) in helmets.items():
        if np.abs(rim - visor).mean() < 5 or np.abs(pads - seat).mean() < 5:
            raise SystemExit(f"{suit} shares the {other} visor or seat")
    helmets[suit] = visor.copy(), seat.copy()

    # Look down at the three screens and switch them to the cameras with B.
    change = np.abs(read("instruments") - read("cameras"))
    for center in (404, 656, 906):
        if change[470:530, center-50:center+50].mean() < 30:
            raise SystemExit(f"Camera missing at x={center}")

    # The shape and colour still come from the game. Change the head
    # pose twice within a single game frame to check the position.
    def cursor(name, channel, center, radius):
        patch = read(name)[450:510, center-30:center+30]
        y, x = np.where(patch[:, :, channel] > patch[:, :, 1-channel] + 60)
        if len(x) < 10 or abs(x.mean() - 30) > radius or abs(y.mean() - 30) > radius:
            raise SystemExit(f"Head pointer missed the {name} view")

    cursor("instruments", 0, 656, 6)
    if suit != "standard":
        print(f"ok: {suit} helmet, sight, instruments, cameras and map pointer")
        return

    # After landing, the ground here is about one 6 m cell away.
    separation(read("ground-left"), read("ground-right"), "terrain",
               260, 425, 145, 25, 5, 7)
    cursor("aim", 1, 642, 6)
    cursor("immediate", 1, 642, 6)
    cursor("map", 0, 656, 6)
    # The old sight would be 30 degrees to the right of the new one.
    old = read("immediate")[450:510, 912:986]
    if np.any(old[:, :, 1] > old[:, :, 0] + 60):
        raise SystemExit("A second cursor stayed at the old position")

    # Open while looking down, then face the room's fixed screen at 1.5 m.
    separation(read("menu-left"), read("menu-right"), "port menu",
               440, 350, 390, 230, 21, 24)
    if not np.array_equal(read("menu-away"), read("closed-away")):
        raise SystemExit("Port menu followed the head around")
    # Doubling the scale halves the disparity on the same piece of ground.
    separation(read("large-left"), read("large-right"), "scaled terrain",
               260, 425, 145, 25, 2, 4)

    # Halving the cockpit doubles the disparity of the displays, but the
    # sight stays at 10 m. The head still points at the middle of the map.
    small = read("small-left"), read("small-right")
    separation(*small, "small compass", 480, 160, 355, 86, 62, 74)
    # Follow the red crosshair, as the ground around it is much farther away.
    marks = [np.where((p[440:520, 600:680, 0] > 200) & (p[440:520, 600:680, 1] < 60))[1]
             for p in small]
    if min(map(len, marks)) < 20 or not 2 <= marks[0].mean() - marks[1].mean() <= 5:
        raise SystemExit("The sight moved with the size of the cockpit")
    cursor("small-map", 0, 672, 8)

    # The row of blue lamps sits farther back than the pads.
    separation(*back, "rear lights", 545, 196, 230, 62, 31, 35)
    print("ok: terrain, sight, instruments, cameras, head pointer, port menu and rear helmet")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program")
    parser.add_argument("game")
    args = parser.parse_args()
    increase = "\n".join(f"{34800+i*180} pad 14" for i in range(10))
    shrink = "\n".join(f"{39000+i*95} pad 13" for i in range(10))

    def play(suit, offset, work, style=0, size=100):
        path = pathlib.Path(work) / "cockpit.txt"
        outfit = choose_suit.format(offset=offset) if offset else "24000 move 0 -15"
        script = mission + displays + (exercise if not offset else "30100 quit\n")
        if style:
            script = mission + helmet
            (work / "settings.conf").write_text(f"suit-style = {style}\ncockpit-size = {size}\n")
        path.write_text(script.format(work=work, outfit=outfit, increase=increase,
                                      shrink=shrink, view=view[suit]))
        subprocess.run([args.program, "--headless", "--vr", "--state-dir", work,
                        "--config-dir", work, "--script", path, args.game], check=True,
                       timeout=180)

    suits = {"standard": 0, "scout": 14, "heavy": 28}
    # Right and up to the VIEW button, in degrees
    view = {"standard": "-23 -34", "scout": "-21 -34", "heavy": "-19 -34"}
    styles = {"helmet": (1, 30), "on head": (2, 100), "no helmet": (3, 100)}
    helmets = {}
    with tempfile.TemporaryDirectory() as root, concurrent.futures.ThreadPoolExecutor(6) as pool:
        work = {suit: pathlib.Path(root) / suit for suit in suits}
        worn = {(suit, style): pathlib.Path(root) / f"{suit}-{style.replace(' ', '-')}"
                for suit in suits for style in styles}
        for path in [*work.values(), *worn.values()]:
            path.mkdir()
        runs = [pool.submit(play, suit, suits[suit], work[suit]) for suit in suits]
        runs += [pool.submit(play, suit, suits[suit], path, *styles[style])
                 for (suit, style), path in worn.items()]
        for run in runs:
            run.result()
        for suit in suits:
            check(work[suit], suit, helmets)
        for (suit, style), path in worn.items():
            check_helmet(path, suit, style)


if __name__ == "__main__":
    main()
