/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "render.h"
#include "glutil.h"
#include <math.h>

enum { UNIT_PALETTE, UNIT_TABLES, UNIT_PIXELS, UNIT_CELLS };
enum { CHUNK = 32, FINE_CHUNKS = 16, COARSE_CHUNKS = 8 };

static const float near_z = 0.02f, far_z = 2000;

/* Colors are numbers up to the end, as in the game: a texel goes through the
   tables for light and haze and then the palette. Filtering comes last. */
static const char common[] =
    "uniform usampler2D palette;\n"
    "uniform usampler2D tables;\n"
    "vec3 color(uint index)\n"
    "{\n"
    "    return vec3(texelFetch(palette, ivec2(index, 0), 0).rgb) / 255.0;\n"
    "}\n"
    "uint look_up(int table, uint index)\n"
    "{\n"
    "    return table < 0 ? index : texelFetch(tables, ivec2(index, table), 0).r;\n"
    "}\n"
    "uniform vec4 window;\n" // Scale and offset of the view in the picture
    "uniform vec2 depth_range;\n"
    "vec4 project(vec3 p)\n"
    "{\n"
    "    float n = depth_range.x, f = depth_range.y;\n"
    "    return vec4(p.xy * window.xy + p.z * window.zw,\n"
    "                p.z * (f + n) / (f - n) - 2.0 * f * n / (f - n), p.z);\n"
    "}\n";

static const char quad_vertex[] =
    "out vec2 at;\n"
    "void main()\n"
    "{\n"
    "    at = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "    gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

/* The clouds are a plane over the camera with one texel per cell. */
static const char sky_fragment[] =
    "in vec2 at;\n"
    "out vec4 result;\n"
    "uniform usampler2D pixels;\n"
    "uniform mat3 to_world;\n"
    "uniform vec3 camera;\n" // Row, minus the height, column
    "uniform vec2 wind;\n"
    "uniform int horizon;\n"
    "void main()\n"
    "{\n"
    "    vec2 view = (at * 2.0 - 1.0 - window.zw) / window.xy;\n"
    "    vec3 ray = to_world * vec3(view, 1.0);\n"
    "    vec2 p = ray.xz / max(-ray.y, 1e-6) * ((128.0 + camera.y) / 3.0 * 0.989);\n"
    "    float distance = length(p);\n"
    "    vec2 spot = (p + camera.xz + wind).xy;\n"
    "    vec2 dx = dFdx(spot), dy = dFdy(spot);\n"
    "    float stops[9] = float[](150.0, 200.0, 250.0, 325.0, 400.0, 500.0, 625.0, 800.0,\n"
    "                             1e9);\n"
    "    if (ray.y >= 0.0 || distance >= 800.0) {\n"
    "        float beyond = ray.y >= 0.0 ? 1e9 : distance;\n"
    "        int c = horizon + (beyond < 937.0 ? 3 : beyond < 2500.0 ? 2 : beyond < 5000.0 ? 1 : 0);\n"
    "        result = vec4(color(uint(c)), 1.0);\n"
    "        return;\n"
    "    }\n"
    "    int line = 0;\n"
    "    while (distance >= stops[line])\n"
    "        line++;\n"
    "    float start = line > 0 ? stops[line - 1] : 0.0;\n"
    "    float mixing = line > 0 ? clamp((distance - start) / (stops[line] - start), 0.0, 1.0)\n"
    "                            : 0.0;\n"
    // Line 0 means no haze. The others fade into the next one.
    "    vec3 sum = vec3(0.0);\n"
    "    int taps = clamp(int(ceil(max(length(dx), length(dy)))), 1, 12);\n"
    "    vec2 axis = length(dx) > length(dy) ? dx : dy;\n"
    "    for (int i = 0; i < taps; i++) {\n"
    "        vec2 q = spot + axis * ((float(i) + 0.5) / float(taps) - 0.5) - 0.5;\n"
    "        ivec2 cell = ivec2(floor(q));\n"
    "        vec2 f = fract(q);\n"
    "        for (int j = 0; j < 4; j++) {\n"
    "            ivec2 o = ivec2(j & 1, j >> 1);\n"
    "            uint t = texelFetch(pixels, (cell + o) & 255, 0).r;\n"
    "            vec3 near = line == 0 ? color(t) : color(look_up(CLOUD_TABLE + line, t));\n"
    "            vec3 next = line == 0 || line >= 7 ? near\n"
    "                                               : color(look_up(CLOUD_TABLE + line + 1, t));\n"
    "            vec2 w = mix(1.0 - f, f, vec2(o));\n"
    "            sum += mix(near, next, mixing) * w.x * w.y;\n"
    "        }\n"
    "    }\n"
    "    result = vec4(sum / float(taps), 1.0);\n"
    "}\n";

