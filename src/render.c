/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render.h"
#include "glutil.h"
#include <math.h>
#include <stdio.h>

enum { UNIT_PALETTE, UNIT_TABLES, UNIT_PIXELS, UNIT_CELLS, UNIT_FINE, UNIT_REFLECTION, UNIT_CURSOR };
enum { CHUNK = 32, FINE_CHUNKS = 16, COARSE_CHUNKS = 8 };

static const float far_z = 2000;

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

static const char quad_vertex[] = "out vec2 at;\n"
                                  "void main()\n"
                                  "{\n"
                                  "    at = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
                                  "    gl_Position = vec4(at * 2.0 - 1.0, 1.0, 1.0);\n"
                                  "}\n";

/* The clouds are a plane over the camera with one texel per cell. */
static const char sky_fragment[] =
    "in vec2 at;\n"
    "out vec4 result;\n"
    "uniform usampler2D pixels;\n"
    "uniform mat3 to_world;\n"
    "uniform vec3 camera;\n" // Row, minus the height, column
    "uniform vec2 wind;\n"
    "uniform ivec4 horizon;\n"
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
    "        int c = beyond < 937.0 ? 0 : beyond < 2500.0 ? 1 : beyond < 5000.0 ? 2 : 3;\n"
    "        result = vec4(color(uint(horizon[c])), 1.0);\n"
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
    "            vec3 near = color(look_up(CLOUD_TABLE + line, t));\n"
    "            vec3 next = line == 0 || line >= 7 ? near\n"
    "                                               : color(look_up(CLOUD_TABLE + line + 1, t));\n"
    "            vec2 w = mix(1.0 - f, f, vec2(o));\n"
    "            sum += mix(near, next, mixing) * w.x * w.y;\n"
    "        }\n"
    "    }\n"
    "    result = vec4(sum / float(taps), 1.0);\n"
    "}\n";

/* Without buffers: the number of the vertex gives the cell. Chunks of 32 by
   32 cells follow each other, so that hidden ones can be left out. Walls
   close the gap where the fine grid meets the coarse one, which in some maps
   has another height. */
static const char ground_vertex[] =
    "uniform usampler2D cells;\n"
    "uniform usampler2D fine;\n"
    "uniform bool walls;\n"
    "uniform vec3 camera;\n"
    "uniform mat3 to_view;\n"
    "uniform vec3 grid;\n" // Size of a cell, first position, chunks per side
    "out vec2 spot;\n"
    "out vec3 offset;\n"
    "flat out uvec2 cell;\n" // Tile, turns
    "out vec2 place;\n"      // In cells of the grid
    "int word(uvec3 p)\n"
    "{\n"
    "    return int(p.g | p.b << 8u);\n"
    "}\n"
    "int height_at(usampler2D grid, ivec2 at)\n"
    "{\n"
    "    return (word(texelFetch(grid, at, 0).rgb) ^ 0x8000) - 0x8000 >> 4;\n"
    "}\n"
    "void finish(uvec3 own, vec2 ground, float height)\n"
    "{\n"
    "    cell = uvec2(own.r & 63u, uint(word(own)) >> 2u & 3u);\n"
    "    offset = vec3(ground.y, -height / 24.0, ground.x) - camera;\n"
    "    gl_Position = project(to_view * offset);\n"
    "}\n"
    "void wall()\n"
    "{\n"
    "    int number = gl_VertexID / 6, side = number / 512, i = number % 512;\n"
    "    int corners[6] = int[](0, 1, 3, 0, 3, 2);\n"
    "    ivec2 c = ivec2(corners[gl_VertexID % 6] & 1, corners[gl_VertexID % 6] >> 1);\n"
    "    int along = i + c.x, across = (side & 1) * 512, part = i / 4;\n"
    "    bool turned = side >= 2;\n"
    "    ivec2 a = ivec2(64 + part, 64 + across / 4), b = a + ivec2(1, 0);\n"
    "    ivec2 outside = ivec2(64 + part, (side & 1) == 0 ? 63 : 192);\n"
    "    ivec2 inside = ivec2(along, across);\n"
    "    if (turned) {\n"
    "        a = a.yx;\n"
    "        b = b.yx;\n"
    "        outside = outside.yx;\n"
    "        inside = inside.yx;\n"
    "    }\n"
    "    float height = c.y == 1 ? float(height_at(fine, inside))\n"
    "                            : mix(float(height_at(cells, a)), float(height_at(cells, b)),\n"
    "                                  float(along - part * 4) / 4.0);\n"
    "    spot = vec2(float(along - part * 4) / 4.0, c.y);\n"
    "    place = vec2(outside) + 0.5;\n"
    "    finish(texelFetch(cells, outside, 0).rgb, vec2(inside), height);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    if (walls) {\n"
    "        wall();\n"
    "        return;\n"
    "    }\n"
    "    int number = gl_VertexID / 6, chunk = number / 1024, side = int(grid.z);\n"
    "    ivec2 at = ivec2(chunk % side, chunk / side) * 32 +\n"
    "               ivec2(number % 32, number / 32 % 32);\n"
    "    int even[6] = int[](0, 1, 3, 0, 3, 2), odd[6] = int[](0, 1, 2, 1, 3, 2);\n"
    "    int corner = ((at.x + at.y) & 1) == 0 ? even[gl_VertexID % 6] : odd[gl_VertexID % 6];\n"
    "    ivec2 c = ivec2(corner & 1, corner >> 1);\n"
    "    spot = vec2(c);\n"
    "    place = vec2(at + c);\n"
    "    finish(texelFetch(cells, at, 0).rgb, vec2(at + c) * grid.x + grid.y,\n"
    "           float(height_at(cells, at + c)));\n"
    "}\n";

