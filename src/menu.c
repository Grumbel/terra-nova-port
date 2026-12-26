/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "input.h"
#include "vr.h"

static void page(Input *in, MenuItem next)
{
    Menu *m = &in->menu;
    m->page = next;
    m->count = m->row = 0;
    switch (next) {
    case MAIN:
        m->items[m->count++] = CONTINUE;
        if (!m->headset)
            m->items[m->count++] = GRAPHICS;
        if (in->guest->sound.samples || in->guest->sound.music)
            m->items[m->count++] = SOUND;
        m->items[m->count++] = CONTROLS;
        if (m->headset)
            m->items[m->count++] = HEADSET;
        m->items[m->count++] = OPTIONS;
        m->items[m->count++] = HELP;
        if (in->window)
            m->items[m->count++] = FULL_SCREEN;
        m->items[m->count++] = QUIT;
        return;
    case GRAPHICS:
        m->items[m->count++] = RENDERER;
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

static void navigate(Input *in, SDL_Scancode key, const SDL_Event *event)
{
    Menu *m = &in->menu;
    MenuItem item = m->items[m->row];
    m->dirty = true;
    m->message[0] = 0;
    bool select =
        key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER || key == SDL_SCANCODE_SPACE;
    if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN) {
        int step = key == SDL_SCANCODE_UP ? -1 : 1;
        m->row = (m->row + step + m->count) % m->count;
    } else if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_BACKSPACE ||
               (select && item == BACK)) {
        if (m->page == MAIN)
            close_menu(in, event);
        else {
            page(in, MAIN);
            m->row = m->parent;
        }
    } else if (select || key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT) {
        int step = key == SDL_SCANCODE_LEFT ? -1 : 1;
        if (item == TOPIC)
            m->topic = (m->topic + step + menu_topics) % menu_topics;
        else if (item < SETTING_COUNT || (item == RESET && select))
            menu_change(in, item, select ? 0 : step);
        else if (select) {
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
                m->parent = m->row;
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
    float scale = menu_scale(pw, ph);
    float x = ((click ? e->button.x : e->motion.x) / w - .5f) * pw / scale + MENU_W / 2;
    float y = ((click ? e->button.y : e->motion.y) / h - .5f) * ph / scale + MENU_H / 2;
    if (x < MENU_X || x >= MENU_RIGHT || y < FIRST_ROW || y >= FIRST_ROW + m->count * ROW_HEIGHT)
        return;
    int row = (int)(y - FIRST_ROW) / ROW_HEIGHT;
    if (row != m->row) {
        m->row = row;
        m->dirty = true;
        m->message[0] = 0;
    }
    if (click) {
        MenuItem item = m->items[row];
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
        return false;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_GAMEPAD_REMOVED:
        SDL_zeroa(m->stick);
        SDL_zeroa(m->blocked);
        if (m->release)
            menu_resume(in);
        return false;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int axis = e->gaxis.axis, value = e->gaxis.value;
        if (axis >= SDL_GAMEPAD_AXIS_COUNT)
            return true;
        if (!m->open && !m->release && !m->blocked[axis])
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
        return m->open || m->release;
    case SDL_EVENT_MOUSE_WHEEL:
        if (m->open && e->wheel.y)
            navigate(in, e->wheel.y > 0 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, e);
        return m->open || m->release;
    default:
        return false;
    }
    if (m->release) {
        if (e->type == m->release && m->button == button)
            menu_resume(in);
        return true;
    }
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