/* Without buffers: the number of the vertex gives the cell. Chunks of 32 by
   32 cells follow each other, so that hidden ones can be left out. */
static const char ground_vertex[] =
    "uniform usampler2D cells;\n"
    "uniform vec3 camera;\n"
    "uniform mat3 to_view;\n"
    "uniform vec3 grid;\n" // Size of a cell, first position, chunks per side
    "out vec2 spot;\n"
    "out vec3 offset;\n"
    "flat out uvec2 cell;\n" // Tile, turns
    "flat out int shade;\n"
    "int word(uvec3 p)\n"
    "{\n"
    "    return int(p.g | p.b << 8u);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    int number = gl_VertexID / 6, chunk = number / 1024, side = int(grid.z);\n"
    "    ivec2 at = ivec2(chunk % side, chunk / side) * 32 +\n"
    "               ivec2(number % 32, number / 32 % 32);\n"
    "    int even[6] = int[](0, 1, 3, 0, 3, 2), odd[6] = int[](0, 1, 2, 1, 3, 2);\n"
    "    int corner = ((at.x + at.y) & 1) == 0 ? even[gl_VertexID % 6] : odd[gl_VertexID % 6];\n"
    "    ivec2 c = ivec2(corner & 1, corner >> 1);\n"
    "    uvec3 own = texelFetch(cells, at, 0).rgb;\n"
    "    int height = word(texelFetch(cells, at + c, 0).rgb);\n"
    "    height = (height ^ 0x8000) - 0x8000 >> 4;\n"
    "    spot = vec2(c);\n"
    "    cell = uvec2(own.r & 63u, uint(word(own)) >> 2u & 3u);\n"
    "    shade = (word(own) & 3) << 1 | int(own.r >> 7u);\n"
    "    vec2 place = vec2(at + c) * grid.x + grid.y;\n"
    "    offset = vec3(place.y, -float(height) / 24.0, place.x) - camera;\n"
    "    gl_Position = project(to_view * offset);\n"
    "}\n";

