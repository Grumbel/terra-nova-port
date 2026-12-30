/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "video.h"

/* The 3D view of a mission as the game describes it to its own renderer.
   docs/renderer.md explains the values. */
enum {
    FINE_POINTS = 513, // Per side of the detailed ground
    COARSE_POINTS = 257,
    TILES = 64,
    TILE_SIZE = 64,
    CLOUD_SIZE = 256,
    SCENE_VERTICES = 32768,
    SCENE_DRAWS = 8192,
    SCENE_TABLES = 144,
    LIGHT_TABLE = 0, // First line, 15 is the brightest
    HAZE_TABLE = 16,
    CLOUD_TABLE = 32,
    WATER_TABLE = 40,
    OTHER_TABLES = 56,
    WATER_FIRST = 0xa2,
    WATER_COLORS = 14,
    SCENE_TEXTURES = 4096,
    VIEW_COLOR = 0xfe, // Marks the first view in the picture of the game
    SCENES = 4,        // The next ones have the colors below.
    MAIN_WIDTH = 200,  // Narrower views are extra cameras.
};

/* Coordinates of the view: x and y grow to the right and up, and the picture
   ends where they are as large as z. */
typedef struct {
    float x, y, z, u, v;
} SceneVertex;

/* A convex polygon. Lines and dots become thin ones. */
typedef struct {
    int first, count;
    int texture; // Or -1 for a plain color
    int table;   // Line of the tables, or -1
    int blend;   // Line that gives the new color for each one behind, or 0
    int anchor;  // Vertex whose distance counts for all of it, or -1
    uint8_t color;
    bool translucent;
} SceneDraw;

typedef struct {
    bool valid;
    uint32_t view, row;           // Its address in the buffer of the game
    int left, top, width, height; // Of the view in the picture
    /* Row, minus the height, and column of the camera in cells, and what one
       cell along each adds to x, y and z */
    float position[3], matrix[3][3];
    /* The matrix of the camera that the interface belongs to. It is another one
       if the scene was recorded for a headset. */
    float camera[3][3];
    bool wide;
    float wind[2];
    uint8_t horizon[4]; // Colors of the sky behind the clouds, the last one far away
    // The game mirrors rows above the waterline, before drawing the interface.
    bool reflections;
    int waterline, water_end;
    float ripple[WATER_COLORS][2];
    uint8_t tables[SCENE_TABLES][256];
    int table_count, vertex_count, draw_count;
    SceneVertex vertices[SCENE_VERTICES];
    SceneDraw draws[SCENE_DRAWS];
    uint8_t drawn[320 * 200]; // Original view for reflections and comparisons
} Scene;

typedef struct {
    uint64_t hash;
    int width, height;
    bool transparent; // Color 0
    uint8_t *pixels;
} SceneTexture;

/* What changes rarely. The serial grows with each change. */
typedef struct {
    unsigned ground_serial, tiles_serial, clouds_serial;
    uint8_t fine[FINE_POINTS * FINE_POINTS * 3], coarse[COARSE_POINTS * COARSE_POINTS * 3];
    uint8_t tiles[TILES][TILE_SIZE * TILE_SIZE];
    uint8_t clouds[CLOUD_SIZE * CLOUD_SIZE];
    SceneTexture textures[SCENE_TEXTURES];
    int texture_count; // They stay until the end.
} SceneAssets;

/* The mouse image and the pixels saved under it. A zero width leaves
   the cursor in the picture, as on the desktop. */
enum { CURSOR_SIZE = 64 };
typedef struct {
    int left, top, width, height, hot_x, hot_y;
    uint8_t pixels[CURSOR_SIZE * CURSOR_SIZE], background[CURSOR_SIZE * CURSOR_SIZE];
} CursorImage;

/* A finished frame: the picture of the game and the views that belong to it,
   the main one first */
typedef struct {
    Picture picture;
    CursorImage cursor;
    Scene scenes[SCENES];
} Frame;