static const char ground_fragment[] =
    "in vec2 spot;\n"
    "in vec3 offset;\n"
    "flat in uvec2 cell;\n"
    "in vec2 place;\n"
    "out vec4 result;\n"
    "uniform usampler2D cells;\n"
    "uniform usampler2DArray pixels;\n"
    "uniform usampler2D reflection;\n"
    "uniform mat3 recorded;\n"
    "uniform bool reflections;\n"
    "uniform vec2 water_rows;\n"
    "uniform vec2 ripple[WATER_COLORS];\n"
    "uniform float stops[16];\n" // Distance at which each line of the haze starts
    "vec2 mirror;\n"
    "int tint;\n"
    "vec3 reflected(uint t)\n"
    "{\n"
    "    if (tint < 0)\n"
    "        return color(look_up(WATER_TABLE + 15, t));\n"
    "    vec2 q = mirror + ripple[t - WATER_FIRST];\n"
    "    ivec2 last = textureSize(reflection, 0) - 1;\n"
    "    vec2 f = fract(q);\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        ivec2 o = ivec2(i & 1, i >> 1);\n"
    "        ivec2 p = clamp(ivec2(floor(q)) + o, ivec2(0), last);\n"
    "        uint index = texelFetch(reflection, p, 0).r;\n"
    "        vec2 w = mix(1.0 - f, f, vec2(o));\n"
    "        sum += color(look_up(WATER_TABLE + tint, index)) * w.x * w.y;\n"
    "    }\n"
    "    return sum;\n"
    "}\n"
    "vec3 hazy(uint t, int line, float mixing)\n"
    "{\n"
    "    return mix(color(look_up(HAZE_TABLE + line, t)),\n"
    "               color(look_up(HAZE_TABLE + min(line + 1, 15), t)), mixing);\n"
    "}\n"
    "vec3 texel(vec2 p, float light, int line, float mixing)\n"
    "{\n"
    "    uint t = texelFetch(pixels, ivec3(clamp(p, 0.0, 63.0), cell.x), 0).r;\n"
    "    if (reflections && t >= WATER_FIRST && t < WATER_FIRST + uint(WATER_COLORS))\n"
    "        return reflected(t);\n"
    "    int low = int(light);\n"
    "    vec3 dark = hazy(look_up(LIGHT_TABLE + low, t), line, mixing);\n"
    "    if (fract(light) == 0.0)\n"
    "        return dark;\n"
    "    return mix(dark, hazy(look_up(LIGHT_TABLE + low + 1, t), line, mixing), fract(light));\n"
    "}\n"
    "float light_at(ivec2 at)\n"
    "{\n"
    "    uvec3 c = texelFetch(cells, clamp(at, ivec2(0), textureSize(cells, 0) - 1), 0).rgb;\n"
    "    return float(15u - 2u * ((c.g & 3u) << 1u | c.r >> 7u));\n"
    "}\n"
    // The game fades from the light of one cell to that of the next, too.
    "float smooth_light()\n"
    "{\n"
    "    vec2 q = place - 0.5, f = fract(q);\n"
    "    ivec2 at = ivec2(floor(q));\n"
    "    return mix(mix(light_at(at), light_at(at + ivec2(1, 0)), f.x),\n"
    "               mix(light_at(at + ivec2(0, 1)), light_at(at + ivec2(1, 1)), f.x), f.y);\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    float distance = length(offset);\n"
    "    int line = 0;\n"
    "    while (line < 15 && distance >= stops[line + 1])\n"
    "        line++;\n"
    "    float mixing = line < 15 ? (distance - stops[line]) / (stops[line + 1] - stops[line]) : "
    "0.0;\n"
    "    vec2 p = cell.y == 0u ? spot : cell.y == 1u ? vec2(spot.y, 1.0 - spot.x)\n"
    "           : cell.y == 2u ? 1.0 - spot : vec2(1.0 - spot.y, spot.x);\n"
    "    p *= 64.0;\n"
    "    vec2 dx = dFdx(p), dy = dFdy(p);\n"
    // Mirror in the recorded camera, also when the head has turned since.
    "    if (reflections) {\n"
    "        vec3 v = recorded * offset;\n"
    "        vec2 pixel = (v.xy / max(v.z, 1e-6) * vec2(0.5, -0.5) + 0.5) *\n"
    "                     vec2(textureSize(reflection, 0)) - 0.5;\n"
    "        mirror = vec2(pixel.x, 2.0 * water_rows.x - pixel.y);\n"
    "        float span = water_rows.y - water_rows.x;\n"
    "        tint = span > 0.0 && pixel.y < water_rows.y && v.z > 0.0\n"
    "             ? int(clamp((pixel.y - water_rows.x) * 16.0 / span, 0.0, 15.0)) : -1;\n"
    "    }\n"
    "    bool wide = length(dx) > length(dy);\n"
    "    vec2 major = wide ? dx : dy, minor = wide ? dy : dx;\n"
    "    float light = smooth_light();\n"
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

