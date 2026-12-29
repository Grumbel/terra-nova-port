/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "cockpit.h"
#include "glutil.h"
#include "helmet.h"
#include <math.h>

/* The first rectangle of chunk 02fb in RESHELM{N,S,H}.RES. Full view
   and other interfaces do not share these instruments. */
static const Helmet *helmet_of(const Frame *frame)
{
    const Scene *s = &frame->scenes[0];
    if (frame->picture.width != 320 || frame->picture.height != 200)
        return NULL;
    if (s->left == 12 && s->top == 21 && s->width == 296 && s->height == 99)
        return &standard_helmet;
    if (s->left == 3 && s->top == 20 && s->width == 314 && s->height == 98)
        return &scout_helmet;
    if (s->left == 15 && s->top == 21 && s->width == 292 && s->height == 99)
        return &heavy_helmet;
    return NULL;
}

// Height, outer edge and inner edge in pixels on the left half of the sight.
static const int aperture[][3] = {
    {22, 68, 160}, {31, 68, 160}, {32, 33, 160},  {43, 20, 160},  {53, 17, 160},  {66, 18, 160},
    {84, 21, 160}, {95, 28, 160}, {105, 42, 160}, {105, 42, 142}, {110, 47, 134}, {117, 75, 114},
};

bool cockpit_on_sight(float u, float v)
{
    float x = 320 * fminf(u, 1 - u), y = v * 200;
    for (unsigned i = 1; i < SDL_arraysize(aperture); i++) {
        const int *a = aperture[i - 1], *b = aperture[i];
        if (y >= a[0] && y < b[0]) {
            float t = (y - a[0]) / (b[0] - a[0]);
            return x >= a[1] + (b[1] - a[1]) * t && x <= a[2] + (b[2] - a[2]) * t;
        }
    }
    return false;
}

Plane plane(Vec center, float yaw, float tilt)
{
    float a = yaw * SDL_PI_F / 180, b = tilt * SDL_PI_F / 180;
    float s = sinf(a), c = cosf(a), t = sinf(b), h = cosf(b);
    return (Plane){center, {c, 0, -s}, {s * t, h, c * t}, {-s * h, t, -c * h}};
}

