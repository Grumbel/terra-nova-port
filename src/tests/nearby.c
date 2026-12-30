/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Sweep wide views over a made-up map. Each cell needs all of its corners,
   and no cell in view may be missing. */
#include "../bytes.h"
#include "../guest.h"
#include "../nearby.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

enum {
    CAMERA = HEAP,
    LENS = HEAP + 0x100,
    MAP = HEAP + 0x1000,
    GROUND = HEAP + 0x10000,
    SLOTS = HEAP + 0x200000,
    POINTS = SLOTS + 0x4000,
    AFTER_POINTS = POINTS + NEARBY_POINTS * 0x27,
    CELLS = HEAP + 0x300000,
    AFTER_CELLS = CELLS + NEARBY_CELLS * 32,
    ROW = 513 * 3,
    RADIUS = 12,
};

static Guest g;

static void set(uint32_t at, uint32_t value)
{
    put32(g.mem + IMAGE_DELTA + at, value);
}

static void check(float column, float row, int heading, int pitch, float tangent)
{
    const float turn = 2 * SDL_PI_F / 65536;
    float sh = SDL_sinf(heading * turn), ch = SDL_cosf(heading * turn);
    float sp = SDL_sinf(pitch * turn), cp = SDL_cosf(pitch * turn);
    put16(g.mem + CAMERA + 0xc, heading);
    put16(g.mem + CAMERA + 0x16, pitch);
    set(0x209b68, column * 65536);
    set(0x209b6c, row * 65536);
    // For row, height and column: to the right, up and ahead
    const float m[9] = {ch / tangent, 0, -sh / tangent, sh * sp / tangent, cp / tangent,
                        ch * sp / tangent, sh * cp, -sp, ch * cp};
    for (int i = 0; i < 9; i++)
        set(0x209b92 + 4 * i, (int32_t)(m[i] * 65536));
    memset(g.mem + SLOTS, 0xa5, 0x4000);
    memset(g.mem + AFTER_POINTS, 0x5a, 64);
    memset(g.mem + AFTER_CELLS, 0x5a, 64);

    nearby_collect(&g, CAMERA, LENS, tangent);
    int count = get16(g.mem + IMAGE_DELTA + 0x212de4);
    assert(count > 0 && count <= NEARBY_CELLS);
    for (int i = 0; i < 64; i++)
        assert(g.mem[AFTER_POINTS + i] == 0x5a && g.mem[AFTER_CELLS + i] == 0x5a);

    static bool listed[512][512];
    memset(listed, 0, sizeof listed);
    for (int i = 0; i < count; i++) {
        const uint8_t *cell = g.mem + CELLS + 32 * i;
        int x = get16(cell + 0x10), y = get16(cell + 0x12);
        assert(x < 512 && y < 512 && !listed[y][x]);
        listed[y][x] = true;
        for (int k = 0; k < 4; k++) {
            unsigned slot = get16(cell + 0x14 + 2 * k);
            assert(slot < 4096 && get32(g.mem + SLOTS + 4 * slot) < NEARBY_POINTS);
        }
    }
    // Rays through the view, on the ground at any height
    for (int a = -4; a <= 4; a++)
        for (int b = -4; b <= 4; b++) {
            float right = a / 4.0f * tangent, up = b / 4.0f * tangent;
            float x = -sh * right + ch * (cp + sp * up), y = ch * right + sh * (cp + sp * up);
            float length = SDL_sqrtf(x * x + y * y);
            for (float d = 0; length > 0.01f && d < RADIUS - 2; d += 0.25f) {
                int cx = SDL_floorf(column + x / length * d);
                int cy = SDL_floorf(row + y / length * d);
                assert(cx < 0 || cy < 0 || cx >= 512 || cy >= 512 || listed[cy][cx]);
            }
        }
}

int main(void)
{
    g.mem = calloc(1, RAM_SIZE);
    assert(g.mem);
    set(0x146fb4, MAP);
    set(0x212de0, CELLS);
    set(0x223c34, SLOTS);
    set(0x223c38, POINTS);
    for (int i = 0; i < 513; i++)
        put32(g.mem + MAP + 0x84e + 4 * i, GROUND + i * ROW);
    for (int i = 0; i < 513 * ROW; i++)
        g.mem[GROUND + i] = i * 7;
    put16(g.mem + LENS + 0x58, 2);
    put16(g.mem + LENS + 0x5f, 2);
    put16(g.mem + LENS + 0x5f + 12, RADIUS);

    static const float places[][2] = {
        {246.4f, 241.9f}, {63.99f, 128}, {0.5f, 0.5f}, {511.5f, 300.2f}, {511.9f, 511.9f}};
    static const float tangents[] = {0.5f, 1, 1.5f, 2};
    for (unsigned p = 0; p < SDL_arraysize(places); p++)
        for (unsigned t = 0; t < SDL_arraysize(tangents); t++)
            for (int heading = 0; heading < 65536; heading += 1499)
                for (int pitch = -0x2000; pitch <= 0x2000; pitch += 0x800)
                    check(places[p][0], places[p][1], heading, pitch, tangents[t]);

    // More than the game has room for: the nearest cells stay.
    put16(g.mem + LENS + 0x5f + 12, 31);
    check(246.4f, 241.9f, 0, 0x2000, 2);
    assert(get16(g.mem + IMAGE_DELTA + 0x212de4) > 400);
    free(g.mem);
    puts("ok: cells near the camera");
}
