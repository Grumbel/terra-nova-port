/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bytes.h"
#include "guest.h"
#include "nearby.h"

/* Functions of the game, as linked. docs/renderer.md describes them. */
enum {
    DRAW_VIEW = 0x6a700, // Once per mission frame, including the original view
    DRAW_CAMERA = 0x6adb4, // With a camera in eax and a lens in edx
    CAMERA_START = 0x6adbd,
    CAMERA_DRAWN = 0x6ae6b,
    DRAW_SCENE = 0x6a2d8,
    CELLS_COLLECTED = 0x6a305,
    REFLECT_WATER = 0x74658,
    SCENE_DRAWN = 0x6a804,
    FRAME_SHOWN = 0xaaaa0,
    IMAGE_PLACE = 0x67ef1,
    IMAGE_TABLE = 0x68022,
    TEXTURED = 0xc4f89, // All of its entries meet here.
    POLYGON = 0xc55f5,
    LINE = 0xc57f4,
    POINT = 0xc574d,
    BEAM = 0x692b0,
    LIGHTNING = 0x68fc4,
    PARTICLE = 0x719dc,
    PARTICLE_DISC = 0x72af8,
    PARTICLE_DISC_2 = 0x72b44,
    PARTICLE_DOT = 0x72478,
    LIGHT_PARTICLE = 0x71ba4,
    SPARK = 0x71b74,
    FAR_PARTICLE = 0x71833, // A cloud of them at one distance
    TURNED_PARTICLE = 0x718ff,
    STREAK = 0x71bf4,
    STREAK_LINE = 0x71c80,
    FIGURE = 0xc34f0, // A person in armor
    FIGURE_DRAWN = 0xc3aa8,
    LIMB = 0xc3266, // Three places that draw one, by the light
    LIMB_LIT = 0xc32d3,
    LIMB_LIT_TWICE = 0xc3311,
    WEATHER = 0x7ba5c,
    FLAKE_SHORT = 0x7bb47, // Three places that draw a pixel
    FLAKE_UPPER = 0x7bb6a,
    FLAKE_LOWER = 0x7bb82,
    FLAKE_IMAGE = 0x7bbad,
};

/* Its data */
enum {
    CURSOR_IMAGE = 0x2320a8,
    CURSOR_SAVE = 0x2320f4,
    CANVAS = 0x2361a0,
    MAP = 0x146fb4,
    VIEW_POSITION = 0x14d2b2,
    VIEW_MATRIX = 0x14d28e,
    VIEW_HALF = 0x14d2e2,
    VIEW_CENTER = 0x14d2ea,
    LIGHT = 0x207228,
    HAZE = 0x1baee0,
    CLOUD_HAZE = 0x1b95e0,
    TILE_LIST = 0x208c40,
    TILE_MATERIALS = 0x208d58,
    WATER_MATERIALS = 0x208d84,
    FAR_TILES = 0x208d50, // Points to the list of small ones, 16 x 16
    INFRARED = 0x202328,  // Tables that replace light
    INFRARED_CLOUDS = 0x202428,
    INFRARED_PARTICLES = 0x202628,
    BRIGHT_CLOUDS = 0x202828,
    CLOUDS = 0x212d88,
    WIND = 0x212dbc,
    WATER_TINTS = 0x20f940, // Pointers to 16 palette maps
    WATER_OFFSETS = 0x20ed40,
    WATER_START = 0x212d84,
    WATER_END = 0x212d80,
    DAYTIME = 0x22d44b,
    LINE_COLOR = 0x14f424,
    ZOOM_X = 0x209bcc,
    BLEND_TABLES = 0x20e230, // One for each color, or 0
    PIXEL_ASPECT = 0x14a8cc, // Points to it
    PICKED = 0x209c79,       // Object under the cursor
    CLOUD_DEPTH = 0x20c95c,  // Of a cloud of particles
    ZOOM_Y = 0x209bd0,
};

/* Parts of a camera and a lens */
enum {
    HEADING = 0xc,
    PITCH = 0x16,
    ROLL = 0x20,
    LENS_CANVAS = 0x1c,
    PICK = 0xa9, // Flag, column, row, a color, address of the pixel, result
    PICK_RESULT = PICK + 0xc,
    PICK_RESULT_SIZE = 5,
    STEEPEST = 0x3c71, // For the edge of a view
};

/* The library makes the field of view narrower by this. Pixels are 1.2 times
   as high as wide. */
static const float lens_factor = 0x11999 / 65536.0f, pixel_aspect = 1.2f;

typedef struct {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp;
} Registers;

static uint8_t *data(Guest *g, uint32_t at)
{
    return g->mem + IMAGE_DELTA + at;
}

static int32_t fix_raw(const uint8_t *p)
{
    return (int32_t)get32(p);
}

static float fix(const uint8_t *p)
{
    return fix_raw(p) / 65536.0f;
}

static Registers registers(const Cpu *cpu)
{
    const uint32_t *r = cpu->r;
    return (Registers){.eax = r[EAX], .ebx = r[EBX], .ecx = r[ECX], .edx = r[EDX],
                       .esi = r[ESI], .edi = r[EDI], .ebp = r[EBP], .esp = r[ESP]};
}

/* Copy if different */
static bool update(uint8_t *copy, const uint8_t *now, size_t size)
{
    if (!now || !memcmp(copy, now, size))
        return false;
    memcpy(copy, now, size);
    return true;
}

static void average(const uint8_t *pixels, int count, const uint8_t *palette, int sum[3])
{
    for (int i = 0; i < count * 3; i++)
        sum[i % 3] += palette[pixels[i / 3] * 3 + i % 3];
    for (int i = 0; i < 3; i++)
        sum[i] /= count;
}

/* The game draws only the nearest cells with large tiles. Lakes have another
   color in the small ones, which would be missing without them. */
static bool update_tile(Guest *g, int number)
{
    uint32_t at = get32(data(g, TILE_LIST + 4 * number));
    const uint8_t *tile = at ? guest_at(g, at, TILE_SIZE * TILE_SIZE) : NULL;
    if (!tile)
        return false;
    const uint8_t *list = guest_at(g, get32(data(g, FAR_TILES)), 4 * TILES);
    const uint8_t *small = list ? guest_at(g, get32(list + 4 * number), 256) : NULL;
    uint8_t large[TILE_SIZE * TILE_SIZE];
    if (small) {
        const uint8_t *palette = g->capture.work->picture.palette;
        int near[3] = {0}, far[3] = {0}, difference = 0;
        average(tile, TILE_SIZE * TILE_SIZE, palette, near);
        average(small, 256, palette, far);
        for (int i = 0; i < 3; i++)
            difference = SDL_max(difference, SDL_abs(near[i] - far[i]));
        if (difference >= 8) { // Of 63
            for (int i = 0; i < TILE_SIZE * TILE_SIZE; i++)
                large[i] = small[i / TILE_SIZE / 4 * 16 + i % TILE_SIZE / 4];
            tile = large;
        }
    }
    return update(g->capture.assets->tiles[number], tile, sizeof large);
}

