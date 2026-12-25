/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "bytes.h"
#include "guest.h"

/* Functions of the game, as linked. docs/renderer.md describes them. */
enum {
    DRAW_SCENE = 0x6a2d8,
    SCENE_DRAWN = 0x6a804,
    FRAME_SHOWN = 0xaaaa0,
    IMAGE_PLACE = 0x67ef1,
    IMAGE_TABLE = 0x68022,
    TEXTURED = 0xc4f74,
    POLYGON = 0xc55f5,
    LINE = 0xc57f4,
    POINT = 0xc574d,
};

/* Its data */
enum {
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
    CLOUDS = 0x212d88,
    WIND = 0x212dbc,
    DAYTIME = 0x22d44b,
    LINE_COLOR = 0x14f424,
    ZOOM_X = 0x209bcc,
    ZOOM_Y = 0x209bd0,
};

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

static Registers registers(uc_engine *cpu)
{
    Registers r;
    int ids[] = {UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX,
                 UC_X86_REG_ESI, UC_X86_REG_EDI, UC_X86_REG_EBP, UC_X86_REG_ESP};
    void *values[] = {&r.eax, &r.ebx, &r.ecx, &r.edx, &r.esi, &r.edi, &r.ebp, &r.esp};
    uc_reg_read_batch(cpu, ids, values, SDL_arraysize(ids));
    return r;
}

/* Copy if different */
static bool update(uint8_t *copy, const uint8_t *now, size_t size)
{
    if (!now || !memcmp(copy, now, size))
        return false;
    memcpy(copy, now, size);
    return true;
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
    for (int i = 0; i < TILES; i++) {
        uint32_t at = get32(data(g, TILE_LIST + 4 * i));
        if (at)
            tiles |= update(a->tiles[i], guest_at(g, at, sizeof a->tiles[i]), sizeof a->tiles[i]);
    }
    a->tiles_serial += tiles;
    uint32_t clouds = get32(data(g, CLOUDS));
    if (clouds)
        a->clouds_serial +=
            update(a->clouds, guest_at(g, clouds, sizeof a->clouds), sizeof a->clouds);
    SDL_UnlockMutex(g->capture.lock);
}

static void begin(Guest *g)
{
    Capture *c = &g->capture;
    Scene *s = &c->work->scene;
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    c->recording = c->complete = false;
    s->valid = false;
    memset(c->images, 0, sizeof c->images);
    if (g->video.width != 320 || !canvas || SDL_GetAtomicInt(&c->original))
        return;
    s->width = get16(canvas + 8);
    s->height = get16(canvas + 10);
    for (int i = 0; i < 3; i++) {
        s->position[i] = fix(data(g, VIEW_POSITION + 4 * i));
        for (int j = 0; j < 3; j++)
            s->matrix[i][j] = fix(data(g, VIEW_MATRIX + 12 * i + 4 * j));
    }
    s->table_count = OTHER_TABLES;
    s->vertex_count = s->draw_count = 0;
    c->recording = true;
}

static int find_table(Guest *g, uint32_t at)
{
    Scene *s = &g->capture.work->scene;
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
    s->vertex_count += draw.count;
    s->draws[s->draw_count++] = draw;
    return s->vertices + draw.first;
}

static SceneVertex read_point(const uint8_t *p, float width, float height)
{
    return (SceneVertex){fix(p), fix(p + 4), fix(p + 8),
                         (int16_t)get16(p + 0x16) / 256.0f * width,
                         (int16_t)get16(p + 0x18) / 256.0f * height};
}

static void add_polygon(Guest *g, uint32_t list, unsigned count, SceneDraw draw, float w, float h)
{
    const uint8_t *in = guest_at(g, list, 4 * count);
    if (!in || count < 1 || count > 64)
        return;
    draw.count = count;
    SceneVertex *out = add_draw(&g->capture.work->scene, draw);
    for (unsigned i = 0; out && i < count; i++) {
        const uint8_t *p = guest_at(g, get32(in + 4 * i), 0x1c);
        out[i] = p ? read_point(p, w, h) : (SceneVertex){0};
    }
}

/* The game has the place on the screen, the distance on its stack and the size
   in cells. The place is the foot, or the hot spot if the image has one. */
