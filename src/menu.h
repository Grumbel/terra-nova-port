/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "stereo.h"
#include "state.h"

typedef enum { POINTER_HEAD, POINTER_HAND, POINTER_MANUAL } PointerMode;

/* Auto keeps the session, and the window takes over while nobody wears the headset. */
typedef enum { HEADSET_OFF, HEADSET_ON, HEADSET_AUTO, HEADSET_MODES } HeadsetMode;

typedef enum {
    RENDERER,
    FULL_SCREEN,
    MUTE,
    EFFECTS,
    MUSIC,
    TURN,
    PITCH,
    DEADZONE,
    CURSOR,
    POINTER,
    SCALE,
    STYLE,
    COCKPIT,
    SETTING_COUNT,
    MAIN,
    SAVE,
    LOAD,
    GRAPHICS,
    SOUND,
    CONTROLS,
    HEADSET,
    HELP,
    CONTINUE,
    OPTIONS,
    QUIT,
    BACK,
    RESET,
    RECENTER,
    SWITCH,
    SLOT,
    TOPIC
} MenuItem;

typedef struct {
    bool open, dirty, captured;
    HeadsetMode headset;
    SDL_AtomicInt wanted; // The mode that vr_switch() should set
    /* The window and the headset each have a choice of the 3D view. This is
       that of the one that is not in use. */
    int other_view;
    SDL_AtomicInt paused; // Also while waiting for the closing button to come up
    Uint32 release;
    int button;
    bool blocked[SDL_GAMEPAD_AXIS_COUNT];
    int stick[2];
    SDL_JoystickID pad;
    MenuItem page, items[12];
    int row, count, topic;
    char message[60];
    Slot *slots;
    int slot_count, first;
    unsigned next;
    SDL_Scancode confirm;
    Preview picture;
    bool pictured;
    // The guest handles one request at a time while the menu holds it paused.
    SDL_AtomicInt request;
    char path[STATE_PATH];
    bool replace;
    const char *error;
    int settings[SETTING_COUNT];
    const char *config;
} Menu;

struct Input;
void menu_init(struct Input *in, const char *config);
bool menu_event(struct Input *in, const SDL_Event *event);
void menu_draw(struct Input *in, int width, int height, const Eye *eye);
void menu_resume(struct Input *in);
/* After the headset came or went */
void menu_refresh(struct Input *in);
void menu_quit(void);
void menu_request(struct Input *in);
void menu_finish(struct Input *in);
const Slot *menu_slot(const Menu *m, int row);
void menu_picture(Menu *m, int width, int height);

/* Shared by navigation, drawing and the settings file. */
enum {
    MENU_W = 480,
    MENU_H = 360,
    MENU_X = 126,
    MENU_RIGHT = MENU_W - MENU_X,
    FIRST_ROW = 87,
    ROW_HEIGHT = 20,
    SLOT_LEFT = 32,
    SLOT_RIGHT = 260,
    SLOT_ROWS = 10
};
float menu_scale(int width, int height);
bool menu_left_arrow(struct Input *in, MenuItem item, float x);
Suit menu_suit(const Menu *m);
int menu_value(struct Input *in, MenuItem item);
void menu_change(struct Input *in, MenuItem item, int step);
extern const int menu_topics;
