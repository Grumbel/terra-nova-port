/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nearby.h"
#include "bytes.h"
#include "guest.h"

/* Data of the game, as linked. docs/renderer.md describes the lists. */
enum {
    MAP = 0x146fb4,
    MAP_ROWS = 0x84e, // Pointers to the rows of the fine grid, in the map
    MAP_SIZE = 512,   // Cells
    CELLS = 0x212de0,
    CELL_COUNT = 0x212de4,
    SLOTS = 0x223c34,
    POINTS = 0x223c38,
    EYE = 0x209b68,    // Column and row
    MATRIX = 0x209b92, // Three rows for row, height and column
    OFFSET = 0x209bb6,
    HALF_VIEW = 0x209bd4,
    COLOR_MODE = 0x209c20,
    MATERIALS = 0x208d54, // Points to the material of each tile
    COLORS = 0x14a8c4,    // Points to the color of each material
};

enum {
    CELL_SIZE = 32,
    POINT_SIZE = 0x27,
    SLOT_COUNT = 64 * 64,
    HEADING = 0xc, // In a camera
    PITCH = 0x16,
    LEVELS = 0x58, // In a lens: how many levels of detail, and where each ends
    LEVEL_END = 0x5f,
    LEVEL_SIZE = 12,
    MAX_LEVELS = 7,
    MAX_RADIUS = 31, // So that no two corners share a slot
};

static uint8_t *data(Guest *g, uint32_t at)
{
    return g->mem + IMAGE_DELTA + at;
}

static int32_t scale(int32_t a, int32_t b)
{
    return (int64_t)a * b >> 16;
}

static uint32_t fix_middle(uint32_t whole)
{
    return whole << 16 | 0x8000;
}

/* As 79f58 */
static void color_point(Guest *g, uint8_t *point, uint16_t tile)
{
    const uint8_t *material = guest_at(g, get32(data(g, MATERIALS)) + (tile & 0x3ff), 1);
    const uint8_t *color =
        material ? guest_at(g, get32(data(g, COLORS)) + 4 * *material, 4) : NULL;
    uint32_t c = color ? get32(color) : 0;
    put32(point + 0x8, fix_middle(c >> 2 & 0xff));
    put32(point + 0xc, fix_middle(c >> 13 & 0xff));
    put32(point + 0x10, fix_middle(c >> 24));
    point[0x25] = 0x10;
}

/* As 7d218: the sides of the view that the point is beyond, or its pixel */
static void project_point(Guest *g, uint8_t *point, const int32_t v[3])
{
    uint8_t beyond = v[2] < 0 ? 0x80 : 0;
    beyond |= v[0] > v[2] ? 2 : v[0] <= -v[2] ? 1 : 0;
    beyond |= v[1] >= v[2] ? 4 : v[1] <= -v[2] ? 8 : 0;
    point[0x24] = beyond;
    if (beyond)
        return;
    for (int i = 0; i < 2; i++) {
        int32_t from_edge = ((int64_t)v[i] << 16) / v[2] + 0x10000;
        put32(point + 4 * i, get32(data(g, HALF_VIEW + 4 * i)) * (uint32_t)from_edge);
    }
    point[0x25] |= 8;
}

/* As 7a004 does for each point */
static bool make_point(Guest *g, uint8_t *point, int column, int row)
{
    const uint8_t *map = guest_at(g, get32(data(g, MAP)) + MAP_ROWS + 4 * row, 4);
    const uint8_t *ground = map ? guest_at(g, get32(map) + 3 * column, 3) : NULL;
    if (!ground)
        return false;
    uint16_t tile = get16(ground), shape = get16(ground + 1);
    int32_t height = (int16_t)shape >> 4, v[3];
    int32_t dx = ((uint32_t)column << 16) - get32(data(g, EYE));
    int32_t dy = ((uint32_t)row << 16) - get32(data(g, EYE + 4));
    for (int i = 0; i < 3; i++) {
        const uint8_t *m = data(g, MATRIX + 12 * i);
        v[i] = scale(dy, get32(m)) + scale(dx, get32(m + 8)) + height * (int32_t)get32(m + 4) +
               (int32_t)get32(data(g, OFFSET + 4 * i));
        put32(point + 0x18 + 4 * i, v[i]);
    }
    put32(point + 0x14, fix_middle(15 - (tile >> 6 & 0xe)));
    point[0x26] = shape >> 2 & 3;
    if (*data(g, COLOR_MODE) == 3)
        color_point(g, point, tile);
    else
        point[0x25] = 5;
    project_point(g, point, v);
    return true;
}

typedef struct {
    int16_t column, row; // From the cell of the camera
    int square;
} Cell;

