/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once

/* Helmet construction in millimetres. Positive z points through the visor.
   A plane's normal points towards the pilot. */
typedef struct {
    float x, y, z;
} Vec;

typedef struct {
    Vec center, right, up, normal;
} Plane;

typedef struct {
    Vec center;
    float yaw, tilt; // Degrees towards the middle and up
    float width, height;
    int left, top, right, bottom; // In the live 320 x 200 panel
} Instrument;

enum { BROW, ZOOM, TARGET, WEAPON, MAP, COMM, STATUS, INSTRUMENTS };
typedef struct {
    Instrument mounts[INSTRUMENTS];
    unsigned trim; // Crown and collar bands
    void (*shell)(const Instrument *mounts);
    void (*housing)(int index, Plane p, float width, float height);
} Helmet;

extern const Helmet standard_helmet, scout_helmet, heavy_helmet;

enum {
    SEAL = 0x0d1319,
    RUBBER = 0x1e272c,
    FRAME = 0x34424a,
    STEEL = 0x76868b,
    ARMOUR = 0x33564b,
    PAINT = 0x476d5c,
    BRASS = 0xd39342,
    OPTIC = 0x678eff
};

Plane plane(Vec center, float yaw, float tilt);
Plane instrument_plane(const Instrument *d);
/* Offset along the plane's axes, then rotate in the plane, in degrees. */
Plane detail(Plane p, float x, float y, float degrees);
void plate(Plane p, float x, float y, float w, float h, float front, float thickness, float cut,
           float bevel, unsigned rgb);
void bolt(Plane p, float x, float y, float z);
/* A bevelled band from the given inner radii outwards. Angles start at +x. */
void arc(Plane p, float rx, float ry, float start, float end, float width, float front,
         float thickness, float bevel, unsigned rgb);
void hose(Plane p, float x);
void nameplate(Plane p);
