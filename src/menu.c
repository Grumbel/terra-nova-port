/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "input.h"
#include "vr.h"
#include <stdlib.h>

enum { FINISHED = -1 };

static bool listing(const Menu *m)
{
    return m->page == SAVE || m->page == LOAD;
}

const Slot *menu_slot(const Menu *m, int row)
{
    int i = row - (m->page == SAVE);
    return i >= 0 && i < m->slot_count ? &m->slots[i] : NULL;
}

static MenuItem entry(const Menu *m, int row)
{
    return listing(m) ? (row == m->count - 1 ? BACK : SLOT) : m->items[row];
}

static void scroll(Menu *m)
{
    m->first = SDL_clamp(m->first, SDL_max(0, m->row - SLOT_ROWS + 1), m->row);
}

static void focus(Menu *m, MenuItem item)
{
    for (int i = 0; i < m->count; i++)
        if (m->items[i] == item)
            m->row = i;
}

static void page(Input *in, MenuItem next)
{
    Menu *m = &in->menu;
    m->page = next;
    m->count = m->row = m->first = 0;
    m->confirm = SDL_SCANCODE_UNKNOWN;
    m->pictured = false;
    switch (next) {
    case MAIN:
        m->items[m->count++] = CONTINUE;
        m->items[m->count++] = SAVE;
        m->items[m->count++] = LOAD;
        if (!m->headset || in->window)
            m->items[m->count++] = GRAPHICS;
        if (in->guest->sound.samples || in->guest->sound.music)
            m->items[m->count++] = SOUND;
        m->items[m->count++] = CONTROLS;
        if (m->headset)
            m->items[m->count++] = HEADSET;
        m->items[m->count++] = OPTIONS;
        m->items[m->count++] = HELP;
        m->items[m->count++] = QUIT;
        return;
    case SAVE:
    case LOAD: {
        const char *error = state_list(in->guest->dos.saves, &m->slots, &m->slot_count, &m->next);
        if (error)
            SDL_strlcpy(m->message, error, sizeof m->message);
        m->count = m->slot_count + (next == SAVE) + 1;
        return;
    }
    case GRAPHICS:
        if (m->headset != HEADSET_ON && !vr_shown())
            m->items[m->count++] = RENDERER;
        if (in->window) {
            m->items[m->count++] = FULL_SCREEN;
            m->items[m->count++] = SWITCH;
        }
        break;
    case SOUND:
        m->items[m->count++] = MUTE;
        if (in->guest->sound.samples)
            m->items[m->count++] = EFFECTS;
        if (in->guest->sound.music)
            m->items[m->count++] = MUSIC;
        break;
    case CONTROLS:
        m->items[m->count++] = TURN;
        m->items[m->count++] = PITCH;
        m->items[m->count++] = DEADZONE;
        m->items[m->count++] = CURSOR;
        m->items[m->count++] = RESET;
        break;
    case HEADSET:
        m->items[m->count++] = POINTER;
        m->items[m->count++] = SCALE;
        m->items[m->count++] = STYLE;
        m->items[m->count++] = COCKPIT;
        if (vr_active())
            m->items[m->count++] = RECENTER;
        break;
    case HELP:
        m->items[m->count++] = TOPIC;
        break;
    default:
        SDL_assert(false);
    }
    m->items[m->count++] = BACK;
}

void menu_refresh(Input *in)
{
    Menu *m = &in->menu;
    m->dirty = true;
    if (!m->open || (m->page != MAIN && m->page != GRAPHICS && m->page != HEADSET))
        return;
    MenuItem item = m->items[m->row];
    page(in, m->page == HEADSET && !m->headset ? MAIN : m->page);
    focus(m, item);
}