static float dot(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Vec add(Vec a, float scale, Vec b)
{
    return (Vec){a.x + scale * b.x, a.y + scale * b.y, a.z + scale * b.z};
}

static Vec point(Plane p, float x, float y, float depth)
{
    return add(add(add(p.center, x, p.right), y, p.up), depth, p.normal);
}

Plane instrument_plane(const Instrument *d)
{
    return plane(d->center, d->yaw, d->tilt);
}

Plane detail(Plane p, float x, float y, float degrees)
{
    float a = degrees * SDL_PI_F / 180, c = cosf(a), s = sinf(a);
    Vec zero = {0};
    return (Plane){point(p, x, y, 0), add(add(zero, c, p.right), s, p.up),
                   add(add(zero, c, p.up), -s, p.right), p.normal};
}

typedef struct {
    Vec position, color;
    float u, v; // u is -1 for painted faces, -2 for glowing lines, and 2 more for gaps
} Vertex;

static struct {
    GLuint program, array, buffer;
    Vertex *vertices;
    // Each part ends where the next one starts: sight, cockpit, helmet, screens.
    int count, sight, cockpit, worn;
    Instrument screens[INSTRUMENTS];
    const Helmet *helmet;
    bool ready;
} mesh;

bool cockpit_point(const float origin[3], const float direction[3], const float head[3],
                   const Suit *suit, float *x, float *y)
{
    bool cockpit = suit->style == STYLE_COCKPIT;
    const Instrument *mounts = cockpit ? mesh.helmet->mounts : mesh.screens;
    float k = 1000 / (cockpit ? suit->cockpit : 1);
    Vec o = {k * origin[0], k * origin[1], k * origin[2]};
    if (!cockpit)
        o = add(o, -k, (Vec){head[0], head[1], head[2]});
    Vec ray = {direction[0], direction[1], direction[2]};
    float nearest = INFINITY;
    for (unsigned i = 0; i < INSTRUMENTS; i++) {
        const Instrument *d = &mounts[i];
        Plane p = instrument_plane(d);
        Vec from = add(o, -1, p.center);
        float slope = dot(ray, p.normal);
        if (slope >= 0)
            continue;
        float distance = -dot(from, p.normal) / slope;
        if (distance <= 0 || distance >= nearest)
            continue;
        Vec hit = add(from, distance, ray);
        float u = 0.5f + dot(hit, p.right) / d->width;
        float v = 0.5f - dot(hit, p.up) / d->height;
        if (u < 0 || u > 1 || v < 0 || v > 1)
            continue;
        nearest = distance;
        *x = (d->left + u * (d->right - d->left)) / 320;
        *y = (d->top + v * (d->bottom - d->top)) / 200;
    }
    return nearest < INFINITY;
}

static void triangle(Vertex a, Vertex b, Vertex c)
{
    if (!mesh.vertices) {
        mesh.count += 3;
        return;
    }
    mesh.vertices[mesh.count++] = a;
    mesh.vertices[mesh.count++] = b;
    mesh.vertices[mesh.count++] = c;
}

static void quad(Vertex a, Vertex b, Vertex c, Vertex d)
{
    triangle(a, b, c);
    triangle(a, c, d);
}

static Vec color_of(unsigned rgb)
{
    return (Vec){(rgb >> 16) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f};
}

/* A chamfered casting with a bevel catching the light along the front. */
void plate(Plane p, float x, float y, float w, float h, float front, float thickness, float cut,
           float bevel, unsigned rgb)
{
    Vec color = color_of(rgb);
    Vertex rim[3][8];
    for (int j = 0; j < 3; j++) {
        float inset = j == 2 ? bevel : 0;
        float a = w / 2 - inset, b = h / 2 - inset, k = cut - inset * 0.5f;
        float z = front - (j == 0 ? thickness : j == 1 ? bevel : 0);
        const float corners[8][2] = {{-a + k, b}, {a - k, b},   {a, b - k},   {a, -b + k},
                                     {a - k, -b}, {-a + k, -b}, {-a, -b + k}, {-a, b - k}};
        for (int i = 0; i < 8; i++) {
            Vec v = point(p, x + corners[i][0], y + corners[i][1], z);
            rim[j][i] = (Vertex){v, color, -1, 0};
        }
    }
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 8; i++) {
            int k = (i + 1) % 8;
            quad(rim[j][i], rim[j][k], rim[j + 1][k], rim[j + 1][i]);
        }
    for (int i = 1; i < 7; i++) {
        triangle(rim[2][0], rim[2][i], rim[2][i + 1]);
        triangle(rim[0][0], rim[0][i + 1], rim[0][i]);
    }
}

void bolt(Plane p, float x, float y, float z)
{
    plate(p, x, y, 17, 17, z + 1, 3, 5, 1, SEAL);
    plate(p, x, y, 12, 12, z + 4, 4, 4, 2, STEEL);
    plate(p, x, y, 7, 2, z + 5, 2, 1, 0.5f, SEAL);
}

/* Sweep a closed, six-sided section around the visor or a circular fitting. */
void arc(Plane p, float rx, float ry, float start, float end, float width, float front,
         float thickness, float bevel, unsigned rgb)
{
    const float offsets[] = {0, 0, bevel, width - bevel, width, width};
    const float depths[] = {thickness, bevel, 0, 0, bevel, thickness};
    Vec color = color_of(rgb);
    int steps = (int)ceilf((end - start) / (rx > 250 ? 3 : 8));
    Vertex section[2][6];
    for (int i = 0; i <= steps; i++) {
        float angle = (start + (end - start) * i / steps) * SDL_PI_F / 180;
        float c = cosf(angle), s = sinf(angle);
        Vertex *next = section[i % 2], *last = section[1 - i % 2];
        for (int j = 0; j < 6; j++) {
            Vec v = point(p, c * (rx + offsets[j]), s * (ry + offsets[j]), front - depths[j]);
            next[j] = (Vertex){v, color, -1, 0};
        }
        if (i)
            for (int j = 0; j < 6; j++) {
                int k = (j + 1) % 6;
                quad(last[j], last[k], next[k], next[j]);
            }
        if ((!i || i == steps) && end - start < 360)
            for (int j = 1; j < 5; j++)
                triangle(next[0], next[j], next[j + 1]);
    }
}

