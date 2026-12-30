/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "helmet.h"
#include <stdlib.h>

static void housing(int index, Plane p, float w, float h)
{
    if (index == MAP || index == COMM || index == STATUS) {
        plate(p, 0, -28, w + 94, h + 148, -26, 160, 52, 16, RUBBER);
        plate(p, 0, -16, w + 80, h + 100, -16, 60, 40, 12, ARMOUR);
        plate(p, 0, 0, w + 58, h + 58, -10, 24, 28, 8, FRAME);
        for (int i = -1; i <= 1; i += 2) {
            for (int j = -1; j <= 1; j += 2)
                bolt(p, i * (w / 2 + 12), j * (h / 2 + 11), -10);
            plate(p, i * (w / 2 - 48), -h / 2 - 47, 82, 10, -10, 9, 3, 2, BRASS);
        }
    }
    plate(p, 0, 0, w + 24, h + 24, -6, 26, 12, 4, STEEL);
}

/* The split headrest sits proud of the rear armour on two guide rails. */
static void headrest(void)
{
    Plane back = plane((Vec){0, 0, -1000}, 180, 0);
    plate(back, 0, -65, 1030, 1910, -202, 180, 82, 30, SEAL);
    plate(back, 0, -34, 862, 1504, -123, 164, 121, 37, ARMOUR);
    plate(back, 0, -24, 736, 1320, -81, 115, 116, 35, FRAME);
    plate(back, 0, -14, 618, 1112, -60, 106, 109, 20, SEAL);
    for (int i = -1; i <= 1; i += 2) {
        float x = i * 338;
        plate(back, x, -23, 80, 1070, -61, 122, 34, 13, RUBBER);
        plate(back, x, -23, 41, 1010, -43, 62, 18, 8, STEEL);
        plate(back, x, -23, 15, 992, -40, 16, 5, 3, FRAME);
        for (int j = -1; j <= 1; j += 2) {
            plate(back, x, j * 323, 134, 196, -9, 124, 28, 18, PAINT);
            plate(back, x, j * 323, 94, 58, 2, 28, 12, 6, SEAL);
            plate(back, x, j * 323, 71, 31, 8, 24, 9, 6, BRASS);
            bolt(back, x, j * 323 + 58, -9);
            bolt(back, x, j * 323 - 58, -9);
        }
    }

    // Recessed centre and raised side pads.
    plate(back, 0, 60, 598, 732, 22, 136, 114, 44, RUBBER);
    plate(back, 0, 60, 512, 650, 61, 96, 95, 34, SEAL);
    for (int j = -3; j <= 3; j++)
        plate(back, 0, 60 + 78 * j, 388 - 9 * j * j, 74, 82 + 3 * j * j, 77, 29, 19, RUBBER);
    for (int i = -1; i <= 1; i += 2) {
        Plane wing = plane((Vec){-i * 212, 60, -905}, 180 + i * 23, 0);
        plate(wing, 0, 0, 163, 650, 25, 144, 64, 24, SEAL);
        plate(wing, 0, 0, 143, 608, 62, 109, 57, 34, RUBBER);
    }

    Plane top = plane((Vec){0, 443, -1000}, 180, 0);
    plate(top, 0, 57, 512, 184, -41, 109, 57, 20, ARMOUR);
    plate(top, 0, 52, 382, 50, -30, 48, 16, 7, SEAL);
    for (int i = -4; i <= 4; i++)
        plate(top, i * 37, 52, 27, 16, -24, 10, 5, 3, abs(i) < 3 ? OPTIC : FRAME);
    nameplate(top);

    Plane neck = plane((Vec){0, -545, -930}, 180, 19);
    plate(neck, 0, -34, 713, 544, -103, 270, 114, 46, RUBBER);
    plate(neck, 0, 0, 592, 425, -48, 170, 95, 34, ARMOUR);
    plate(neck, 0, 0, 463, 294, -33, 99, 69, 19, SEAL);
    for (int j = -3; j <= 3; j++)
        plate(neck, 0, j * 36, 407 - 10 * j * j, 23, -10, 42, 9, 6, FRAME);
}