static const char object_vertex[] = "layout(location = 0) in vec3 position;\n"
                                    "layout(location = 1) in vec2 texel;\n"
                                    "uniform mat3 turn;\n"
                                    "uniform vec3 shift;\n"
                                    "out vec2 spot;\n"
                                    "void main()\n"
                                    "{\n"
                                    "    spot = texel;\n"
                                    "    gl_Position = project(turn * position - shift);\n"
                                    "}\n";

static const char object_fragment[] =
    "in vec2 spot;\n"
    "out vec4 result;\n"
    "uniform usampler2D pixels;\n"
    "uniform int table;\n"
    "uniform int plain;\n" // Color, -1 for the texture, -2 for fill
    "uniform vec4 fill;\n"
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
    "    if (plain == -2) {\n"
    "        result = fill;\n"
    "        return;\n"
    "    }\n"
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
    "uniform ivec4 views[SCENES];\n" // Left, top, right, bottom
    "vec4 texel(ivec2 p)\n"
    "{\n"
    "    p = clamp(p, ivec2(0), textureSize(pixels, 0) - 1);\n"
    "    uint t = texelFetch(pixels, p, 0).r;\n"
    "    int i = VIEW_COLOR - int(t);\n"
    "    if (i >= 0 && i < SCENES && all(greaterThanEqual(p, views[i].xy)) &&\n"
    "        all(lessThan(p, views[i].zw)))\n"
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

/* A finished picture somewhere in space */
static const char quad_in_space_vertex[] = "uniform vec4 corners[4];\n"
                                           "out vec2 at;\n"
                                           "void main()\n"
                                           "{\n"
                                           "    at = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
                                           "    gl_Position = corners[gl_VertexID];\n"
                                           "}\n";

/* The cursor uses the same UVs as the instruments. The eyes see it at
   the depth of the surface it hits, including the distant sight. */
const char render_panel_source[] =
    "uniform sampler2D panel, cursor;\n"
    "uniform vec4 cursor_rect;\n"
    "vec4 panel_pixel(vec2 uv) {\n"
    "    vec4 base = texture(panel, uv);\n"
    "    vec2 p = vec2(uv.x, 1.0 - uv.y) * cursor_rect.xy + cursor_rect.zw;\n"
    "    if (all(greaterThanEqual(p, vec2(0))) && all(lessThan(p, vec2(1)))) {\n"
    "        vec2 size = vec2(textureSize(cursor, 0));\n"
    "        vec2 edge = floor(p * size + 0.5);\n"
    "        vec2 pixel = edge + clamp((p * size - edge) * 2.0, -0.5, 0.5);\n"
    "        vec4 c = textureLod(cursor, pixel / size, 0.0);\n"
    "        return c + (1.0 - c.a) * base;\n"
    "    }\n"
    "    return base;\n"
    "}\n";

