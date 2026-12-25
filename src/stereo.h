/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "render.h"

/* The game for a headset. Its room has x to the right, y up and z back, in
   meters, with the middle where the head was at the start. The world is around
   it, and the interface a surface in it. In missions that surface follows the
   view of the game, so that its cursor points to the right place. */
typedef struct {
    float position[3], axes[3][3];  // To the right, up and back
    float left, right, bottom, top; // Tangents
} Eye;

/* Take the newest frame, and tell the game what the head can see. */
void stereo_update(Capture *c, const Eye eyes[2]);
/* Into the current framebuffer */
void stereo_draw(Capture *c, const Eye *eye, int width, int height);
/* Where a ray meets the picture, as fractions from the top left. Returns false
   if that is well outside. */
bool stereo_point(const float origin[3], const float direction[3], float *x, float *y);
