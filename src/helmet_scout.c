/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "helmet.h"
#include <stdlib.h>

/* The Scout's silver rim is carried on two swept supports. Blue vanes
   under the rim echo the vents either side of the painted visor. */
enum {
    ALLOY = 0xb9c8ce,
    TITANIUM = 0x788897,
    JADE = 0x52847a,
    COBALT = 0x243b91,
    LIGHT = 0x69d5ff
};

static void housing(int index, Plane p, float w, float h)
{
    plate(p, 0, 0, w + 48, h + 40, -14, 74, 20, 7, FRAME);
    plate(p, 0, 0, w + 33, h + 30, -5, 23, 15, 5, ALLOY);
    if (index == MAP || index == COMM || index == STATUS) {
        for (int i = -1; i <= 1; i += 2) {
            plate(p, i * (w / 2 + 19), 0, 26, h * .62f, 4, 56, 10, 4, JADE);
            plate(p, i * (w / 2 + 19), 0, 12, h * .43f, 7, 9, 4, 2, SEAL);
            for (int j = -1; j <= 1; j += 2)
                bolt(p, i * (w / 2 + 19), j * h * .26f, 4);
        }
        plate(p, 0, -h / 2 - 25, w * .67f, 36, -7, 45, 16, 5, RUBBER);
        for (int i = -3; i <= 3; i++)
            plate(p, 31 * i, -h / 2 - 29, 22, 7, -4, 8, 2, 1, i ? COBALT : LIGHT);
    }
}

/* Concentric races around the blue glass of the optical pods. */
static void lens(Plane p)
{
    plate(p, 0, 0, 212, 212, -12, 104, 62, 18, FRAME);
    arc(p, 75, 75, 0, 360, 28, 8, 46, 7, ALLOY);
    arc(p, 59, 59, 0, 360, 18, 12, 32, 4, RUBBER);
    arc(p, 44, 44, 0, 360, 14, 4, 30, 3, TITANIUM);
    plate(p, 0, 0, 94, 94, -4, 22, 27, 8, COBALT);
    arc(p, 33, 33, 30, 150, 6, 2, 12, 2, LIGHT);
    arc(p, 33, 33, 210, 330, 6, 2, 12, 2, OPTIC);
    plate(p, 0, 0, 47, 47, 3, 10, 14, 6, SEAL);
    plate(p, -6, 7, 14, 14, 6, 4, 5, 2, LIGHT);
}

static void visor(int side)
{
    Plane p = plane((Vec){side * 530, 14, 1115}, 0, 0);
    p.right.x = side;
    arc(p, 640, 529, -89, 84, 89, -32, 82, 16, RUBBER);
    arc(p, 625, 514, -89, 83, 24, 4, 68, 6, ALLOY);
    arc(p, 649, 538, -89, 83, 46, -3, 44, 8, TITANIUM);
    arc(p, 693, 582, -72, 81, 14, 7, 52, 4, ALLOY);
    arc(p, 709, 598, -62, -9, 95, -14, 88, 14, SEAL);
    for (int i = 0; i < 8; i++) {
        float a = -59 + i * 6;
        arc(p, 719, 608, a, a + 5, 72, -3, 40, 8, COBALT);
        arc(p, 724, 613, a, a + 1, 62, 0, 5, 2, OPTIC);
    }
    arc(p, 697, 586, 18, 71, 145, -13, 135, 23, JADE);
    for (int i = 0; i < 3; i++)
        arc(p, 716, 605, 25 + i * 5, 28 + i * 5, 88, -7, 15, 5, FRAME);
    arc(p, 659, 548, 8, 62, 8, 1, 12, 2, LIGHT);

    Plane temple = plane((Vec){side * 896, 555, 845}, side * 51, -26);
    plate(temple, 0, 92, 750, 417, -104, 165, 92, 22, SEAL);
    plate(temple, 0, 38, 613, 310, -70, 127, 89, 23, JADE);
    plate(temple, 0, 9, 375, 248, -46, 83, 98, 21, TITANIUM);
    lens(temple);
    for (int i = 0; i < 3; i++) {
        Plane gill = detail(temple, side * (155 + 40 * i), 21, -side * 25);
        plate(gill, 0, 0, 27, 115, -32, 48, 10, 5, SEAL);
        plate(gill, 0, 0, 10, 90, -28, 18, 4, 2, OPTIC);
    }
}