static void place_image(Guest *g, const Registers *r)
{
    Capture *c = &g->capture;
    const Scene *s = &c->work->scene;
    const uint8_t *stack = guest_at(g, r->esp, 12), *image = guest_at(g, r->esi, 28);
    const uint8_t *object = guest_at(g, r->ebp, 0x1b);
    c->image.known = false;
    if (!stack || !image || !object || fix_raw(stack + 8) <= 0 || !get16(image + 8))
        return;
    float half_x = fix(data(g, VIEW_HALF)), half_y = fix(data(g, VIEW_HALF + 4));
    float center_x = fix(data(g, VIEW_CENTER)), center_y = fix(data(g, VIEW_CENTER + 4));
    // Column, row and height become row, minus height and column.
    float world[3] = {fix(object + 0x13), -fix(object + 0x17), fix(object + 0xf)}, z = 0;
    for (int i = 0; i < 3; i++)
        z += (world[i] - s->position[i]) * s->matrix[i][2];
    if (z <= 0)
        return;
    int iw = get16(image + 8), ih = get16(image + 10);
    int hot_x = (int16_t)get16(image + 16), hot_y = (int16_t)get16(image + 18);
    double scale = (double)(int32_t)r->edi / fix_raw(stack + 8) / 65536;
    float width = fix_raw(data(g, ZOOM_X)) * scale;
    float height = fix_raw(data(g, ZOOM_Y)) * scale * ih / iw;
    float x = fix(stack + 4), y = fix(stack);
    if (hot_x || hot_y) {
        x -= width * hot_x / iw;
        y -= height * hot_y / ih;
    } else {
        x -= width / 2;
        y -= height;
    }
    c->image.x = (x - center_x) / half_x * z;
    c->image.y = (center_y - y) / half_y * z;
    c->image.z = z;
    c->image.width = width / half_x * z;
    c->image.height = height / half_y * z;
    c->image.known = true;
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
    SceneVertex *v = add_draw(&c->work->scene, (SceneDraw){.count = 4,
                                                           .texture = texture,
                                                           .table = find_table(g, r->edi),
                                                           .translucent = image[4] == 5});
    if (!v)
        return;
    float w = get16(image + 8), h = get16(image + 10);
    for (int i = 0; i < 4; i++) {
        bool right = i == 1 || i == 2, low = i >= 2;
        v[i] = (SceneVertex){c->image.x + right * c->image.width,
                             c->image.y - low * c->image.height, c->image.z, right * w, low * h};
    }
}

static void end(Guest *g)
{
    Capture *c = &g->capture;
    Scene *s = &c->work->scene;
    const uint8_t *canvas = guest_at(g, get32(data(g, CANVAS)), 0x28);
    c->recording = false;
    if (!canvas)
        return;
    unsigned row = get16(canvas + 12);
    uint32_t bits = get32(canvas);
    uint8_t *view = guest_at(g, bits, row * s->height);
    if (!view || row < (unsigned)s->width || s->width * s->height > (int)sizeof s->drawn)
        return;
    memcpy(s->tables[LIGHT_TABLE], data(g, LIGHT), 16 * 256);
    memcpy(s->tables[HAZE_TABLE], data(g, HAZE), 16 * 256);
    memcpy(s->tables[CLOUD_TABLE], data(g, CLOUD_HAZE), 8 * 256);
    s->wind[0] = fix(data(g, WIND));
    s->wind[1] = fix(data(g, WIND + 4));
    s->horizon = *data(g, DAYTIME) == 2 ? 0x20 : 0xa2;
    update_assets(g);
    for (int y = 0; y < s->height; y++) {
        memcpy(s->drawn + y * s->width, view + y * row, s->width);
        memset(view + y * row, VIEW_COLOR, s->width);
    }
    c->view = bits;
    c->row = row;
    c->complete = true;
}

/* The game copies its buffer to the screen, and then draws a few things like
   the crosshair there. Find the view by the best match. */