static const char copy_fragment[] = "in vec2 at;\n"
                                    "out vec4 result;\n"
                                    "void main() { result = panel_pixel(at); }\n";

static struct {
    GLuint sky, ground, object, picture, copy; // Programs
    GLuint palette, tables, cells[2], tiles, clouds, screen, empty, reflection;
    GLuint array, plain_array, buffer;
    GLuint panel, panel_buffer, panel_depth;
    GLuint textures[SCENE_TEXTURES];
    float low[2][FINE_CHUNKS * FINE_CHUNKS], high[2][FINE_CHUNKS * FINE_CHUNKS];
    unsigned ground_serial, tiles_serial, clouds_serial;
    GLuint cursor;
    bool original;
    float cursor_rect[4], original_rect[4], hot_x, hot_y;
} r;

/* Distances at which the lines of the haze start, measured in the game */
static const float haze_stops[16] = {0,  30,  38,  46,  54,  64,  72,  82,
                                     98, 115, 130, 145, 175, 215, 260, 340};

static GLint at(GLuint program, const char *name)
{
    return glGetUniformLocation(program, name);
}

static GLuint make_program(const char *vertex, const char *fragment)
{
    char text[4096];
    snprintf(text, sizeof text,
             "const int LIGHT_TABLE = %d, HAZE_TABLE = %d, CLOUD_TABLE = %d, VIEW_COLOR = %d,\n"
             "SCENES = %d, WATER_TABLE = %d, WATER_COLORS = %d;\n"
             "const uint WATER_FIRST = %du;\n%s",
             LIGHT_TABLE, HAZE_TABLE, CLOUD_TABLE, VIEW_COLOR, SCENES, WATER_TABLE, WATER_COLORS,
             WATER_FIRST, common);
    GLuint p = gl_program(text, vertex, fragment);
    if (!p)
        return 0;
    glUseProgram(p);
    glUniform1i(at(p, "palette"), UNIT_PALETTE);
    glUniform1i(at(p, "tables"), UNIT_TABLES);
    glUniform1i(at(p, "pixels"), UNIT_PIXELS);
    glUniform1i(at(p, "cells"), UNIT_CELLS);
    glUniform1i(at(p, "fine"), UNIT_FINE);
    glUniform1i(at(p, "reflection"), UNIT_REFLECTION);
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

/* The opacity of what is behind stays, for pictures with a hole. */
static void set_blending(void)
{
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

bool render_init(void)
{
    r.sky = make_program(quad_vertex, sky_fragment);
    r.ground = make_program(ground_vertex, ground_fragment);
    r.object = make_program(object_vertex, object_fragment);
    r.picture = make_program(quad_vertex, picture_fragment);
    r.copy = gl_program(render_panel_source, quad_in_space_vertex, copy_fragment);
    if (!r.sky || !r.ground || !r.object || !r.picture || !r.copy)
        return false;
    glUseProgram(r.ground);
    glUniform1fv(at(r.ground, "stops"), 16, haze_stops);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    set_blending();
    glDepthFunc(GL_LEQUAL); // Later parts of an object lie on top.
    glActiveTexture(GL_TEXTURE0 + UNIT_PIXELS);
    r.palette = gl_table(GL_TEXTURE_2D);
    r.tables = gl_table(GL_TEXTURE_2D);
    r.cells[0] = gl_table(GL_TEXTURE_2D);
    r.cells[1] = gl_table(GL_TEXTURE_2D);
    r.tiles = gl_table(GL_TEXTURE_2D_ARRAY);
    r.clouds = gl_table(GL_TEXTURE_2D);
    r.screen = gl_table(GL_TEXTURE_2D);
    r.reflection = gl_table(GL_TEXTURE_2D);
    r.cursor = gl_table(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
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
    GLuint textures[] = {r.palette, r.tables, r.cells[0], r.cells[1],   r.tiles,
                         r.clouds,  r.screen, r.empty,    r.reflection, r.cursor};
    glDeleteTextures(SDL_arraysize(textures), textures);
    glDeleteTextures(SCENE_TEXTURES, r.textures);
    glDeleteTextures(1, &r.panel);
    glDeleteRenderbuffers(1, &r.panel_depth);
    glDeleteFramebuffers(1, &r.panel_buffer);
    glDeleteBuffers(1, &r.buffer);
    glDeleteVertexArrays(1, &r.array);
    glDeleteVertexArrays(1, &r.plain_array);
    glDeleteProgram(r.sky);
    glDeleteProgram(r.ground);
    glDeleteProgram(r.object);
    glDeleteProgram(r.picture);
    glDeleteProgram(r.copy);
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
    static Picture scratch;
    const Picture *p = r.original ? capture_original(f, &scratch) : &f->picture;
    uint8_t colors[768];
    for (int i = 0; i < 768; i++)
        colors[i] = p->palette[i] << 2 | p->palette[i] >> 4;
    bind(UNIT_PALETTE, GL_TEXTURE_2D, r.palette);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8UI, 256, 1, 0, GL_RGB_INTEGER, GL_UNSIGNED_BYTE, colors);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.screen);
    bytes(p->width, p->height, p->pixels);
}

/* The matrices of a view only scale and turn. */
static void invert(const float m[3][3], float out[3][3])
{
    float det = 0;
    for (int i = 0; i < 3; i++)
        det += m[0][i] *
               (m[1][(i + 1) % 3] * m[2][(i + 2) % 3] - m[1][(i + 2) % 3] * m[2][(i + 1) % 3]);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            out[i][j] = (m[(j + 1) % 3][(i + 1) % 3] * m[(j + 2) % 3][(i + 2) % 3] -
                         m[(j + 1) % 3][(i + 2) % 3] * m[(j + 2) % 3][(i + 1) % 3]) /
                        (det ? det : 1);
}

static void upload_scene(const Scene *s)
{
    bind(UNIT_TABLES, GL_TEXTURE_2D, r.tables);
    bytes(256, s->table_count, s->tables);
    glUseProgram(r.ground);
    glUniform1i(at(r.ground, "reflections"), s->reflections);
    if (s->reflections) {
        bind(UNIT_REFLECTION, GL_TEXTURE_2D, r.reflection);
        bytes(s->width, s->height, s->drawn);
        glUniformMatrix3fv(at(r.ground, "recorded"), 1, GL_FALSE, s->matrix[0]);
        glUniform2f(at(r.ground, "water_rows"), s->waterline, s->water_end);
        glUniform2fv(at(r.ground, "ripple"), WATER_COLORS, s->ripple[0]);
    }
    glBindBuffer(GL_ARRAY_BUFFER, r.buffer);
    glBufferData(GL_ARRAY_BUFFER, s->vertex_count * sizeof(SceneVertex), s->vertices,
                 GL_STREAM_DRAW);
}

static bool chunk_visible(const RenderView *view, const float *camera, int grid, int chunks,
                          int number, float cell, float start)
{
    float low = r.low[grid][number], high = r.high[grid][number];
    unsigned outside = 31;
    for (int i = 0; i < 8; i++) {
        float col = (number % chunks + (i & 1)) * CHUNK * cell + start;
        float row = (number / chunks + (i >> 1 & 1)) * CHUNK * cell + start;
        float p[3] = {row - camera[0], -(i & 4 ? high : low) - camera[1], col - camera[2]};
        float v[3] = {0};
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++)
                v[k] += p[j] * view->matrix[j][k];
        outside &= (v[0] < view->left * v[2]) | (v[0] > view->right * v[2]) << 1 |
                   (v[1] < view->bottom * v[2]) << 2 | (v[1] > view->top * v[2]) << 3 |
                   (v[2] < 0) << 4;
    }
    return !outside;
}

