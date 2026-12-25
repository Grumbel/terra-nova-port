/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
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
        if (!strcmp(l.action, "key") || !strcmp(l.action, "click")) {
            bool key = *l.action == 'k';
            strcpy(l.action, key ? "down" : "press");
            ok = insert(s, l);
            strcpy(l.action, key ? "up" : "release");
            l.ms += HOLD_MS;
        }
        ok = ok && insert(s, l);
    }
    fclose(f);
    if (!ok)
        fprintf(stderr, "%s: not understood: %s", path, text);
    return ok;
}

void script_run(Script *s, Guest *g)
{
    for (; s->next < s->count && s->lines[s->next].ms * SDL_NS_PER_MS <= g->now; s->next++) {
        const ScriptLine *l = &s->lines[s->next];
        if (!strcmp(l->action, "down") || !strcmp(l->action, "up"))
            guest_key(g, l->a, *l->action == 'd');
        else if (!strcmp(l->action, "press") || !strcmp(l->action, "release"))
            guest_mouse_button(g, l->a, *l->action == 'p');
        else if (!strcmp(l->action, "move"))
            guest_mouse_move(g, l->a, l->b);
        else if (!strcmp(l->action, "save") && g->video.width) {
            if (!picture_save(&g->video.picture, l->text))
                fprintf(stderr, "%s: %s\n", l->text, SDL_GetError());
        } else if (!strcmp(l->action, "quit"))
            guest_stop(g, 0);
    }
}
