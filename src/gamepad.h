/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "guest.h"

enum { TRIGGER_ON = 10000, TRIGGER_OFF = 7000 };

typedef struct {
    int deadzone, turn, cursor; // Percent
    int pitch; // 1 normal, -1 inverted, 0 off
} GamepadSettings;

/* Plays the game with a gamepad. Its sticks move the joystick of the guest in
   a mission, and the mouse elsewhere. Buttons press keys and mouse buttons. */
typedef struct {
    Guest *guest;
    GamepadSettings settings;
    bool mission;
    bool squad;         // Left shoulder: the second set of actions
    bool aiming;        // Left trigger: the right stick moves the cursor
    bool run;           // Until the left stick is back in the middle
    bool options; // On the screen, as far as the gamepad knows
    float aim_x, aim_y; // Where the cursor was before
    bool parked; // The mission is paused, and the cursor was here:
    float pause_x, pause_y;
    int16_t axes[SDL_GAMEPAD_AXIS_COUNT];
    uint16_t pressed[SDL_GAMEPAD_BUTTON_COUNT + 2]; // What each one holds down, triggers last
    bool held[7];                                   // Keys for the sticks
    uint64_t updated;
} Gamepad;

/* Thread-safe, as the rest */
void gamepad_event(Gamepad *p, const SDL_Event *event);
/* Call it regularly on the thread of the guest. */
void gamepad_update(Gamepad *p);
void gamepad_release(Gamepad *p);
void gamepad_options(Gamepad *p);