static void flank(int side)
{
    // Slender forward mullion and a long window back to the shoulder.
    Plane p = plane((Vec){side * 1090, 0, 589}, side * 62, 0);
    plate(p, 0, 0, 226, 1460, -91, 165, 78, 20, RUBBER);
    plate(p, 0, 0, 143, 1320, -46, 130, 62, 15, TITANIUM);
    plate(p, 0, 0, 89, 1095, -31, 45, 36, 12, FRAME);
    plate(p, 0, 0, 21, 1002, -15, 38, 8, 5, ALLOY);
    for (int i = -1; i <= 1; i += 2) {
        Plane rail = plane((Vec){side * 1055, i > 0 ? 592 : -701, 125}, side * 86, -i * 25);
        plate(rail, 0, 0, 1146, 432, -108, 189, 78, 18, SEAL);
        plate(rail, 0, 0, 1024, 322, -68, 112, 94, 20, JADE);
        plate(rail, 0, -i * 112, 910, 71, -31, 93, 30, 12, ALLOY);
        plate(rail, 0, 12, 657, 104, -49, 50, 51, 9, RUBBER);
        for (int j = -5; j <= 5; j++)
            plate(detail(rail, j * 52, 12, 29), 0, 0, 32, 84, -38, 40, 10, 5, TITANIUM);
    }
    Plane shoulder = plane((Vec){side * 814, 0, -705}, side * 132, 0);
    plate(shoulder, 0, -28, 1220, 1870, -165, 229, 98, 35, SEAL);
    plate(shoulder, 0, 0, 937, 1390, -101, 174, 193, 24, FRAME);
    for (int i = -1; i <= 1; i += 2) {
        plate(shoulder, i * 368, 0, 125, 1314, -26, 142, 56, 15, JADE);
        plate(shoulder, i * 368, 0, 38, 1080, -9, 71, 17, 7, ALLOY);
    }
    arc(shoulder, 247, 526, 0, 360, 43, -21, 134, 11, ALLOY);
    arc(shoulder, 213, 476, 0, 360, 33, -29, 108, 9, RUBBER);
    for (int i = -5; i <= 5; i++) {
        Plane fin = detail(shoulder, 0, i * 78, -side * 19);
        plate(fin, 0, 0, 388 - i * i * 8, 63, -51, 87, 22, 11, TITANIUM);
        plate(fin, 0, 0, 312 - i * i * 8, 36, -44, 38, 17, 8, COBALT);
    }
    lens(shoulder);
}

static void seat(void)
{
    Plane p = plane((Vec){0, 0, -1020}, 180, 0);
    plate(p, 0, -40, 1240, 1830, -180, 252, 172, 37, SEAL);
    plate(p, 0, 0, 916, 1460, -116, 135, 241, 41, JADE);
    arc(p, 393, 604, 0, 360, 49, 1, 155, 12, ALLOY);
    arc(p, 360, 563, 0, 360, 30, 12, 156, 10, RUBBER);
    for (int i = -1; i <= 1; i += 2) {
        Plane pad = detail(p, i * 151, 12, -i * 5);
        plate(pad, 0, 0, 242, 876, 31, 175, 106, 28, FRAME);
        for (int j = -3; j <= 3; j++)
            plate(pad, 0, 110 * j, 222 - 7 * j * j, 104, 87 + 4 * j * j, 98, 41, 22, RUBBER);
        arc(p, 407, 618, 90 * i - 25, 90 * i + 25, 13, 6, 9, 3, LIGHT);
    }
    for (int j = -4; j <= 4; j++)
        plate(p, 0, j * 44, 22, 28, -35, 91, 8, 4, j ? COBALT : OPTIC);
}