static void update_assets(Guest *g)
{
    SceneAssets *a = g->capture.assets;
    const uint8_t *map = guest_at(g, get32(data(g, MAP)), 0x4a);
    if (!map)
        return;
    SDL_LockMutex(g->capture.lock);
    bool ground = update(a->fine, guest_at(g, get32(map + 0x46), sizeof a->fine), sizeof a->fine);
    ground |= update(a->coarse, guest_at(g, get32(map + 0x42), sizeof a->coarse), sizeof a->coarse);
    a->ground_serial += ground;
    bool tiles = false;
    for (int i = 0; i < TILES; i++)
        tiles |= update_tile(g, i);
    a->tiles_serial += tiles;
    uint32_t clouds = get32(data(g, CLOUDS));
    if (clouds)
        a->clouds_serial +=
            update(a->clouds, guest_at(g, clouds, sizeof a->clouds), sizeof a->clouds);
    SDL_UnlockMutex(g->capture.lock);
}

static Scene *current(Capture *c)
{
    return &c->work->scenes[c->slot];
}

/* Extra cameras keep their place as long as their buffer does. */
static int find_slot(const Capture *c, uint32_t view, int width)
{
    if (width >= MAIN_WIDTH)
        return 0;
    int slot = 1;
    for (int i = 1; i < SCENES; i++) {
        if (c->found[i].view == view)
            return i;
        if (!c->found[i].view && c->found[slot].view)
            slot = i;
    }
    return slot;
}

static void read_matrix(Guest *g, float matrix[3][3])
{
    for (int i = 0; i < 9; i++)
        matrix[i / 3][i % 3] = fix(data(g, VIEW_MATRIX + 4 * i));
}

static void begin(Guest *g)
{
    Capture *c = &g->capture;
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    c->recording = c->figure = false;
    memset(c->images, 0, sizeof c->images);
    if (g->video.width != 320 || !canvas || SDL_GetAtomicInt(&c->original))
        return;
    c->slot = find_slot(c, get32(canvas), get16(canvas + 8));
    Scene *s = current(c);
    s->valid = false;
    s->view = get32(canvas);
    s->width = get16(canvas + 8);
    s->height = get16(canvas + 10);
    s->row = get16(canvas + 12);
    for (int i = 0; i < 3; i++)
        s->position[i] = fix(data(g, VIEW_POSITION + 4 * i));
    read_matrix(g, s->matrix);
    memcpy(s->camera, s->matrix, sizeof s->camera);
    s->wide = c->head.state == HEAD_CAMERA;
    s->reflections = false;
    c->spray_count = 0;
    s->table_count = OTHER_TABLES;
    s->vertex_count = s->draw_count = 0;
    c->recording = true;
}

/* The offsets are addresses relative to the mirrored pixel. The game adds
   nearby terrain and objects later, so take the source rows from end(). */
static void capture_water(Guest *g, Scene *s)
{
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    if (!canvas || get32(canvas + 0x20))
        return;
    for (int i = 0; i < 16; i++) {
        const uint8_t *table = guest_at(g, get32(data(g, WATER_TINTS + 4 * i)), 256);
        if (!table)
            return;
        memcpy(s->tables[WATER_TABLE + i], table, 256);
    }
    for (int i = 0; i < WATER_COLORS; i++) {
        int offset = fix_raw(data(g, WATER_OFFSETS + 4 * (WATER_FIRST + i)));
        int dy = offset > 1 ? 1 : offset < -1 ? -1 : 0;
        s->ripple[i][0] = offset - dy * (int)s->row;
        s->ripple[i][1] = dy;
    }
    s->waterline = get32(data(g, WATER_START));
    s->water_end = get32(data(g, WATER_END));
    s->reflections = true;
}

static int find_table(Guest *g, uint32_t at)
{
    Scene *s = current(&g->capture);
    const uint8_t *table = guest_at(g, at, 256);
    if (!table)
        return -1;
    if (at >= IMAGE_DELTA + LIGHT && at < IMAGE_DELTA + LIGHT + 4096 && !((at - LIGHT) & 255))
        return LIGHT_TABLE + (at - IMAGE_DELTA - LIGHT) / 256;
    for (int i = OTHER_TABLES; i < s->table_count; i++)
        if (!memcmp(s->tables[i], table, 256))
            return i;
    if (s->table_count == SCENE_TABLES)
        return -1;
    memcpy(s->tables[s->table_count], table, 256);
    return s->table_count++;
}

/* The table that the canvas applies to everything drawn */
static int canvas_table(Guest *g)
{
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    return canvas && get32(canvas + 0x20) == 1 ? find_table(g, get32(canvas + 0x24)) : -1;
}

/* The same for particles, which have a table of their own */
static int particle_table(Guest *g)
{
    return canvas_table(g) < 0 ? -1 : find_table(g, IMAGE_DELTA + INFRARED_PARTICLES);
}

/* Run lengths as in docs/assets.md */
static void unpack(uint8_t *out, size_t size, const uint8_t *in, const uint8_t *end)
{
    size_t at = 0;
    while (in < end && at < size) {
        unsigned code = *in++, count;
        bool repeat = false, copy = false;
        if (!code) {
            if (in == end)
                return;
            count = *in++;
            repeat = true;
        } else if (code < 0x80) {
            count = code;
            copy = true;
        } else if (code > 0x80)
            count = code & 0x7f;
        else {
            if (end - in < 2)
                return;
            count = get16(in);
            in += 2;
            if (!count)
                return;
            repeat = count >= 0xc000;
            copy = count >= 0x8000 && !repeat;
            count &= count >= 0x8000 ? 0x3fff : 0x7fff;
        }
        count = SDL_min(count, size - at);
        if (repeat) {
            if (in == end)
                return;
            memset(out + at, *in++, count);
        } else if (copy) {
            count = SDL_min(count, (size_t)(end - in));
            memcpy(out + at, in, count);
            in += count;
        }
        at += count;
    }
}

static int find_texture(Guest *g, const uint8_t *image)
{
    Capture *c = &g->capture;
    SceneAssets *a = c->assets;
    uint32_t at = get32(image);
    unsigned type = image[4], w = get16(image + 8), h = get16(image + 10), row = get16(image + 12);
    if (!w || !h || w > 1024 || h > 1024 || row < w)
        return -1;
    KnownImage *known = NULL;
    for (unsigned i = 0, slot = (at >> 2) * 2654435761u >> 22; i < 16; i++) {
        known = &c->images[(slot + i) % SDL_arraysize(c->images)];
        if (!known->width)
            break;
        if (known->pixels == at && known->width == w && known->height == h)
            return known->texture;
    }
    uint8_t *pixels = SDL_calloc(w, h);
    if (!pixels)
        return -1;
    if (type == 4) {
        const uint8_t *in = guest_at(g, at, 1);
        if (in && at < RAM_SIZE)
            unpack(pixels, w * h, in, g->mem + RAM_SIZE);
    } else {
        const uint8_t *in = guest_at(g, at, row * h);
        for (unsigned y = 0; in && y < h; y++)
            memcpy(pixels + y * w, in + y * row, w);
    }
    uint64_t hash = 14695981039346656037u ^ w ^ (uint64_t)h << 16 ^ (uint64_t)(image[6] & 1) << 32;
    for (unsigned i = 0; i < w * h; i++)
        hash = (hash ^ pixels[i]) * 1099511628211u;
    int texture = 0;
    while (texture < a->texture_count && a->textures[texture].hash != hash)
        texture++;
    if (texture == SCENE_TEXTURES)
        texture = -1;
    else if (texture == a->texture_count) {
        SDL_LockMutex(c->lock);
        a->textures[texture] = (SceneTexture){hash, w, h, image[6] & 1, pixels};
        a->texture_count++;
        SDL_UnlockMutex(c->lock);
        pixels = NULL;
    }
    SDL_free(pixels);
    *known = (KnownImage){at, w, h, texture};
    return texture;
}

