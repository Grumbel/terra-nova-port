/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bytes.h"
#include "guest.h"
#include <strings.h>

/* Layout of a driver: the header, then tables at places of our choice */
enum {
    VERSION = 0x08,
    CONFIGURATIONS = 0x0c, // Far pointer and count
    ENVIRONMENT = 0x12,    // Far pointer to the name of a variable
    IO = 0x16,             // Port, interrupt, DMA channels
    SERVICE_RATE = 0x2e,
    ENTRY = 0x34,
    NAME = 0xba,
    CODE = 0x140,
    PORTS = 0x150,
    VARIABLE = 0x180,
    TABLE = 0x200, // Capabilities
    STATE = 0x300, // Shared while running: buffers, or messages at + 100h
    MESSAGES = STATE + 0x100,
    MESSAGES_SIZE = 512,
};

/* The state of the digital driver: two far pointers and the active buffer */
enum { FIRST = STATE, SECOND = STATE + 4, ACTIVE = STATE + 8, IDLE = 0xffff };

/* Bits of the sample format */
enum { WIDE = 1, STEREO = 2 };

enum { MIDI_RATE = 44100, LEAD_MS = 40, LIMIT_MS = 200 };

static void make_driver(uint8_t *d, const char *id, const char *name)
{
    memcpy(d, id, 7);
    d[7] = 0x1a;
    put16(d + VERSION, 0x112);
    put16(d + ENTRY, CODE);
    strcpy((char *)d + NAME, name);
    d[CODE] = 0xcf; // iret, never reached
    memset(d + PORTS, 0xff, 24);
    put16(d + PORTS, 0x220);
}

static void SDLCALL play_music(void *user, SDL_AudioStream *stream, int bytes, int total)
{
    Sound *s = user;
    int16_t samples[512 * 2];
    (void)total;
    while (bytes > 0) {
        int frames = SDL_min(512, (bytes + 3) / 4);
        if (fluid_synth_write_s16(s->synth, frames, samples, 0, 2, samples, 1, 2) != FLUID_OK ||
            !SDL_PutAudioStreamData(stream, samples, frames * 4))
            return;
        bytes -= frames * 4;
    }
}

static bool open_synth(Sound *s, const char *soundfont)
{
    s->settings = new_fluid_settings();
    fluid_settings_setnum(s->settings, "synth.sample-rate", MIDI_RATE);
    fluid_settings_setnum(s->settings, "synth.gain", 0.5);
    s->synth = new_fluid_synth(s->settings);
    return s->synth && soundfont && *soundfont &&
           fluid_synth_sfload(s->synth, soundfont, 1) != FLUID_FAILED;
}

bool sound_init(Sound *s, bool device, const char *soundfont)
{
    static const uint16_t rates[] = {11025, 22050, 44100};
    make_driver(s->digital, "AIL3DIG", "SDL3 digital audio");
    make_driver(s->midi, "AIL3MDI", "General MIDI");
    strcpy((char *)s->digital + VARIABLE, "BLASTER");
    for (int format = 0; format < 4; format++) {
        uint8_t *t = s->digital + TABLE;
        t[format] = 1;
        t += 16 + 14 * format;
        for (int i = 0; i < 3; i++)
            put16(t + 2 * i, rates[i]);
        put16(t + 6, format ? 512 : 128); // Bytes in a buffer
        put16(t + 8, 16384);
        put16(t + 10, format & WIDE); // Signed samples
    }
    put16(s->digital + ACTIVE, IDLE);
    put16(s->midi + TABLE + 8, 0xffff);
    put16(s->midi + TABLE + 10, 16);
    put16(s->midi + TABLE + 12, 1);
    put16(s->midi + TABLE + 14, 10);
    if (!device)
        return true;
    s->device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    if (!s->device)
        return false;
    const SDL_AudioSpec samples = {SDL_AUDIO_U8, 1, 22050}, music = {SDL_AUDIO_S16LE, 2, MIDI_RATE};
    s->samples = SDL_CreateAudioStream(&samples, NULL);
    if (!s->samples || !SDL_BindAudioStream(s->device, s->samples))
        return false;
    if (!open_synth(s, soundfont)) {
        fprintf(stderr, "No music: cannot load the SoundFont %s\n", soundfont ? soundfont : "");
        return true;
    }
    s->music = SDL_CreateAudioStream(&music, NULL);
    return s->music && SDL_SetAudioStreamGetCallback(s->music, play_music, s) &&
           SDL_BindAudioStream(s->device, s->music);
}

void sound_destroy(Sound *s)
{
    if (s->device)
        SDL_CloseAudioDevice(s->device);
    SDL_DestroyAudioStream(s->samples);
    SDL_DestroyAudioStream(s->music);
    if (s->synth)
        delete_fluid_synth(s->synth);
    if (s->settings)
        delete_fluid_settings(s->settings);
    if (s->record)
        SDL_CloseIO(s->record);
}

