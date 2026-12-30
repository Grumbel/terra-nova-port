/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "scene.h"
#include "cpu.h"

struct Guest;

/* Where a headset looks, relative to the heading of the suit. Angles are in
   turns, to the right and up. The tangent is that of half the field of view. */
typedef struct {
    bool on;
    float yaw, pitch, tangent;
} Look;

typedef struct {
    uint32_t pixels;
    uint16_t width, height;
    int texture;
} KnownImage;

typedef struct {
    int left, top, width, height;
    uint8_t pixels[320 * 200];
} SavedView;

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
    // Pixels behind capture marks until the game next draws the view.
    SavedView restored[SCENES];
    Frame *work, *ready, *front;
    bool fresh, saved;
    SDL_Mutex *lock; // Of the fields above and of the assets
    SceneAssets *assets;
    struct { // The image being drawn
        float x, y, z, width, height;
        bool known, rooted; // Rooted ones stand on the ground.
    } image;
    KnownImage images[1024]; // Of this frame
    bool figure;             // Between start and end of a person in armor
    float figure_z;          // All of its parts have this distance.
    int figure_anchor;       // Vertex that has it
    float depth[2];          // Of the ends of the particle being drawn
    // Droplets projected onto the water, pending the game's visibility test
    struct {
        uint16_t draw, pixel;
    } spray[SCENE_DRAWS];
    int spray_count;
    Look look;               // Needs the lock
    struct {                 // The camera of the game, while it draws for a headset
        enum { OWN_CAMERA, HEAD_CAMERA, CAMERA_AGAIN } state;
        uint32_t camera, lens;
        uint8_t old_camera[0x5c], old_lens[0xba];
        bool pick;
        float tangent;
        uint32_t aspect; // Of pixels, for the library
    } head;
} Capture;

bool capture_init(Capture *c);
void capture_destroy(Capture *c);
bool capture_probes(Cpu *cpu);
void capture_probe(struct Guest *g, uint32_t address);
/* Called for each vertical retrace. Views come at their own time. */
void capture_retrace(struct Guest *g);
/* The newest frame. It stays valid until the next call. */
Frame *capture_take(Capture *c, bool *fresh);
/* Thread-safe. The game uses it from its next frame on. */
void capture_look(Capture *c, Look look);
/* The DOS picture, using scratch to restore views replaced by capture marks. */
const Picture *capture_original(const Frame *f, Picture *scratch);
/* For scripts: save the frame of the next shot as the game draws it. */
bool capture_save_drawn(Capture *c, const char *path);