static SceneVertex *add_draw(Scene *s, SceneDraw draw)
{
    if (s->draw_count == SCENE_DRAWS || s->vertex_count + draw.count > SCENE_VERTICES)
        return NULL;
    draw.first = s->vertex_count;
    draw.anchor = -1;
    s->vertex_count += draw.count;
    s->draws[s->draw_count++] = draw;
    return s->vertices + draw.first;
}

static SceneVertex read_point(const uint8_t *p, float width, float height)
{
    return (SceneVertex){fix(p), fix(p + 4), fix(p + 8), (int16_t)get16(p + 0x16) / 256.0f * width,
                         (int16_t)get16(p + 0x18) / 256.0f * height};
}

/* The game sorts the parts of a person, whose limbs are flat images. At one
   distance the order of drawing decides here, too. */
static void flatten(Capture *c, SceneVertex *v, int count)
{
    Scene *s = current(c);
    if (!c->figure || count < 1)
        return;
    if (c->figure_z <= 0) {
        c->figure_z = v[0].z;
        c->figure_anchor = v - s->vertices;
    }
    if (c->figure_z > 0)
        s->draws[s->draw_count - 1].anchor = c->figure_anchor;
    for (int i = 0; i < count && c->figure_z > 0; i++) {
        if (v[i].z <= 0)
            continue;
        v[i].x *= c->figure_z / v[i].z;
        v[i].y *= c->figure_z / v[i].z;
        v[i].z = c->figure_z;
    }
}

/* An image between two joints. The corners are on the stack in pixels of the
   game, and after them pointers to the joints. */
static void add_limb(Guest *g, const Registers *r)
{
    Capture *c = &g->capture;
    const uint8_t *image = guest_at(g, r->eax, 28), *corners = guest_at(g, r->esp, 0xfc);
    if (!image || !corners)
        return;
    const uint8_t *joints[] = {guest_at(g, get32(corners + 0xf4), 12),
                               guest_at(g, get32(corners + 0xf8), 12)};
    int texture = find_texture(g, image);
    if (!joints[0] || !joints[1] || texture < 0)
        return;
    SceneVertex *v =
        add_draw(current(c), (SceneDraw){.count = 4, .texture = texture, .table = canvas_table(g)});
    float half_x = fix(data(g, VIEW_HALF)), half_y = fix(data(g, VIEW_HALF + 4));
    float center_x = fix(data(g, VIEW_CENTER)), center_y = fix(data(g, VIEW_CENTER + 4));
    for (int i = 0; v && i < 4; i++) {
        const uint8_t *p = corners + 24 * i;
        float z = fix(joints[i / 2] + 8);
        v[i] = (SceneVertex){(fix(p) - center_x) / half_x * z, (center_y - fix(p + 4)) / half_y * z,
                             z, fix(p + 8), fix(p + 12)};
    }
    if (v)
        flatten(c, v, 4);
}

static void add_polygon(Guest *g, uint32_t list, unsigned count, SceneDraw draw, float w, float h)
{
    const uint8_t *in = guest_at(g, list, 4 * count);
    if (!in || count < 1 || count > 64)
        return;
    draw.count = count;
    SceneVertex *out = add_draw(current(&g->capture), draw);
    for (unsigned i = 0; out && i < count; i++) {
        const uint8_t *p = guest_at(g, get32(in + 4 * i), 0x1c);
        out[i] = p ? read_point(p, w, h) : (SceneVertex){0};
    }
    if (out)
        flatten(&g->capture, out, count);
}

/* Pixels of the game from the middle of the view to its edge */
static float half_size(Guest *g, int axis)
{
    const Scene *s = current(&g->capture);
    return (axis ? s->height : s->width) / 2.0f;
}

/* The same with the lens of the game. For a headset the pixels are larger, but
   lines and dots shall not be. */
static float fine_size(Guest *g, int axis)
{
    if (!current(&g->capture)->wide)
        return half_size(g, axis);
    float size = half_size(g, 0) * lens_factor * g->capture.head.tangent;
    return axis ? size / pixel_aspect : size;
}

/* From pixels of the view to those above */
static float finer(Guest *g)
{
    return fine_size(g, 0) / half_size(g, 0);
}

/* A strip between two points that faces the camera. The widths are in pixels
   of the game. */
static void add_strip(Guest *g, SceneVertex a, SceneVertex b, float wa, float wb, int color,
                      int table)
{
    const float near = 0.05f, hx = fine_size(g, 0), hy = fine_size(g, 1);
    if (a.z < near && b.z < near)
        return;
    SceneVertex *behind = a.z < near ? &a : b.z < near ? &b : NULL;
    if (behind) {
        SceneVertex from = *behind, to = behind == &a ? b : a;
        float t = (near - from.z) / (to.z - from.z);
        behind->x += (to.x - from.x) * t;
        behind->y += (to.y - from.y) * t;
        behind->z = near;
    }
    float dx = (b.x / b.z - a.x / a.z) * hx, dy = (b.y / b.z - a.y / a.z) * hy;
    float length = SDL_sqrtf(dx * dx + dy * dy);
    float nx = length > 0 ? -dy / length : 0, ny = length > 0 ? dx / length : 1;
    SceneVertex *v =
        add_draw(current(&g->capture),
                 (SceneDraw){.count = 4, .texture = -1, .table = table, .color = color});
    for (int i = 0; v && i < 4; i++) {
        SceneVertex p = i == 0 || i == 3 ? a : b;
        float w = (i == 0 || i == 3 ? wa : wb) / 2 * (i < 2 ? 1 : -1);
        p.x += nx * w / hx * p.z;
        p.y += ny * w / hy * p.z;
        v[i] = p;
    }
}

static void add_disc(Guest *g, SceneVertex p, float radius, int corners, SceneDraw draw)
{
    if (p.z <= 0)
        return;
    draw.count = corners;
    draw.texture = -1;
    SceneVertex *v = add_draw(current(&g->capture), draw);
    for (int i = 0; v && i < corners; i++) {
        float angle = (i + 0.5f) * 2 * SDL_PI_F / corners;
        v[i] = p;
        v[i].x += SDL_cosf(angle) * radius / fine_size(g, 0) * p.z;
        v[i].y += SDL_sinf(angle) * radius / fine_size(g, 1) * p.z;
    }
}

static SceneDraw solid(Guest *g, uint8_t color)
{
    return (SceneDraw){.color = color, .table = particle_table(g)};
}