/* Shoulder returns. The low side windows between the temple and these
   uprights keep the pilot's peripheral view clear. */
static void shoulder(int side)
{
    Plane p = plane((Vec){side * 663, 0, -790}, side * 140, 0);
    plate(p, 0, -59, 1050, 1920, -157, 212, 84, 36, SEAL);
    plate(p, 0, -33, 664, 1480, -86, 177, 115, 36, RUBBER);
    plate(p, 0, -16, 585, 1300, -50, 124, 96, 27, ARMOUR);
    plate(p, 0, 78, 485, 968, -23, 112, 78, 19, FRAME);
    plate(p, 0, 120, 387, 754, -6, 99, 76, 20, SEAL);

    // Heat exchanger with a protective rib down its centre.
    for (int i = -6; i <= 6; i++)
        plate(p, 0, 120 + 50 * i, 335 - 2 * i * i, 36, 19, 51, 14, 9, RUBBER);
    plate(p, 0, 120, 47, 783, 43, 82, 18, 10, FRAME);
    for (int j = -1; j <= 1; j += 2) {
        plate(p, 0, 120 + 342 * j, 217, 101, 57, 95, 32, 13, PAINT);
        for (int i = -1; i <= 1; i += 2)
            bolt(p, 75 * i, 120 + 342 * j, 57);
    }
    plate(p, 0, -422, 406, 220, 0, 173, 64, 24, FRAME);
    plate(p, 0, -422, 312, 131, 12, 98, 38, 13, SEAL);
    for (int i = -2; i <= 2; i++)
        plate(p, i * 48, -422, 34, 85, 26, 34, 11, 6, i < 1 ? BRASS : RUBBER);

    hose(p, side * 251);

    Plane jamb = plane((Vec){side * 1006, 0, -328}, side * 108, 0);
    plate(jamb, 0, -67, 598, 1870, -139, 247, 91, 23, SEAL);
    plate(jamb, 0, -22, 445, 1400, -66, 138, 79, 24, FRAME);
    plate(jamb, 0, 23, 356, 1260, -14, 122, 120, 34, ARMOUR);
    plate(jamb, 0, 28, 235, 987, 8, 72, 98, 28, SEAL);
    for (int j = -7; j <= 7; j++)
        plate(jamb, 0, 28 + j * 58, 186 - j * j, 45, 37, 63, 18, 11, RUBBER);
    plate(jamb, -side * 144, 23, 56, 1068, 14, 85, 22, 12, PAINT);
    for (int j = -1; j <= 1; j += 2) {
        Plane rim = plane((Vec){side * 1030, j > 0 ? 555 : -596, 106}, side * 85, -j * 18);
        plate(rim, 0, 0, 821, 547, -101, 195, 106, 27, SEAL);
        plate(rim, 0, 0, 698, 449, -54, 152, 72, 24, ARMOUR);
        plate(rim, 0, 0, 482, 265, -22, 88, 61, 24, FRAME);
        plate(rim, 0, 0, 351, 118, 0, 78, 31, 11, SEAL);
        for (int k = -1; k <= 1; k++)
            plate(rim, k * 91, 0, 74, 24, 8, 16, 8, 5, k ? STEEL : OPTIC);
    }
}

/* The Standard visor has a dark slotted gasket between two steel lips.
   The radial ribs run down into the hinges at the corners of the consoles. */
static void visor(int side)
{
    Plane p = plane((Vec){side * 551, 12, 1040}, 0, 0);
    p.right.x = side;
    arc(p, 457, 451, -92, 75, 204, -38, 73, 22, SEAL);
    arc(p, 451, 445, -91, 64, 33, -9, 58, 8, STEEL);
    arc(p, 475, 469, -91, 64, 146, -15, 42, 16, RUBBER);
    for (int i = -7; i <= 6; i++) {
        arc(p, 490, 484, 9 * i, 9 * i + 8, 118, 2, 34, 9, FRAME);
        arc(p, 513, 507, 9 * i + 1, 9 * i + 7, 80, 5, 12, 4, SEAL);
    }
    arc(p, 613, 607, -88, 65, 43, 13, 74, 10, ARMOUR);
    for (int j = -1; j <= 1; j += 2) {
        Plane latch = detail(p, 482, j * 323, j * 34);
        plate(latch, 0, 0, 204, 89, 25, 68, 23, 9, RUBBER);
        plate(latch, 0, 0, 151, 60, 39, 38, 17, 7, PAINT);
        plate(latch, 0, 0, 72, 22, 43, 15, 6, 4, BRASS);
        bolt(latch, -55, 0, 39);
        bolt(latch, 55, 0, 39);
    }
}

