/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "gamepad.h"

/* A headset through OpenXR, with the current OpenGL context. Prints what is
   wrong if there is none. */
bool vr_open(Guest *guest, Gamepad *pad);
void vr_close(void);
/* Whether it is still there. The runtime may end it. */
bool vr_active(void);
/* Read the controllers, and wait for and draw a frame if the headset wants
   one. Returns false if it was not drawn. */
bool vr_frame(void);
/* The left eye into the window */
void vr_mirror(int width, int height);
/* For scripts: save both eyes, side by side. */
bool vr_save(const char *path);
