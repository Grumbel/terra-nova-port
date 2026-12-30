/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "helmet.h"
#include <stdlib.h>

/* Thick green castings and a narrow brass seal around the Heavy visor. */
enum {
    FOREST = 0x1e402f,
    ENAMEL = 0x386047,
    EDGE = 0x617857,
    BRONZE = 0xaf8438,
    YELLOW = 0xe9ae37,
    LAMP = 0xff7635
};

static void stud(Plane p, float x, float y, float z)
{
    plate(p, x, y, 52, 52, z + 4, 17, 15, 5, SEAL);
    plate(p, x, y, 36, 36, z + 13, 17, 11, 5, STEEL);
    plate(p, x, y, 17, 17, z + 15, 5, 5, 2, RUBBER);
}

static void caution(Plane p, float x, float y, float z)
{
    plate(p, x, y, 186, 47, z, 17, 10, 4, SEAL);
    for (int j = -2; j <= 2; j++)
        plate(detail(p, x + 31 * j, y, -30), 0, 0, 16, 36, z + 2, 5, 2, 1, YELLOW);
}

static void housing(int index, Plane p, float w, float h)
{
    if (index == MAP || index == COMM || index == STATUS) {
        plate(p, 0, -28, w + 134, h + 171, -45, 202, 71, 23, FOREST);
        plate(p, 0, -18, w + 104, h + 124, -22, 130, 52, 17, ENAMEL);
        plate(p, 0, 0, w + 76, h + 75, -16, 57, 34, 11, RUBBER);
        for (int i = -1; i <= 1; i += 2) {
            for (int j = -1; j <= 1; j += 2)
                bolt(p, i * (w / 2 + 22), j * (h / 2 + 21), -16);
            plate(p, i * (w / 2 + 31), 0, 43, 220, 4, 79, 16, 7, EDGE);
            for (int j = -2; j <= 2; j++)
                plate(p, i * (w / 2 + 31), j * 34, 30, 21, 12, 21, 6, 4, FOREST);
        }
        plate(p, 0, -h / 2 - 57, 282, 64, -8, 84, 22, 8, FOREST);
        if (index == MAP)
            caution(p, 0, -h / 2 - 57, -4);
        else
            for (int j = -3; j <= 3; j++)
                plate(p, 32 * j, -h / 2 - 57, 21, 38, -5, 12, 7, 4, SEAL);
    } else {
        plate(p, 0, 0, w + 83, h + 72, -28, 137, 34, 13, FOREST);
        plate(p, 0, 0, w + 52, h + 50, -12, 65, 24, 7, ENAMEL);
    }
    plate(p, 0, 0, w + 28, h + 28, -5, 42, 13, 4, BRONZE);
}

enum { CORNER_X = 763, CORNER_Y = 161 };

/* Rolled corners meet straight runs of the gasket and reinforcing ribs.
   The stepped sill leaves room for the instrument boxes. */
static void return_rail(Plane p, float radius, float width, float front, float depth, float bevel,
                        unsigned rgb)
{
    const float x = CORNER_X, y = CORNER_Y;
    plate(p, x + radius + width / 2, 0, width, 2 * y + 8, front, depth, bevel, bevel, rgb);
    for (int i = -1; i <= 1; i += 2) {
        Plane corner = detail(p, x, i * y, 0);
        arc(corner, radius, radius, i < 0 ? -90 : 0, i < 0 ? 0 : 90, width, front, depth, bevel,
            rgb);
        if (p.right.x > 0) // Both sides share the straight run.
            plate(p, 0, i * (y + radius + width / 2), 2 * x + 8, width, front, depth, bevel, bevel,
                  rgb);
    }
}

static void visor(int side)
{
    Plane p = plane((Vec){0, 0, 1060}, 0, 0);
    p.right.x = side;
    return_rail(p, 324, 302, -77, 117, 25, SEAL);
    return_rail(p, 247, 43, -30, 56, 9, FOREST);
    return_rail(p, 254, 10, -26, 13, 2, BRONZE);
    return_rail(p, 285, 230, -9, 97, 27, ENAMEL);
    return_rail(p, 303, 24, -2, 48, 6, FOREST);
    for (int i = 0; i < 3; i++)
        arc(detail(p, CORNER_X, -CORNER_Y, 0), 340 + 62 * i, 340 + 62 * i, -73, -9, 49, 18 + 9 * i,
            73, 11, i == 1 ? EDGE : FOREST);
    for (int j = -1; j <= 1; j += 2) {
        plate(p, 1045, j * 161, 85, 68, 3, 83, 13, 6, FOREST);
        bolt(p, 1045, j * 161, 3);
    }
    plate(p, 1146, 0, 206, 347, 29, 86, 39, 13, FOREST);
    for (int i = -2; i <= 2; i++)
        plate(p, 1146, i * 51, 176, 38, 42, 40, 13, 8, RUBBER);
    Plane cheek = detail(p, 1024, 367, 39);
    plate(cheek, 0, 0, 286, 432, 35, 182, 63, 23, FOREST);
    plate(cheek, 0, 0, 224, 371, 55, 96, 46, 17, ENAMEL);
    for (int j = -1; j <= 1; j += 2)
        stud(cheek, 0, j * 126, 55);
    arc(cheek, 53, 53, 0, 360, 32, 76, 62, 8, RUBBER);
    arc(cheek, 43, 43, 0, 360, 13, 80, 35, 4, BRONZE);
    stud(cheek, 0, 0, 58);
}

