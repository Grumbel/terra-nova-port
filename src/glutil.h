/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <epoxy/gl.h>

/* Compiles for OpenGL 3.3. Returns zero after printing errors. */
GLuint gl_program(const char *common, const char *vertex, const char *fragment);
/* A texture of whole numbers, read with texelFetch() */
GLuint gl_table(GLenum target);
