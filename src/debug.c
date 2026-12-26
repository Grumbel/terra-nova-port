/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "debug.h"

enum { POINTER, SCALE, TURN, PITCH, DEADZONE, CURSOR, RESET, ROWS };
enum { WIDTH = 288, HEIGHT = 178 };
static GLuint texture;

void debug_defaults(Input *in)
{
    in->debug.pointer = POINTER_HEAD;
    in->debug.scale = 100;
    in->gamepad.settings = (GamepadSettings){.turn = 100, .pitch = 1, .deadzone = 18, .cursor = 80};
}

static void change(Input *in, int step)
{
    DebugMenu *m = &in->debug;
    GamepadSettings *p = &in->gamepad.settings;
    SDL_LockMutex(in->guest->lock);
    switch (m->row) {
    case POINTER:
        m->pointer = (m->pointer + 3 + step) % 3;
        break;
    case SCALE:
        m->scale = SDL_clamp(m->scale + step * 10, 50, 300);
        break;
    case TURN:
        p->turn = SDL_clamp(p->turn + step * 5, 10, 100);
        break;
    case PITCH:
        p->pitch += step;
        if (p->pitch > 1)
            p->pitch = -1;
        else if (p->pitch < -1)
            p->pitch = 1;
        break;
    case DEADZONE:
        p->deadzone = SDL_clamp(p->deadzone + step * 2, 0, 40);
        break;
    case CURSOR:
        p->cursor = SDL_clamp(p->cursor + step * 10, 10, 200);
        break;
    case RESET:
        debug_defaults(in);
        break;
    }
    SDL_UnlockMutex(in->guest->lock);
}

static SDL_Scancode navigation(Input *in, int button)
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
    case SDL_GAMEPAD_BUTTON_MISC1:
        return SDL_SCANCODE_F7;
    case SDL_GAMEPAD_BUTTON_START:
        if (in->debug.open || in->gamepad.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] > TRIGGER_ON)
            return SDL_SCANCODE_F7;
        break;
    }
    return SDL_SCANCODE_UNKNOWN;
}

bool debug_event(Input *in, const SDL_Event *e)
{
    DebugMenu *m = &in->debug;
    SDL_Scancode key;
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        key = navigation(in, e->gbutton.button);
        break;
    case SDL_EVENT_KEY_DOWN:
        key = e->key.scancode;
        if (key == SDL_SCANCODE_F7 && e->key.repeat)
            return true;
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        // Releasing a trigger gives intermediate readings. Do not start
        // firing again as the player lets go after closing the menu.
        int axis = e->gaxis.axis;
        if ((axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) &&
            (m->open || m->blocked[axis])) {
            m->blocked[axis] = e->gaxis.value >= TRIGGER_OFF;
            return true;
        }
        return m->open;
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        SDL_zeroa(m->blocked);
        return false;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION:
        return m->open;
    default:
        return false; // Focus and device changes still reach the host.
    }
    if (key == SDL_SCANCODE_F7) {
        if (!m->open) {
            for (int i = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; i <= SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; i++)
                m->blocked[i] |= in->gamepad.axes[i] >= TRIGGER_OFF;
            input_release(in);
        }
        m->open = !m->open;
    } else if (!m->open)
        return false;
    else if (key == SDL_SCANCODE_ESCAPE)
        m->open = false;
    else if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN)
        m->row = (m->row + (key == SDL_SCANCODE_UP ? ROWS - 1 : 1)) % ROWS;
    else if (key == SDL_SCANCODE_RETURN || (m->row != RESET && key == SDL_SCANCODE_RIGHT))
        change(in, 1);
    else if (m->row != RESET && key == SDL_SCANCODE_LEFT)
        change(in, -1);
    m->dirty = true;
    return true;
}

/* SDL's fixed font needs no assets. Rasterize only when a setting changes,
   and share the resulting texture between eyes. */