/* A recessed impeller behind an armoured grille. */
static void blower(Plane p)
{
    plate(p, 0, 0, 570, 570, -45, 160, 164, 27, FOREST);
    plate(p, 0, 0, 511, 511, -21, 70, 151, 14, SEAL);
    arc(p, 214, 214, 0, 360, 47, 28, 97, 12, EDGE);
    arc(p, 195, 195, 0, 360, 19, 18, 75, 4, RUBBER);
    for (int i = 0; i < 16; i++) {
        Plane arm = detail(p, 0, 0, i * 22.5f);
        Plane blade = detail(arm, 131, 0, -26);
        plate(blade, 0, 0, 139, 37, 1, 45, 13, 7, FRAME);
        if (i % 4 == 0)
            plate(arm, 138, 0, 205, 24, 38, 27, 8, 5, FOREST);
    }
    arc(p, 66, 66, 0, 360, 21, 46, 41, 5, BRONZE);
    plate(p, 0, 0, 135, 135, 36, 67, 39, 12, FOREST);
    stud(p, 0, 0, 36);
}

static void flank(int side)
{
    Plane post = plane((Vec){side * 1060, 0, 620}, side * 62, 0);
    plate(post, 0, -20, 630, 1630, -138, 282, 117, 41, SEAL);
    plate(post, 0, 0, 538, 1440, -55, 205, 106, 34, FOREST);
    for (int j = -1; j <= 1; j += 2) {
        plate(post, j * 179, 0, 112, 1216, -8, 148, 41, 16, ENAMEL);
        for (int k = -1; k <= 1; k += 2)
            stud(post, j * 179, k * 480, -8);
        Plane rim = plane((Vec){side * 1050, j > 0 ? 530 : -590, 102}, side * 85, -j * 20);
        plate(rim, 0, 0, 882, 632, -122, 240, 114, 39, SEAL);
        plate(rim, 0, 0, 784, 520, -71, 208, 94, 24, FOREST);
        for (int k = -1; k <= 1; k += 2) {
            plate(rim, 0, 169 * k, 654, 97, -39, 96, 42, 17, ENAMEL);
            stud(rim, 234 * k, 169 * k, -39);
        }
        caution(rim, 0, 0, -55);
    }
    hose(post, 0);
    Plane jamb = plane((Vec){side * 1030, -40, -295}, side * 107, 0);
    plate(jamb, 0, 0, 490, 1700, -105, 296, 83, 27, SEAL);
    plate(jamb, 0, 0, 298, 1285, -63, 165, 74, 19, FOREST);
    plate(jamb, 0, 0, 148, 1050, -32, 121, 61, 14, ENAMEL);
    for (int j = -3; j <= 3; j++)
        plate(jamb, 0, j * 91, 107, 67, -16, 41, 22, 8, RUBBER);
    Plane rear = plane((Vec){side * 750, 0, -766}, side * 134, 0);
    plate(rear, 0, 0, 1229, 1996, -148, 290, 175, 37, SEAL);
    plate(rear, 0, 0, 1064, 1510, -94, 198, 102, 29, ENAMEL);
    blower(detail(rear, 0, 137, 0));
    for (int j = -1; j <= 1; j += 2)
        hose(rear, j * 377);
    for (int j = 0; j < 5; j++)
        plate(rear, 0, -237 - 69 * j, 521 - 22 * j, 55, -29, 112, 18, 11, FOREST);
}

