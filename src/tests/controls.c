/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "../input.h"
#include <assert.h>

static void axis(Input *in, int axis, int value)
{
    SDL_Event e = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .axis = axis, .value = value}};
    input_event(in, &e);
    gamepad_update(&in->gamepad);
}

static void button(Input *in, int button, bool down)
{
    SDL_Event e = {.gbutton = {.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN
                                            : SDL_EVENT_GAMEPAD_BUTTON_UP,
                               .button = button}};
    input_event(in, &e);
}

int main(void)
{
    static Guest g;
    Input in = {.guest = &g, .gamepad.guest = &g};
    g.lock = SDL_CreateMutex();
    g.video.width = 320;
    g.video.height = 200;
    g.now = g.drawn = SDL_NS_PER_SECOND;
    g.mouse = (Mouse){.max_x = 638, .max_y = 199, .x = 320, .y = 75};

    // Drift, then a short push on each stick, then a full turn.
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, -2000);
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 3000);
    assert(!g.gameport.axes[0] && !g.gameport.axes[1]);
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, -12000);
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 12000);
    assert(g.gameport.axes[1] < -.4f && g.gameport.axes[0] > .23f && g.gameport.axes[0] < .5f);
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 32767);
    assert(g.gameport.axes[0] == 1);

    // LT lends the stick to the cursor. Releasing it restores the sight.
    g.now += 50 * SDL_NS_PER_MS;
    axis(&in, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 30000);
    assert(!g.gameport.axes[0] && g.mouse.x > 320);
    axis(&in, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
    assert(g.gameport.axes[0] == 1 && g.mouse.x == 320);

    // Y cycles forward, LB+Y orders an attack, even if LB comes up first.
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, true);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, false);
    button(&in, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, true);
    button(&in, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, false);
    const uint8_t expected[] = {21, 21 | 128, 56, 20, 20 | 128, 56 | 128};
    assert(g.key_write == sizeof expected && !memcmp(g.keys, expected, sizeof expected));
    input_release(&in);
    assert(!g.gameport.axes[0] && !g.gameport.axes[1]);
    SDL_DestroyMutex(g.lock);
    return 0;
}
