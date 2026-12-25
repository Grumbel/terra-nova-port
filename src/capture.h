/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "scene.h"
#include <unicorn/unicorn.h>

struct Guest;

typedef struct {
    uint32_t pixels;
    uint16_t width, height;
    int texture;
} KnownImage;

/* Records what the game draws in a mission. The game fills `work`, and the
   window takes finished frames with capture_take(). */
typedef struct {
    SDL_AtomicInt original;        // Show the view that the game has drawn
    bool recording, drawn[SCENES]; // Views since the last frame
    int slot;                      // Of the view being drawn
    uint64_t published;            // Guest time of the last frame with a view
    struct {                       // Where a view is in the picture
        uint32_t view;
        int left, top, width, height;
    } found[SCENES];
    Frame *work, *ready, *front;
    bool fresh, saved;
    SDL_Mutex *lock; // Of the fields above and of the assets
    SceneAssets *assets;
    struct { // The image being drawn
        float x, y, z, width, height;
        bool known;
    } image;
    KnownImage images[1024]; // Of this frame
    bool figure;             // Between start and end of a person in armor
    float figure_z;          // All of its parts have this distance.
    float depth[2];          // Of the ends of the particle being drawn
} Capture;

bool capture_init(Capture *c);
void capture_destroy(Capture *c);
uc_err capture_hook(struct Guest *g);
/* Called for each vertical retrace. Views come at their own time. */
void capture_retrace(struct Guest *g);
/* The newest frame. It stays valid until the next call. */
Frame *capture_take(Capture *c, bool *fresh);
/* For scripts: save the frame of the next shot as the game draws it. */
bool capture_save_drawn(Capture *c, const char *path);
