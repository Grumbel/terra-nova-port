/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "gamepad.h"
#include "menu.h"

/* Turns SDL events into input of the guest */
typedef struct Input {
    Guest *guest;
    SDL_Window *window;
    bool down[SDL_SCANCODE_COUNT];
    unsigned buttons;
    Gamepad gamepad;
    Menu menu;
} Input;

void input_init(Input *in, Guest *guest, const char *config);
void input_event(Input *in, const SDL_Event *event);
void input_release(Input *in);
