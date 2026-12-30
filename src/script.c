/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "script.h"
#include <stdio.h>
#include <stdlib.h>

enum { HOLD_MS = 120 };

static bool insert(Script *s, ScriptLine line)
{
    if (s->count == SDL_arraysize(s->lines))
        return false;
    int i = s->count++;
    for (; i && s->lines[i - 1].ms > line.ms; i--)
        s->lines[i] = s->lines[i - 1];
    s->lines[i] = line;
    return true;
}

bool script_load(Script *s, const char *path)
{
    FILE *f = fopen(path, "r");
    char text[512];
    if (!f) {
        perror(path);
        return false;
    }
    bool ok = true;
    while (ok && fgets(text, sizeof text, f)) {
        ScriptLine l = {0};
        unsigned long long ms;
        if (*text == '#' || *text == '\n')
            continue;
        if (sscanf(text, "%llu %7s %239s", &ms, l.action, l.text) < 2) {
            ok = false;
            break;
        }
        l.ms = ms;
        sscanf(text, "%*s %*s %i %i", &l.a, &l.b);
        static const char *const pairs[][3] = {
            {"key", "down", "up"}, {"click", "press", "release"}, {"pad", "hold", "free"}};
        for (unsigned i = 0; i < SDL_arraysize(pairs); i++)
            if (!strcmp(l.action, pairs[i][0])) {
                strcpy(l.action, pairs[i][1]);
                ok = insert(s, l);
                strcpy(l.action, pairs[i][2]);
                l.ms += HOLD_MS;
                break;
            }
        ok = ok && insert(s, l);
    }
    fclose(f);
    if (!ok)
        fprintf(stderr, "%s: not understood: %s", path, text);
    return ok;
}

/* With a window, the port menu and host shortcuts belong to its thread. */
static void send_event(Input *input, SDL_Event *event)
{
    if (input->guest->virtual_clock)
        input_event(input, event);
    else
        SDL_PushEvent(event);
}

void script_run(Script *s, Guest *g, Input *input, uint64_t now)
{
    for (; s->next < s->count && s->lines[s->next].ms * SDL_NS_PER_MS <= now; s->next++) {
        const ScriptLine *l = &s->lines[s->next];
        if (SDL_GetAtomicInt(&input->menu.paused) &&
            (!strcmp(l->action, "down") || !strcmp(l->action, "press") ||
             !strcmp(l->action, "move")))
            continue;
        if (!strcmp(l->action, "down") || !strcmp(l->action, "up"))
            guest_key(g, l->a, *l->action == 'd');
        else if (!strcmp(l->action, "press") || !strcmp(l->action, "release"))
            guest_mouse_button(g, l->a, *l->action == 'p');
        else if (!strcmp(l->action, "hold") || !strcmp(l->action, "free")) {
            SDL_Event e = {.gbutton = {.type = *l->action == 'h' ? SDL_EVENT_GAMEPAD_BUTTON_DOWN
                                                                 : SDL_EVENT_GAMEPAD_BUTTON_UP,
                                       .button = l->a}};
            send_event(input, &e);
        } else if (!strcmp(l->action, "axis")) {
            SDL_Event e = {
                .gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .axis = l->a, .value = l->b}};
            send_event(input, &e);
        } else if (!strcmp(l->action, "move"))
            guest_mouse_move(g, l->a, l->b);
        else if (!strcmp(l->action, "save") && g->video.width) {
            static Picture picture;
            if (!video_copy(&g->video, &picture) || !picture_save(&picture, l->text))
                fprintf(stderr, "%s: %s\n", l->text, SDL_GetError());
        } else if (s->shot && (!strcmp(l->action, "shot") || !strcmp(l->action, "left") ||
                               !strcmp(l->action, "right"))) {
            int eye = *l->action == 'l' ? -1 : *l->action == 'r' ? 1 : 0;
            s->shot(s->shot_user, l->text, eye);
        } else if (!strcmp(l->action, "drawn")) {
            capture_save_drawn(&g->capture, l->text);
        } else if (!strcmp(l->action, "view")) {
            SDL_SetAtomicInt(&g->capture.original, !l->a);
        } else if (!strcmp(l->action, "look")) {
            capture_look(&g->capture, (Look){true, l->a / 360.0f, l->b / 360.0f, 1.5f});
        } else if (!strcmp(l->action, "quit"))
            guest_stop(g, 0);
    }
}