static void shell(const Instrument *m)
{
    Plane brow = instrument_plane(&m[BROW]);
    plate(brow, 0, 140, 1800, 446, -99, 211, 123, 29, SEAL);
    plate(brow, 0, 68, 1728, 278, -49, 136, 94, 18, JADE);
    plate(brow, 0, 36, 1612, 210, -28, 103, 55, 16, TITANIUM);
    plate(brow, 0, 110, 1080, 58, -16, 45, 25, 6, FRAME);
    plate(brow, 0, 110, 922, 12, -10, 14, 5, 2, LIGHT);
    Plane bridge = plane((Vec){0, -506, 1115}, 0, 0);
    plate(bridge, 0, -53, 1196, 95, -25, 68, 31, 8, JADE);
    plate(bridge, 0, -21, 1128, 24, 4, 68, 6, 4, ALLOY);
    for (int i = -1; i <= 1; i += 2) {
        plate(bridge, i * 536, -43, 102, 90, 14, 111, 22, 7, FRAME);
        bolt(bridge, i * 536, -24, 14);
    }
    Plane chin = instrument_plane(&m[MAP]);
    plate(chin, 0, -39, 1010, 414, -176, 132, 122, 23, FRAME);
    plate(chin, 0, -49, 568, 615, -79, 205, 102, 24, JADE);
    plate(chin, 0, 170, 303, 260, -36, 120, 78, 17, TITANIUM);
    plate(chin, 0, -311, 358, 162, -41, 95, 78, 15, FRAME);
    for (int i = -1; i <= 1; i += 2) {
        visor(i);
        flank(i);
        plate(brow, i * 631, -69, 332, 155, -24, 119, 41, 13, ALLOY);
        plate(brow, i * 641, 105, 132, 26, -10, 44, 10, 5, RUBBER);
        bolt(brow, i * 770, 98, -28);
        Plane brace = detail(chin, i * 262, -19, i * 7);
        plate(brace, 0, 0, 46, 564, -29, 100, 19, 9, ALLOY);
        plate(brace, 0, 0, 23, 454, -22, 21, 9, 4, COBALT);
        Plane arm = plane((Vec){i * 895, -685, 521}, i * 60, 32);
        plate(arm, 0, -123, 764, 615, -172, 224, 124, 32, RUBBER);
        plate(arm, 0, -49, 507, 434, -121, 160, 92, 24, JADE);
        for (int k = -2; k <= 2; k++) {
            Plane slot = detail(arm, k * 53, -3, -i * 30);
            plate(slot, 0, 0, 39, 189, -105, 32, 16, 5, FRAME);
            plate(slot, 0, 0, 23, 167, -98, 16, 10, 4, COBALT);
        }
        for (int j = -1; j <= 1; j += 2)
            plate(arm, 0, j * 126, 485, 51, -68, 95, 21, 9, ALLOY);
    }
    seat();
}

/* The Scout wears goggles over a breathing mask: a smooth silver oval with
   blue vanes, a bridge above the nose and a filter at each cheek. */