static Vertex pixel(Vec pos, float x, float y)
{
    return (Vertex){pos, {0, 0, 0}, x / 320, 1 - y / 200};
}

static void display(int index)
{
    const Instrument *d = &mesh.helmet->mounts[index];
    Plane p = instrument_plane(d);
    float w = d->width, h = d->height;
    mesh.helmet->housing(index, p, w, h);
    plate(p, 0, 0, w + 17, h + 17, -2, 10, 9, 4, SEAL);
    quad(pixel(point(p, -w / 2, h / 2, 0), d->left, d->top),
         pixel(point(p, w / 2, h / 2, 0), d->right, d->top),
         pixel(point(p, w / 2, -h / 2, 0), d->right, d->bottom),
         pixel(point(p, -w / 2, -h / 2, 0), d->left, d->bottom));
}

/* The opening common to the helmet paintings. Leave the painted rim off the
   distant sight, including the notch for the raised weapon indicator. */
static void sight(Plane p, float pixel_width, float pixel_height)
{
    for (int side = 0; side < 2; side++) {
        Vertex last[2];
        for (unsigned i = 0; i < SDL_arraysize(aperture); i++) {
            Vertex next[2];
            for (int j = 0; j < 2; j++) {
                int x = aperture[i][j + 1], y = aperture[i][0];
                if (side)
                    x = 320 - x;
                next[j] = pixel(point(p, x * pixel_width, -y * pixel_height, 0), x, y);
            }
            if (i && aperture[i][0] != aperture[i - 1][0])
                quad(last[0], last[1], next[1], next[0]);
            memcpy(last, next, sizeof last);
        }
    }
}

/* The crown and collar bend back from the visor. Overlap the seals under
   adjacent plates and leave the sides open for peripheral vision. */
static void surround(void)
{
    for (int i = -9; i <= 9; i++) {
        float angle = 360.f / 19 * i, s = sinf(angle * SDL_PI_F / 180),
              c = cosf(angle * SDL_PI_F / 180);
        if (abs(i) >= 6)
            plate(plane((Vec){1275 * s, 0, 1275 * c}, angle, 0), 0, -44, 558, 1612, -31, 99, 34, 17,
                  SEAL);
        for (int j = -1; j <= 1; j += 2) {
            // A continuous liner overlaps the returns of the shoulder plates.
            Plane seam = plane((Vec){1275 * s, j > 0 ? 994 : -1078, 1275 * c}, angle, 0);
            plate(seam, 0, 0, 562, 819, -26, 91, 27, 14, SEAL);
            Plane p = plane((Vec){728 * s, j > 0 ? 866 : -1000, 728 * c}, angle, -j * 58);
            plate(p, 0, 0, 480, 890, -118, 184, 45, 21, SEAL);
            plate(p, 0, 0, 294, 635, -57, 144, 31, 16, RUBBER);
            plate(p, 0, j * 46, 206, 405, -44, 27, 42, 13, FRAME);
            plate(p, 0, j * 46, 175, 365, -36, 27, 35, 10, SEAL);
            for (int k = -3; k <= 3; k++)
                plate(p, 0, j * 46 + k * 43, 150, 32, -23, 18, 8, 7, RUBBER);
            plate(p, 0, j * 277, 181, 64, -27, 62, 20, 10, mesh.helmet->trim);
            bolt(p, 0, j * 277, -27);
        }
    }
}