/* Some colors of particles are translucent. */
static SceneDraw particle(Guest *g, uint8_t color)
{
    uint32_t table = get32(data(g, BLEND_TABLES + 4 * color));
    int blend = table ? find_table(g, table) : 0;
    SceneDraw draw = solid(g, color);
    if (blend > 0 && draw.table < 0) {
        draw.blend = blend;
        draw.translucent = true;
    }
    return draw;
}

static void add_dot(Guest *g, SceneVertex p, SceneDraw draw)
{
    add_disc(g, p, 0.7071f, 4, draw); // A square as large as a pixel
}

/* A pixel of the game at a distance */
static SceneVertex from_pixel(Guest *g, int32_t x, int32_t y, float z)
{
    float hx = half_size(g, 0), hy = half_size(g, 1);
    return (SceneVertex){(x + 0.5f - hx) / hx * z, (hy - y - 0.5f) / hy * z, z, 0, 0};
}

/* The game draws spray over the water even as the droplets fall below it.
   Bring submerged dots up to the surface along the viewing ray. They keep
   their place on screen, but the bank and intervening objects still hide them. */
static SceneVertex project_spray(Guest *g, SceneVertex p)
{
    const Scene *s = current(&g->capture);
    uint32_t water = get32(data(g, WATER_MATERIALS));
    if (!water || p.z <= 0)
        return p;
    const uint8_t *map = guest_at(g, get32(data(g, MAP)), 0x4a);
    const uint8_t *materials = guest_at(g, get32(data(g, TILE_MATERIALS)), TILES);
    if (!map || !materials)
        return p;
    // Undo the lens and rotation. The three columns are orthogonal.
    float v[] = {p.x, p.y, p.z}, ray[3] = {0}, radius = 0;
    for (int j = 0; j < 3; j++) {
        float square = 0;
        for (int i = 0; i < 3; i++)
            square += s->matrix[i][j] * s->matrix[i][j];
        if (square <= 0)
            return p;
        for (int i = 0; i < 3; i++)
            ray[i] += s->matrix[i][j] * v[j] / square;
        // The bottom edge of the pixel should just touch the water.
        if (j < 2)
            radius += SDL_fabsf(s->matrix[1][j]) * p.z / (2 * fine_size(g, j) * square);
    }
    int x = SDL_floorf(s->position[2] + ray[2]), y = SDL_floorf(s->position[0] + ray[0]);
    if (x < 0 || y < 0 || x >= FINE_POINTS - 1 || y >= FINE_POINTS - 1)
        return p;
    const uint8_t *cell = guest_at(g, get32(map + 0x46) + 3 * (y * FINE_POINTS + x), 3);
    if (!cell)
        return p;
    int material = materials[*cell & 63];
    if (material >= 32 || !(water & (1u << material)))
        return p;
    float down = -((int16_t)get16(cell + 1) >> 4) / 24.0f - s->position[1];
    if (down > 0 && ray[1] + radius > down) {
        float scale = down / (ray[1] + radius);
        p.x *= scale;
        p.y *= scale;
        p.z *= scale;
    }
    return p;
}

static void add_particle_dot(Guest *g, uint32_t x, uint32_t y, uint8_t color)
{
    Capture *c = &g->capture;
    Scene *s = current(c);
    SceneVertex p = from_pixel(g, x, y, c->depth[0]);
    SceneDraw draw = particle(g, color);
    if (color >= WATER_FIRST && color < WATER_FIRST + WATER_COLORS)
        p = project_spray(g, p);
    int index = s->draw_count;
    add_dot(g, p, draw);
    if (p.z < c->depth[0] && s->draw_count > index && !draw.blend && draw.table < 0 &&
        x < (unsigned)s->width && y < (unsigned)s->height) {
        c->spray[c->spray_count].draw = index;
        c->spray[c->spray_count].pixel = y * s->width + x;
        c->spray_count++;
    }
}

/* An image with its corner at a pixel */
static void add_flake(Guest *g, const Registers *r)
{
    const uint8_t *image = guest_at(g, r->eax, 28);
    int texture = image ? find_texture(g, image) : -1;
    if (texture < 0)
        return;
    SceneVertex *v =
        add_draw(current(&g->capture), (SceneDraw){.count = 4, .texture = texture, .table = -1});
    int w = get16(image + 8), h = get16(image + 10);
    for (int i = 0; v && i < 4; i++) {
        int x = i == 1 || i == 2 ? w : 0, y = i >= 2 ? h : 0;
        v[i] = from_pixel(g, r->edx, r->ebx, g->capture.depth[0]);
        v[i].x += x / fine_size(g, 0) * v[i].z;
        v[i].y -= y / fine_size(g, 1) * v[i].z;
        v[i].u = x;
        v[i].v = y;
    }
}

static SceneVertex from_world(const Scene *s, uint32_t col, uint32_t row, uint32_t height)
{
    float p[3] = {(int32_t)row / 65536.0f, (int32_t)height / -65536.0f, (int32_t)col / 65536.0f};
    float v[3] = {0};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            v[j] += (p[i] - s->position[i]) * s->matrix[i][j];
    return (SceneVertex){v[0], v[1], v[2], 0, 0};
}

/* From eax, edx, ebx to ecx and two values on the stack, all in cells */
static void add_beam(Guest *g, const Registers *r, bool wide)
{
    const Scene *s = current(&g->capture);
    const uint8_t *stack = guest_at(g, r->esp, 20);
    if (!stack)
        return;
    SceneVertex a = from_world(s, r->eax, r->edx, r->ebx);
    SceneVertex b = from_world(s, r->ecx, get32(stack + 4), get32(stack + 8));
    float wa = 1, wb = 1;
    if (wide) {
        float size = fix(stack + 12) * fix(data(g, ZOOM_X)) * finer(g);
        wa = SDL_max(size / SDL_max(a.z, 0.05f), 1);
        wb = SDL_max(size / SDL_max(b.z, 0.05f), 1);
    }
    add_strip(g, a, b, wa, wb, stack[wide ? 16 : 12], particle_table(g));
}

static float depth_from(const uint8_t *inverse)
{
    int32_t i = fix_raw(inverse);
    return i > 0 ? 65536.0f / i : 0;
}

/* The game has the size in cells, and the distance on its stack. The place is
   the foot, or the hot spot if the image has one. The game also has it on the
   screen, but up to a pixel too high, and the error changes as the camera
   moves. So project it again, with the matrix that the ground gets. */
static void place_image(Guest *g, const Registers *r)
{
    Capture *c = &g->capture;
    const Scene *s = current(c);
    const uint8_t *stack = guest_at(g, r->esp, 12), *image = guest_at(g, r->esi, 28);
    const uint8_t *object = guest_at(g, r->ebp, 0x1b);
    c->image.known = false;
    if (!stack || !image || !object || fix_raw(stack + 8) <= 0 || !get16(image + 8))
        return;
    float half_x = fix(data(g, VIEW_HALF)), half_y = fix(data(g, VIEW_HALF + 4));
    // Column, row and height become row, minus height and column.
    float world[3] = {fix(object + 0x13), -fix(object + 0x17), fix(object + 0xf)};
    float place[3] = {0};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            place[j] += (world[i] - s->position[i]) * s->matrix[i][j];
    float z = place[2];
    if (z <= 0)
        return;
    int iw = get16(image + 8), ih = get16(image + 10);
    int hot_x = (int16_t)get16(image + 16), hot_y = (int16_t)get16(image + 18);
    double scale = (double)(int32_t)r->edi / fix_raw(stack + 8) / 65536;
    c->image.width = fix_raw(data(g, ZOOM_X)) * scale / half_x * z;
    c->image.height = fix_raw(data(g, ZOOM_Y)) * scale * ih / iw / half_y * z;
    bool hot = hot_x || hot_y;
    c->image.x = place[0] - c->image.width * (hot ? (float)hot_x / iw : 0.5f);
    c->image.y = place[1] + c->image.height * (hot ? (float)hot_y / ih : 1);
    c->image.z = z;
    c->image.rooted = !hot && object[1] == 0; // Plants and rocks
    c->image.known = true;
}