static bool locate(Guest *g)
{
    Capture *c = &g->capture;
    Scene *s = &c->work->scene;
    const Picture *p = &c->work->picture;
    const uint8_t *view = guest_at(g, c->view, c->row * s->height);
    if (!view)
        return false;
    if (c->found.view != c->view || c->found.width != s->width || c->found.height != s->height) {
        int size = s->width * s->height, least = size / 10;
        c->found.width = 0;
        for (int top = 0; top + s->height <= p->height; top++)
            for (int left = 0; left + s->width <= p->width; left++) {
                int wrong = 0;
                for (int y = 0; y < s->height && wrong < least; y++)
                    for (int x = 0; x < s->width; x++)
                        wrong += p->pixels[(top + y) * p->width + left + x] != view[y * c->row + x];
                if (wrong < least) {
                    least = wrong;
                    c->found.view = c->view;
                    c->found.left = left;
                    c->found.top = top;
                    c->found.width = s->width;
                    c->found.height = s->height;
                }
            }
    }
    s->left = c->found.left;
    s->top = c->found.top;
    return c->found.width;
}

static void swap(Frame **a, Frame **b)
{
    Frame *f = *a;
    *a = *b;
    *b = f;
}

static void publish(Guest *g)
{
    Capture *c = &g->capture;
    c->work->scene.valid = c->complete;
    c->complete = false;
    SDL_LockMutex(c->lock);
    swap(&c->work, &c->ready);
    c->fresh = true;
    SDL_UnlockMutex(c->lock);
}

static void probe(uc_engine *cpu, uint64_t pc, uint32_t size, void *user)
{
    Guest *g = user;
    Capture *c = &g->capture;
    (void)size;
    uint32_t at = pc - IMAGE_DELTA;
    if (at == DRAW_SCENE)
        begin(g);
    if (at == FRAME_SHOWN && c->complete && video_copy(&g->video, &c->work->picture)) {
        c->complete = locate(g);
        c->published = g->now;
        publish(g);
    }
    if (!c->recording)
        return;
    Registers r = registers(cpu);
    SceneDraw draw = {.texture = -1};
    switch (at) {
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
        draw.kind = at == LINE ? DRAW_LINE : DRAW_POINT;
        draw.count = at == LINE ? 2 : 1;
        draw.color = at == LINE ? *data(g, LINE_COLOR) : canvas[0x10];
        draw.table = canvas_table(g);
        SceneVertex *v = add_draw(&c->work->scene, draw);
        if (v) {
            v[0] = read_point(a, 1, 1);
            if (at == LINE)
                v[1] = read_point(b, 1, 1);
        }
        break;
    }
    }
}

uc_err capture_hook(Guest *g)
{
    static const uint32_t places[] = {DRAW_SCENE,  SCENE_DRAWN, FRAME_SHOWN, IMAGE_PLACE,
                                      IMAGE_TABLE, TEXTURED,    POLYGON,     LINE,
                                      POINT};
    uc_err e = UC_ERR_OK;
    uc_hook hook;
    for (unsigned i = 0; !e && i < SDL_arraysize(places); i++) {
        uint64_t at = IMAGE_DELTA + places[i];
        e = uc_hook_add(g->cpu, &hook, UC_HOOK_CODE, probe, g, at, at);
    }
    return e;
}

void capture_retrace(Guest *g)
{
    Capture *c = &g->capture;
    // A frame with a view may be half done now.
    if (c->recording || c->complete || (c->published && g->now - c->published < 100 * SDL_NS_PER_MS))
        return;
    if (!video_copy(&g->video, &c->work->picture))
        return;
    /* While the game is paused, its picture still has marks, so the last view
       must stay. */
    SDL_LockMutex(c->lock);
    if (c->published && g->video.width == 320) {
        const Frame *last = c->fresh ? c->ready : c->front;
        memcpy(&c->work->scene, &last->scene, sizeof(Scene));
        c->complete = c->work->scene.valid;
    }
    SDL_UnlockMutex(c->lock);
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

bool capture_save_drawn(Capture *c, const char *path)
{
    bool fresh;
    const Frame *f = capture_take(c, &fresh);
    c->saved |= fresh;
    static Picture p;
    p = f->picture;
    for (int y = 0; f->scene.valid && y < f->scene.height; y++)
        for (int x = 0; x < f->scene.width; x++) {
            uint8_t *out = &p.pixels[(f->scene.top + y) * p.width + f->scene.left + x];
            if (*out == VIEW_COLOR)
                *out = f->scene.drawn[y * f->scene.width + x];
        }
    return picture_save(&p, path);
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