// Stencil on the rangefinder cover.
void nameplate(Plane p)
{
    static const char *const rows[] = {
        "#   #  ####          #####", " # #   #   #         #    ", "  #    #   #         #    ",
        "  #    ####   #####  #### ", " # #   # #               #", " # #   #  #              #",
        "#   #  #   #         #### ",
    };
    plate(p, 0, 149, 220, 88, 0, 48, 20, 7, FRAME);
    plate(p, 0, 149, 192, 67, 5, 11, 11, 4, SEAL);
    for (unsigned y = 0; y < SDL_arraysize(rows); y++)
        for (int x = 0; rows[y][x]; x++)
            if (rows[y][x] == '#') {
                Vertex corners[4];
                for (int i = 0; i < 4; i++) {
                    Vec pos = point(p, 6 * (x + (i == 1 || i == 2)) - 78,
                                    170 - 6 * ((int)y + (i >= 2)), 6);
                    corners[i] = (Vertex){pos, {0.83f, 0.79f, 0.69f}, -1, 0};
                }
                quad(corners[0], corners[1], corners[2], corners[3]);
            }
}

/* Close the centre of the segmented crown and collar. The outer lip
   overlaps the ribs so that leaning cannot open a view through a seam. */
static void cap(int side)
{
    Plane p = plane((Vec){0, side > 0 ? 1160 : -1294, 0}, 0, -side * 90);
    plate(p, 0, 0, 1480, 1480, -55, 190, 424, 38, SEAL);
    plate(p, 0, 0, 1070, 1070, -20, 86, 318, 24, mesh.helmet->trim);
    plate(p, 0, 0, 944, 944, 10, 78, 276, 27, FRAME);
    plate(p, 0, 0, 792, 792, 25, 52, 234, 18, SEAL);
    if (side > 0) {
        for (int i = -4; i <= 4; i++)
            plate(p, 0, 78 * i, 705 - 24 * i * i, 69, 48, 46, 22, 16, RUBBER);
    } else {
        // Stepped coupling at the neck of the suit.
        for (int i = 0; i < 4; i++) {
            float w = 736 - 110 * i;
            plate(p, 0, 0, w, w, 44 + 19 * i, 40, w * .29f, 14,
                  i == 0 ? mesh.helmet->trim : RUBBER);
            plate(p, 0, 0, w - 61, w - 61, 48 + 19 * i, 21, (w - 61) * .29f, 7, SEAL);
        }
    }
    for (int i = -1; i <= 1; i += 2)
        for (int j = -1; j <= 1; j += 2)
            bolt(p, i * 307, j * 307, 10);
}

static Vec on_ring(Ring r, float degrees)
{
    float a = degrees * SDL_PI_F / 180, c = cosf(a), s = sinf(a), e = 2 / r.corner;
    return (Vec){copysignf(r.width * powf(fabsf(c), e), c),
                 copysignf((s > 0 ? r.up : r.down) * powf(fabsf(s), e), s), r.z};
}

void loft(const Ring *rings, const unsigned *colors, int bands)
{
    enum { STEPS = 96 };
    for (int i = 0; i < bands * STEPS; i++) {
        Ring a = rings[i / STEPS], b = rings[i / STEPS + 1];
        Vec color = color_of(colors[i / STEPS]);
        float from = 360.f * (i % STEPS) / STEPS, to = 360.f * (i % STEPS + 1) / STEPS;
        quad((Vertex){on_ring(a, from), color, -1, 0}, (Vertex){on_ring(a, to), color, -1, 0},
             (Vertex){on_ring(b, to), color, -1, 0}, (Vertex){on_ring(b, from), color, -1, 0});
    }
}

static Vec unit(Vec v)
{
    Vec zero = {0};
    return add(zero, 1 / sqrtf(dot(v, v)), v);
}