/* Empty rows below the picture */
static int empty_rows(const SceneTexture *t)
{
    int count = 0;
    if (t->transparent)
        for (int i = t->width * t->height - 1; i >= 0 && !t->pixels[i]; i--)
            count++;
    return count / t->width;
}

static void add_image(Guest *g, const Registers *r)
{
    Capture *c = &g->capture;
    const uint8_t *image = guest_at(g, r->esi, 28);
    if (!c->image.known || !image)
        return;
    c->image.known = false;
    int texture = find_texture(g, image);
    if (texture < 0)
        return;
    SceneVertex *v = add_draw(current(c), (SceneDraw){.count = 4,
                                                      .texture = texture,
                                                      .table = find_table(g, r->edi),
                                                      .translucent = image[4] == 5});
    if (!v)
        return;
    float w = get16(image + 8), h = get16(image + 10);
    if (c->image.rooted) // Otherwise the trunk ends above the ground.
        c->image.y -= c->image.height * empty_rows(&c->assets->textures[texture]) / h;
    for (int i = 0; i < 4; i++) {
        bool right = i == 1 || i == 2, low = i >= 2;
        v[i] = (SceneVertex){c->image.x + right * c->image.width,
                             c->image.y - low * c->image.height, c->image.z, right * w, low * h};
    }
}

static uint8_t mark(int slot)
{
    return VIEW_COLOR - slot;
}

/* Infrared and the like replace light with a table for everything. The clouds
   have another one instead of haze. */
static void set_sky(Guest *g, Scene *s)
{
    uint8_t (*clouds)[256] = s->tables + CLOUD_TABLE;
    int horizon = *data(g, DAYTIME) == 2 ? 0x20 : 0xa2;
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    const uint8_t *table =
        canvas && get32(canvas + 0x20) == 1 ? guest_at(g, get32(canvas + 0x24), 256) : NULL;
    for (int i = 0; i < 256; i++)
        clouds[0][i] = i;
    for (int i = 0; i < 4; i++)
        s->horizon[i] = horizon + 3 - i;
    if (!table)
        return;
    bool infrared = get32(canvas + 0x24) == IMAGE_DELTA + INFRARED;
    const uint8_t *sky = data(g, infrared ? INFRARED_CLOUDS : BRIGHT_CLOUDS);
    for (int i = 0; i < 4; i++)
        s->horizon[i] = sky[s->horizon[i]];
    for (int i = 0; i < 8; i++)
        memcpy(clouds[i], sky, 256);
    for (int line = 0; line < 16; line++)
        for (int i = 0; i < 256; i++) {
            s->tables[LIGHT_TABLE + line][i] = i;
            s->tables[HAZE_TABLE + line][i] = table[s->tables[HAZE_TABLE + line][i]];
        }
}

static void end(Guest *g)
{
    Capture *c = &g->capture;
    Scene *s = current(c);
    c->recording = false;
    uint8_t *view = guest_at(g, s->view, s->row * s->height);
    if (!view || s->row < (unsigned)s->width || s->width * s->height > (int)sizeof s->drawn)
        return;
    memcpy(s->tables[LIGHT_TABLE], data(g, LIGHT), 16 * 256);
    memcpy(s->tables[HAZE_TABLE], data(g, HAZE), 16 * 256);
    memcpy(s->tables[CLOUD_TABLE], data(g, CLOUD_HAZE), 8 * 256);
    s->wind[0] = fix(data(g, WIND));
    s->wind[1] = fix(data(g, WIND + 4));
    set_sky(g, s);
    update_assets(g);
    for (int y = 0; y < s->height; y++) {
        memcpy(s->drawn + y * s->width, view + y * s->row, s->width);
        memset(view + y * s->row, mark(c->slot), s->width);
    }
    // Nearer water can cover a droplet again. Only lift dots that survived
    // the game's drawing order, which the depth of a submerged dot can't tell.
    for (int i = 0; i < c->spray_count; i++) {
        SceneDraw *d = &s->draws[c->spray[i].draw];
        if (s->drawn[c->spray[i].pixel] != d->color)
            d->count = 0;
    }
    c->drawn[c->slot] = true;
}

/* How many pixels differ, up to a limit */
static int compare(const Picture *p, const Scene *s, const uint8_t *view, int left, int top,
                   int limit)
{
    int wrong = 0;
    for (int y = 0; y < s->height && wrong < limit; y++)
        for (int x = 0; x < s->width; x++)
            wrong += p->pixels[(top + y) * p->width + left + x] != view[y * s->row + x];
    return wrong;
}

/* The game copies its buffer to the screen, and then draws a few things like
   the crosshair there. Find the view by the best match. */
static bool locate(Guest *g, int slot)
{
    Capture *c = &g->capture;
    Scene *s = &c->work->scenes[slot];
    const Picture *p = &c->work->picture;
    const uint8_t *view = guest_at(g, s->view, s->row * s->height);
    if (!view)
        return false;
    int least = s->width * s->height / 5;
    if (c->found[slot].view != s->view || c->found[slot].width != s->width ||
        c->found[slot].height != s->height ||
        compare(p, s, view, c->found[slot].left, c->found[slot].top, least) >= least) {
        c->found[slot].width = 0;
        for (int top = 0; top + s->height <= p->height; top++)
            for (int left = 0; left + s->width <= p->width; left++) {
                int wrong = compare(p, s, view, left, top, least);
                if (wrong < least) {
                    least = wrong;
                    c->found[slot].left = left;
                    c->found[slot].top = top;
                    c->found[slot].width = s->width;
                }
            }
        c->found[slot].view = s->view;
        c->found[slot].height = s->height;
    }
    s->left = c->found[slot].left;
    s->top = c->found[slot].top;
    return c->found[slot].width;
}

static bool marked(const Picture *p, const Scene *s, int slot)
{
    if (!s->valid || s->left + s->width > p->width || s->top + s->height > p->height)
        return false;
    for (int y = 0; y < s->height; y++)
        if (memchr(p->pixels + (s->top + y) * p->width + s->left, mark(slot), s->width))
            return true;
    return false;
}

static void swap(Frame **a, Frame **b)
{
    Frame *f = *a;
    *a = *b;
    *b = f;
}

/* The game saves the background before drawing its transparent bitmap
   (be5e0) and restores it on motion (be6e8). Take both while the guest
   is stopped. Accept only an image that matches the displayed pixels. */