static const char ground_fragment[] =
    "in vec2 spot;\n"
    "in vec3 offset;\n"
    "flat in uvec2 cell;\n"
    "flat in int shade;\n"
    "out vec4 result;\n"
    "uniform usampler2DArray pixels;\n"
    "uniform float stops[16];\n" // Distance at which each line of the haze starts
    "vec3 texel(vec2 p, int light, int line, float mixing)\n"
    "{\n"
    "    uint t = texelFetch(pixels, ivec3(clamp(p, 0.0, 63.0), cell.x), 0).r;\n"
    "    t = look_up(light, t);\n"
    "    return mix(color(look_up(HAZE_TABLE + line, t)),\n"
    "               color(look_up(HAZE_TABLE + min(line + 1, 15), t)), mixing);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    float distance = length(offset);\n"
    "    int line = 0;\n"
    "    while (line < 15 && distance >= stops[line + 1])\n"
    "        line++;\n"
    "    float mixing = line < 15 ? (distance - stops[line]) / (stops[line + 1] - stops[line]) : 0.0;\n"
    "    vec2 p = cell.y == 0u ? spot : cell.y == 1u ? vec2(spot.y, 1.0 - spot.x)\n"
    "           : cell.y == 2u ? 1.0 - spot : vec2(1.0 - spot.y, spot.x);\n"
    "    p *= 64.0;\n"
    "    vec2 dx = dFdx(p), dy = dFdy(p);\n"
    "    bool wide = length(dx) > length(dy);\n"
    "    vec2 major = wide ? dx : dy, minor = wide ? dy : dx;\n"
    "    int light = LIGHT_TABLE + max(15 - 2 * shade, 0);\n"
    "    vec3 sum = vec3(0.0);\n"
    "    if (length(major) <= 1.0) {\n"
    "        vec2 q = p - 0.5, f = fract(q);\n"
    "        q = floor(q);\n"
    "        sum = mix(mix(texel(q, light, line, mixing),\n"
    "                      texel(q + vec2(1, 0), light, line, mixing), f.x),\n"
    "                  mix(texel(q + vec2(0, 1), light, line, mixing),\n"
    "                      texel(q + vec2(1, 1), light, line, mixing), f.x), f.y);\n"
    "    } else {\n"
    "        int n = clamp(int(ceil(length(major))), 2, 16);\n"
    "        int m = clamp(int(ceil(length(minor))), 1, 4);\n"
    "        for (int i = 0; i < n; i++)\n"
    "            for (int j = 0; j < m; j++) {\n"
    "                vec2 q = p + major * ((float(i) + 0.5) / float(n) - 0.5) +\n"
    "                         minor * ((float(j) + 0.5) / float(m) - 0.5);\n"
    // A footprint beyond the cell stays in the cell, whose neighbor is alike.
    "                q = 64.0 * abs(fract(q / 128.0 + 0.5) * 2.0 - 1.0);\n"
    "                sum += texel(q, light, line, mixing);\n"
    "            }\n"
    "        sum /= float(n * m);\n"
    "    }\n"
    "    result = vec4(sum, 1.0);\n"
    "}\n";

static const char object_vertex[] =
    "layout(location = 0) in vec3 position;\n"
    "layout(location = 1) in vec2 texel;\n"
    "out vec2 spot;\n"
    "void main()\n"
    "{\n"
    "    spot = texel;\n"
    "    gl_Position = project(position);\n"
    "}\n";

static const char object_fragment[] =
    "in vec2 spot;\n"
    "out vec4 result;\n"
    "uniform usampler2D pixels;\n"
    "uniform int table;\n"
    "uniform int plain;\n" // Color, or -1 for the texture
    "uniform bool clear;\n" // Color 0 is transparent
    "uniform float opacity;\n"
    "vec4 texel(vec2 p)\n"
    "{\n"
    "    ivec2 size = textureSize(pixels, 0);\n"
    "    uint t = texelFetch(pixels, clamp(ivec2(floor(p)), ivec2(0), size - 1), 0).r;\n"
    "    return clear && t == 0u ? vec4(0.0) : vec4(color(look_up(table, t)), 1.0);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    if (plain >= 0) {\n"
    "        result = vec4(color(look_up(table, uint(plain))), opacity);\n"
    "        return;\n"
    "    }\n"
    "    vec2 dx = dFdx(spot), dy = dFdy(spot);\n"
    "    vec4 sum = vec4(0.0);\n"
    "    if (max(length(dx), length(dy)) <= 1.0) {\n"
    "        vec2 q = spot - 0.5, f = fract(q);\n"
    "        sum = mix(mix(texel(q), texel(q + vec2(1, 0)), f.x),\n"
    "                  mix(texel(q + vec2(0, 1)), texel(q + vec2(1, 1)), f.x), f.y);\n"
    "    } else {\n"
    "        int n = clamp(int(ceil(length(dx))), 1, 8), m = clamp(int(ceil(length(dy))), 1, 8);\n"
    "        for (int i = 0; i < n; i++)\n"
    "            for (int j = 0; j < m; j++)\n"
    "                sum += texel(spot + dx * ((float(i) + 0.5) / float(n) - 0.5) +\n"
    "                             dy * ((float(j) + 0.5) / float(m) - 0.5));\n"
    "        sum /= float(n * m);\n"
    "    }\n"
    "    if (sum.a < 0.5)\n"
    "        discard;\n"
    "    result = vec4(sum.rgb / sum.a, opacity);\n"
    "}\n";

