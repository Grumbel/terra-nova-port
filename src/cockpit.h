/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "stereo.h"

/* For the usual 320 x 200 helmet only. Place its sight at the given distance
   and pixel size in metres. Fall back to the original panel on failure. */
bool cockpit_prepare(const Frame *frame, float distance, float pixel, float aspect);
void cockpit_quit(void);
/* In the suit, x is right, y up and z forward. The size scales the cockpit
   around the origin. The sight keeps its distance. A helmet moves along with
   the head, and its screens keep facing the front of the suit. */
void cockpit_draw(const Eye *eye, const Eye *head, const float window[4], GLuint panel,
                  const Suit *suit);
bool cockpit_point(const float origin[3], const float direction[3], const float head[3],
                   const Suit *suit, float *x, float *y);
bool cockpit_on_sight(float u, float v);