static void capture_cursor(Guest *g, Frame *f)
{
    CursorImage *c = &f->cursor;
    c->width = 0;
    const uint8_t *image = data(g, CURSOR_IMAGE), *save = data(g, CURSOR_SAVE);
    int w = get16(image + 8), h = get16(image + 10);
    int pitch = get16(image + 12), stride = get16(save + 20);
    if (!save[28] || !w || !h || w > CURSOR_SIZE || h > CURSOR_SIZE || w != get16(save + 16) ||
        h != get16(save + 18) || pitch < w || stride < w)
        return;
    const uint8_t *sprite = guest_at(g, get32(image), pitch * h);
    const uint8_t *behind = guest_at(g, get32(save + 8), stride * h);
    if (!sprite || !behind)
        return;
    c->left = (int16_t)get16(save + 4);
    c->top = (int16_t)get16(save + 6);
    c->hot_x = (int16_t)get16(image + 16);
    c->hot_y = (int16_t)get16(image + 18);
    const Picture *p = &f->picture;
    bool visible = false;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = c->left + x, v = c->top + y;
            uint8_t pixel = sprite[y * pitch + x];
            c->pixels[y * w + x] = pixel;
            if (u < 0 || v < 0 || u >= p->width || v >= p->height)
                continue;
            uint8_t shown = p->pixels[v * p->width + u];
            if (pixel && pixel != shown)
                return;
            visible |= pixel != 0;
            c->background[y * w + x] = pixel ? behind[y * stride + x] : shown;
        }
    if (visible) {
        c->width = w;
        c->height = h;
    }
}

/* Keep the actual video memory intact. A restored machine may be
   paused with capture marks still on screen and no 3D scene yet. */
static void fill_marks(Capture *c, Frame *f)
{
    Picture *p = &f->picture;
    for (int i = 0; i < SCENES; i++) {
        SavedView *v = &c->restored[i];
        if (!v->width)
            continue;
        bool found = false;
        if (!f->scenes[i].valid && v->left + v->width <= p->width &&
            v->top + v->height <= p->height)
            for (int y = 0; y < v->height; y++)
                for (int x = 0; x < v->width; x++) {
                    uint8_t *pixel = p->pixels + (y + v->top) * p->width + x + v->left;
                    if (*pixel == mark(i)) {
                        *pixel = v->pixels[y * v->width + x];
                        found = true;
                    }
                }
        if (!found)
            v->width = 0;
    }
}

/* Views that weren't drawn again stay as long as the picture has their marks,
   as in a pause. */
static void publish(Guest *g)
{
    Capture *c = &g->capture;
    capture_cursor(g, c->work);
    for (int i = 0; i < SCENES; i++)
        c->work->scenes[i].valid = c->drawn[i] && locate(g, i);
    SDL_LockMutex(c->lock);
    const Frame *last = c->fresh ? c->ready : c->front;
    for (int i = 0; i < SCENES; i++) {
        if (!c->drawn[i] && marked(&c->work->picture, &last->scenes[i], i))
            memcpy(&c->work->scenes[i], &last->scenes[i], sizeof(Scene));
        c->drawn[i] = false;
    }
    fill_marks(c, c->work);
    swap(&c->work, &c->ready);
    c->fresh = true;
    SDL_UnlockMutex(c->lock);
}

static bool any_drawn(const Capture *c)
{
    for (int i = 0; i < SCENES; i++)
        if (c->drawn[i])
            return true;
    return false;
}

/* Continue elsewhere, after an interrupt if there is one now */
static void jump(Guest *g, uint32_t at)
{
    if (g->vector < 0)
        g->vector = JUMP;
    g->resume = IMAGE_DELTA + at;
    cpu_stop(g->cpu);
}

/* As in Scene.matrix, but without the lens. A positive pitch looks down. */
static void axes(uint16_t heading, uint16_t pitch, float out[3][3])
{
    const float turn = 2 * SDL_PI_F / 65536;
    float sh = SDL_sinf(heading * turn), ch = SDL_cosf(heading * turn);
    float sp = SDL_sinf(pitch * turn), cp = SDL_cosf(pitch * turn);
    const float m[3][3] = {{ch, sh * sp, sh * cp}, {0, -cp, sp}, {-sh, ch * sp, ch * cp}};
    memcpy(out, m, sizeof m);
}

/* The game marks the pixel under the cursor and watches which object changes
   it. Find that pixel in the view of the head. */
static bool move_pick(uint8_t *pick, const uint8_t *canvas, const uint8_t *old_camera,
                      const uint8_t *old_lens, const uint8_t *camera, float tangent)
{
    float from[3][3], to[3][3], p[3] = {0};
    float hx = get16(canvas + 8) / 2.0f, hy = get16(canvas + 10) / 2.0f;
    const float view[3] = {
        (get16(pick + 2) + 0.5f - hx) / hx / (fix(old_lens) * lens_factor),
        (hy - get16(pick + 4) - 0.5f) / hy / (fix(old_lens + 4) * lens_factor), 1};
    axes(get16(old_camera + HEADING), get16(old_camera + PITCH), from);
    axes(get16(camera + HEADING), get16(camera + PITCH), to);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++)
                p[k] += view[j] * from[i][j] * to[i][k];
    if (p[2] <= 0)
        return false;
    int x = SDL_floorf(hx + p[0] / p[2] / tangent * hx);
    int y = SDL_floorf(hy - p[1] / p[2] / tangent * hy);
    if (x < 0 || y < 0 || x >= get16(canvas + 8) || y >= get16(canvas + 10))
        return false;
    put16(pick + 2, x);
    put16(pick + 4, y);
    put32(pick + 8, get32(canvas) + y * get16(canvas + 12) + x);
    return true;
}

/* Only what turn_camera() changes. The game keeps more in a lens, such as the
   memory for the view, which it allocates while it draws. */
static void restore_camera(Guest *g)
{
    static const struct {
        int start, size;
    } parts[] = {{0, 0x10}, {0x18, 4}, {PICK, PICK_RESULT + PICK_RESULT_SIZE - PICK}};
    Capture *c = &g->capture;
    uint8_t *lens = guest_at(g, c->head.lens, sizeof c->head.old_lens);
    uint8_t *aspect = guest_at(g, get32(data(g, PIXEL_ASPECT)), 4);
    memcpy(guest_at(g, c->head.camera, sizeof c->head.old_camera), c->head.old_camera,
           sizeof c->head.old_camera);
    for (unsigned i = 0; i < SDL_arraysize(parts); i++)
        memcpy(lens + parts[i].start, c->head.old_lens + parts[i].start, parts[i].size);
    if (aspect)
        put32(aspect, c->head.aspect);
}

