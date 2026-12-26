/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "gamepad.h"

typedef enum { POINTER_HEAD, POINTER_HAND, POINTER_MANUAL } PointerMode;

typedef struct {
    bool open, dirty;
    bool blocked[SDL_GAMEPAD_AXIS_COUNT]; // Triggers held in the menu
    int row;
    PointerMode pointer;
    int scale; // World size in percent
} DebugMenu;

/* Turns SDL events into input of the guest */
typedef struct {
    Guest *guest;
    SDL_Window *window;
    bool down[SDL_SCANCODE_COUNT];
    unsigned buttons;
    Gamepad gamepad;
    DebugMenu debug;
} Input;

void input_init(Input *in, Guest *guest);
void input_event(Input *in, const SDL_Event *event);
void input_release(Input *in);