Plane between(Ring a, Ring b, float degrees)
{
    Vec front = on_ring(a, degrees), rear = on_ring(b, degrees), zero = {0};
    Vec x = unit(add(add(on_ring(a, degrees + 2), 1, on_ring(b, degrees + 2)), -1,
                     add(on_ring(a, degrees - 2), 1, on_ring(b, degrees - 2))));
    Vec y = add(rear, -1, front);
    y = unit(add(y, -dot(x, y), x));
    Vec n = {x.y * y.z - x.z * y.y, x.z * y.x - x.x * y.z, x.x * y.y - x.y * y.x};
    Vec center = add(add(zero, 0.5f, front), 0.5f, rear);
    return (Plane){center, x, y, dot(n, center) > 0 ? add(zero, -1, n) : n};
}

void pads(Ring a, Ring b, float start, float end, float step, float width, float height,
          float front, float cut, unsigned rgb)
{
    for (float angle = start; angle <= end; angle += step)
        plate(between(a, b, angle), 0, 0, width, height, front, front + 6, cut, cut / 2, rgb);
}

/* The screens float 2.5 m away, where both eyes meet without effort. A pixel
   covers the same angle on all of them. The lower ones stay below the sight. */
static void place_screens(void)
{
    static const struct {
        float yaw, pitch;
    } at[INSTRUMENTS] = {[BROW] = {0, 25},          [ZOOM] = {0, 25},    [TARGET] = {0, 25},
                         [WEAPON] = {0, -29.5f},    [MAP] = {0, -29.5f}, [COMM] = {-26.5f, -29.5f},
                         [STATUS] = {26.5f, -29.5f}};
    const float distance = 2500, across = 9.4f, down = across * 1.2f;
    for (int i = 0; i < INSTRUMENTS; i++) {
        const Instrument *from = &mesh.helmet->mounts[i];
        // These share the plane of the instrument next to them.
        const Instrument *base = i == ZOOM || i == TARGET ? &mesh.helmet->mounts[BROW]
                                 : i == WEAPON            ? &mesh.helmet->mounts[MAP]
                                                          : from;
        float a = at[i].yaw * SDL_PI_F / 180, b = at[i].pitch * SDL_PI_F / 180;
        Vec center = {distance * sinf(a) * cosf(b), distance * sinf(b),
                      distance * cosf(a) * cosf(b)};
        Plane p = plane(center, at[i].yaw, -at[i].pitch);
        float x = (from->left + from->right - base->left - base->right) / 2.f;
        float y = (from->top + from->bottom - base->top - base->bottom) / 2.f;
        Instrument *to = &mesh.screens[i];
        *to = *from;
        to->center = point(p, x * across, -y * down, 0);
        to->yaw = at[i].yaw;
        to->tilt = -at[i].pitch;
        to->width = (from->right - from->left) * across;
        to->height = (from->bottom - from->top) * down;
    }
}

/* From the panel to a screen */
static Vec on_screen(const Instrument *d, float x, float y)
{
    return point(instrument_plane(d), ((x - d->left) / (d->right - d->left) - 0.5f) * d->width,
                 (0.5f - (y - d->top) / (d->bottom - d->top)) * d->height, 0);
}

static void line(const Instrument *d, float left, float top, float right, float bottom)
{
    Vec color = color_of(mesh.helmet->glow);
    quad((Vertex){on_screen(d, left, top), color, -2, 0},
         (Vertex){on_screen(d, right, top), color, -2, 0},
         (Vertex){on_screen(d, right, bottom), color, -2, 0},
         (Vertex){on_screen(d, left, bottom), color, -2, 0});
}

/* Brackets just outside the corners of the large screens */
static void brackets(const Instrument *d, const Piece *s)
{
    const float gap = 1.2f, thick = 0.6f, length = 9;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            float x = i ? s->right + gap : s->left - gap, y = j ? s->bottom + gap : s->top - gap;
            float in = i ? -length : length, out = j ? -length : length;
            line(d, fminf(x, x + in), y - thick / 2, fmaxf(x, x + in), y + thick / 2);
            line(d, x - thick / 2, fminf(y, y + out), x + thick / 2, fmaxf(y, y + out));
        }
}