static void draw_ground(const RenderView *view, const float *camera)
{
    glUseProgram(r.ground);
    glUniform3fv(at(r.ground, "camera"), 1, camera);
    glUniformMatrix3fv(at(r.ground, "to_view"), 1, GL_FALSE, &view->matrix[0][0]);
    bind(UNIT_PIXELS, GL_TEXTURE_2D_ARRAY, r.tiles);
    glBindVertexArray(r.plain_array);
    glUniform1i(at(r.ground, "walls"), 0);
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
            if (chunk_visible(view, camera, grid, chunks, i, cell, start))
                glDrawArrays(GL_TRIANGLES, i * CHUNK * CHUNK * 6, CHUNK * CHUNK * 6);
        }
    }
    glUniform1i(at(r.ground, "walls"), 1);
    bind(UNIT_FINE, GL_TEXTURE_2D, r.cells[0]);
    glDrawArrays(GL_TRIANGLES, 0, 4 * (FINE_POINTS - 1) * 6);
}

/* A table for blending gives the new color for each one behind. Find the color
   and opacity that come closest. */
static void fit_blend(const uint8_t *table, const uint8_t *palette, float fill[4])
{
    float behind[3] = {0}, after[3] = {0}, product = 0, square = 0;
    for (int i = 0; i < 256 * 3; i++) {
        behind[i % 3] += palette[i] / (63.0f * 256);
        after[i % 3] += palette[table[i / 3] * 3 + i % 3] / (63.0f * 256);
    }
    for (int i = 0; i < 256 * 3; i++) {
        float x = palette[i] / 63.0f - behind[i % 3];
        product += x * (palette[table[i / 3] * 3 + i % 3] / 63.0f - after[i % 3]);
        square += x * x;
    }
    float kept = square > 0 ? fminf(fmaxf(product / square, 0), 0.98f) : 0;
    for (int i = 0; i < 3; i++)
        fill[i] = fminf(fmaxf((after[i] - kept * behind[i]) / (1 - kept), 0), 1);
    fill[3] = 1 - kept;
}

