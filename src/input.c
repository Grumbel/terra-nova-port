/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "input.h"
#include "keyboard.h"

void input_init(Input *in, Guest *guest, const char *config)
{
    *in = (Input){.guest = guest, .gamepad.guest = guest};
    menu_init(in, config);
}

/* The mouse stays in the window from the first click until Ctrl+F10. */
static void grab(Input *in, bool on)
{
    SDL_SetWindowRelativeMouseMode(in->window, on);
}

static void key(Input *in, SDL_Scancode code, bool down)
{
    if (code >= SDL_arraysize(scan_table) || !scan_table[code] || in->down[code] == down)
        return;
    in->down[code] = down;
    // F12 belongs to the port menu. Keep the mission map layer on F6.
    if (code == SDL_SCANCODE_F6)
        code = SDL_SCANCODE_F12;
    guest_key(in->guest, scan_table[code] | (extended_key(code) ? 0x100 : 0), down);
}

static void button(Input *in, unsigned number, bool down)
{
    if (!(in->buttons >> number & 1) == !down)
        return;
    in->buttons ^= 1u << number;
    guest_mouse_button(in->guest, number, down);
}

void input_release(Input *in)
{
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
        if (in->down[i])
            key(in, i, false);
    for (unsigned i = 0; i < 3; i++)
        button(in, i, false);
    gamepad_release(&in->gamepad);
}

void input_event(Input *in, const SDL_Event *e)
{
    if (menu_event(in, e))
        return;
    static const int8_t buttons[] = {-1, 0, 2, 1};
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        if (e->key.scancode == SDL_SCANCODE_F10 && (e->key.mod & SDL_KMOD_CTRL)) {
            grab(in, !SDL_GetWindowRelativeMouseMode(in->window));
            break;
        }
        if (!e->key.repeat)
            key(in, e->key.scancode, true);
        break;
    case SDL_EVENT_KEY_UP:
        key(in, e->key.scancode, false);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (SDL_GetWindowRelativeMouseMode(in->window))
            guest_mouse_move(in->guest, e->motion.xrel, e->motion.yrel);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!SDL_GetWindowRelativeMouseMode(in->window)) {
            grab(in, true);
            break;
        }
        if (e->button.button < SDL_arraysize(buttons))
            button(in, buttons[e->button.button], true);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button < SDL_arraysize(buttons))
            button(in, buttons[e->button.button], false);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        input_release(in);
        break;
    default:
        gamepad_event(&in->gamepad, e);
    }
}