static void screens(void)
{
    place_screens();
    for (int i = 0; i < INSTRUMENTS; i++) {
        const Instrument *d = &mesh.screens[i];
        // The cursor may cross the gaps between the pieces.
        const float gap = 2 * 320;
        quad(pixel(on_screen(d, d->left, d->top), d->left + gap, d->top),
             pixel(on_screen(d, d->right, d->top), d->right + gap, d->top),
             pixel(on_screen(d, d->right, d->bottom), d->right + gap, d->bottom),
             pixel(on_screen(d, d->left, d->bottom), d->left + gap, d->bottom));
        for (const Piece *s = mesh.helmet->pieces; s->right; s++) {
            // A piece may continue on the next screen, such as the zoom buttons.
            int left = SDL_max(s->left, d->left), right = SDL_min(s->right, d->right);
            int top = SDL_max(s->top, d->top), bottom = SDL_min(s->bottom, d->bottom);
            if (left >= right || top >= bottom)
                continue;
            quad(pixel(on_screen(d, left, top), left, top),
                 pixel(on_screen(d, right, top), right, top),
                 pixel(on_screen(d, right, bottom), right, bottom),
                 pixel(on_screen(d, left, bottom), left, bottom));
            if (bottom - top > 40)
                brackets(d, s);
        }
    }
}

/* A corrugated line runs up each exchanger. Sweep the rings normal
   to an elliptical bend so the ends go back into the fittings. */
void hose(Plane p, float x)
{
    enum { SIDES = 12, STEPS = 80 };
    Vertex rings[2][SIDES];
    for (int i = 0; i <= STEPS; i++) {
        float a = SDL_PI_F * i / STEPS;
        float y = -425 * cosf(a), z = 167 * sinf(a);
        float dy = 425 * sinf(a), dz = 167 * cosf(a), length = hypotf(dy, dz);
        int end = SDL_min(i, STEPS - i);
        float radius = end < 7 ? 44 : end < 10 ? 38 : i % 2 ? 31 : 35;
        Vec color = color_of(end < 7 ? STEEL : end < 10 ? BRASS : FRAME);
        Vertex *ring = rings[i % 2], *last = rings[1 - i % 2];
        for (int j = 0; j < SIDES; j++) {
            float b = 2 * SDL_PI_F * j / SIDES, r = radius * sinf(b) / length;
            Vec v = point(p, x + radius * cosf(b), y + 22 - r * dz, z + r * dy);
            ring[j] = (Vertex){v, color, -1, 0};
        }
        if (i)
            for (int j = 0; j < SIDES; j++) {
                int k = (j + 1) % SIDES;
                quad(last[j], last[k], ring[k], ring[j]);
            }
    }
    for (int i = -1; i <= 1; i += 2) {
        plate(p, x, 22 + i * 425, 148, 166, 12, 144, 43, 16, ARMOUR);
        plate(p, x, 22 + i * 425, 118, 128, 24, 53, 38, 9, SEAL);
    }
}

static const char vertex[] =
    "layout(location=0) in vec3 position;\n"
    "layout(location=1) in vec3 paint;\n"
    "layout(location=2) in vec2 uv;\n"
    "uniform vec3 origin;\n"
    "uniform mat3 axes;\n"
    "uniform vec4 window;\n"
    "out vec3 local, base;\n"
    "out vec2 at;\n"
    "void main() {\n"
    "    local = position; base = paint; at = uv;\n"
    "    vec3 p = position * 0.001;\n"
    "    vec3 v = (p - origin) * axes;\n"
    "    float z = -v.z;\n"
    // Infinite far plane, near plane at 3 cm.
    "    gl_Position = vec4(v.xy * window.xy + z * window.zw, z - 0.06, z);\n"
    "}\n";