/* All of a person lies at one distance, whatever the view. */
static void set_depth(const Scene *s, int anchor, const float turn[3][3], const float *shift,
                      float near)
{
    if (anchor < 0) {
        glDepthRange(0, 1);
        return;
    }
    const SceneVertex *v = &s->vertices[anchor];
    float z = v->x * turn[0][2] + v->y * turn[1][2] + v->z * turn[2][2] - shift[2];
    z = fmaxf(z, near);
    float depth = ((far_z + near) - 2 * far_z * near / z) / (far_z - near) / 2 + 0.5f;
    glDepthRange(depth, depth);
}

static void draw_objects(Capture *c, const Scene *s, const RenderView *view,
                         const uint8_t *palette)
{
    // From the view in the recording to the world, and to this view
    float to_world[3][3], turn[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, shift[3] = {0};
    invert(s->matrix, to_world);
    if (memcmp(s->matrix, view->matrix, sizeof s->matrix))
        for (int i = 0; i < 9; i++) {
            turn[i / 3][i % 3] = 0;
            for (int j = 0; j < 3; j++)
                turn[i / 3][i % 3] += to_world[i / 3][j] * view->matrix[j][i % 3];
        }
    for (int i = 0; i < 9; i++)
        shift[i % 3] += view->offset[i / 3] * view->matrix[i / 3][i % 3];
    int anchor = -1;
    float fills[SCENE_TABLES][4] = {0};
    GLint fill = at(r.object, "fill");
    GLint table = at(r.object, "table"), plain = at(r.object, "plain");
    GLint clear = at(r.object, "clear"), opacity = at(r.object, "opacity");
    glUseProgram(r.object);
    glUniformMatrix3fv(at(r.object, "turn"), 1, GL_FALSE, turn[0]);
    glUniform3fv(at(r.object, "shift"), 1, shift);
    glBindVertexArray(r.array);
    glEnable(GL_BLEND);
    for (int i = 0; i < s->draw_count; i++) {
        const SceneDraw *d = &s->draws[i];
        if (!d->count)
            continue;
        glUniform1i(table, d->table);
        glUniform1i(plain, d->blend ? -2 : d->texture < 0 ? d->color : -1);
        if (d->blend) {
            if (!fills[d->blend][3])
                fit_blend(s->tables[d->blend], palette, fills[d->blend]);
            glUniform4fv(fill, 1, fills[d->blend]);
        }
        glUniform1f(opacity, d->translucent ? 0.5f : 1);
        glUniform1i(clear, d->texture >= 0 && c->assets->textures[d->texture].transparent);
        bind(UNIT_PIXELS, GL_TEXTURE_2D, d->texture < 0 ? r.empty : object_texture(c, d->texture));
        glDepthMask(!d->translucent);
        if (d->anchor != anchor)
            set_depth(s, anchor = d->anchor, turn, shift, view->near);
        glDrawArrays(GL_TRIANGLE_FAN, d->first, d->count);
    }
    glDepthRange(0, 1);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

/* Clears nothing, as the sky fills the view. */
static void draw_view(Capture *c, const Frame *f, const Scene *s, const RenderView *view)
{
    float camera[3], to_world[3][3];
    for (int i = 0; i < 3; i++)
        camera[i] = s->position[i] + view->offset[i];
    invert(view->matrix, to_world);
    GLuint programs[] = {r.sky, r.ground, r.object};
    for (int i = 0; i < 3; i++) {
        glUseProgram(programs[i]);
        glUniform4fv(at(programs[i], "window"), 1, view->window);
        glUniform2f(at(programs[i], "depth_range"), view->near, far_z);
    }
    glEnable(GL_DEPTH_TEST);
    draw_ground(view, camera);
    // As far away as possible, so that it fills what is left
    glUseProgram(r.sky);
    glUniformMatrix3fv(at(r.sky, "to_world"), 1, GL_FALSE, to_world[0]);
    glUniform3fv(at(r.sky, "camera"), 1, camera);
    glUniform2fv(at(r.sky, "wind"), 1, s->wind);
    glUniform4i(at(r.sky, "horizon"), s->horizon[0], s->horizon[1], s->horizon[2], s->horizon[3]);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.clouds);
    glBindVertexArray(r.plain_array);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    draw_objects(c, s, view, f->picture.palette);
    glDisable(GL_DEPTH_TEST);
}

const Frame *render_update(Capture *c, bool *fresh)
{
    const Frame *f = capture_take(c, fresh);
    if (f->picture.width) {
        // The menu can switch views without advancing the guest a single frame.
        bool original = SDL_GetAtomicInt(&c->original);
        if (r.original != original) {
            r.original = original;
            *fresh = true;
        }
        if (*fresh)
            upload_frame(f);
        upload_assets(c);
    }
    return f;
}

void render_scene(Capture *c, const Frame *f, const RenderView *view)
{
    upload_scene(&f->scenes[0]);
    glClear(GL_DEPTH_BUFFER_BIT);
    draw_view(c, f, &f->scenes[0], view);
}

/* The picture of the game with its views. Without the main one, there is a
   transparent hole. */
static void draw_picture(Capture *c, const Frame *f, int left, int low, int w, int h, bool hole)
{
    float pw = f->picture.width, ph = f->picture.height, sx = w / pw, sy = h / ph;
    GLint views[SCENES][4] = {0};
    glViewport(left, low, w, h);
    glEnable(GL_SCISSOR_TEST);
    int views_to_draw = r.original ? 0 : SCENES;
    for (int i = 0; i < views_to_draw; i++) {
        const Scene *s = &f->scenes[i];
        if (!s->valid)
            continue;
        views[i][0] = s->left;
        views[i][1] = s->top;
        views[i][2] = s->left + s->width;
        views[i][3] = s->top + s->height;
        if (!i && hole)
            continue;
        glScissor(left + (int)(s->left * sx), low + (int)(h - views[i][3] * sy),
                  (int)(s->width * sx) + 2, (int)(s->height * sy) + 2);
        glClear(GL_DEPTH_BUFFER_BIT);
        RenderView view = {.left = -1, .right = 1, .bottom = -1, .top = 1, .near = 0.02f};
        view.window[0] = s->width / pw;
        view.window[1] = s->height / ph;
        view.window[2] = (2 * s->left + s->width) / pw - 1;
        view.window[3] = 1 - (2 * s->top + s->height) / ph;
        memcpy(view.matrix, s->camera, sizeof view.matrix);
        upload_scene(s);
        draw_view(c, f, s, &view);
    }
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(r.picture);
    glUniform4iv(at(r.picture, "views"), SCENES, views[0]);
    glUniform2f(at(r.picture, "scale"), sx, sy);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.screen);
    glBindVertexArray(r.plain_array);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    set_blending();
    glDisable(GL_BLEND);
}

