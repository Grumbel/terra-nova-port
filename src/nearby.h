/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

struct Guest;

enum { NEARBY_CELLS = 500, NEARBY_POINTS = 750 }; // What the game allocates

/* Replace the terrain cells near the camera that the game has collected by all
   that a wide view can show, with their corners. Tangent is that of half the
   field of view. Takes the addresses of the camera and the lens. */
void nearby_collect(struct Guest *g, uint32_t camera, uint32_t lens, float tangent);
