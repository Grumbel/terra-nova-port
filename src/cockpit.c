/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "cockpit.h"
#include "glutil.h"
#include <math.h>

/* The XR-5 helmet. Dimensions in millimetres. Each instrument has a piece of
   the live 320 x 200 picture and a mounting plane facing the pilot. */
typedef struct {
    float x, y, z;
} Vec;

typedef struct {
    Vec center;
    float yaw, tilt; // Degrees towards the middle and up
    float width, height;
    int left, top, right, bottom;
} Instrument;

enum { BROW, ZOOM, TARGET, WEAPON, MAP, COMM, STATUS };
static const Instrument instruments[] = {
    [BROW] = {{0, 509, 1000}, 0, -22, 1430, 126, 17, 0, 303, 21},
    [ZOOM] = {{-583, 424, 1040}, 0, -22, 250, 60, 17, 21, 67, 31},
    [TARGET] = {{583, 424, 1040}, 0, -22, 250, 60, 253, 21, 303, 31},
    [WEAPON] = {{0, -397, 1026}, 0, 22, 172, 92, 145, 112, 175, 127},
    [MAP] = {{0, -633, 943}, 0, 24, 418, 374, 111, 127, 209, 200},
    [COMM] = {{-518, -594, 808}, -32, 24, 473, 404, 0, 121, 111, 200},
    [STATUS] = {{518, -594, 808}, 32, 24, 473, 404, 209, 121, 320, 200},
};

