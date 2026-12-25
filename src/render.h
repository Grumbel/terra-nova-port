/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "capture.h"

/* Draws frames into the current context, OpenGL 3.3. */
bool render_init(void);
void render_quit(void);
/* The picture has 4:3, as large as possible. */
void render_draw(Capture *c, int width, int height);
bool render_save(const char *path, int width, int height);