const uint8_t *sound_driver(const Sound *s, const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot)
        return NULL;
    return !strcasecmp(dot, ".DIG") ? s->digital : !strcasecmp(dot, ".MDI") ? s->midi : NULL;
}

/* Send the active buffer, which plays from now on. */
static void send_buffer(Guest *g)
{
    Sound *s = &g->sound;
    const uint8_t *d = g->mem + s->driver, *p = d + (get16(d + ACTIVE) ? SECOND : FIRST);
    uint32_t size = (uint16_t)(get16(d + SECOND) - get16(d + FIRST));
    const uint8_t *data = guest_at(g, get16(p + 2) * 16 + get16(p), size);
    unsigned frame = (s->format & WIDE ? 2 : 1) * (s->format & STEREO ? 2 : 1);
    if (!data || size < frame || !s->rate) {
        s->playing = false;
        return;
    }
    s->due += (uint64_t)(size / frame) * SDL_NS_PER_SECOND / s->rate;
    s->sent += size;
    for (uint32_t i = 0; i + 1 < size; i += 2) {
        int v = s->format & WIDE ? (int16_t)get16(data + i) : (data[i] - 128) * 256;
        s->peak = SDL_max(s->peak, SDL_abs(v));
    }
    if (s->record)
        SDL_WriteIO(s->record, data, size);
    if (!s->samples)
        return;
    const SDL_AudioSpec spec = {s->format & WIDE ? SDL_AUDIO_S16LE : SDL_AUDIO_U8,
                                s->format & STEREO ? 2 : 1, s->rate};
    int second = s->rate * frame, queued = SDL_GetAudioStreamQueued(s->samples);
    SDL_SetAudioStreamFormat(s->samples, &spec, NULL);
    if (queued > second * LIMIT_MS / 1000) { // The clocks drift apart.
        SDL_ClearAudioStream(s->samples);
        queued = 0;
    }
    if (!queued) { // Silence first, so that a late buffer leaves no gap
        uint8_t silence[1024];
        memset(silence, SDL_GetSilenceValueForFormat(spec.format), sizeof silence);
        for (int n = s->rate * LEAD_MS / 1000 * frame; n > 0; n -= sizeof silence)
            SDL_PutAudioStreamData(s->samples, silence, SDL_min(n, (int)sizeof silence));
    }
    SDL_PutAudioStreamData(s->samples, data, size);
}

void sound_tick(Guest *g)
{
    Sound *s = &g->sound;
    while (s->playing && g->clock.now >= s->due) {
        uint8_t *active = g->mem + s->driver + ACTIVE;
        put16(active, !get16(active));
        send_buffer(g);
    }
}

static void send_message(Sound *s, const uint8_t *m, uint32_t size)
{
    int channel = m[0] & 15;
    s->messages++;
    // Zero means unset for controls and pitch bend.
    typeof(s->channels[0]) *c = &s->channels[channel];
    switch (m[0] & 0xf0) {
    case 0x80:
        c->velocity[m[1]] = 0;
        break;
    case 0x90:
        c->velocity[m[1]] = m[2];
        break;
    case 0xb0:
        if (m[1] == 120 || m[1] == 123)
            SDL_zeroa(c->velocity);
        else if (m[1] == 121) {
            SDL_zeroa(c->control);
            c->bend = 0;
        } else
            c->control[m[1]] = m[2] + 1;
        break;
    case 0xc0:
        c->program = m[1];
        break;
    case 0xe0:
        c->bend = 1 + (m[1] | m[2] << 7);
        break;
    }
    if (!s->synth)
        return;
    switch (m[0] & 0xf0) {
    case 0x80:
        fluid_synth_noteoff(s->synth, channel, m[1]);
        break;
    case 0x90:
        if (m[2])
            fluid_synth_noteon(s->synth, channel, m[1], m[2]);
        else
            fluid_synth_noteoff(s->synth, channel, m[1]);
        break;
    case 0xa0:
        fluid_synth_key_pressure(s->synth, channel, m[1], m[2]);
        break;
    case 0xb0:
        fluid_synth_cc(s->synth, channel, m[1], m[2]);
        break;
    case 0xc0:
        fluid_synth_program_change(s->synth, channel, m[1]);
        break;
    case 0xd0:
        fluid_synth_channel_pressure(s->synth, channel, m[1]);
        break;
    case 0xe0:
        fluid_synth_pitch_bend(s->synth, channel, m[1] | m[2] << 7);
        break;
    case 0xf0:
        if (size > 1)
            fluid_synth_sysex(s->synth, (const char *)m + 1, size - 1, NULL, NULL, NULL, 0);
        break;
    }
}