/* With a headset, the game collects and draws what the head can see. */
static void turn_camera(Guest *g)
{
    Capture *c = &g->capture;
    Registers r = registers(g->cpu);
    uint8_t *camera = guest_at(g, r.eax, sizeof c->head.old_camera);
    uint8_t *lens = guest_at(g, r.edx, sizeof c->head.old_lens);
    if (!camera || !lens)
        return;
    // An interrupt at this place comes back to it.
    if (c->head.state == HEAD_CAMERA && c->head.camera == r.eax && c->head.lens == r.edx)
        restore_camera(g);
    c->head.state = OWN_CAMERA;
    SDL_LockMutex(c->lock);
    Look look = c->look;
    SDL_UnlockMutex(c->lock);
    const uint8_t *canvas = guest_at(g, get32(lens + LENS_CANVAS), 0x28);
    if (!look.on || !canvas || g->video.width != 320 || get16(canvas + 8) < MAIN_WIDTH ||
        SDL_GetAtomicInt(&c->original))
        return;
    c->head.state = HEAD_CAMERA;
    c->head.camera = r.eax;
    c->head.lens = r.edx;
    c->head.tangent = look.tangent;
    memcpy(c->head.old_camera, camera, sizeof c->head.old_camera);
    memcpy(c->head.old_lens, lens, sizeof c->head.old_lens);
    // As 6a830 fills it: zoom, zoom in pixels, half the size, half the angles
    float zoom = 1 / (lens_factor * look.tangent);
    int angle = SDL_atanf(1 / zoom) * 65536 / (2 * SDL_PI_F);
    int steepest = SDL_max(STEEPEST - angle, 0);
    for (int i = 0; i < 2; i++) {
        put32(lens + 4 * i, zoom * 65536);
        put32(lens + 8 + 4 * i, (int)(zoom * 65536) * (int)get32(lens + 0x10 + 4 * i));
        put16(lens + 0x18 + 2 * i, angle);
    }
    put16(camera + HEADING, get16(camera + HEADING) + (int)(look.yaw * 65536));
    put16(camera + PITCH, SDL_clamp((int)(look.pitch * -65536), -steepest, steepest));
    put16(camera + ROLL, 0);
    // The library has only one zoom and gets the other one from the pixels.
    uint8_t *aspect = guest_at(g, get32(data(g, PIXEL_ASPECT)), 4);
    if (aspect) {
        c->head.aspect = get32(aspect);
        put32(aspect, 65536 * get16(canvas + 8) / get16(canvas + 10));
    }
    uint8_t *pick = lens + PICK;
    c->head.pick = get16(pick) && move_pick(pick, canvas, c->head.old_camera, c->head.old_lens,
                                            camera, look.tangent);
    if (!c->head.pick)
        put16(pick, 0);
}

/* The scene is recorded. The interface needs the camera of the game again, with
   all that it derives from it. So start again, and leave out the scene. */
static void return_camera(Guest *g)
{
    Capture *c = &g->capture;
    uint8_t *result = c->head.old_lens + PICK_RESULT;
    if (c->head.pick)
        memcpy(result, data(g, PICKED), PICK_RESULT_SIZE);
    else
        put16(result, 0);
    restore_camera(g);
    c->head.state = CAMERA_AGAIN;
    g->cpu->r[EAX] = c->head.camera;
    jump(g, CAMERA_START);
}

static void skip_scene(Guest *g)
{
    Capture *c = &g->capture;
    c->head.state = OWN_CAMERA;
    read_matrix(g, c->work->scenes[0].camera);
    g->cpu->r[ESP] += 4; // The way back
    jump(g, SCENE_DRAWN);
}

void capture_probe(Guest *g, uint32_t address)
{
    Capture *c = &g->capture;
    uint32_t at = address - IMAGE_DELTA;
    if (at == DRAW_VIEW) {
        g->drawn = g->clock.now;
        return;
    }
    if (at == DRAW_CAMERA)
        turn_camera(g);
    if (at == CAMERA_DRAWN && c->head.state == HEAD_CAMERA)
        return_camera(g);
    if (at == DRAW_SCENE) {
        if (c->head.state == CAMERA_AGAIN) {
            skip_scene(g);
            return;
        }
        begin(g);
    }
    if (at == CELLS_COLLECTED) {
        if (c->head.state == HEAD_CAMERA)
            nearby_collect(g, c->head.camera, c->head.lens, c->head.tangent);
        return;
    }
    if (at == FRAME_SHOWN && any_drawn(c) && video_copy(&g->video, &c->work->picture)) {
        c->published = g->clock.now;
        publish(g);
    }
    if (!c->recording)
        return;
    Registers r = registers(g->cpu);
    SceneDraw draw = {.texture = -1};
    switch (at) {
    case REFLECT_WATER:
        capture_water(g, current(c));
        break;
    case SCENE_DRAWN:
        end(g);
        break;
    case IMAGE_PLACE:
        place_image(g, &r);
        break;
    case IMAGE_TABLE:
        add_image(g, &r);
        break;
    case TEXTURED: {
        const uint8_t *image = guest_at(g, r.ebx, 28);
        if (image && (draw.texture = find_texture(g, image)) >= 0) {
            draw.table = canvas_table(g);
            add_polygon(g, r.edx, r.eax, draw, get16(image + 8), get16(image + 10));
        }
        break;
    }
    case POLYGON:
        draw.color = r.eax;
        draw.table = canvas_table(g);
        add_polygon(g, r.esi, r.ecx, draw, 1, 1);
        break;
    case LINE:
    case POINT: {
        const uint8_t *a = guest_at(g, r.esi, 0x1c), *b = guest_at(g, r.edi, 0x1c);
        const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
        if (!a || !canvas || (at == LINE && !b))
            break;
        int color = at == LINE ? *data(g, LINE_COLOR) : canvas[0x10], table = canvas_table(g);
        if (at == LINE)
            add_strip(g, read_point(a, 1, 1), read_point(b, 1, 1), 1, 1, color, table);
        else
            add_dot(g, read_point(a, 1, 1), (SceneDraw){.color = color, .table = table});
        break;
    }
    case BEAM:
    case LIGHTNING:
        add_beam(g, &r, at == BEAM);
        break;
    case PARTICLE:
    case STREAK: {
        const uint8_t *stack = guest_at(g, r.esp, 20);
        if (stack) {
            c->depth[0] = depth_from(stack + 4);
            c->depth[1] = depth_from(stack + (at == STREAK ? 16 : 4));
        }
        break;
    }
    case PARTICLE_DISC:
    case PARTICLE_DISC_2:
        // The game draws the smaller ones as dots.
        if ((int32_t)r.ebx >= 0x8000)
            add_disc(g, from_pixel(g, r.eax, r.edx, c->depth[0]),
                     (int32_t)r.ebx / 65536.0f * finer(g), 16, particle(g, r.ecx));
        break;
    case PARTICLE_DOT:
        add_particle_dot(g, r.eax, r.edx, r.ebx);
        break;
    case WEATHER: {
        // Rain and snow come in layers, with the last one behind the ground.
        static const float depths[] = {4, 12, 30, 1500};
        c->depth[0] = depths[SDL_min(r.edx, 3)];
        break;
    }
    case FIGURE:
    case FIGURE_DRAWN:
        c->figure = at == FIGURE;
        c->figure_z = 0;
        break;
    case LIMB:
    case LIMB_LIT:
    case LIMB_LIT_TWICE:
        add_limb(g, &r);
        break;
    case LIGHT_PARTICLE:
    case SPARK:
        add_dot(g, from_pixel(g, (int16_t)r.edx, (int16_t)r.ebx, c->depth[0]), solid(g, r.eax));
        break;
    case FAR_PARTICLE:
    case TURNED_PARTICLE:
        c->depth[0] = fix(data(g, CLOUD_DEPTH));
        add_dot(g, from_pixel(g, (int16_t)r.edx, (int16_t)r.ebx, c->depth[0]), solid(g, r.eax));
        break;
    case FLAKE_SHORT:
    case FLAKE_UPPER:
    case FLAKE_LOWER:
        add_dot(g, from_pixel(g, r.edx, r.ebx, c->depth[0]), solid(g, r.eax));
        break;
    case FLAKE_IMAGE:
        add_flake(g, &r);
        break;
    case STREAK_LINE: {
        const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
        if (canvas)
            add_strip(g, from_pixel(g, r.eax, r.edx, c->depth[0]),
                      from_pixel(g, r.ebx, r.ecx, c->depth[1]), 1, 1, canvas[0x10],
                      particle_table(g));
        break;
    }
    }
}