// Height, outer edge and inner edge in pixels on the left half of the sight.
static const int aperture[][3] = {
    {22, 68, 160}, {31, 68, 160}, {32, 33, 160},  {43, 20, 160},  {53, 17, 160},  {66, 18, 160},
    {84, 21, 160}, {95, 28, 160}, {105, 42, 160}, {105, 42, 142}, {110, 47, 134}, {118, 75, 114},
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

typedef struct {
    Vec center, right, up, normal;
} Plane;

static Plane plane(Vec center, float yaw, float tilt)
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

bool cockpit_point(const float origin[3], const float direction[3], float *x, float *y)
{
    Vec o = {1000 * origin[0], 1000 * origin[1], 1000 * origin[2]};
    Vec ray = {direction[0], direction[1], direction[2]};
    float nearest = INFINITY;
    for (unsigned i = 0; i < SDL_arraysize(instruments); i++) {
        const Instrument *d = &instruments[i];
        Plane p = plane(d->center, d->yaw, d->tilt);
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

typedef struct {
    Vec position, color;
    float u, v; // u < 0 for painted faces
} Vertex;

static struct {
    GLuint program, array, buffer;
    Vertex *vertices;
    int count;
    bool tried, ready;
} mesh;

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

enum {
    SEAL = 0x0d1319,
    RUBBER = 0x1e272c,
    FRAME = 0x34424a,
    STEEL = 0x76868b,
    ARMOUR = 0x33564b,
    PAINT = 0x476d5c,
    BRASS = 0xd39342,
    OPTIC = 0x678eff
};

/* A chamfered casting with a bevel catching the light along the front. */
static void plate(Plane p, float x, float y, float w, float h, float front, float thickness,
                  float cut, float bevel, unsigned rgb)
{
    Vec color = {(rgb >> 16) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f};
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

static void bolt(Plane p, float x, float y, float z)
{
    plate(p, x, y, 17, 17, z + 1, 3, 5, 1, SEAL);
    plate(p, x, y, 12, 12, z + 4, 4, 4, 2, STEEL);
    plate(p, x, y, 7, 2, z + 5, 2, 1, 0.5f, SEAL);
}

static Vertex pixel(Vec pos, float x, float y)
{
    return (Vertex){pos, {0, 0, 0}, x / 320, 1 - y / 200};
}

static void display(int index)
{
    const Instrument *d = &instruments[index];
    Plane p = plane(d->center, d->yaw, d->tilt);
    float w = d->width, h = d->height;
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
    for (int i = -4; i <= 4; i++) {
        float angle = 19 * i, s = sinf(angle * SDL_PI_F / 180), c = cosf(angle * SDL_PI_F / 180);
        for (int j = -1; j <= 1; j += 2) {
            Plane p = plane((Vec){728 * s, j > 0 ? 866 : -1000, 728 * c}, angle, -j * 58);
            plate(p, 0, 0, 480, 890, -118, 184, 45, 21, SEAL);
            plate(p, 0, 0, 294, 635, -57, 144, 31, 16, RUBBER);
            plate(p, 0, j * 46, 206, 405, -44, 27, 42, 13, FRAME);
            plate(p, 0, j * 46, 175, 365, -36, 27, 35, 10, SEAL);
            for (int k = -3; k <= 3; k++)
                plate(p, 0, j * 46 + k * 43, 150, 32, -23, 18, 8, 7, RUBBER);
            plate(p, 0, j * 277, 181, 64, -27, 62, 20, 10, ARMOUR);
            bolt(p, 0, j * 277, -27);
        }
    }
}

// Stencil on the rangefinder cover.
static void nameplate(Plane p)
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

static void shell(void)
{
    surround();
    Plane brow = plane(instruments[BROW].center, 0, -22);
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
    Plane chin = plane(instruments[MAP].center, 0, 24);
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
    "uniform sampler2D panel;\n"
    "uniform vec3 origin;\n"
    "void main() {\n"
    "    if (at.x >= 0.0) { result = texture(panel, at); return; }\n"
    "    vec3 n = normalize(cross(dFdx(local), dFdy(local)));\n"
    "    vec3 v = normalize(origin - local * 0.001);\n"
    "    if (dot(n,v) < 0.0) n = -n;\n"
    "    vec3 light = normalize(vec3(-0.4, 0.85, 0.6));\n"
    "    float shine = pow(max(dot(n,normalize(light+v)),0.0),24.0);\n"
    "    float rim = pow(1.0 - clamp(dot(v,n),0.0,1.0),3.0);\n"
    "    vec3 rgb = base * (0.65 + 0.9*max(dot(light,n),0.0));\n"
    "    rgb += vec3(0.7,0.87,1.0) * (shine * 0.3 + rim * 0.15);\n"
    "    float grain = fract(52.982 * fract(dot(floor(local * 0.36),vec3(0.067,0.0058,0.39))));\n"
    "    float shade = smoothstep(0.34,1.0,local.z*0.001);\n"
    "    rgb *= (0.62 + 0.38*shade) * (0.91 + 0.18*grain);\n"
    "    rgb += base * 0.3 * max(0.0,dot(n,normalize(vec3(0.55,0.12,-0.6))));\n"
    "    if (base.b > 0.99) rgb = base;\n"
    "    result = vec4(rgb,1.0);\n"
    "}\n";

static void build(const Scene *s, float distance, float pixel, float aspect)
{
    float w = pixel * 1000, h = w * aspect;
    Vec corner = {-(s->left + s->width / 2.f) * w, (s->top + s->height / 2.f) * h, 1000 * distance};
    sight(plane(corner, 0, 0), w, h);
    shell();
    for (unsigned i = 0; i < SDL_arraysize(instruments); i++)
        display(i);
}

bool cockpit_prepare(const Frame *frame, float distance, float pixel, float aspect)
{
    const Scene *s = &frame->scenes[0];
    if (frame->picture.width != 320 || frame->picture.height != 200 || s->left != 12 ||
        s->top != 21 || s->width != 296 || s->height != 99)
        return false;
    if (mesh.tried)
        return mesh.ready;
    mesh.tried = true;
    mesh.program = gl_program("", vertex, fragment);
    if (!mesh.program)
        return false;
    // Count first, then fill one static buffer shared by both eyes.
    build(s, distance, pixel, aspect);
    mesh.vertices = SDL_malloc(mesh.count * sizeof(Vertex));
    if (!mesh.vertices)
        return false;
    mesh.count = 0;
    build(s, distance, pixel, aspect);
    glGenVertexArrays(1, &mesh.array);
    glBindVertexArray(mesh.array);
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

void cockpit_draw(const Eye *eye, const float window[4], GLuint panel)
{
    GLuint p = mesh.program;
    glUseProgram(p);
    glUniform3fv(glGetUniformLocation(p, "origin"), 1, eye->position);
    glUniformMatrix3fv(glGetUniformLocation(p, "axes"), 1, GL_FALSE, eye->axes[0]);
    glUniform4fv(glGetUniformLocation(p, "window"), 1, window);
    glBindVertexArray(mesh.array);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    render_draw_panel(panel, glGetUniformLocation(p, "panel"), GL_TRIANGLES, mesh.count);
    glDisable(GL_DEPTH_TEST);
}
