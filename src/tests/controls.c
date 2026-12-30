/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../vr.h"
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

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

static void key(Input *in, SDL_Scancode code)
{
    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = code}};
    input_event(in, &e);
    e.type = SDL_EVENT_KEY_UP;
    input_event(in, &e);
}

static void check_menu(Input *in)
{
    Guest *g = in->guest;
    Menu *m = &in->menu;
    unsigned keys = g->key_write;
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 30000);
    assert(g->mouse.buttons == 1);
    tap(in, SDL_GAMEPAD_BUTTON_START);
    assert(m->open && SDL_GetAtomicInt(&m->paused) && !g->mouse.buttons);
    assert(!g->gameport.axes[0] && !g->gameport.axes[1] && g->key_write == keys);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, -31000);
    assert(m->items[m->row] == CONTINUE);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 25000);
    assert(!g->mouse.buttons);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_UP);
    assert(m->items[m->row] == QUIT);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    assert(m->items[m->row] == CONTINUE);

    // One step per deflection, with a neutral position between steps.
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 22000);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 31000);
    assert(m->items[m->row] == SAVE);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    assert(m->items[m->row] == LOAD);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    assert(m->items[m->row] == GRAPHICS);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 0);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 30000);
    assert(m->items[m->row] == CONTROLS);
    tap(in, SDL_GAMEPAD_BUTTON_SOUTH);
    assert(m->page == CONTROLS);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    assert(in->gamepad.settings.turn == 95);
    tap(in, SDL_GAMEPAD_BUTTON_EAST);
    assert(m->page == MAIN && m->items[m->row] == CONTROLS);
    button(in, SDL_GAMEPAD_BUTTON_START, true);
    assert(!m->open && SDL_GetAtomicInt(&m->paused));
    tap(in, SDL_GAMEPAD_BUTTON_SOUTH);
    button(in, SDL_GAMEPAD_BUTTON_START, false);
    assert(!SDL_GetAtomicInt(&m->paused) && g->key_write == keys);

    // Do not move or fire on the way back to center.
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 15000);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 18000);
    assert(!g->mouse.buttons && !g->gameport.axes[1]);
    axis(in, SDL_GAMEPAD_AXIS_LEFTY, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 20000);
    assert(g->mouse.buttons == 1);
    axis(in, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHTX, 0);
    axis(in, SDL_GAMEPAD_AXIS_RIGHTX, 32767);
    assert(g->gameport.axes[0] > .9f && g->gameport.axes[0] < 1);

    key(in, SDL_SCANCODE_F12);
    assert(m->open && !g->gameport.axes[0]);
    for (int i = 0; i < 4; i++)
        key(in, SDL_SCANCODE_DOWN);
    key(in, SDL_SCANCODE_RETURN);
    key(in, SDL_SCANCODE_UP);
    key(in, SDL_SCANCODE_UP);
    key(in, SDL_SCANCODE_SPACE);
    assert(in->gamepad.settings.turn == 100);
    key(in, SDL_SCANCODE_BACKSPACE);
    key(in, SDL_SCANCODE_ESCAPE);
    assert(!m->open && g->key_write == keys);

    m->headset = HEADSET_ON;
    tap(in, SDL_GAMEPAD_BUTTON_GUIDE);
    for (int i = 0; i < 4; i++)
        tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_SOUTH);
    assert(m->page == HEADSET);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(m->settings[POINTER] == POINTER_HAND);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(m->settings[POINTER] == POINTER_MANUAL);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(m->settings[SCALE] == 110);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(menu_suit(m).style == STYLE_HELMET);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(menu_suit(m).style == STYLE_HEAD);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(menu_suit(m).style == STYLE_NONE);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    assert(menu_suit(m).style == STYLE_COCKPIT);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    tap(in, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    assert(m->settings[COCKPIT] == 95);
    tap(in, SDL_GAMEPAD_BUTTON_GUIDE);
    assert(!m->open && g->key_write == keys);
}

static void click(Input *in, int x, int row)
{
    SDL_Event e = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN,
                              .button = SDL_BUTTON_LEFT,
                              .x = x,
                              .y = FIRST_ROW + row * ROW_HEIGHT + 5}};
    input_event(in, &e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    input_event(in, &e);
}