/* The picture of the game with square, smooth-edged pixels. The view shows
   through where the game has left its mark. */
static const char picture_fragment[] =
    "in vec2 at;\n"
    "out vec4 result;\n"
    "uniform usampler2D pixels;\n"
    "uniform vec2 scale;\n"
    "uniform ivec4 view;\n" // Left, top, right, bottom
    "vec4 texel(ivec2 p)\n"
    "{\n"
    "    p = clamp(p, ivec2(0), textureSize(pixels, 0) - 1);\n"
    "    uint t = texelFetch(pixels, p, 0).r;\n"
    "    if (t == uint(VIEW_COLOR) && all(greaterThanEqual(p, view.xy)) &&\n"
    "        all(lessThan(p, view.zw)))\n"
    "        return vec4(0.0);\n"
    "    return vec4(color(t), 1.0);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec2 p = vec2(at.x, 1.0 - at.y) * vec2(textureSize(pixels, 0)) - 0.5;\n"
    "    ivec2 cell = ivec2(floor(p));\n"
    "    vec2 f = clamp((fract(p) - 0.5) * scale + 0.5, 0.0, 1.0);\n"
    "    result = mix(mix(texel(cell), texel(cell + ivec2(1, 0)), f.x),\n"
    "                 mix(texel(cell + ivec2(0, 1)), texel(cell + ivec2(1, 1)), f.x), f.y);\n"
    "}\n";

static struct {
    GLuint sky, ground, object, picture; // Programs
    GLuint palette, tables, cells[2], tiles, clouds, screen, empty;
    GLuint array, plain_array, buffer;
    GLuint textures[SCENE_TEXTURES];
    float low[2][FINE_CHUNKS * FINE_CHUNKS], high[2][FINE_CHUNKS * FINE_CHUNKS];
    unsigned ground_serial, tiles_serial, clouds_serial;
    int screen_width, screen_height;
    const Frame *frame;
} r;

/* Distances at which the lines of the haze start, measured in the game */
static const float haze_stops[16] = {0,  30, 38, 46,  54,  64,  72,  82,
                                     98, 115, 130, 145, 175, 215, 260, 340};

static GLint at(GLuint program, const char *name)
{
    return glGetUniformLocation(program, name);
}

static GLuint make_program(const char *vertex, const char *fragment)
{
    char text[4096];
    snprintf(text, sizeof text,
             "const int LIGHT_TABLE = %d, HAZE_TABLE = %d, CLOUD_TABLE = %d, VIEW_COLOR = %d;\n%s",
             LIGHT_TABLE, HAZE_TABLE, CLOUD_TABLE, VIEW_COLOR, common);
    GLuint p = gl_program(text, vertex, fragment);
    if (!p)
        return 0;
    glUseProgram(p);
    glUniform1i(at(p, "palette"), UNIT_PALETTE);
    glUniform1i(at(p, "tables"), UNIT_TABLES);
    glUniform1i(at(p, "pixels"), UNIT_PIXELS);
    glUniform1i(at(p, "cells"), UNIT_CELLS);
    glUniform2f(at(p, "depth_range"), near_z, far_z);
    return p;
}

static void bind(int unit, GLenum target, GLuint texture)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(target, texture);
}

static void bytes(GLsizei width, GLsizei height, const void *pixels)
{
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, width, height, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                 pixels);
}

