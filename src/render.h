/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "capture.h"
#include <epoxy/gl.h>

/* How to look at a scene. The axes are those of Scene. */
typedef struct {
    float matrix[3][3];
    float offset[3];                // From the camera of the game, in cells
    float left, right, bottom, top; // Where the view ends, for z = 1
    float window[4];                // Scale and offset of x and y in the viewport
    float near;
} RenderView;

/* Draws frames into the current context, OpenGL 3.3. */
bool render_init(void);
void render_quit(void);
/* The picture has 4:3, as large as possible. */
void render_draw(Capture *c, int width, int height);
bool render_save(const char *path, int width, int height);

/* In parts, for a headset. The newest frame: */
const Frame *render_update(Capture *c, bool *fresh);
/* Its main scene, which has to be valid, into the current viewport */
void render_scene(Capture *c, const Frame *f, const RenderView *view);
/* The rest as a texture, with or without a hole for the main scene */
GLuint render_panel(Capture *c, const Frame *f, bool hole);
/* Position the cursor independently of the captured picture. Negative
   coordinates restore the original location. */
void render_cursor(float x, float y);
/* Shared by flat panels and the cockpit. */
extern const char render_panel_source[];
/* A texture with its corners in clip space: bottom left, bottom right, top
   left, top right */
void render_texture(GLuint texture, const float corners[4][4]);
/* Draw the current vertex array with the premultiplied panel texture. */
void render_draw_panel(GLuint program, GLuint texture, GLenum mode, int first, int count);
