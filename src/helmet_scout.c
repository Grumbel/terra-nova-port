/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "helmet.h"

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
};