static void shell(const Instrument *instruments)
{
    headrest();
    for (int i = -1; i <= 1; i += 2) {
        visor(i);
        shoulder(i);
    }
    Plane brow = instrument_plane(&instruments[BROW]);
    plate(brow, 0, 117, 1850, 454, -57, 190, 92, 28, RUBBER);
    plate(brow, 0, 46, 1610, 302, -39, 140, 82, 22, ARMOUR);
    plate(brow, 0, 0, 1500, 198, -22, 64, 46, 12, FRAME);
    plate(brow, 0, 147, 788, 87, -23, 48, 31, 9, SEAL);
    for (int i = -10; i <= 10; i++)
        plate(brow, 34 * i, 147, 20, 73, -10, 21, 7, 5, FRAME);

    nameplate(brow);
    for (int i = -1; i <= 1; i += 2) {
        plate(brow, i * 524, 142, 201, 60, -23, 30, 17, 5, FRAME);
        plate(brow, i * 524, 142, 165, 24, -15, 15, 8, 4, SEAL);
        for (int k = 0; k < 4; k++)
            plate(brow, i * (477 + k * 31), 142, 21, 9, -12, 7, 2, 1, k < 3 ? BRASS : RUBBER);
        bolt(brow, i * 669, 141, -38);
    }
    Plane chin = instrument_plane(&instruments[MAP]);
    plate(chin, 0, -30, 1060, 419, -159, 186, 91, 24, SEAL);
    plate(chin, 0, -59, 844, 571, -140, 260, 90, 36, RUBBER);
    plate(chin, 0, -68, 787, 596, -101, 124, 83, 23, FRAME);
    plate(chin, 0, 184, 378, 298, -73, 186, 95, 24, ARMOUR);
    plate(chin, 0, 243, 263, 178, -37, 128, 48, 12, FRAME);
    plate(chin, 0, 248, 211, 140, 1, 69, 32, 12, RUBBER);
    for (int i = -1; i <= 1; i += 2) {
        for (int j = -1; j <= 1; j += 2)
            bolt(chin, 109 * i, 244 + j * 39, -37);
        plate(chin, i * 292, -40, 77, 487, -59, 86, 33, 13, SEAL);
        for (int j = -6; j <= 6; j++)
            plate(chin, i * 292, -40 + j * 32, 59, 21, -45, 35, 8, 5, FRAME);
    }
    plate(chin, 0, -341, 554, 200, -51, 196, 64, 18, ARMOUR);
    plate(chin, 0, -336, 384, 146, -36, 40, 44, 12, SEAL);
    for (int j = -2; j <= 2; j++)
        plate(chin, 0, -336 + 26 * j, 331 - 12 * abs(j), 15, -23, 24, 6, 5, FRAME);

    for (int i = -1; i <= 1; i += 2) {
        plate(brow, i * 592, -62, 358, 203, -28, 96, 55, 18, ARMOUR);
        plate(brow, i * 754, 58, 98, 237, -5, 76, 28, 12, PAINT);
        bolt(brow, i * 756, 141, -5);
        bolt(brow, i * 756, -26, -5);
        for (int j = 0; j < 4; j++)
            plate(brow, i * 756, 22 + j * 20, 48, 10, -3, 8, 4, 2, SEAL);

        // Ribbed temple seals and the return around the ear.
        Plane side = plane((Vec){i * 1000, 0, 546}, i * 67, 0);
        plate(side, 0, 45, 470, 1400, -168, 260, 112, 39, SEAL);
        plate(side, 0, 711, 556, 413, -153, 270, 74, 30, RUBBER);
        plate(side, 0, 20, 355, 1280, -92, 180, 118, 36, RUBBER);
        plate(side, 0, 0, 302, 1174, -58, 134, 96, 22, FRAME);
        plate(side, 0, 0, 245, 965, -38, 92, 97, 18, SEAL);
        for (int j = -7; j <= 7; j++)
            plate(side, 0, j * 59, 222 - abs(j) * 4, 44, -14, 48, 15, 12, FRAME);
        plate(side, i * 120, 0, 62, 1104, 6, 98, 28, 13, ARMOUR);

        Plane arch = plane((Vec){i * 867, 529, 839}, i * 46, -24);
        plate(arch, 0, 124, 672, 536, -123, 215, 95, 21, SEAL);
        plate(arch, 0, 34, 528, 424, -61, 226, 98, 24, RUBBER);
        plate(arch, 0, 0, 438, 355, -24, 160, 91, 22, ARMOUR);
        plate(arch, 0, 0, 322, 235, -14, 60, 62, 14, FRAME);
        plate(arch, 0, 0, 235, 136, -5, 42, 38, 10, SEAL);
        for (int j = -1; j <= 1; j++)
            plate(arch, 0, 32 * j, 168, 18, 0, 12, 7, 4, j ? FRAME : OPTIC);
        plate(arch, 0, -27, 17, 59, 1, 11, 6, 3, OPTIC);
        bolt(arch, i * 119, 70, -14);
        bolt(arch, -i * 119, -70, -14);

        Plane hinge = plane((Vec){i * 887, -517, 509}, i * 65, 26);
        plate(hinge, 0, -98, 696, 769, -120, 222, 117, 39, SEAL);
        plate(hinge, 0, -18, 508, 680, -77, 212, 114, 27, RUBBER);
        plate(hinge, 0, 0, 417, 583, -51, 130, 86, 20, ARMOUR);
        plate(hinge, 0, 56, 315, 361, -34, 100, 66, 18, FRAME);
        plate(hinge, 0, 56, 243, 276, -24, 38, 49, 12, SEAL);
        for (int j = -3; j <= 3; j++)
            plate(hinge, 0, 56 + 34 * j, 186, 19, -7, 26, 8, 6, FRAME);
        plate(hinge, 0, -176, 214, 44, -38, 36, 13, 8, BRASS);
        for (int j = -1; j <= 1; j += 2)
            bolt(hinge, j * 117, 187, -34);
    }
}