static int by_distance(const void *a, const void *b)
{
    const Cell *p = a, *q = b;
    if (p->square != q->square)
        return p->square - q->square;
    return p->row != q->row ? p->row - q->row : p->column - q->column;
}

/* The game goes outwards in rings, by the distance rounded to whole cells. */
static bool within(const Cell *c, int ring)
{
    return 4 * c->square < (2 * ring + 1) * (2 * ring + 1);
}

/* Whether any height above or below the cell can be in view. The corners of a
   view that looks up or down reach further to the sides than its middle. */
static bool in_view(const Cell *c, float heading, float half)
{
    float distance = SDL_sqrtf(c->square);
    if (distance < 3)
        return true;
    float angle = SDL_fabsf(SDL_atan2f(c->row, c->column) - heading);
    angle = SDL_min(angle, 2 * SDL_PI_F - angle);
    // Objects reach into the cells around their own.
    return angle <= half || (angle - half < SDL_PI_F / 2 &&
                             distance * SDL_sinf(angle - half) < 2);
}

void nearby_collect(Guest *g, uint32_t camera, uint32_t lens, float tangent)
{
    const uint8_t *from = guest_at(g, camera, PITCH + 2);
    const uint8_t *levels = guest_at(g, lens, LEVEL_END + MAX_LEVELS * LEVEL_SIZE);
    uint8_t *cells = guest_at(g, get32(data(g, CELLS)), NEARBY_CELLS * CELL_SIZE);
    uint8_t *points = guest_at(g, get32(data(g, POINTS)), NEARBY_POINTS * POINT_SIZE);
    uint8_t *slots = guest_at(g, get32(data(g, SLOTS)), SLOT_COUNT * 4);
    int level_count = levels ? get16(levels + LEVELS) : 0;
    if (!from || !cells || !points || !slots || level_count < 1 || level_count > MAX_LEVELS)
        return;
    int radius = get16(levels + LEVEL_END + (level_count - 1) * LEVEL_SIZE);
    radius = SDL_min(radius, MAX_RADIUS);

    const float turn = 2 * SDL_PI_F / 65536;
    float heading = (int16_t)get16(from + HEADING) * turn;
    float pitch = SDL_fabsf((int16_t)get16(from + PITCH) * turn);
    // With the point straight above or below in view, it reaches all around.
    float ahead = SDL_cosf(pitch) - tangent * SDL_sinf(pitch);
    float half = ahead > 0 ? SDL_atan2f(tangent, ahead) : SDL_PI_F;
    int column = (int32_t)get32(data(g, EYE)) >> 16, row = (int32_t)get32(data(g, EYE + 4)) >> 16;

    static Cell found[(2 * MAX_RADIUS + 1) * (2 * MAX_RADIUS + 1)];
    int count = 0;
    for (int y = -radius; y <= radius; y++)
        for (int x = -radius; x <= radius; x++) {
            Cell c = {x, y, x * x + y * y};
            if (within(&c, radius - 1) && column + x >= 0 && column + x < MAP_SIZE &&
                row + y >= 0 && row + y < MAP_SIZE && in_view(&c, heading, half))
                found[count++] = c;
        }
    SDL_qsort(found, count, sizeof *found, by_distance);

    // The nearest ones, if there isn't room for all
    int used = 0, point_count = 0, level = 0;
    memset(slots, 0xff, SLOT_COUNT * 4);
    for (int i = 0; i < count && used < NEARBY_CELLS && point_count + 4 <= NEARBY_POINTS; i++) {
        static const uint8_t corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        int x = column + found[i].column, y = row + found[i].row;
        uint8_t *cell = cells + used * CELL_SIZE;
        bool complete = true;
        for (int k = 0; k < 4 && complete; k++) {
            int px = x + corners[k][0], py = y + corners[k][1];
            unsigned slot = (py & 63) << 6 | (px & 63);
            if (get32(slots + 4 * slot) == UINT32_MAX) {
                complete = make_point(g, points + point_count * POINT_SIZE, px, py);
                if (complete)
                    put32(slots + 4 * slot, point_count++);
            }
            put16(cell + 0x14 + 2 * k, slot);
        }
        if (!complete)
            continue;
        while (level < level_count - 1 &&
               !within(&found[i], get16(levels + LEVEL_END + level * LEVEL_SIZE)))
            level++;
        put32(cell, 0);
        put16(cell + 0x10, x);
        put16(cell + 0x12, y);
        put16(cell + 0x1c, 0);
        cell[0x1e] = 0;
        cell[0x1f] = level;
        used++;
    }
    put16(data(g, CELL_COUNT), used);
}