static const char fragment[] =
    "in vec3 local, base;\n"
    "in vec2 at;\n"
    "out vec4 result;\n"
    "uniform vec3 origin;\n"
    "uniform float detail;\n" // Finer in a close helmet
    "uniform bool screens;\n"
    "void main() {\n"
    "    if (at.x < -1.5) { result = vec4(base, 1.0) * 0.8; return; }\n"
    "    if (at.x > 1.5) {\n" // Only the cursor
    "        vec2 uv = at - vec2(2.0, 0.0);\n"
    "        result = panel_pixel(uv);\n"
    "        if (distance(result, texture(panel, uv)) < 0.02) discard;\n"
    "        return;\n"
    "    }\n"
    "    if (at.x >= 0.0) {\n"
    "        result = panel_pixel(at);\n"
    "        if (!screens) return;\n"
    // Dark parts let some of the world through. Lines fade out before they
    // get too thin to draw.
    "        float bright = max(result.r, max(result.g, result.b));\n"
    "        float row = at.y * 400.0;\n"
    "        float lines = 0.07 * (1.0 - smoothstep(0.2, 0.5, fwidth(row)));\n"
    "        float solid = mix(0.76, 0.96, smoothstep(0.03, 0.35, bright));\n"
    "        solid *= 1.0 - lines * (0.5 + 0.5 * cos(6.2832 * row));\n"
    "        result = result * solid + vec4(0.01, 0.035, 0.045, 0.0) * result.a;\n"
    "        return;\n"
    "    }\n"
    "    vec3 n = normalize(cross(dFdx(local), dFdy(local)));\n"
    "    vec3 v = normalize(origin - local * 0.001);\n"
    "    if (dot(n,v) < 0.0) n = -n;\n"
    "    vec3 light = normalize(vec3(-0.4, 0.85, 0.6));\n"
    "    float shine = pow(max(dot(n,normalize(light+v)),0.0),24.0);\n"
    "    float rim = pow(1.0 - clamp(dot(v,n),0.0,1.0),3.0);\n"
    "    vec3 rgb = base * (0.65 + 0.9*max(dot(light,n),0.0));\n"
    "    rgb += vec3(0.7,0.87,1.0) * (shine * 0.3 + rim * 0.15);\n"
    "    float grain = fract(52.982 * fract(dot(floor(local * 0.36 * "
    "detail),vec3(0.067,0.0058,0.39))));\n"
    "    float shade = smoothstep(0.34,1.0,local.z*0.001*detail);\n"
    "    rgb *= (0.62 + 0.38*shade) * (0.91 + 0.18*grain);\n"
    "    rgb += base * 0.3 * max(0.0,dot(n,normalize(vec3(0.55,0.12,-0.6))));\n"
    "    if (max(base.r, base.b) > 0.99) rgb = base;\n"
    "    result = vec4(rgb,1.0);\n"
    "}\n";

static void build(const Scene *s, float distance, float pixel, float aspect)
{
    float w = pixel * 1000, h = w * aspect;
    Vec corner = {-(s->left + s->width / 2.f) * w, (s->top + s->height / 2.f) * h, 1000 * distance};
    sight(plane(corner, 0, 0), w, h);
    mesh.sight = mesh.count;
    surround();
    cap(1);
    cap(-1);
    mesh.helmet->shell(mesh.helmet->mounts);
    for (unsigned i = 0; i < INSTRUMENTS; i++)
        display(i);
    mesh.cockpit = mesh.count;
    mesh.helmet->worn();
    mesh.worn = mesh.count;
    screens();
}

