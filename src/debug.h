/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "input.h"
#include "stereo.h"

void debug_defaults(Input *in);
/* Consumes navigation and keeps it out of the game. */
bool debug_event(Input *in, const SDL_Event *event);
/* On the desktop, or projected into an eye when head and eye are given. */
void debug_draw(Input *in, int width, int height, const Eye *head, const Eye *eye);
void debug_quit(void);