static void open_menu(Input *in)
{
    Menu *m = &in->menu;
    SDL_SetAtomicInt(&m->paused, 1);
    m->open = m->dirty = true;
    m->message[0] = 0;
    m->topic = 0;
    page(in, MAIN);
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        m->blocked[i] |= SDL_abs((int)in->gamepad.axes[i]) >= TRIGGER_OFF;
    // A stick held forward when Start is pressed must not select Quit.
    for (int i = 0; i < 2; i++)
        m->stick[i] = m->blocked[i] ? (in->gamepad.axes[i] < 0 ? -1 : 1) : 0;
    input_release(in);
    m->captured = in->window && SDL_GetWindowRelativeMouseMode(in->window);
    if (m->captured)
        SDL_SetWindowRelativeMouseMode(in->window, false);
    Sound *s = &in->guest->sound;
    if (s->device)
        SDL_PauseAudioDevice(s->device);
    if (s->samples)
        SDL_ClearAudioStream(s->samples);
    if (s->music)
        SDL_ClearAudioStream(s->music);
}

void menu_resume(Input *in)
{
    Menu *m = &in->menu;
    m->open = false;
    m->release = 0;
    if (SDL_GetAtomicInt(&m->request))
        return;
    free(m->slots);
    m->slots = NULL;
    m->slot_count = 0;
    if (m->captured)
        SDL_SetWindowRelativeMouseMode(in->window, true);
    if (in->guest->sound.device)
        SDL_ResumeAudioDevice(in->guest->sound.device);
    SDL_SetAtomicInt(&m->paused, 0);
}

/* Keep the guest stopped through the release of the closing button. */
static void close_menu(Input *in, const SDL_Event *e)
{
    Menu *m = &in->menu;
    m->open = false;
    if (e->type == SDL_EVENT_KEY_DOWN) {
        m->release = SDL_EVENT_KEY_UP;
        m->button = e->key.scancode;
    } else if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        m->release = SDL_EVENT_GAMEPAD_BUTTON_UP;
        m->button = e->gbutton.button;
    } else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        m->release = SDL_EVENT_MOUSE_BUTTON_UP;
        m->button = e->button.button;
    } else
        menu_resume(in);
}

/* Only the guest thread touches the CPU. The window can still handle
   releases while compression or a load is in progress. */
void menu_request(Input *in)
{
    Menu *m = &in->menu;
    Guest *g = in->guest;
    int request = SDL_GetAtomicInt(&m->request);
    if (request == SAVE)
        m->error = state_save(g, m->path, m->pictured ? &m->picture : NULL, m->replace);
    else if (request == LOAD)
        m->error = state_load(g, m->path);
    else
        return;
    if (m->error)
        fprintf(stderr, "%s: %s\n", m->path, m->error);
    SDL_SetAtomicInt(&m->request, FINISHED);
}

void menu_finish(Input *in)
{
    Menu *m = &in->menu;
    if (SDL_GetAtomicInt(&m->request) != FINISHED)
        return;
    SDL_SetAtomicInt(&m->request, 0);
    if (m->error) {
        SDL_strlcpy(m->message, m->error, sizeof m->message);
        m->open = m->dirty = true;
        m->release = 0;
    } else {
        if (m->page == LOAD) {
            stereo_reset();
            SDL_LockMutex(in->guest->lock);
            in->gamepad = (Gamepad){.guest = in->guest, .settings = in->gamepad.settings};
            SDL_UnlockMutex(in->guest->lock);
        }
        if (!m->release)
            menu_resume(in);
    }
}

static void state_action(Input *in, const SDL_Event *event, bool remove, SDL_Scancode confirm)
{
    Menu *m = &in->menu;
    const Slot *slot = menu_slot(m, m->row);
    if (remove && !slot)
        return;
    if (slot && (remove || m->page == SAVE)) {
        SDL_Scancode action = remove ? SDL_SCANCODE_DELETE : SDL_SCANCODE_RETURN;
        if (confirm != action) {
            m->confirm = action;
            SDL_strlcpy(m->message,
                        remove ? "Repeat to delete this savestate" : "Select again to replace",
                        sizeof m->message);
            return;
        }
    }
    const char *root = in->guest->dos.saves;
    state_path(m->path, root, slot ? slot->number : m->next);
    if (remove) {
        if (SDL_RemovePath(m->path)) {
            int row = m->row;
            page(in, m->page);
            m->row = SDL_min(row, m->count - 1);
            scroll(m);
        } else
            SDL_strlcpy(m->message, "Cannot delete savestate", sizeof m->message);
        return;
    }
    if (m->page == SAVE) {
        char dir[STATE_PATH];
        snprintf(dir, sizeof dir, "%s/savestates", root);
        if (!SDL_CreateDirectory(dir)) {
            SDL_strlcpy(m->message, "Cannot create savestates directory", sizeof m->message);
            return;
        }
    }
    m->replace = slot != NULL;
    SDL_SetAtomicInt(&m->request, m->page);
    close_menu(in, event);
}