static bool paint(const Input *in)
{
    static const char *const labels[] = {"VR pointer",    "World size",      "Turn speed",
                                         "Look Y",        "Stick dead zone", "Cursor speed",
                                         "Reset defaults"};
    static const char *const pointer[] = {"Head", "Right hand", "Manual"};
    static const char *const pitch[] = {"Inverted", "Off", "Normal"};
    const DebugMenu *m = &in->debug;
    const GamepadSettings *p = &in->gamepad.settings;
    const int value[] = {0, m->scale, p->turn, 0, p->deadzone, p->cursor, 0};
    SDL_Surface *surface = SDL_CreateSurface(WIDTH, HEIGHT, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        return false;
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surface);
    if (!r) {
        SDL_DestroySurface(surface);
        return false;
    }
    SDL_SetRenderDrawColor(r, 10, 22, 28, 255);
    SDL_RenderClear(r);
    SDL_SetRenderDrawColor(r, 107, 226, 200, 255);
    SDL_RenderDebugText(r, 12, 10, "TERRA NOVA  /  DEBUG");
    SDL_RenderDebugText(r, WIDTH - 100, 10, "Esc/B close");
    SDL_RenderLine(r, 12, 24, WIDTH - 13, 24);
    for (int i = 0; i < ROWS; i++) {
        int y = 33 + i * 17;
        if (m->row == i) {
            SDL_SetRenderDrawColor(r, 255, 199, 98, 255);
            SDL_RenderFillRect(r, &(SDL_FRect){8, y - 4, WIDTH - 16, 16});
            SDL_SetRenderDrawColor(r, 10, 22, 28, 255);
        } else
            SDL_SetRenderDrawColor(r, 223, 236, 234, 255);
        SDL_RenderDebugText(r, 15, y, labels[i]);
        char text[16];
        if (i == POINTER)
            SDL_strlcpy(text, pointer[m->pointer], sizeof text);
        else if (i == PITCH)
            SDL_strlcpy(text, pitch[p->pitch + 1], sizeof text);
        else if (i == RESET)
            SDL_strlcpy(text, "Enter / A", sizeof text);
        else
            SDL_snprintf(text, sizeof text, "%d%%", value[i]);
        SDL_RenderDebugText(r, WIDTH - 16 - 8 * SDL_strlen(text), y, text);
    }
    SDL_SetRenderDrawColor(r, 107, 226, 200, 255);
    SDL_RenderLine(r, 12, 153, WIDTH - 13, 153);
    SDL_RenderDebugText(r, 12, 161, "Up/down select  Left/right adjust");
    SDL_DestroyRenderer(r);
    SDL_FlipSurface(surface, SDL_FLIP_VERTICAL);
    if (!texture)
        glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, WIDTH, HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 surface->pixels);
    SDL_DestroySurface(surface);
    return true;
}

void debug_draw(Input *in, int width, int height, const Eye *head, const Eye *eye)
{
    if (!in->debug.open || width <= 0 || height <= 0)
        return;
    if (in->debug.dirty || !texture) {
        if (!paint(in)) {
            fprintf(stderr, "Debug menu: %s\n", SDL_GetError());
            in->debug.open = false;
            return;
        }
        in->debug.dirty = false;
    }
    glViewport(0, 0, width, height);
    if (eye)
        stereo_overlay(head, eye, texture, (float)WIDTH / HEIGHT);
    else {
        float scale = .8f * SDL_min((float)width / WIDTH, (float)height / HEIGHT);
        if (scale >= 1)
            scale = SDL_floorf(scale);
        float x = WIDTH * scale / width, y = HEIGHT * scale / height;
        const float corners[4][4] = {{-x, -y, 0, 1}, {x, -y, 0, 1}, {-x, y, 0, 1}, {x, y, 0, 1}};
        render_texture(texture, corners);
    }
}

void debug_quit(void)
{
    glDeleteTextures(1, &texture);
    texture = 0;
}
