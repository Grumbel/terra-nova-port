/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "gamepad.h"
#include "keyboard.h"

static const int full = 31000;

/* A scan code, maybe with a modifier, or a mouse button */
enum {
    CTRL = 0x1000,
    ALT = 0x2000,
    MOUSE = 0x4000,
    FIRE = MOUSE,
    LOCK = MOUSE | 1,
    LT = SDL_GAMEPAD_BUTTON_COUNT,
    RT,
    COUNT
};
#define KEY(name) SDL_SCANCODE_##name

/* In a mission, alone and with the left shoulder */
static const uint16_t mission[COUNT][2] = {
    [SDL_GAMEPAD_BUTTON_SOUTH] = {KEY(SPACE), ALT | KEY(M)},   // Jump jets, follow me
    [SDL_GAMEPAD_BUTTON_EAST] = {KEY(GRAVE), ALT | KEY(H)},    // Crouch, hold fire
    [SDL_GAMEPAD_BUTTON_WEST] = {KEY(5), ALT | KEY(A)},        // Special equipment, attack
    [SDL_GAMEPAD_BUTTON_NORTH] = {KEY(Y), ALT | KEY(T)},       // Next target, attack mine
    [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = {LOCK, CTRL | LOCK}, // Lock on, attack this
    [SDL_GAMEPAD_BUTTON_DPAD_UP] = {KEY(1), KEY(F4)},          // Weapons, entire squad
    [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = {KEY(2), KEY(F1)},        // Members of the squad
    [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = {KEY(3), KEY(F2)},        //
    [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = {KEY(4), KEY(F3)},       //
    [SDL_GAMEPAD_BUTTON_START] = {KEY(P), KEY(O)},             // Pause, options
    [SDL_GAMEPAD_BUTTON_BACK] = {KEY(M), KEY(F8)},             // Map, objectives
    [SDL_GAMEPAD_BUTTON_LEFT_STICK] = {0, KEY(I)},             // Run, infrared
    [SDL_GAMEPAD_BUTTON_RIGHT_STICK] = {KEY(F), KEY(G)},       // Center the view, full screen
    [RT] = {FIRE, CTRL | FIRE},                                // Fire, orders at the cursor
};

static const uint16_t menu[COUNT] = {
    [SDL_GAMEPAD_BUTTON_SOUTH] = FIRE,          [RT] = FIRE,
    [SDL_GAMEPAD_BUTTON_EAST] = KEY(ESCAPE),    [SDL_GAMEPAD_BUTTON_WEST] = LOCK,
    [SDL_GAMEPAD_BUTTON_NORTH] = KEY(RETURN),   [SDL_GAMEPAD_BUTTON_START] = KEY(O),
    [SDL_GAMEPAD_BUTTON_DPAD_UP] = KEY(UP),     [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = KEY(DOWN),
    [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = KEY(LEFT), [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = KEY(RIGHT),
};

/* Order of Gamepad.held */
enum { STEP_LEFT, STEP_RIGHT, FORWARD, BACK, LOOK_UP, LOOK_DOWN, RUN };
static const SDL_Scancode stick_keys[] = {KEY(Z), KEY(C), KEY(W),     KEY(X),
                                          KEY(R), KEY(V), KEY(LSHIFT)};

static void key(Gamepad *p, SDL_Scancode code, bool down)
{
    guest_key(p->guest, scan_table[code] | (extended_key(code) ? 0x100 : 0), down);
}

static void act(Gamepad *p, uint16_t action, bool down)
{
    SDL_Scancode modifier = action & CTRL ? KEY(LCTRL) : action & ALT ? KEY(LALT) : 0;
    if (modifier && down)
        key(p, modifier, true);
    if (action & MOUSE)
        guest_mouse_button(p->guest, action & 1, down);
    else
        key(p, action & 0xfff, down);
    if (modifier && !down)
        key(p, modifier, false);
}

static void hold(Gamepad *p, int index, bool down)
{
    if (p->held[index] == down)
        return;
    p->held[index] = down;
    key(p, stick_keys[index], down);
}

static void aim(Gamepad *p, bool on)
{
    if (p->aiming == on)
        return;
    p->aiming = on;
    if (on)
        guest_mouse_position(p->guest, &p->aim_x, &p->aim_y);
    else if (p->mission)
        guest_mouse_place(p->guest, p->aim_x, p->aim_y);
}

static void press(Gamepad *p, unsigned button, bool down)
{
    if (button >= COUNT || (down && p->pressed[button]))
        return;
    if (button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)
        p->squad = down;
    // Release what was pressed, even if the shoulder has changed since.
    if (p->pressed[button])
        act(p, p->pressed[button], false);
    p->pressed[button] = 0;
    if (button == LT)
        aim(p, down && p->mission);
    if (!down)
        return;
    if (p->mission) {
        p->pressed[button] = mission[button][p->squad];
        p->options = p->pressed[button] == KEY(O);
        if (button == SDL_GAMEPAD_BUTTON_LEFT_STICK && !p->squad)
            p->run = true;
    } else if (button == SDL_GAMEPAD_BUTTON_START && guest_paused(p->guest))
        p->pressed[button] = KEY(P);
    else if (p->options && menu[button] == KEY(ESCAPE)) {
        p->pressed[button] = KEY(O); // Escape does not close them.
        p->options = false;
    } else {
        p->pressed[button] = menu[button];
        p->options ^= menu[button] == KEY(O);
    }
    if (p->pressed[button])
        act(p, p->pressed[button], true);
}

static void trigger(Gamepad *p, unsigned button, int value)
{
    if (value > TRIGGER_ON)
        press(p, button, true);
    else if (value < TRIGGER_OFF)
        press(p, button, false);
}

static void release(Gamepad *p)
{
    SDL_zeroa(p->axes);
    for (unsigned i = 0; i < COUNT; i++)
        press(p, i, false);
    for (unsigned i = 0; i < SDL_arraysize(p->held); i++)
        hold(p, i, false);
    p->run = false;
    guest_joystick(p->guest, 0, 0);
}

void gamepad_release(Gamepad *p)
{
    SDL_LockMutex(p->guest->lock);
    release(p);
    SDL_UnlockMutex(p->guest->lock);
}

void gamepad_event(Gamepad *p, const SDL_Event *e)
{
    SDL_LockMutex(p->guest->lock);
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: {
        SDL_Gamepad *pad = SDL_OpenGamepad(e->gdevice.which);
        if (pad) {
            char guid[33];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(e->gdevice.which), guid, sizeof guid);
            fprintf(stderr, "Gamepad: %s (%s)\n", SDL_GetGamepadName(pad), guid);
        } else
            fprintf(stderr, "Cannot open gamepad: %s\n", SDL_GetError());
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        SDL_CloseGamepad(SDL_GetGamepadFromID(e->gdevice.which));
        release(p);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.axis >= SDL_GAMEPAD_AXIS_COUNT)
            break;
        p->axes[e->gaxis.axis] = e->gaxis.value;
        if (e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER)
            trigger(p, LT, e->gaxis.value);
        else if (e->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            trigger(p, RT, e->gaxis.value);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        press(p, e->gbutton.button, e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        break;
    }
    SDL_UnlockMutex(p->guest->lock);
}

/* Removes a round dead zone. */
static bool position(const int16_t *axes, float slack, float *x, float *y)
{
    float length = SDL_sqrtf((float)axes[0] * axes[0] + (float)axes[1] * axes[1]);
    *x = *y = 0;
    if (length <= slack)
        return false;
    float strength = SDL_min((length - slack) / (full - slack), 1.f);
    *x = axes[0] / length * strength;
    *y = axes[1] / length * strength;
    return true;
}

/* The DOS joystick has its own dead zones, about 22% for turning and
   35% for walking. Map the usable stick travel to the active range. */
static float joystick(float value, float dead)
{
    if (!value)
        return 0;
    return SDL_copysignf(dead, value) + (1 - dead) * value;
}

/* A key for a direction, which stays down until the stick is well back */
static void direction(Gamepad *p, int index, float value)
{
    hold(p, index, value > (p->held[index] ? .25f : .4f));
}

void gamepad_update(Gamepad *p)
{
    Guest *g = p->guest;
    float lx, ly, rx, ry;
    SDL_LockMutex(g->lock);
    float seconds = SDL_min((float)(g->now - p->updated) / SDL_NS_PER_SECOND, .1f);
    p->updated = g->now;
    bool now = guest_in_mission(g);
    if (!now && !guest_paused(g))
        p->parked = false;
    if (now != p->mission) {
        aim(p, false);
        // The sticks may move the cursor during a pause.
        if (now && p->parked)
            guest_mouse_place(g, p->pause_x, p->pause_y);
        p->parked = !now && guest_paused(g);
        if (p->parked)
            guest_mouse_position(g, &p->pause_x, &p->pause_y);
        p->mission = now;
        p->run = false;
        for (unsigned i = 0; i < SDL_arraysize(p->held); i++)
            hold(p, i, false);
        guest_joystick(g, 0, 0);
    }
    float slack = p->settings.deadzone * 32767.f / 100;
    bool left = position(p->axes + SDL_GAMEPAD_AXIS_LEFTX, slack, &lx, &ly);
    position(p->axes + SDL_GAMEPAD_AXIS_RIGHTX, slack, &rx, &ry);
    float x = 0, y = 0; // Of the cursor
    if (now) {
        p->run &= left;
        if (p->aiming) {
            x = rx, y = ry;
            rx = ry = 0;
        }
        // Shift only changes the keys for walking, and has to come first.
        if (p->run != p->held[RUN])
            for (int i = STEP_LEFT; i <= BACK; i++)
                hold(p, i, false);
        hold(p, RUN, p->run);
        direction(p, FORWARD, p->run ? -ly : 0);
        direction(p, BACK, p->run ? ly : 0);
        // Blend linear and quadratic response for fine turns near centre.
        float turn = rx * (.5f + .5f * SDL_fabsf(rx));
        guest_joystick(g, joystick(turn * p->settings.turn / 100, .22f),
                       p->run ? 0 : joystick(ly, .35f));
        direction(p, STEP_LEFT, -lx);
        direction(p, STEP_RIGHT, lx);
        ry *= p->settings.pitch;
        direction(p, LOOK_UP, -ry);
        direction(p, LOOK_DOWN, ry);
    } else {
        x = SDL_clamp(lx + rx, -1.f, 1.f);
        y = SDL_clamp(ly + ry, -1.f, 1.f);
    }
    if (x || y) {
        float speed = SDL_sqrtf(x * x + y * y) * p->settings.cursor / 100 * seconds;
        // The picture is always shown at 4:3.
        guest_mouse_move(g, x * speed * g->video.width, y * speed * g->video.height * 4 / 3);
    }
    SDL_UnlockMutex(g->lock);
}