static void navigate(Input *in, SDL_Scancode key, const SDL_Event *event)
{
    Menu *m = &in->menu;
    MenuItem item = entry(m, m->row);
    SDL_Scancode confirm = m->confirm;
    m->confirm = SDL_SCANCODE_UNKNOWN;
    m->dirty = true;
    m->message[0] = 0;
    bool select =
        key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER || key == SDL_SCANCODE_SPACE;
    if (item == SLOT && (select || key == SDL_SCANCODE_DELETE)) {
        state_action(in, event, !select, confirm);
    } else if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN) {
        int step = key == SDL_SCANCODE_UP ? -1 : 1;
        m->row = (m->row + step + m->count) % m->count;
        if (listing(m))
            scroll(m);
    } else if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_BACKSPACE ||
               (select && item == BACK)) {
        if (m->page == MAIN)
            close_menu(in, event);
        else {
            MenuItem from = m->page;
            page(in, MAIN);
            focus(m, from);
        }
    } else if (select || key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT) {
        int step = key == SDL_SCANCODE_LEFT ? -1 : 1;
        if (item == TOPIC)
            m->topic = (m->topic + step + menu_topics) % menu_topics;
        else if (item < SETTING_COUNT || (item == RESET && select))
            menu_change(in, item, select ? 0 : step);
        else if (item == SWITCH) {
            // Not here: a button of the headset comes in the middle of a frame.
            int mode = SDL_GetAtomicInt(&m->wanted) + step + HEADSET_MODES;
            SDL_SetAtomicInt(&m->wanted, mode % HEADSET_MODES);
        } else if (select) {
            switch (item) {
            case CONTINUE:
            case OPTIONS:
                close_menu(in, event);
                if (item == OPTIONS)
                    gamepad_options(&in->gamepad);
                break;
            case QUIT:
                guest_quit(in->guest);
                break;
            case RECENTER:
                vr_recenter();
                break;
            default:
                page(in, item);
                break;
            }
        }
    }
}

static SDL_Scancode gamepad_key(int button)
{
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return SDL_SCANCODE_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return SDL_SCANCODE_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return SDL_SCANCODE_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return SDL_SCANCODE_RIGHT;
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return SDL_SCANCODE_RETURN;
    case SDL_GAMEPAD_BUTTON_WEST:
        return SDL_SCANCODE_DELETE;
    case SDL_GAMEPAD_BUTTON_EAST:
        return SDL_SCANCODE_ESCAPE;
    case SDL_GAMEPAD_BUTTON_START:
    case SDL_GAMEPAD_BUTTON_GUIDE:
    case SDL_GAMEPAD_BUTTON_MISC1:
        return SDL_SCANCODE_F12;
    default:
        return SDL_SCANCODE_UNKNOWN;
    }
}

static void mouse(Input *in, const SDL_Event *e)
{
    Menu *m = &in->menu;
    bool click = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    if (click && e->button.button == SDL_BUTTON_RIGHT) {
        navigate(in, SDL_SCANCODE_ESCAPE, e);
        return;
    }
    if (!in->window || (click && e->button.button != SDL_BUTTON_LEFT))
        return;
    int w, h, pw, ph;
    SDL_GetWindowSize(in->window, &w, &h);
    SDL_GetWindowSizeInPixels(in->window, &pw, &ph);
    if (!w || !h || !pw || !ph)
        return;
    float x = (click ? e->button.x : e->motion.x) / w;
    float y = (click ? e->button.y : e->motion.y) / h;
    const Eye *eye = vr_mirror_eye(&x, &y);
    if (eye) {
        if (!stereo_overlay_point(eye, (float)MENU_W / MENU_H, &x, &y))
            return;
        x *= MENU_W;
        y *= MENU_H;
    } else {
        float scale = menu_scale(pw, ph);
        x = (x - .5f) * pw / scale + MENU_W / 2;
        y = (y - .5f) * ph / scale + MENU_H / 2;
    }
    int left = listing(m) ? SLOT_LEFT : MENU_X;
    int right = listing(m) ? SLOT_RIGHT : MENU_RIGHT;
    int rows = listing(m) ? SDL_min(m->count, SLOT_ROWS) : m->count;
    if (x < left || x >= right || y < FIRST_ROW || y >= FIRST_ROW + rows * ROW_HEIGHT)
        return;
    int row = m->first + (int)(y - FIRST_ROW) / ROW_HEIGHT;
    if (row != m->row) {
        m->confirm = SDL_SCANCODE_UNKNOWN;
        m->row = row;
        m->dirty = true;
        m->message[0] = 0;
    }
    if (click) {
        MenuItem item = entry(m, row);
        bool left = menu_left_arrow(in, item, x);
        navigate(in, left ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RETURN, e);
    }
}