void render_draw(Capture *c, int width, int height)
{
    bool fresh;
    const Frame *f = render_update(c, &fresh);
    int w = SDL_min(width, height * 4 / 3), h = SDL_min(height, width * 3 / 4);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (f->picture.width)
        draw_picture(c, f, (width - w) / 2, (height - h) / 2, w, h, false);
}

/* Temporarily put the saved pixels back in the screen texture. Keep
   the original intact for the desktop and for comparison shots. */
static void patch_cursor(const Frame *f, bool restore)
{
    const CursorImage *c = &f->cursor;
    const Picture *p = &f->picture;
    int x = SDL_max(0, c->left), y = SDL_max(0, c->top);
    int w = SDL_min(c->left + c->width, p->width) - x;
    int h = SDL_min(c->top + c->height, p->height) - y;
    const uint8_t *pixels = restore ? p->pixels + y * p->width + x
                                    : c->background + (y - c->top) * c->width + (x - c->left);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.screen);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, restore ? p->width : c->width);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED_INTEGER, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

static void upload_cursor(const Frame *f)
{
    const CursorImage *c = &f->cursor;
    const Picture *p = &f->picture;
    uint8_t rgba[CURSOR_SIZE * CURSOR_SIZE][4] = {0};
    for (int i = 0; i < c->width * c->height; i++) {
        if (!c->pixels[i])
            continue;
        for (int j = 0; j < 3; j++) {
            uint8_t v = p->palette[3 * c->pixels[i] + j];
            rgba[i][j] = v << 2 | v >> 4;
        }
        rgba[i][3] = 255;
    }
    bind(UNIT_CURSOR, GL_TEXTURE_2D, r.cursor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, c->width, c->height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba);
    r.hot_x = (c->hot_x + 0.5f) / c->width;
    r.hot_y = (c->hot_y + 0.5f) / c->height;
    r.original_rect[0] = (float)p->width / c->width;
    r.original_rect[1] = (float)p->height / c->height;
    r.original_rect[2] = -(float)c->left / c->width;
    r.original_rect[3] = -(float)c->top / c->height;
}