bool cockpit_prepare(const Frame *frame, float distance, float pixel, float aspect)
{
    const Scene *s = &frame->scenes[0];
    const Helmet *helmet = helmet_of(frame);
    if (!helmet)
        return false;
    if (mesh.helmet == helmet)
        return mesh.ready;
    // Changing suits also changes the sight's centre and pixel scale.
    mesh.helmet = helmet;
    mesh.ready = false;
    if (!mesh.program)
        mesh.program = gl_program(render_panel_source, vertex, fragment);
    if (!mesh.program)
        return false;
    // Count first, then fill one static buffer shared by both eyes.
    mesh.count = 0;
    build(s, distance, pixel, aspect);
    mesh.vertices = SDL_malloc(mesh.count * sizeof(Vertex));
    if (!mesh.vertices)
        return false;
    mesh.count = 0;
    build(s, distance, pixel, aspect);
    if (!mesh.array)
        glGenVertexArrays(1, &mesh.array);
    glBindVertexArray(mesh.array);
    if (!mesh.buffer)
        glGenBuffers(1, &mesh.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.buffer);
    glBufferData(GL_ARRAY_BUFFER, mesh.count * sizeof(Vertex), mesh.vertices, GL_STATIC_DRAW);
    SDL_free(mesh.vertices);
    mesh.vertices = NULL;
    for (int i = 0; i < 3; i++)
        glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), NULL);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          (void *)offsetof(Vertex, color));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, u));
    mesh.ready = glGetError() == GL_NO_ERROR;
    return mesh.ready;
}

void cockpit_quit(void)
{
    glDeleteBuffers(1, &mesh.buffer);
    glDeleteVertexArrays(1, &mesh.array);
    glDeleteProgram(mesh.program);
    memset(&mesh, 0, sizeof mesh);
}

static void draw_part(const Eye *eye, float size, GLuint panel, int first, int end)
{
    const float *e = eye->position;
    GLuint p = mesh.program;
    glUniformMatrix3fv(glGetUniformLocation(p, "axes"), 1, GL_FALSE, eye->axes[0]);
    // Moving the eye instead of the cockpit also scales the near plane.
    glUniform3f(glGetUniformLocation(p, "origin"), e[0] / size, e[1] / size, e[2] / size);
    render_draw_panel(p, panel, GL_TRIANGLES, first, end - first);
}

/* The eye as the head sees it, with z forward like the suit */
static Eye in_head(const Eye *eye, const Eye *head)
{
    Eye out = *eye;
    for (int i = 0; i < 3; i++) {
        float sign = i == 2 ? -1 : 1;
        out.position[i] = 0;
        for (int j = 0; j < 3; j++) {
            out.position[i] += sign * (eye->position[j] - head->position[j]) * head->axes[i][j];
            out.axes[j][i] = 0;
            for (int k = 0; k < 3; k++)
                out.axes[j][i] += sign * eye->axes[j][k] * head->axes[i][k];
        }
    }
    return out;
}

void cockpit_draw(const Eye *eye, const Eye *head, const float window[4], GLuint panel,
                  const Suit *suit)
{
    GLuint p = mesh.program;
    glUseProgram(p);
    glUniform4fv(glGetUniformLocation(p, "window"), 1, window);
    GLint detail = glGetUniformLocation(p, "detail"), floating = glGetUniformLocation(p, "screens");
    glUniform1f(detail, 1);
    glUniform1i(floating, false);
    glBindVertexArray(mesh.array);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    draw_part(eye, 1, panel, 0, mesh.sight);
    if (suit->style == STYLE_COCKPIT)
        draw_part(eye, suit->cockpit, panel, mesh.sight, mesh.cockpit);
    else {
        // The helmet travels with the head. Its neck may not turn, though.
        Eye worn = *eye, turned = in_head(eye, head);
        for (int i = 0; i < 3; i++)
            worn.position[i] -= head->position[i];
        // The sight is behind the helmet and the screens, whatever its depth.
        glClear(GL_DEPTH_BUFFER_BIT);
        glUniform1f(detail, 6);
        draw_part(suit->style == STYLE_HEAD ? &turned : &worn, 1, panel, mesh.cockpit, mesh.worn);
        glUniform1i(floating, true);
        draw_part(&worn, 1, panel, mesh.worn, mesh.count);
    }
    glDisable(GL_DEPTH_TEST);
}