bool menu_event(Input *in, const SDL_Event *e)
{
    Menu *m = &in->menu;
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    int button = -1;
    switch (e->type) {
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        m->dirty = true;
        return false;
    case SDL_EVENT_GAMEPAD_ADDED:
        m->pad = e->gdevice.which;
        m->dirty = true;
        return false;
    case SDL_EVENT_GAMEPAD_REMAPPED:
        m->dirty = true;
        return false;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_GAMEPAD_REMOVED:
        m->dirty = true;
        SDL_zeroa(m->stick);
        SDL_zeroa(m->blocked);
        if (m->release)
            menu_resume(in);
        return false;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int axis = e->gaxis.axis, value = e->gaxis.value;
        if (axis >= SDL_GAMEPAD_AXIS_COUNT)
            return true;
        if (!SDL_GetAtomicInt(&m->paused) && !m->blocked[axis])
            return false;
        m->blocked[axis] = SDL_abs(value) >= TRIGGER_OFF;
        if (m->open && axis <= SDL_GAMEPAD_AXIS_LEFTY) {
            int dir = value > 16000 ? 1 : value < -16000 ? -1 : 0;
            if (dir && dir != m->stick[axis]) {
                if (axis == SDL_GAMEPAD_AXIS_LEFTX)
                    key = dir > 0 ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_LEFT;
                else
                    key = dir > 0 ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP;
                navigate(in, key, e);
            }
            if (dir || !m->blocked[axis])
                m->stick[axis] = dir;
        }
        return true;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e->gbutton.which && e->gbutton.which != m->pad) {
            m->pad = e->gbutton.which;
            m->dirty = true;
        }
        key = gamepad_key(e->gbutton.button);
        break;
    case SDL_EVENT_KEY_DOWN:
        key = e->key.scancode;
        break;
    case SDL_EVENT_KEY_UP:
        button = e->key.scancode;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        button = e->gbutton.button;
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        button = e->button.button;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_MOTION:
        if (m->open)
            mouse(in, e);
        return SDL_GetAtomicInt(&m->paused);
    case SDL_EVENT_MOUSE_WHEEL:
        if (m->open && e->wheel.y)
            navigate(in, e->wheel.y > 0 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, e);
        return SDL_GetAtomicInt(&m->paused);
    default:
        return false;
    }
    if (m->release) {
        if (e->type == m->release && m->button == button)
            menu_resume(in);
        return true;
    }
    if (SDL_GetAtomicInt(&m->request))
        return true;
    if (key == SDL_SCANCODE_F7 || key == SDL_SCANCODE_F12) {
        if (e->type == SDL_EVENT_KEY_DOWN && e->key.repeat)
            return true;
        if (m->open)
            close_menu(in, e);
        else
            open_menu(in);
        return true;
    }
    if (!m->open)
        return false;
    if (e->type == SDL_EVENT_KEY_DOWN && e->key.repeat && key != SDL_SCANCODE_UP &&
        key != SDL_SCANCODE_DOWN && key != SDL_SCANCODE_LEFT && key != SDL_SCANCODE_RIGHT)
        return true;
    if (key != SDL_SCANCODE_UNKNOWN)
        navigate(in, key, e);
    return true;
}