static void seat(void)
{
    Plane back = plane((Vec){0, 0, -1020}, 180, 0);
    plate(back, 0, -40, 1240, 1821, -177, 253, 115, 36, SEAL);
    plate(back, 0, 0, 1045, 1440, -104, 170, 132, 43, FOREST);
    plate(back, 0, 0, 895, 1270, -33, 158, 114, 29, ENAMEL);
    plate(back, 0, 0, 665, 1000, 7, 112, 107, 30, RUBBER);
    for (int j = -2; j <= 2; j++) {
        plate(back, 0, j * 167, 601 - 21 * j * j, 154, 77 + 8 * j * j, 113, 48, 31, SEAL);
        plate(back, 0, j * 167, 490 - 20 * j * j, 101, 91 + 8 * j * j, 43, 38, 17, RUBBER);
    }
    for (int i = -1; i <= 1; i += 2) {
        Plane rail = plane((Vec){-i * 375, 0, -940}, 180 + i * 26, 0);
        plate(rail, 0, 0, 175, 1130, 35, 222, 61, 26, FOREST);
        plate(rail, 0, 0, 139, 831, 86, 109, 60, 29, RUBBER);
        for (int j = -1; j <= 1; j += 2) {
            stud(rail, 0, j * 478, 35);
            stud(back, i * 271, j * 544, -33);
        }
        caution(back, 0, i * 551, -18);
    }
}

static void shell(const Instrument *m)
{
    Plane brow = instrument_plane(&m[BROW]);
    plate(brow, 0, 151, 2048, 516, -98, 283, 92, 33, SEAL);
    plate(brow, 0, 87, 1810, 376, -58, 181, 84, 27, FOREST);
    plate(brow, 0, 161, 1500, 125, -17, 96, 37, 13, ENAMEL);
    plate(brow, 0, 158, 548, 83, -5, 53, 17, 6, RUBBER);
    for (int j = -5; j <= 5; j++) {
        plate(brow, j * 44, 158, 34, 57, 4, 26, 7, 4, FRAME);
        plate(brow, j * 44, 158, 20, 14, 8, 10, 3, 2, j % 5 ? SEAL : LAMP);
    }
    Plane chin = instrument_plane(&m[MAP]);
    plate(chin, 0, 0, 1278, 460, -160, 185, 87, 30, FOREST);
    plate(chin, 0, -69, 857, 684, -131, 289, 101, 41, FOREST);
    plate(chin, 0, 189, 459, 266, -77, 185, 90, 29, ENAMEL);
    for (int i = -1; i <= 1; i += 2) {
        Plane corner = plane((Vec){i * 885, 607, 839}, i * 49, -32);
        plate(corner, 0, 41, 812, 620, -130, 264, 95, 29, SEAL);
        plate(corner, 0, 0, 673, 426, -90, 177, 80, 31, FOREST);
        for (int k = -2; k <= 2; k++)
            plate(corner, 0, 69 * k, 408 - 21 * k * k, 58, -65, 77, 23, 10, ENAMEL);
        visor(i);
        flank(i);
        plate(brow, i * 606, -60, 431, 207, -41, 144, 64, 17, FOREST);
        plate(brow, i * 788, 63, 146, 362, 4, 123, 32, 14, ENAMEL);
        for (int j = -1; j <= 1; j += 2)
            stud(brow, i * 788, 63 + j * 117, 4);
        caution(brow, i * 503, 161, -10);
        Plane shoulder = plane((Vec){i * 873, -532, 524}, i * 63, 27);
        plate(shoulder, 0, -61, 870, 713, -152, 306, 151, 33, SEAL);
        plate(shoulder, 0, 0, 722, 567, -95, 205, 113, 29, FOREST);
        for (int j = -2; j <= 2; j++)
            plate(shoulder, 0, j * 89, 522 - 25 * j * j, 76, -61, 129, 25, 16, ENAMEL);
        plate(chin, i * 299, -39, 69, 472, -50, 123, 25, 11, BRONZE);
    }
    seat();
}

/* The tall cowl of the Heavy suit: a deep, squared opening behind thick
   plate, a wide ringed collar and one camera at the temple. */