void render_cursor(float x, float y)
{
    memcpy(r.cursor_rect, r.original_rect, sizeof r.cursor_rect);
    if (x >= 0 && y >= 0 && r.cursor_rect[0] > 0) {
        r.cursor_rect[2] = r.hot_x - x * r.cursor_rect[0];
        r.cursor_rect[3] = r.hot_y - y * r.cursor_rect[1];
    }
}

GLuint render_panel(Capture *c, const Frame *f, bool hole)
{
    enum { WIDTH = 1600, HEIGHT = 1200 };
    GLint before;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &before);
    glActiveTexture(GL_TEXTURE0 + UNIT_PIXELS);
    if (!r.panel) {
        glGenTextures(1, &r.panel);
        glBindTexture(GL_TEXTURE_2D, r.panel);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, WIDTH, HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenRenderbuffers(1, &r.panel_depth);
        glBindRenderbuffer(GL_RENDERBUFFER, r.panel_depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, WIDTH, HEIGHT);
        glGenFramebuffers(1, &r.panel_buffer);
        glBindFramebuffer(GL_FRAMEBUFFER, r.panel_buffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r.panel, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
                                  r.panel_depth);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, r.panel_buffer);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (f->cursor.width) {
        upload_cursor(f);
        patch_cursor(f, false);
    } else
        memcpy(r.original_rect, (float[]){0, 0, -1, -1}, sizeof r.original_rect);
    draw_picture(c, f, 0, 0, WIDTH, HEIGHT, hole);
    if (f->cursor.width)
        patch_cursor(f, true);
    glBindFramebuffer(GL_FRAMEBUFFER, before);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, r.panel);
    glGenerateMipmap(GL_TEXTURE_2D);
    return r.panel;
}

void render_texture(GLuint texture, const float corners[4][4])
{
    glUseProgram(r.copy);
    glUniform4fv(at(r.copy, "corners"), 4, corners[0]);
    glBindVertexArray(r.plain_array);
    render_draw_panel(r.copy, texture, GL_TRIANGLE_STRIP, 0, 4);
}

void render_draw_panel(GLuint program, GLuint texture, GLenum mode, int first, int count)
{
    glUniform1i(at(program, "panel"), UNIT_PIXELS);
    glUniform1i(at(program, "cursor"), UNIT_CURSOR);
    glUniform4fv(at(program, "cursor_rect"), 1,
                 texture == r.panel ? r.cursor_rect : (float[]){0, 0, -1, -1});
    bind(UNIT_CURSOR, GL_TEXTURE_2D, r.cursor);
    bind(UNIT_PIXELS, GL_TEXTURE_2D, texture);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(mode, first, count);
    set_blending();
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
