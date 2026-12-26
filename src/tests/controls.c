/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "../vr.h"
#include <assert.h>

static void axis(Input *in, int axis, int value)
{
    SDL_Event e = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .axis = axis, .value = value}};
    input_event(in, &e);
    gamepad_update(&in->gamepad);
}

static void button(Input *in, int button, bool down)
{
    SDL_Event e = {
        .gbutton = {.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP,
                    .button = button}};
    input_event(in, &e);
}

static void tap(Input *in, int code)
{
    button(in, code, true);
    button(in, code, false);
}

static void check_menu(Input *in)
{
    Guest *g = in->guest;
    unsigned keys = g->key_write;
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 30000);
    assert(g->mouse.buttons == 1);
    axis(in, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 30000);
    tap(in, SDL_GAMEPAD_BUTTON_START);
    assert(in->debug.open && !g->mouse.buttons && !g->gameport.axes[1]);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 25000);
    assert(!g->mouse.buttons);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(in->debug.pointer == POINTER_HAND);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(in->debug.pointer == POINTER_MANUAL);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(in->debug.scale == 110);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    tap(in, SDL_GAMEPAD_BUTTON_EAST);
    assert(!in->debug.open && g->key_write == keys);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 15000);
    assert(!g->mouse.buttons);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 20000);
    assert(g->mouse.buttons == 1);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHTX, 32767);
    assert(g->gameport.axes[0] > .9f && g->gameport.axes[0] < 1);

    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F7}};
    input_event(in, &e);
    assert(in->debug.open && !g->gameport.axes[0]);
    for (int i = 0; i < 3; i++)
        tap(in, SDL_GAMEPAD_BUTTON_DPAD_UP);
    tap(in, SDL_GAMEPAD_BUTTON_SOUTH);
    assert(in->debug.pointer == POINTER_HEAD && in->debug.scale == 100);
    assert(in->gamepad.settings.turn == 100 && g->key_write == keys);
    input_event(in, &e);
    assert(!in->debug.open);
}

static void check_head(void)
{
    // Symmetrically canted displays and the player leaning to the right.
    Eye eyes[2] = {{.position = {.068f, 0, 0}, .axes = {{.8f, 0, -.6f}, {0, 1, 0}, {.6f, 0, .8f}}},
                   {.position = {.132f, 0, 0}, .axes = {{.8f, 0, .6f}, {0, 1, 0}, {-.6f, 0, .8f}}}};
    Eye head = stereo_head(eyes);
    assert(SDL_fabsf(head.position[0] - .1f) < .00001f);
    assert(head.axes[2][0] == 0 && head.axes[2][2] == 1);
}

int main(void)
{
    static Guest g;
    Input in;
    input_init(&in, &g);
    g.lock = SDL_CreateMutex();
    g.video.width = 320;
    g.video.height = 200;
    g.now = g.drawn = SDL_NS_PER_SECOND;
    g.mouse = (Mouse){.max_x = 638, .max_y = 199, .x = 320, .y = 75};

    // Drift, then a short push on each stick.
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, -2000);
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 3000);
    assert(!g.gameport.axes[0] && !g.gameport.axes[1]);
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, -12000);
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 12000);
    assert(g.gameport.axes[1] < -.4f && g.gameport.axes[0] > .23f && g.gameport.axes[0] < .5f);

    // SDL stick up is negative Y. Walking and turning are independent.
    axis(&in, SDL_GAMEPAD_AXIS_RIGHTX, 32767);
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, 32767);
    assert(g.gameport.axes[1] == 1 && g.gameport.axes[0] == 1);
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, 0);
    assert(!g.gameport.axes[1] && g.gameport.axes[0] == 1);
    axis(&in, SDL_GAMEPAD_AXIS_LEFTY, -32768);
    assert(g.gameport.axes[1] == -1 && g.gameport.axes[0] == 1);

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
    check_menu(&in);
    check_head();
    input_release(&in);
    assert(!g.gameport.axes[0] && !g.gameport.axes[1]);
    SDL_DestroyMutex(g.lock);
    return 0;
}