bool capture_probes(Cpu *cpu)
{
    static const uint32_t places[] = {DRAW_VIEW,
                                      DRAW_CAMERA,
                                      CAMERA_DRAWN,
                                      DRAW_SCENE,
                                      CELLS_COLLECTED,
                                      REFLECT_WATER,
                                      SCENE_DRAWN,
                                      FRAME_SHOWN,
                                      IMAGE_PLACE,
                                      IMAGE_TABLE,
                                      TEXTURED,
                                      POLYGON,
                                      LINE,
                                      POINT,
                                      BEAM,
                                      LIGHTNING,
                                      PARTICLE,
                                      PARTICLE_DISC,
                                      PARTICLE_DOT,
                                      STREAK,
                                      STREAK_LINE,
                                      WEATHER,
                                      FLAKE_SHORT,
                                      FLAKE_UPPER,
                                      FLAKE_LOWER,
                                      FLAKE_IMAGE,
                                      FAR_PARTICLE,
                                      TURNED_PARTICLE,
                                      LIGHT_PARTICLE,
                                      SPARK,
                                      PARTICLE_DISC_2,
                                      FIGURE,
                                      FIGURE_DRAWN,
                                      LIMB,
                                      LIMB_LIT,
                                      LIMB_LIT_TWICE};
    for (unsigned i = 0; i < SDL_arraysize(places); i++)
        if (!cpu_probe(cpu, IMAGE_DELTA + places[i]))
            return false;
    return true;
}

void capture_retrace(Guest *g)
{
    Capture *c = &g->capture;
    // A frame with a view may be half done now.
    if (c->recording || any_drawn(c) ||
        (c->published && g->clock.now - c->published < 100 * SDL_NS_PER_MS))
        return;
    if (video_copy(&g->video, &c->work->picture))
        publish(g);
}

Frame *capture_take(Capture *c, bool *fresh)
{
    SDL_LockMutex(c->lock);
    *fresh = c->fresh || c->saved;
    c->saved = false;
    if (c->fresh)
        swap(&c->ready, &c->front);
    c->fresh = false;
    SDL_UnlockMutex(c->lock);
    return c->front;
}

void capture_look(Capture *c, Look look)
{
    SDL_LockMutex(c->lock);
    c->look = look;
    SDL_UnlockMutex(c->lock);
}

const Picture *capture_original(const Frame *f, Picture *out)
{
    bool copied = false;
    for (int i = 0; i < SCENES; i++) {
        const Scene *s = &f->scenes[i];
        if (!s->valid)
            continue;
        if (!copied) {
            *out = f->picture;
            copied = true;
        }
        for (int y = 0; y < s->height; y++)
            for (int x = 0; x < s->width; x++) {
                uint8_t *pixel = &out->pixels[(s->top + y) * out->width + s->left + x];
                if (*pixel == mark(i))
                    *pixel = s->drawn[y * s->width + x];
            }
    }
    return copied ? out : &f->picture;
}

bool capture_save_drawn(Capture *c, const char *path)
{
    bool fresh;
    const Frame *f = capture_take(c, &fresh);
    c->saved |= fresh;
    static Picture p;
    return picture_save(capture_original(f, &p), path);
}

bool capture_init(Capture *c)
{
    c->work = SDL_calloc(1, sizeof(Frame));
    c->ready = SDL_calloc(1, sizeof(Frame));
    c->front = SDL_calloc(1, sizeof(Frame));
    c->assets = SDL_calloc(1, sizeof(SceneAssets));
    c->lock = SDL_CreateMutex();
    return c->work && c->ready && c->front && c->assets && c->lock;
}

void capture_destroy(Capture *c)
{
    for (int i = 0; c->assets && i < c->assets->texture_count; i++)
        SDL_free(c->assets->textures[i].pixels);
    SDL_free(c->assets);
    SDL_free(c->work);
    SDL_free(c->ready);
    SDL_free(c->front);
    SDL_DestroyMutex(c->lock);
}

/* A retrace can interrupt a headset draw. Its return hook still needs to
   undo the temporary camera and lens, even when loading on a desktop. */
bool capture_state(State *s, Guest *g)
{
    Capture *c = &g->capture;
    FIELD(s, c->head);
    for (int i = 0; i < SCENES; i++) {
        SavedView current;
        SavedView *v = &c->restored[i];
        if (!s->loading) {
            SDL_LockMutex(c->lock);
            const Frame *last = c->fresh ? c->ready : c->front;
            const Scene *scene = &last->scenes[i];
            if (scene->valid) {
                v = &current;
                v->left = scene->left;
                v->top = scene->top;
                v->width = scene->width;
                v->height = scene->height;
                memcpy(v->pixels, scene->drawn, scene->width * scene->height);
            }
            SDL_UnlockMutex(c->lock);
        }
        FIELD(s, v->width);
        if (!v->width)
            continue;
        FIELD(s, v->height);
        FIELD(s, v->left);
        FIELD(s, v->top);
        if ((unsigned)v->width > VIDEO_MAX_WIDTH || (unsigned)v->height > VIDEO_MAX_HEIGHT ||
            (unsigned)v->left > VIDEO_MAX_WIDTH || (unsigned)v->top > VIDEO_MAX_HEIGHT ||
            (unsigned)(v->width * v->height) > sizeof v->pixels)
            return false;
        state_bytes(s, v->pixels, v->width * v->height);
    }
    return !s->failed && (unsigned)c->head.state <= CAMERA_AGAIN &&
           (c->head.state == OWN_CAMERA ||
            (guest_at(g, c->head.camera, sizeof c->head.old_camera) &&
             guest_at(g, c->head.lens, sizeof c->head.old_lens)));
}

void capture_reset(Guest *g)
{
    Capture *c = &g->capture;
    SDL_LockMutex(c->lock);
    c->look = (Look){0};
    c->recording = c->figure = c->saved = false;
    c->slot = c->spray_count = 0;
    c->published = 0;
    SDL_zeroa(c->drawn);
    SDL_zeroa(c->found);
    SDL_zero(*c->work);
    SDL_zero(*c->ready);
    video_copy(&g->video, &c->ready->picture);
    fill_marks(c, c->ready);
    c->fresh = true;
    SDL_UnlockMutex(c->lock);
}
