/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "input.h"
#include "stereo.h"

/* A headset through OpenXR, with the current OpenGL context. Prints what is
   wrong if there is none. */
bool vr_open(Input *input);
/* Also used by headless previews. */
void vr_head_pointer(Input *input, const Eye *head);
void vr_close(void);
/* Between frames: change to the mode that the menu wants. */
void vr_switch(Input *input);
/* Whether it is still there. The runtime may end it. */
bool vr_active(void);
/* Whether the headset has the picture, and not the window. It is not while the
   headset sleeps, or nobody wears it in auto mode. */
bool vr_shown(void);
/* Read the controllers, and wait for and draw a frame if the headset wants
   one. Returns false if it was not drawn. */
bool vr_frame(void);
/* The left eye into the window */
void vr_mirror(int width, int height);
/* Undo the mirror's crop for a point in the window, in fractions. */
const Eye *vr_mirror_eye(float *x, float *y);
/* For scripts: save both eyes, side by side. */
bool vr_save(const char *path);
void vr_recenter(void);
/* What the runtime of SteamVR needs, on Linux */
void vr_load_libraries(void);
