/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "stereo.h"

/* For the usual 320 x 200 helmet only. Place its sight at the given distance
   and pixel size in metres. Fall back to the original panel on failure. */
bool cockpit_prepare(const Frame *frame, float distance, float pixel, float aspect);
void cockpit_quit(void);
/* In the suit, x is right, y up and z forward. The size scales the cockpit
   or helmet around the origin. The sight and the floating screens keep
   their distance. Only a helmet on the head moves along with it. */
#define HELMET_SIZE 0.3f // Where a helmet is as large as a real one
void cockpit_draw(const Eye *eye, const Eye *head, const float window[4], GLuint panel,
                  const Suit *suit);
bool cockpit_point(const float origin[3], const float direction[3], const Suit *suit, float *x,
                   float *y);
bool cockpit_on_sight(float u, float v);
