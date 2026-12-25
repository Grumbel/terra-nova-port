/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "gamepad.h"

/* Input at given times, for tests. Each line has a time in milliseconds and
   one of: key SCAN, down SCAN, up SCAN, move DX DY, click BUTTON,
   axis NUMBER VALUE, pad NUMBER, hold NUMBER, free NUMBER, save FILE, quit.
   Numbers of axes and gamepad buttons are those of SDL. */
typedef struct {
    uint64_t ms;
    char action[8], text[240];
    int a, b;
} ScriptLine;

typedef struct {
    ScriptLine lines[256];
    int count, next;
} Script;

bool script_load(Script *s, const char *path);
/* On the thread of the guest */
void script_run(Script *s, Guest *g, Gamepad *pad);