bool render_init(void)
{
    r.sky = make_program(quad_vertex, sky_fragment);
    r.ground = make_program(ground_vertex, ground_fragment);
    r.object = make_program(object_vertex, object_fragment);
    r.picture = make_program(quad_vertex, picture_fragment);
    if (!r.sky || !r.ground || !r.object || !r.picture)
        return false;
    glUseProgram(r.ground);
    glUniform1fv(at(r.ground, "stops"), 16, haze_stops);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glActiveTexture(GL_TEXTURE0 + UNIT_PIXELS);
    r.palette = gl_table(GL_TEXTURE_2D);
    r.tables = gl_table(GL_TEXTURE_2D);
    r.cells[0] = gl_table(GL_TEXTURE_2D);
    r.cells[1] = gl_table(GL_TEXTURE_2D);
    r.tiles = gl_table(GL_TEXTURE_2D_ARRAY);
    r.clouds = gl_table(GL_TEXTURE_2D);
    r.screen = gl_table(GL_TEXTURE_2D);
    r.empty = gl_table(GL_TEXTURE_2D);
    bytes(1, 1, "");
    glGenVertexArrays(1, &r.plain_array);
    glGenVertexArrays(1, &r.array);
    glBindVertexArray(r.array);
    glGenBuffers(1, &r.buffer);
    glBindBuffer(GL_ARRAY_BUFFER, r.buffer);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), NULL);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          (void *)offsetof(SceneVertex, u));
    return glGetError() == GL_NO_ERROR;
}

void render_quit(void)
{
    GLuint textures[] = {r.palette, r.tables, r.cells[0], r.cells[1],
                         r.tiles,   r.clouds, r.screen,   r.empty};
    glDeleteTextures(SDL_arraysize(textures), textures);
    glDeleteTextures(SCENE_TEXTURES, r.textures);
    glDeleteBuffers(1, &r.buffer);
    glDeleteVertexArrays(1, &r.array);
    glDeleteVertexArrays(1, &r.plain_array);
    glDeleteProgram(r.sky);
    glDeleteProgram(r.ground);
    glDeleteProgram(r.object);
    glDeleteProgram(r.picture);
    memset(&r, 0, sizeof r);
}

/* Heights of each chunk, for finding the visible ones */
static void measure(int grid, const uint8_t *points, int size, int chunks)
{
    for (int i = 0; i < chunks * chunks; i++) {
        float low = 1e9f, high = -1e9f;
        for (int y = i / chunks * CHUNK; y <= (i / chunks + 1) * CHUNK; y++)
            for (int x = i % chunks * CHUNK; x <= (i % chunks + 1) * CHUNK; x++) {
                const uint8_t *p = points + (y * size + x) * 3;
                float h = ((int16_t)(p[1] | p[2] << 8) >> 4) / 24.0f;
                low = fminf(low, h);
                high = fmaxf(high, h);
            }
        r.low[grid][i] = low;
        r.high[grid][i] = high;
    }
}

static void upload_assets(Capture *c)
{
    SceneAssets *a = c->assets;
    SDL_LockMutex(c->lock);
    if (r.ground_serial != a->ground_serial) {
        r.ground_serial = a->ground_serial;
        const uint8_t *points[] = {a->fine, a->coarse};
        static const int sizes[] = {FINE_POINTS, COARSE_POINTS};
        for (int i = 0; i < 2; i++) {
            bind(UNIT_CELLS, GL_TEXTURE_2D, r.cells[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8UI, sizes[i], sizes[i], 0, GL_RGB_INTEGER,
                         GL_UNSIGNED_BYTE, points[i]);
            measure(i, points[i], sizes[i], i ? COARSE_CHUNKS : FINE_CHUNKS);
        }
    }
    if (r.tiles_serial != a->tiles_serial) {
        r.tiles_serial = a->tiles_serial;
        bind(UNIT_PIXELS, GL_TEXTURE_2D_ARRAY, r.tiles);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8UI, TILE_SIZE, TILE_SIZE, TILES, 0,
                     GL_RED_INTEGER, GL_UNSIGNED_BYTE, a->tiles);
    }
    if (r.clouds_serial != a->clouds_serial) {
        r.clouds_serial = a->clouds_serial;
        bind(UNIT_PIXELS, GL_TEXTURE_2D, r.clouds);
        bytes(CLOUD_SIZE, CLOUD_SIZE, a->clouds);
    }
    SDL_UnlockMutex(c->lock);
}