static void check_desktop(Guest *g)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    Sound *s = &g->sound;
    s->device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    SDL_AudioSpec format = {SDL_AUDIO_U8, 1, 22050};
    s->samples = SDL_CreateAudioStream(&format, &format);
    assert(s->device && s->samples && SDL_PutAudioStreamData(s->samples, "audio", 5));

    char dir[] = "/tmp/terranova-test-XXXXXX", path[128];
    assert(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/settings.conf", dir);
    Input in;
    input_init(&in, g, path);
    in.window = SDL_CreateWindow("test", MENU_W, MENU_H, SDL_WINDOW_HIDDEN);
    assert(in.window);
    unsigned keys = g->key_write;
    key(&in, SDL_SCANCODE_F7);
    assert(SDL_AudioDevicePaused(s->device) && !SDL_GetAudioStreamQueued(s->samples));
    // The menu asks for a mode, and the window changes it between frames.
    Menu *m = &in.menu;
    click(&in, 200, 3);
    assert(m->page == GRAPHICS && m->items[0] == RENDERER && m->items[2] == SWITCH);
    click(&in, 200, 2);
    assert(SDL_GetAtomicInt(&m->wanted) == HEADSET_ON && m->headset == HEADSET_OFF);
    key(&in, SDL_SCANCODE_RIGHT);
    assert(SDL_GetAtomicInt(&m->wanted) == HEADSET_AUTO);
    m->headset = HEADSET_AUTO;
    menu_refresh(&in);
    assert(m->items[0] == RENDERER && m->items[m->row] == SWITCH);
    key(&in, SDL_SCANCODE_LEFT);
    m->headset = HEADSET_ON;
    menu_refresh(&in);
    assert(m->items[0] == FULL_SCREEN && m->items[m->row] == SWITCH);
    key(&in, SDL_SCANCODE_ESCAPE);
    assert(m->page == MAIN && m->items[m->row] == GRAPHICS);
    for (int i = 0; i < 3; i++)
        key(&in, SDL_SCANCODE_DOWN);
    key(&in, SDL_SCANCODE_RETURN);
    assert(m->page == HEADSET);
    // It is switched off or goes away while its page is open.
    m->headset = HEADSET_OFF;
    menu_refresh(&in);
    assert(m->page == MAIN && m->row < m->count);
    SDL_SetAtomicInt(&m->wanted, HEADSET_OFF);
    click(&in, 200, 4);
    assert(in.menu.page == SOUND);
    click(&in, 200, 0);
    assert(SDL_GetAudioStreamGain(s->samples) == 0);
    click(&in, 200, 0);
    click(&in, MENU_RIGHT - 12 - 8 * 8, 1); // Left arrow on < 100% >
    assert(in.menu.settings[EFFECTS] == 95 && SDL_GetAudioStreamGain(s->samples) == .95f);
    click(&in, 200, 2);
    click(&in, 200, 0);
    assert(!SDL_GetAtomicInt(&in.menu.paused) && !SDL_AudioDevicePaused(s->device));
    assert(g->key_write == keys && !g->mouse.buttons);
    key(&in, SDL_SCANCODE_F6);
    assert(g->keys[keys] == 88 && g->keys[keys + 1] == (88 | 128));

    // Reopen the configuration in a fresh session.
    Input next;
    input_init(&next, g, path);
    assert(next.menu.settings[EFFECTS] == 95 && !next.menu.settings[MUTE]);
    assert(!unlink(path) && !rmdir(dir));
    SDL_DestroyWindow(in.window);
    sound_destroy(s);
    SDL_Quit();
}

static void check_original(void)
{
    static Frame frame;
    static Picture scratch;
    frame.picture.width = 3;
    frame.picture.height = 1;
    frame.picture.pixels[1] = VIEW_COLOR;
    frame.picture.pixels[2] = 9; // HUD drawn on top of the scene
    assert(capture_original(&frame, &scratch) == &frame.picture);
    Scene *scene = &frame.scenes[0];
    scene->valid = true;
    scene->left = 1;
    scene->width = 2;
    scene->height = 1;
    scene->drawn[0] = 42;
    scene->drawn[1] = 43;
    const Picture *picture = capture_original(&frame, &scratch);
    assert(picture->pixels[1] == 42 && picture->pixels[2] == 9);
    assert(frame.picture.pixels[1] == VIEW_COLOR);
}

static void check_head(void)
{
    // Symmetrically canted displays and the player leaning to the right.
    Eye eyes[2] = {{.position = {.068f, 0, 0}, .axes = {{.8f, 0, -.6f}, {0, 1, 0}, {.6f, 0, .8f}}},
                   {.position = {.132f, 0, 0}, .axes = {{.8f, 0, .6f}, {0, 1, 0}, {-.6f, 0, .8f}}}};
    Eye head = stereo_head(eyes);
    assert(SDL_fabsf(head.position[0] - .1f) < .00001f);
    assert(head.axes[2][0] == 0 && head.axes[2][2] == 1);

    // Lean right and up. The centre of the room's menu moves left and down.
    Eye eye = {.position = {.3f, .15f, 0},
               .axes = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
               .left = -1,
               .right = 1,
               .bottom = -1,
               .top = 1};
    float x = .4f, y = .55f;
    assert(stereo_overlay_point(&eye, 4.f / 3, &x, &y));
    assert(SDL_fabsf(x - .5f) < .00001f && SDL_fabsf(y - .5f) < .00001f);
    eye.axes[0][0] = eye.axes[2][2] = -1;
    assert(!stereo_overlay_point(&eye, 4.f / 3, &x, &y));
}

int main(void)
{
    static Guest g;
    Input in;
    g.lock = SDL_CreateMutex();
    input_init(&in, &g, NULL);
    g.video.width = 320;
    g.video.height = 200;
    g.clock.now = g.drawn = SDL_NS_PER_SECOND;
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
    g.clock.now += 50 * SDL_NS_PER_MS;
    axis(&in, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 30000);
    assert(!g.gameport.axes[0] && g.mouse.x > 320);
    axis(&in, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
    assert(g.gameport.axes[0] == 1 && g.mouse.x == 320);

    // Y cycles forward, RB+Y orders an attack, even if RB comes up first.
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, true);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, false);
    button(&in, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, true);
    button(&in, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, false);
    button(&in, SDL_GAMEPAD_BUTTON_NORTH, false);
    const uint8_t expected[] = {21, 21 | 128, 56, 20, 20 | 128, 56 | 128};
    assert(g.key_write == sizeof expected && !memcmp(g.keys, expected, sizeof expected));
    check_menu(&in);
    check_head();
    check_original();
    input_release(&in);
    assert(!g.gameport.axes[0] && !g.gameport.axes[1]);
    check_desktop(&g);
    SDL_DestroyMutex(g.lock);
    return 0;
}
