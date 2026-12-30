/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "input.h"

/* Input at given times, for tests. Each line has a time in milliseconds and
   one of: key SCAN, down SCAN, up SCAN, move DX DY, click BUTTON,
   axis NUMBER VALUE, pad NUMBER, hold NUMBER, free NUMBER, save FILE, quit,
   shot FILE (as in the window), drawn FILE (the same by the game), view 0 (that of the game) or 1 (OpenGL),
   look YAW PITCH (record the scene for a head that looks there, in degrees).
   With --headless, left FILE or right FILE saves that eye at the last look.
   Add --vr to aim at the last look when saving an eye.
   Numbers of axes and gamepad buttons are those of SDL. */
typedef struct {
    uint64_t ms;
    char action[8], text[240];
    int a, b;
} ScriptLine;

typedef struct {
    ScriptLine lines[256];
    int count, next;
    void (*shot)(void *user, const char *path, int eye);
    void *shot_user;
} Script;

bool script_load(Script *s, const char *path);
/* On the thread of the guest */
void script_run(Script *s, Guest *g, Input *input, uint64_t now);