static GLuint object_texture(Capture *c, int number)
{
    if (!r.textures[number]) {
        SDL_LockMutex(c->lock);
        SceneTexture t = c->assets->textures[number]; // Its pixels stay as they are.
        SDL_UnlockMutex(c->lock);
        r.textures[number] = gl_table(GL_TEXTURE_2D);
        bytes(t.width, t.height, t.pixels);
    }
    return r.textures[number];
}

static void upload_frame(const Frame *f)
{
    const Picture *p = &f->picture;
    uint8_t colors[768];
    for (int i = 0; i < 768; i++)
        colors[i] = p->palette[i] << 2 | p->palette[i] >> 4;
    bind(UNIT_PALETTE, GL_TEXTURE_2D, r.palette);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8UI, 256, 1, 0, GL_RGB_INTEGER, GL_UNSIGNED_BYTE, colors);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.screen);
    bytes(p->width, p->height, p->pixels);
    if (!f->scene.valid)
        return;
    bind(UNIT_TABLES, GL_TEXTURE_2D, r.tables);
    bytes(256, f->scene.table_count, f->scene.tables);
    glBindBuffer(GL_ARRAY_BUFFER, r.buffer);
    glBufferData(GL_ARRAY_BUFFER, f->scene.vertex_count * sizeof(SceneVertex), f->scene.vertices,
                 GL_STREAM_DRAW);
}

static bool chunk_visible(const Scene *s, int grid, int chunks, int number, float cell, float start)
{
    float low = r.low[grid][number], high = r.high[grid][number];
    unsigned outside = 31;
    for (int i = 0; i < 8; i++) {
        float col = (number % chunks + (i & 1)) * CHUNK * cell + start;
        float row = (number / chunks + (i >> 1 & 1)) * CHUNK * cell + start;
        float p[3] = {row - s->position[0], -(i & 4 ? high : low) - s->position[1],
                      col - s->position[2]};
        float v[3] = {0};
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++)
                v[k] += p[j] * s->matrix[j][k];
        outside &= (v[0] > v[2]) | (v[0] < -v[2]) << 1 | (v[1] > v[2]) << 2 |
                   (v[1] < -v[2]) << 3 | (v[2] < 0) << 4;
    }
    return !outside;
}

static void draw_ground(const Scene *s)
{
    glUseProgram(r.ground);
    glUniform3fv(at(r.ground, "camera"), 1, s->position);
    glUniformMatrix3fv(at(r.ground, "to_view"), 1, GL_FALSE, &s->matrix[0][0]);
    bind(UNIT_PIXELS, GL_TEXTURE_2D_ARRAY, r.tiles);
    glBindVertexArray(r.plain_array);
    for (int grid = 0; grid < 2; grid++) {
        int chunks = grid ? COARSE_CHUNKS : FINE_CHUNKS;
        float cell = grid ? 4 : 1, start = grid ? -256 : 0;
        glUniform3f(at(r.ground, "grid"), cell, start, chunks);
        bind(UNIT_CELLS, GL_TEXTURE_2D, r.cells[grid]);
        for (int i = 0; i < chunks * chunks; i++) {
            int x = i % chunks, y = i / chunks;
            // The fine grid replaces the middle of the coarse one.
            if (grid && x >= 2 && x < 6 && y >= 2 && y < 6)
                continue;
            if (chunk_visible(s, grid, chunks, i, cell, start))
                glDrawArrays(GL_TRIANGLES, i * CHUNK * CHUNK * 6, CHUNK * CHUNK * 6);
        }
    }
}