static void worn(void)
{
    enum { LINING = 0x4c5148 };
    static const Ring rings[] = {
        {182, 188, 100, 156, 4},    {168, 179, 94, 149, 4},      {158, 181, 96, 151, 4},
        {128, 218, 126, 186, 4},    {96, 232, 136, 192, 3.4f},   {10, 214, 152, 192, 2.8f},
        {-70, 200, 164, 194, 2.5f}, {-150, 164, 150, 172, 2.4f}, {-210, 104, 100, 112, 2.3f},
        {-234, 0, 0, 0, 2},
    };
    static const unsigned colors[] = {ENAMEL, BRONZE, FOREST, ENAMEL, SEAL, SEAL, SEAL, SEAL, SEAL};
    loft(rings, colors, SDL_arraysize(colors));
    // Few, heavy braces hold the plate around the opening.
    static const float braces[] = {0, 24, 60, 90, 120, 156, 180, 204, 238, 302, 336};
    for (unsigned i = 0; i < SDL_arraysize(braces); i++) {
        Plane p = between(rings[2], rings[3], braces[i]);
        plate(p, 0, 0, 46, 48, 10, 22, 9, 5, ENAMEL);
        plate(p, 0, 0, 28, 30, 13, 8, 6, 3, FOREST);
        plate(p, 0, 0, 12, 12, 16, 6, 4, 2, EDGE);
    }
    Plane chin = between(rings[3], rings[4], 270);
    plate(chin, 0, 0, 150, 24, 8, 18, 8, 4, EDGE);
    for (int i = -3; i <= 3; i++)
        plate(chin, i * 18, 0, 11, 12, 11, 8, 3, 2, abs(i) == 3 ? LAMP : YELLOW);

    Plane camera = between(rings[4], rings[5], 152);
    arc(camera, 27, 27, 0, 360, 16, 24, 32, 5, EDGE);
    arc(camera, 17, 17, 0, 360, 10, 16, 18, 3, SEAL);
    plate(camera, 0, 0, 34, 34, 12, 10, 10, 5, OPTIC);

    for (int i = 0; i < 360; i += 20) {
        if (i < 180 && i != 140 && i != 160)
            pads(rings[4], rings[5], i, i, 20, 62, 62, 12, 14, LINING);
        if (i <= 180)
            pads(rings[5], rings[6], i, i, 20, 64, 70, 14, 16, FRAME);
        if (i <= 180)
            pads(rings[6], rings[7], i, i, 20, 56, 74, 14, 16, LINING);
        pads(rings[7], rings[8], i, i, 20, 36, 60, 12, 12, FRAME);
    }
    Plane rest = plane((Vec){0, -6, -222}, 180, 0);
    plate(rest, 0, 0, 176, 168, 14, 24, 30, 9, ENAMEL);
    plate(rest, 0, 0, 144, 136, 20, 14, 24, 5, SEAL);
    for (int i = -1; i <= 1; i += 2)
        for (int j = -1; j <= 1; j += 2)
            plate(rest, i * 33, j * 31, 60, 56, 36, 22, 14, 9, LINING);
    // Rings of the collar, below the ears
    for (int i = 4; i < 7; i++)
        for (int j = 0; j < 3; j++) {
            const Ring *a = &rings[i], *b = a + 1;
            float t = (j + 0.5f) / 3;
            Ring at = {a->z + (b->z - a->z) * t, a->width + (b->width - a->width) * t,
                       a->up + (b->up - a->up) * t, a->down + (b->down - a->down) * t, a->corner};
            Ring front = at, rear = at;
            front.z += 9;
            rear.z -= 9;
            pads(front, rear, 194, 346, 8, 42, 17, 9, 5, j % 2 ? FRAME : RUBBER);
        }
}

const Helmet heavy_helmet = {
    .mounts =
        {
            [BROW] = {{0, 483, 982}, 0, -21, 1370, 123, 17, 0, 303, 21},
            [ZOOM] = {{-560, 400, 1018}, 0, -21, 240, 58, 17, 21, 67, 31},
            [TARGET] = {{560, 400, 1018}, 0, -21, 240, 58, 253, 21, 303, 31},
            [WEAPON] = {{0, -384, 1020}, 0, 21, 172, 92, 145, 112, 175, 127},
            [MAP] = {{0, -629, 945}, 0, 23, 410, 366, 111, 127, 209, 200},
            [COMM] = {{-550, -564, 798}, -35, 24, 466, 399, 0, 121, 111, 200},
            [STATUS] = {{550, -564, 798}, 35, 24, 466, 399, 209, 121, 320, 200},
        },
    .trim = ENAMEL,
    .shell = shell,
    .housing = housing,
    .worn = worn,
    .glow = 0xe9ae37,
    .pieces =
        {
            // Compass and gauges with the buttons below, then squad, map and weapons
            {26, 1, 293, 13},
            {65, 13, 250, 21},
            {17, 14, 66, 31},
            {254, 14, 303, 31},
            {145, 112, 175, 127},
            {62, 124, 87, 133},
            {25, 128, 55, 136},
            {16, 137, 101, 190},
            {4, 155, 17, 170},
            {4, 176, 17, 189},
            {28, 190, 103, 199},
            {116, 131, 204, 187},
            {111, 187, 209, 200},
            {219, 122, 260, 130},
            {266, 123, 291, 133},
            {215, 131, 300, 189},
            {216, 189, 275, 200},
        },
};
