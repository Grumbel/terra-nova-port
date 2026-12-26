/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "stereo.h"

typedef enum { POINTER_HEAD, POINTER_HAND, POINTER_MANUAL } PointerMode;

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
    SETTING_COUNT,
    MAIN,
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
    TOPIC
} MenuItem;

typedef struct {
    bool open, dirty, captured, headset;
    SDL_AtomicInt paused; // Also while waiting for the closing button to come up
    Uint32 release;
    int button;
    bool blocked[SDL_GAMEPAD_AXIS_COUNT];
    int stick[2];
    MenuItem page, items[12];
    int row, count, parent, topic;
    char message[60];
    int settings[SETTING_COUNT];
    const char *config;
} Menu;

struct Input;
void menu_init(struct Input *in, const char *config);
bool menu_event(struct Input *in, const SDL_Event *event);
void menu_draw(struct Input *in, int width, int height, const Eye *head, const Eye *eye);
void menu_resume(struct Input *in);
void menu_quit(void);

/* Shared by navigation, drawing and the settings file. */
enum {
    MENU_W = 480,
    MENU_H = 360,
    MENU_X = 126,
    MENU_RIGHT = MENU_W - MENU_X,
    FIRST_ROW = 87,
    ROW_HEIGHT = 23
};
float menu_scale(int width, int height);
bool menu_left_arrow(struct Input *in, MenuItem item, float x);
int menu_value(struct Input *in, MenuItem item);
void menu_change(struct Input *in, MenuItem item, int step);
extern const int menu_topics;