static void draw_objects(Capture *c, const Scene *s, float line_width)
{
    GLint table = at(r.object, "table"), plain = at(r.object, "plain");
    GLint clear = at(r.object, "clear"), opacity = at(r.object, "opacity");
    glUseProgram(r.object);
    glBindVertexArray(r.array);
    glEnable(GL_BLEND);
    glDepthFunc(GL_LEQUAL);
    glPointSize(line_width);
    for (int i = 0; i < s->draw_count; i++) {
        const SceneDraw *d = &s->draws[i];
        static const GLenum kinds[] = {GL_TRIANGLE_FAN, GL_LINES, GL_POINTS};
        glUniform1i(table, d->table);
        glUniform1i(plain, d->texture < 0 ? d->color : -1);
        glUniform1f(opacity, d->translucent ? 0.5f : 1);
        glUniform1i(clear, d->texture >= 0 && c->assets->textures[d->texture].transparent);
        bind(UNIT_PIXELS, GL_TEXTURE_2D, d->texture < 0 ? r.empty : object_texture(c, d->texture));
        glDepthMask(!d->translucent);
        glDrawArrays(kinds[d->kind], d->first, d->count);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

static void draw_view(Capture *c, const Frame *f, float scale)
{
    const Scene *s = &f->scene;
    float pw = f->picture.width, ph = f->picture.height;
    float window[4] = {s->width / pw, s->height / ph, (2 * s->left + s->width) / pw - 1,
                       1 - (2 * s->top + s->height) / ph};
    GLuint programs[] = {r.sky, r.ground, r.object};
    for (int i = 0; i < 3; i++) {
        glUseProgram(programs[i]);
        glUniform4fv(at(programs[i], "window"), 1, window);
    }
    // Rays: the inverse of the matrix, which only scales and turns
    const float(*m)[3] = s->matrix;
    float inverse[9], det = 0;
    for (int i = 0; i < 3; i++)
        det += m[0][i] * (m[1][(i + 1) % 3] * m[2][(i + 2) % 3] - m[1][(i + 2) % 3] * m[2][(i + 1) % 3]);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) // Cofactors, for columns of rays
            inverse[i * 3 + j] = (m[(j + 1) % 3][(i + 1) % 3] * m[(j + 2) % 3][(i + 2) % 3] -
                                  m[(j + 1) % 3][(i + 2) % 3] * m[(j + 2) % 3][(i + 1) % 3]) /
                                 (det ? det : 1);
    glUseProgram(r.sky);
    glUniformMatrix3fv(at(r.sky, "to_world"), 1, GL_FALSE, inverse);
    glUniform3fv(at(r.sky, "camera"), 1, s->position);
    glUniform2fv(at(r.sky, "wind"), 1, s->wind);
    glUniform1i(at(r.sky, "horizon"), s->horizon);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.clouds);
    glBindVertexArray(r.plain_array);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glEnable(GL_DEPTH_TEST);
    draw_ground(s);
    draw_objects(c, s, scale);
    glDisable(GL_DEPTH_TEST);
}

void render_draw(Capture *c, int width, int height)
{
    bool fresh;
    const Frame *f = capture_take(c, &fresh);
    int w = SDL_min(width, height * 4 / 3), h = SDL_min(height, width * 3 / 4);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!f->picture.width)
        return;
    glViewport((width - w) / 2, (height - h) / 2, w, h);
    if (fresh)
        upload_frame(f);
    if (f->scene.valid) {
        upload_assets(c);
        draw_view(c, f, (float)w / f->picture.width);
    }
    glUseProgram(r.picture);
    const Scene *s = &f->scene;
    glUniform4i(at(r.picture, "view"), s->left, s->top, s->valid ? s->left + s->width : 0,
                s->valid ? s->top + s->height : 0);
    glUniform2f(at(r.picture, "scale"), (float)w / f->picture.width, (float)h / f->picture.height);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.screen);
    glBindVertexArray(r.plain_array);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
}

bool render_save(const char *path, int width, int height)
{
    SDL_Surface *s = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return false;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, s->pixels);
    bool ok = SDL_FlipSurface(s, SDL_FLIP_VERTICAL);
    for (int i = 0; ok && i < width * height; i++)
        ((uint8_t *)s->pixels)[4 * i + 3] = 255;
    ok = ok && SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}
