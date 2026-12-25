/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "regs.h"
#include <SDL3/SDL.h>

enum { VIDEO_MEMORY = 0x400000, VIDEO_MAX_WIDTH = 1024, VIDEO_MAX_HEIGHT = 768 };

/* A picture with its palette of 6 bits per channel */
typedef struct {
    int width, height;
    uint8_t palette[768];
    uint8_t pixels[VIDEO_MAX_WIDTH * VIDEO_MAX_HEIGHT];
} Picture;

/* A VGA with VESA BIOS extensions and 256 colors */
typedef struct {
    uint8_t *memory;
    unsigned mode; // 13h, a VESA mode, or text
    int width, height, pitch;
    uint32_t start, bank;
    uint8_t dac[768];
    unsigned dac_index, dac_read;
    uint8_t ports[64], index[2], sequencer[8], crtc[32]; // From 3C0h
    SDL_Mutex *lock;                                      // Of the picture
    Picture picture;
    unsigned serial;
} Video;

struct Guest;
bool video_init(Video *v);
void video_destroy(Video *v);
bool video_int(struct Guest *g, Regs *r);
uint8_t video_in(Video *v, unsigned port);
void video_out(Video *v, unsigned port, uint8_t value);
/* Hand the visible picture to the window. */
void video_frame(Video *v);
bool picture_save(const Picture *p, const char *path);
