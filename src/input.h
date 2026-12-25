/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "gamepad.h"

/* Turns SDL events into input of the guest */
typedef struct {
    Guest *guest;
    SDL_Window *window;
    bool down[SDL_SCANCODE_COUNT];
    unsigned buttons;
    Gamepad gamepad;
} Input;

void input_event(Input *in, const SDL_Event *event);
void input_release(Input *in);