static void send_messages(Sound *s, const uint8_t *data, unsigned count)
{
    const uint8_t *p = data, *end = data + MESSAGES_SIZE;
    while (count-- && p + 3 <= end) {
        uint8_t status = *p;
        if (status == 0xf0 || status == 0xf7) { // The length in groups of 7 bits
            uint32_t size = 0;
            do
                size = size << 7 | (*++p & 127);
            while (*p & 128 && p + 1 < end);
            p++;
            if (size > (uint32_t)(end - p))
                return;
            uint8_t message[MESSAGES_SIZE + 1] = {status};
            memcpy(message + 1, p, size);
            // Without the end mark
            send_message(s, message, size && message[size] == 0xf7 ? size : size + 1);
            p += size;
            continue;
        }
        uint8_t message[3] = {status, p[1] & 127, 0};
        unsigned size = (status & 0xe0) == 0xc0 ? 2 : 3;
        if (size == 3)
            message[2] = p[2] & 127;
        send_message(s, message, size);
        p += size;
    }
}

static unsigned common(uint8_t *d, uint16_t segment, bool digital, Regs *r)
{
    switch (r->eax & 0xffff) {
    case 0x300:
        put16(d + CONFIGURATIONS, PORTS);
        put16(d + CONFIGURATIONS + 2, segment);
        put16(d + CONFIGURATIONS + 4, 1);
        put16(d + ENVIRONMENT, digital ? VARIABLE : 0);
        put16(d + ENVIRONMENT + 2, digital ? segment : 0);
        put16(d + SERVICE_RATE, 0xffff);
        return 1;
    case 0x301:
        set_low(&r->ebx, STATE);
        set_low(&r->ecx, segment);
        set_low(&r->edx, segment);
        return TABLE;
    case 0x302:
        return digital ? 1 : 0xffff;
    case 0x303: // There is a port, but no interrupt or DMA channel.
        memset(d + IO, 0xff, 24);
        put16(d + IO, 0x220);
        return digital ? 0x220 : 0xffff;
    default:
        return 1;
    }
}

bool sound_int(Guest *g, Regs *r)
{
    Sound *s = &g->sound;
    unsigned function = r->eax & 0xffff;
    uint16_t segment = get16(g->mem + 0x66 * 4 + 2);
    uint8_t *d = guest_at(g, segment * 16, DRIVER_SIZE);
    if (!d || memcmp(d, "AIL3", 4))
        return false;
    bool digital = d[4] == 'D';
    if (g->trace && function != 0x502)
        fprintf(stderr, "%s driver AX=%04x CX=%04x DX=%04x\n", digital ? "digital" : "MIDI",
                function, r->ecx & 0xffff, r->edx & 0xffff);
    unsigned result = 0xffff;
    if (function >= 0x300 && function < 0x307) {
        if (function == 0x306 && digital)
            s->playing = false;
        if (function == 0x306 && !digital) {
            SDL_zeroa(s->channels);
            if (s->synth)
                fluid_synth_system_reset(s->synth);
        }
        result = common(d, segment, digital, r);
    } else if (digital) {
        switch (function) {
        case 0x400:
            result = 127;
            break;
        case 0x401: // A second call changes the rate.
            if ((r->edx & 0xffff) > 3)
                break;
            s->rate = r->ecx & 0xffff;
            s->format = r->edx & 3;
            s->driver = segment * 16;
            if (!s->playing) {
                s->playing = true;
                s->due = g->clock.now;
                put16(d + ACTIVE, 0);
                send_buffer(g);
            }
            result = 1;
            break;
        case 0x402:
            s->playing = false;
            put16(d + ACTIVE, IDLE);
            result = 1;
            break;
        case 0x403:
        case 0x404:
            result = 1;
            break;
        }
    } else if (function == 0x502) {
        send_messages(s, d + MESSAGES, r->ecx & 0xffff);
        result = 1;
    }
    set_low(&r->eax, result);
    return true;
}

bool sound_state(State *s, Sound *sound)
{
    FIELD(s, sound->playing);
    FIELD(s, sound->driver);
    FIELD(s, sound->rate);
    FIELD(s, sound->format);
    FIELD(s, sound->due);
    FIELD(s, sound->channels);
    return !s->failed && sound->driver <= RAM_SIZE - DRIVER_SIZE && sound->rate <= 65535 &&
           sound->format <= 3;
}

void sound_restore(Sound *s)
{
    if (s->samples)
        SDL_ClearAudioStream(s->samples);
    if (s->music)
        SDL_ClearAudioStream(s->music);
    if (!s->synth)
        return;
    fluid_synth_system_reset(s->synth);
    for (int i = 0; i < 16; i++) {
        const typeof(s->channels[0]) *c = &s->channels[i];
        for (int j = 0; j < 128; j++)
            if (c->control[j])
                fluid_synth_cc(s->synth, i, j, c->control[j] - 1);
        fluid_synth_program_change(s->synth, i, c->program);
        if (c->bend)
            fluid_synth_pitch_bend(s->synth, i, c->bend - 1);
        for (int j = 0; j < 128; j++)
            if (c->velocity[j])
                fluid_synth_noteon(s->synth, i, j, c->velocity[j]);
    }
}