/* The helmet of the suit-up movies: a slotted rim under a broad brow with the
   blue sensor, quilted lining, and an optic over each ear. */
static void worn(void)
{
    enum { LINING = 0x6e3f36 }; // Like the cap of the pilot
    static const Ring rings[] = {
        {150, 150, 84, 132, 3.8f},  {137, 143, 79, 125, 3.8f},   {128, 145, 81, 127, 3.8f},
        {108, 180, 112, 160, 3.2f}, {80, 198, 120, 170, 2.8f},   {10, 198, 134, 176, 2.4f},
        {-60, 182, 140, 172, 2.2f}, {-130, 152, 126, 156, 2.2f}, {-185, 96, 84, 104, 2.2f},
        {-206, 0, 0, 0, 2},
    };
    static const unsigned colors[] = {STEEL, STEEL, SEAL, ARMOUR, SEAL, SEAL, SEAL, SEAL, SEAL};
    loft(rings, colors, SDL_arraysize(colors));
    // Radial slots on both sides of the rim, as painted
    for (int side = 0; side < 2; side++)
        pads(rings[2], rings[3], side * 180 - 54, side * 180 + 54, 9, 24, 36, 6, 4, FRAME);
    pads(rings[2], rings[3], 246, 258, 6, 11, 32, 5, 4, RUBBER);
    pads(rings[2], rings[3], 282, 294, 6, 11, 32, 5, 4, RUBBER);
    // The crossbar of the sensor lights the brow, and its stem the chin.
    Plane brow = between(rings[2], rings[3], 90), chin = between(rings[2], rings[3], 270);
    plate(brow, 0, 0, 190, 20, 5, 14, 6, 3, PAINT);
    plate(brow, 0, 0, 158, 7, 8, 6, 3, 1, OPTIC);
    plate(chin, 0, 4, 58, 34, 6, 18, 8, 3, PAINT);
    plate(chin, 0, 4, 8, 26, 9, 6, 3, 1, OPTIC);
    for (int i = 0; i < 4; i++) {
        Plane latch = between(rings[2], rings[4], (int[]){36, 144, 218, 322}[i]);
        plate(latch, 0, 0, 40, 52, 11, 16, 8, 4, PAINT);
        plate(latch, 0, 0, 22, 9, 14, 6, 3, 2, BRASS);
    }
    // Quilted lining, open around the ears
    for (int i = 0; i < 360; i += 15) {
        bool ear = i % 180 < 30 || i % 180 > 150;
        if (!ear)
            pads(rings[4], rings[5], i, i, 15, 42, 52, 9, 12, LINING);
        if (!ear)
            pads(rings[5], rings[6], i + 7.5f, i + 7.5f, 15, 42, 62, 10, 13, FRAME);
        pads(rings[6], rings[7], i, i, 15, 36, 66, 10, 12, LINING);
        pads(rings[7], rings[8], i + 7.5f, i + 7.5f, 15, 25, 58, 9, 9, FRAME);
    }
    Plane rest = plane((Vec){0, -8, -194}, 180, 0);
    plate(rest, 0, 0, 150, 142, 14, 22, 34, 8, ARMOUR);
    plate(rest, 0, 0, 122, 116, 22, 14, 28, 5, SEAL);
    for (int i = -2; i <= 2; i++)
        plate(rest, 0, i * 22, 104 - 5 * i * i, 18, 32, 14, 7, 5, LINING);
    for (int i = 0; i < 2; i++) {
        Plane ear = between(rings[4], rings[6], i * 180);
        arc(ear, 40, 40, 0, 360, 22, 16, 22, 5, PAINT);
        arc(ear, 25, 25, 0, 360, 15, 10, 14, 3, SEAL);
        arc(ear, 13, 13, 0, 360, 12, 12, 12, 3, STEEL);
        plate(ear, 0, 0, 25, 25, 10, 8, 7, 3, OPTIC);
    }
}

