/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "regs.h"
#include <SDL3/SDL.h>
#include <fluidsynth.h>

/* The game uses the Audio Interface Library, version 3. Its drivers are small
   files with code for real mode, called through interrupt 66h. The host puts
   files of its own in their place and answers the calls. */
enum { DRIVER_SIZE = 0x800 };

typedef struct {
    SDL_AudioDeviceID device;
    SDL_AudioStream *samples, *music;
    fluid_settings_t *settings;
    fluid_synth_t *synth;
    uint8_t digital[DRIVER_SIZE], midi[DRIVER_SIZE];

    // Channel state survives a change of synthesizer or a headless run.
    struct {
        uint8_t program, control[128], velocity[128];
        uint16_t bend;
    } channels[16];

    /* Two buffers that play in turn */
    bool playing;
    uint32_t driver; // Address of the driver in the guest
    unsigned rate, format;
    uint64_t due; // Guest time of the next change of buffers
    uint64_t sent;     // Bytes, for the log
    unsigned messages; // MIDI
    int peak;
    SDL_IOStream *record;
} Sound;

struct Guest;
/* Without a device, the calls still work. */
bool sound_init(Sound *s, bool device, const char *soundfont);
void sound_destroy(Sound *s);
/* The driver for a file name, or null */
const uint8_t *sound_driver(const Sound *s, const char *path);
bool sound_int(struct Guest *g, Regs *r);
void sound_tick(struct Guest *g);
