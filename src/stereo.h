/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "render.h"

/* The game for a headset. Its room has x to the right, y up and z back, in
   meters, with the middle where the head was at the start. The world is around
   it. The instruments follow the suit and the sight stays on the target. */
typedef struct {
    float position[3], axes[3][3];  // To the right, up and back
    float left, right, bottom, top; // Tangents
} Eye;

typedef enum {
    STYLE_COCKPIT, // Room to look around, with solid instruments
    STYLE_HELMET,  // Close to the head, but it faces the front of the suit
    STYLE_HEAD,    // The same turns with the head
    STYLE_NONE     // Only the sight and the floating screens
} SuitStyle;

typedef struct {
    float world, cockpit; // Sizes
    SuitStyle style;
} Suit;

/* The midpoint and common orientation, including canted displays. */
Eye stereo_head(const Eye eyes[2]);
/* Take the newest frame, and tell the game what the head can see. */
void stereo_update(Capture *c, const Eye eyes[2], const Eye *head);
/* Into the current framebuffer */
void stereo_draw(Capture *c, const Eye *eye, int width, int height, const Suit *suit);
/* The port menu on a fixed screen in the room. */
void stereo_overlay(const Eye *eye, GLuint texture, float aspect);
/* From the eye image to the port menu, as fractions from the top left. */
bool stereo_overlay_point(const Eye *eye, float aspect, float *x, float *y);
/* Map a ray through an instrument or the sight back to the original picture,
   as fractions from the top left. */
bool stereo_point(const float origin[3], const float direction[3], const Suit *suit, float *x,
                  float *y);
/* For headless scripts. Prepare the left (-1) or right (+1) eye at the last look. */
Eye stereo_preview(Capture *c, int side);
/* Discard motion interpolation and panel placement after loading. */
void stereo_reset(void);
void stereo_quit(void);