const Helmet standard_helmet = {
    .mounts =
        {
            [BROW] = {{0, 509, 1000}, 0, -22, 1430, 126, 17, 0, 303, 21},
            [ZOOM] = {{-583, 424, 1040}, 0, -22, 250, 60, 17, 21, 67, 31},
            [TARGET] = {{583, 424, 1040}, 0, -22, 250, 60, 253, 21, 303, 31},
            [WEAPON] = {{0, -397, 1026}, 0, 22, 172, 92, 145, 112, 175, 127},
            [MAP] = {{0, -633, 943}, 0, 24, 418, 374, 111, 127, 209, 200},
            [COMM] = {{-518, -594, 808}, -32, 24, 473, 404, 0, 121, 111, 200},
            [STATUS] = {{518, -594, 808}, 32, 24, 473, 404, 209, 121, 320, 200},
        },
    .trim = ARMOUR,
    .shell = shell,
    .housing = housing,
    .worn = worn,
    .glow = 0x4fe0a8,
    .pieces =
        {
            // Compass and gauges with the buttons below, then squad, map and weapons
            {26, 1, 293, 13},
            {65, 13, 250, 21},
            {17, 14, 66, 31},
            {254, 14, 303, 31},
            {145, 112, 175, 127},
            {9, 123, 33, 132},
            {34, 127, 97, 135},
            {27, 135, 111, 189},
            {15, 156, 27, 170},
            {15, 178, 27, 191},
            {35, 189, 84, 197},
            {116, 129, 204, 185},
            {111, 186, 209, 200},
            {222, 127, 284, 135},
            {286, 123, 312, 132},
            {209, 135, 293, 189},
            {227, 189, 278, 197},
        },
};
