/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bytes.h"
#include "guest.h"

bool mouse_int(Guest *g, Regs *r)
{
    Mouse *m = &g->mouse;
    unsigned bx = r->ebx & 0xffff;
    int cx = (int16_t)r->ecx, dx = (int16_t)r->edx;
    bool known = true;
    SDL_LockMutex(g->lock);
    switch (r->eax & 0xffff) {
    case 0x00:
    case 0x21:
        *m = (Mouse){.max_x = 639, .max_y = 199, .x = 320, .y = 100, .buttons = m->buttons};
        set_low(&r->eax, 0xffff);
        set_low(&r->ebx, 2);
        break;
    case 0x01: // Show and hide the cursor, which the game draws itself
    case 0x02:
    case 0x0f:
    case 0x10:
    case 0x13:
    case 0x1a:
        break;
    case 0x03:
        set_low(&r->ebx, m->buttons);
        set_low(&r->ecx, m->x);
        set_low(&r->edx, m->y);
        break;
    case 0x04:
        m->x = SDL_clamp(cx, m->min_x, m->max_x);
        m->y = SDL_clamp(dx, m->min_y, m->max_y);
        break;
    case 0x05:
    case 0x06: {
        unsigned *count = (r->eax & 255) == 5 ? m->pressed : m->released;
        set_low(&r->eax, m->buttons);
        if (bx < 3) {
            set_low(&r->ebx, count[bx]);
            count[bx] = 0;
        }
        set_low(&r->ecx, m->x);
        set_low(&r->edx, m->y);
        break;
    }
    case 0x07:
        m->min_x = SDL_min(cx, dx);
        m->max_x = SDL_max(cx, dx);
        m->x = SDL_clamp(m->x, m->min_x, m->max_x);
        break;
    case 0x08:
        m->min_y = SDL_min(cx, dx);
        m->max_y = SDL_max(cx, dx);
        m->y = SDL_clamp(m->y, m->min_y, m->max_y);
        break;
    case 0x0b: {
        int x = m->dx, y = m->dy;
        m->dx -= x;
        m->dy -= y;
        set_low(&r->ecx, x);
        set_low(&r->edx, y);
        break;
    }
    case 0x0c:
    case 0x14: {
        uint16_t selector = m->selector;
        uint32_t offset = m->offset;
        unsigned mask = m->mask;
        m->mask = r->ecx & 0xffff;
        m->selector = m->mask ? r->es : 0;
        m->offset = r->edx;
        m->events = 0;
        if ((r->eax & 255) == 0x14) {
            set_low(&r->ecx, mask);
            r->es = selector;
            r->edx = offset;
        }
        break;
    }
    case 0x1b:
        set_low(&r->ebx, 50);
        set_low(&r->ecx, 50);
        set_low(&r->edx, 50);
        break;
    case 0x24:
        set_low(&r->ebx, 0x0800);
        set_low(&r->ecx, 0x0400);
        break;
    default:
        known = false;
    }
    SDL_UnlockMutex(g->lock);
    unsigned function = r->eax & 0xffff;
    if (g->trace && (function == 4 || function == 7 || function == 8 || function == 0x0f))
        fprintf(stderr, "mouse %x: %d %d\n", function, cx, dx);
    return known;
}

void guest_mouse_move(Guest *g, float dx, float dy)
{
    Mouse *m = &g->mouse;
    SDL_LockMutex(g->lock);
    m->dx += dx;
    m->dy += dy;
    // The game asks for a finer range than it has pixels.
    int width = SDL_max(g->video.width, 1), height = SDL_max(g->video.height, 1);
    m->x += dx * (m->max_x - m->min_x + 1) / width;
    m->y += dy * (m->max_y - m->min_y + 1) / height;
    m->x = SDL_clamp(m->x, m->min_x, m->max_x);
    m->y = SDL_clamp(m->y, m->min_y, m->max_y);
    m->events |= 1;
    SDL_UnlockMutex(g->lock);
}

void guest_mouse_position(Guest *g, float *x, float *y)
{
    SDL_LockMutex(g->lock);
    *x = g->mouse.x;
    *y = g->mouse.y;
    SDL_UnlockMutex(g->lock);
}

void guest_mouse_place(Guest *g, float x, float y)
{
    Mouse *m = &g->mouse;
    SDL_LockMutex(g->lock);
    m->x = SDL_clamp(x, m->min_x, m->max_x);
    m->y = SDL_clamp(y, m->min_y, m->max_y);
    m->events |= 1;
    SDL_UnlockMutex(g->lock);
}

void guest_mouse_point(Guest *g, float x, float y)
{
    const Mouse *m = &g->mouse;
    SDL_LockMutex(g->lock);
    // A headset samples continuously. Only interrupt the guest for motion
    // it can see, even if it has moved the cursor itself in the meantime.
    x = SDL_clamp(m->min_x + x * (m->max_x - m->min_x + 1), m->min_x, m->max_x);
    y = SDL_clamp(m->min_y + y * (m->max_y - m->min_y + 1), m->min_y, m->max_y);
    if ((int)m->x != (int)x || (int)m->y != (int)y)
        guest_mouse_place(g, x, y);
    SDL_UnlockMutex(g->lock);
}

void guest_mouse_button(Guest *g, unsigned button, bool down)
{
    Mouse *m = &g->mouse;
    if (button > 2)
        return;
    SDL_LockMutex(g->lock);
    m->buttons = down ? m->buttons | 1u << button : m->buttons & ~(1u << button);
    (down ? m->pressed : m->released)[button]++;
    m->events |= (down ? 2 : 4) << 2 * button;
    SDL_UnlockMutex(g->lock);
}

bool mouse_report(Guest *g)
{
    Mouse *m = &g->mouse;
    SDL_LockMutex(g->lock);
    unsigned events = m->events & m->mask;
    m->events = 0;
    if (events && m->selector) {
        const uint32_t values[] = {events, m->buttons, m->x, m->y, (int)m->dx, (int)m->dy,
                                   m->offset, m->selector};
        for (unsigned i = 0; i < SDL_arraysize(values); i++)
            put32(g->mem + MOUSE_CALL + 4 * i, values[i]);
    }
    bool call = events && m->selector;
    SDL_UnlockMutex(g->lock);
    return call;
}