static void worn(void)
{
    enum { OCHRE = 0x8a5a2c, CAMO = 0x3f5c3c, LINING = 0x4d5b61 };
    static const Ring rings[] = {
        {150, 155, 84, 135, 3.2f},  {142, 150, 80, 130, 3.2f},   {132, 155, 85, 135, 3.2f},
        {128, 156, 86, 136, 3.2f},  {106, 188, 116, 166, 2.8f},  {10, 200, 134, 176, 2.3f},
        {-60, 178, 138, 170, 2.1f}, {-130, 146, 122, 150, 2.1f}, {-180, 92, 82, 100, 2.1f},
        {-200, 0, 0, 0, 2},
    };
    static const unsigned colors[] = {TITANIUM, ALLOY, TITANIUM, SEAL, CAMO,
                                      SEAL,     SEAL,  SEAL,     SEAL};
    loft(rings, colors, SDL_arraysize(colors));
    for (int side = 0; side < 2; side++) {
        // The vanes of the painting run up from the cheeks.
        float cheek = side ? 212 : 292, ear = side * 180;
        pads(rings[3], rings[4], cheek, cheek + 36, 6, 12, 25, 6, 4, COBALT);
        pads(rings[3], rings[4], side ? 118 : 26, side ? 154 : 62, 6, 11, 18, 4, 3, JADE);
        pads(rings[1], rings[2], ear - 8, ear + 8, 4, 6, 8, 3, 2, LIGHT);

        Plane filter = between(rings[4], rings[5], side ? 224 : 316);
        arc(filter, 25, 25, 0, 360, 11, 20, 26, 4, TITANIUM);
        plate(filter, 0, 0, 48, 48, 10, 14, 14, 3, SEAL);
        for (int i = -2; i <= 2; i++)
            plate(filter, 0, i * 9, 42 - 4 * i * i, 5, 15, 8, 2, 1, FRAME);

        Plane pod = between(rings[4], rings[6], ear);
        arc(pod, 34, 34, 0, 360, 13, 15, 22, 4, ALLOY);
        arc(pod, 20, 20, 0, 360, 14, 8, 14, 3, SEAL);
        arc(pod, 12, 12, 0, 360, 5, 11, 9, 2, LIGHT);
        plate(pod, 0, 0, 20, 20, 9, 8, 6, 3, COBALT);
    }
    Plane bridge = between(rings[2], rings[4], 90);
    plate(bridge, 0, 0, 74, 34, 8, 16, 12, 4, ALLOY);
    plate(bridge, 0, 2, 46, 7, 11, 6, 3, 1, LIGHT);
    Plane rest = plane((Vec){0, -8, -190}, 180, 0);
    arc(rest, 48, 58, 0, 360, 14, 18, 26, 5, TITANIUM);
    for (int i = -1; i <= 1; i += 2)
        for (int j = -2; j <= 2; j++)
            plate(rest, i * 21, j * 20, 36 - 3 * abs(j), 17, 18, 16, 6, 5, LINING);
    // Two broad ochre bands cross the lining, like the paint outside.
    for (int i = 0; i < 360; i += 18) {
        bool side = i % 180 < 30 || i % 180 > 150, cheek = i > 200 && i < 340;
        unsigned rgb = i == 54 || i == 126 ? OCHRE : LINING;
        if (!side && !cheek)
            pads(rings[4], rings[5], i, i, 18, 48, 58, 8, 16, rgb);
        if (!side)
            pads(rings[5], rings[6], i, i, 18, 48, 62, 9, 16, rgb);
        pads(rings[6], rings[7], i, i, 18, 40, 64, 9, 14, rgb);
        pads(rings[7], rings[8], i, i, 18, 26, 52, 8, 10, rgb);
    }
}

const Helmet scout_helmet = {
    .mounts =
        {
            [BROW] = {{0, 556, 1020}, 0, -26, 1510, 112, 17, 0, 303, 18},
            [ZOOM] = {{-620, 473, 1058}, 0, -26, 264, 63, 17, 18, 67, 28},
            [TARGET] = {{620, 473, 1058}, 0, -26, 264, 63, 253, 18, 303, 28},
            [WEAPON] = {{0, -445, 1060}, 0, 26, 166, 87, 145, 108, 175, 123},
            [MAP] = {{0, -680, 970}, 0, 27, 417, 372, 111, 127, 209, 200},
            [COMM] = {{-550, -654, 830}, -36, 29, 480, 410, 0, 121, 111, 200},
            [STATUS] = {{550, -654, 830}, 36, 29, 480, 410, 209, 121, 320, 200},
        },
    .trim = TITANIUM,
    .shell = shell,
    .housing = housing,
    .worn = worn,
    .glow = 0x63c8ff,
    .pieces =
        {
            // Compass and gauges with the buttons below, then squad, map and weapons
            {26, 1, 293, 13},
            {65, 13, 250, 20},
            {20, 13, 68, 28},
            {251, 13, 297, 28},
            {145, 108, 175, 123},
            {9, 122, 33, 131},
            {38, 127, 97, 135},
            {29, 135, 111, 189},
            {16, 158, 29, 171},
            {16, 179, 29, 191},
            {43, 189, 94, 197},
            {116, 127, 204, 183},
            {111, 187, 209, 200},
            {221, 127, 283, 135},
            {287, 122, 313, 131},
            {209, 135, 293, 189},
            {223, 189, 275, 197},
        },
};
