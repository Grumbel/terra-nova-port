/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "input.h"
#include "platform.h"
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static const struct {
    const char *key;
    int initial, min, max, step;
} options[SETTING_COUNT] = {
    [RENDERER] = {"original", 0, 0, 1, 1},
    [FULL_SCREEN] = {"fullscreen", 0, 0, 1, 1},
    [MUTE] = {"mute", 0, 0, 1, 1},
    [EFFECTS] = {"sound-volume", 100, 0, 100, 5},
    [MUSIC] = {"music-volume", 100, 0, 100, 5},
    [TURN] = {"turn-speed", 100, 10, 100, 5},
    [PITCH] = {"vertical-look", 1, -1, 1, 1},
    [DEADZONE] = {"dead-zone", 18, 0, 40, 2},
    [CURSOR] = {"cursor-speed", 80, 10, 200, 10},
    [POINTER] = {"vr-pointer", POINTER_HEAD, POINTER_HEAD, POINTER_MANUAL, 1},
    [SCALE] = {"world-size", 100, 50, 300, 10},
    [STYLE] = {"suit-style", STYLE_COCKPIT, STYLE_COCKPIT, STYLE_NONE, 1},
    [COCKPIT] = {"cockpit-size", 100, 10, 150, 5},
};

static void apply(Input *in)
{
    const int *s = in->menu.settings;
    SDL_LockMutex(in->guest->lock);
    in->gamepad.settings = (GamepadSettings){
        .turn = s[TURN], .pitch = s[PITCH], .deadzone = s[DEADZONE], .cursor = s[CURSOR]};
    SDL_UnlockMutex(in->guest->lock);
    Sound *sound = &in->guest->sound;
    if (sound->samples)
        SDL_SetAudioStreamGain(sound->samples, s[MUTE] ? 0 : s[EFFECTS] / 100.f);
    if (sound->music)
        SDL_SetAudioStreamGain(sound->music, s[MUTE] ? 0 : s[MUSIC] / 100.f);
}

void menu_init(Input *in, const char *config)
{
    Menu *m = &in->menu;
    m->config = config;
    for (int i = 0; i < SETTING_COUNT; i++)
        m->settings[i] = options[i].initial;
    FILE *f = config ? fopen(config, "r") : NULL;
    if (f) {
        char line[256], key[64], extra;
        long value;
        while (fgets(line, sizeof line, f))
            if (sscanf(line, " %63[a-z-] = %ld %c", key, &value, &extra) == 2)
                for (int i = 0; i < SETTING_COUNT; i++)
                    if (!strcmp(key, options[i].key) && value >= options[i].min &&
                        value <= options[i].max)
                        m->settings[i] = value;
        fclose(f);
    } else if (config && errno != ENOENT)
        perror(config);
    apply(in);
}

/* Write a complete file next to the old one before replacing it. */
static bool save(const Menu *m)
{
    if (!m->config)
        return true;
    char path[1200];
    snprintf(path, sizeof path, "%s.XXXXXX", m->config);
    char *slash = strrchr(path, '/');
    if (slash) {
        *slash = 0;
        if (!SDL_CreateDirectory(path))
            return false;
        *slash = '/';
    }
    int fd = mkstemp(path);
    if (fd < 0)
        return false;
    bool ok = true;
    for (int i = 0; i < SETTING_COUNT && ok; i++) {
        char line[96];
        int n = snprintf(line, sizeof line, "%s = %d\n", options[i].key, m->settings[i]);
        ok = write(fd, line, n) == n;
    }
    if (!close(fd) && ok && !replace_file(path, m->config))
        return true;
    int error = errno;
    unlink(path);
    errno = error;
    return false;
}

Suit menu_suit(const Menu *m)
{
    const int *s = m->settings;
    return (Suit){.world = s[SCALE] / 100.f, .cockpit = s[COCKPIT] / 100.f, .style = s[STYLE]};
}

/* Shortcuts and command-line overrides last only for this run. */
int menu_value(Input *in, MenuItem item)
{
    if (item == RENDERER)
        return SDL_GetAtomicInt(&in->guest->capture.original);
    if (item == FULL_SCREEN && in->window)
        return !!(SDL_GetWindowFlags(in->window) & SDL_WINDOW_FULLSCREEN);
    return in->menu.settings[item];
}

void menu_change(Input *in, MenuItem item, int step)
{
    Menu *m = &in->menu;
    if (item == RESET) {
        for (int i = TURN; i <= CURSOR; i++)
            m->settings[i] = options[i].initial;
    } else {
        // Selecting cycles through values. Left and right stop at the ends of a slider.
        int value = menu_value(in, item) + (step ? step : 1) * options[item].step;
        int min = options[item].min, max = options[item].max;
        if (!step || max - min <= 3)
            value = value < min ? max : value > max ? min : value;
        value = SDL_clamp(value, min, max);
        if (item == FULL_SCREEN && !SDL_SetWindowFullscreen(in->window, value)) {
            snprintf(m->message, sizeof m->message, "Full screen: %.43s", SDL_GetError());
            return;
        }
        if (item == RENDERER)
            SDL_SetAtomicInt(&in->guest->capture.original, value);
        m->settings[item] = value;
    }
    apply(in);
    if (!save(m)) {
        snprintf(m->message, sizeof m->message, "Cannot save settings: %.34s", strerror(errno));
        perror(m->config);
    }
}
