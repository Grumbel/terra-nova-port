/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "capture.h"
#include "cd.h"
#include "dos.h"
#include "regs.h"
#include "sound.h"
#include "state.h"
#include "video.h"
#include <SDL3/SDL.h>
#include <unicorn/unicorn.h>

/* The program is linked at 64 KiB. It moves up by IMAGE_DELTA, which leaves
   the first megabyte to DOS and the video memory. */
enum {
    RAM_SIZE = 0x4000000,
    DOS_START = 0x1000, // Paragraphs
    DOS_END = 0x9f00,
    WINDOW = 0xa0000, // Shows a bank of the video memory
    WINDOW_SIZE = 0x10000,
    GDT = 0xf0000,
    EXCEPTION_STACK = 0xf2000,
    EXCEPTION_STACK_SIZE = 0x4000,
    STUBS = 0xf8000,
    MOUSE_STUB = STUBS + 64,
    EXCEPTION_RETURN = STUBS + 0xf0,
    MOUSE_CALL = STUBS + 0x200, // Arguments for the stub
    IMAGE_DELTA = 0x1000000,
    IMAGE_SIZE = 0x140000, // Up to the data
    HEAP = 0x2000000,
    HEAP_SIZE = RAM_SIZE - HEAP,
    FRAMEBUFFER = 0x8000000, // Linear, outside of the RAM
    SELECTORS = 256,
    PAGE = 4096,
};

/* Values of Guest.vector: an interrupt, an exception with its number added,
   only a jump to Guest.resume, or nothing */
enum { NO_VECTOR = -1, EXCEPTION = 256, LEAVE_EXCEPTION = 512, JUMP, RETRACE };

typedef struct {
    uint32_t base, limit;
    uint16_t rights;
    bool used;
} Selector;

typedef struct {
    uint16_t start, size; // Paragraphs
    uint16_t selector;
} DosBlock;

typedef struct {
    uint32_t start, size;
} HeapBlock;

typedef struct {
    uint64_t start, due; // Guest time
    uint32_t count;
    uint16_t latch;
    uint8_t low;
    bool high_write, high_read, latched;
} Pit;

/* A joystick with four axes */
typedef struct {
    float axes[4]; // From -1 to 1
    uint64_t start;
} Gameport;

typedef struct {
    float x, y;                     // In the range below
    int min_x, max_x, min_y, max_y; // Set by the game
    float dx, dy;                   // Movement not yet reported, in mickeys
    unsigned buttons;
    unsigned pressed[3], released[3];
    uint16_t selector; // The game's function for events, or zero
    uint32_t offset;
    unsigned mask, events;
} Mouse;

typedef struct Guest {
    uc_engine *cpu;
    uint8_t *mem;
    Dos dos;
    Cd cd;
    Video video;
    Capture capture;
    Sound sound;
    uint32_t program_crc;
    bool trace;
    uint8_t *operands; // Width at each patched operand, high bit set by Unicorn
    bool virtual_clock;
    uint64_t wall_start, guest_start;

    /* The guest has its own clock in nanoseconds. It advances with the code
       that runs. Once per frame it waits for the wall clock, unless the run
       is virtual. */
    uc_block_clock clock; // Nanoseconds, scale in ns per 256 bytes of code
    uint64_t next_frame;
    uint32_t resume;
    unsigned status_reads;
    uint8_t scan, masks[2];
    Pit pit, timer; // Channels 0 and 2
    Gameport gameport;
    uint64_t drawn; // When the game last drew the view of a mission, or 0
    unsigned irqs; // Requested
    int vector;    // To enter, or one of those below
    struct {
        uint16_t selector;
        uint32_t offset;
    } vectors[256], exceptions[32];
    Selector selectors[SELECTORS];
    DosBlock blocks[64];
    HeapBlock heap[256];
    unsigned heap_count;
    bool done, failed;
    int result;

    SDL_Mutex *lock;
    uint8_t keys[128]; // Scan codes for port 60h
    unsigned key_read, key_write;
    Mouse mouse;
    SDL_AtomicInt quit;

    /* Called once per frame on the thread of the guest. */
    void (*frame)(struct Guest *guest, void *user);
    void *frame_user;
} Guest;

bool guest_init(Guest *g);
void guest_destroy(Guest *g);
/* Run a program from drive C and return its exit code, or -1. */
int guest_run(Guest *g, const char *path, const char *arguments);
/* Thread-safe. A code above 255 has the prefix E0. */
void guest_key(Guest *g, unsigned scan, bool down);
/* In pixels of the game's picture */
void guest_mouse_move(Guest *g, float dx, float dy);
/* In the range that the game has set */
void guest_mouse_position(Guest *g, float *x, float *y);
void guest_mouse_place(Guest *g, float x, float y);
/* As fractions of that range */
void guest_mouse_point(Guest *g, float x, float y);
void guest_mouse_button(Guest *g, unsigned button, bool down);
/* Axes of the joystick, from -1 to 1 */
void guest_joystick(Guest *g, float x, float y);
/* Whether the player controls the suit. Needs the lock. */
bool guest_in_mission(const Guest *g);
/* Whether a mission is on the screen, but does not run */
bool guest_paused(const Guest *g);
void guest_quit(Guest *g);
void guest_stop(Guest *g, int result);
/* Host address of size bytes at a guest address, or a null pointer. */
uint8_t *guest_at(Guest *g, uint32_t at, uint32_t size);
uint8_t *guest_pointer(Guest *g, const Regs *r, uint16_t segment, uint32_t offset, uint32_t size);
bool guest_interrupt(Guest *g, unsigned num, Regs *r);

/* dpmi.c */
void dpmi_init(Guest *g);
bool dpmi_int(Guest *g, Regs *r);
uint32_t dpmi_base(const Guest *g, uint16_t selector);
uint16_t dpmi_selector(Guest *g, uint32_t base, uint32_t limit);
uint16_t dos_allocate(Guest *g, uint16_t paragraphs, uint16_t *largest);
bool dos_release(Guest *g, uint16_t segment);
/* Returns the largest possible size. The block changes only if it fits. */
uint16_t dos_resize(Guest *g, uint16_t segment, uint16_t paragraphs);
/* mouse.c */
bool mouse_int(Guest *g, Regs *r);
/* Prepare a call of the game's function. Returns false if nothing happened. */
bool mouse_report(Guest *g);

/* At retrace, between calls to uc_emu_start. */
uc_err guest_cpu(Guest *machine, Guest *host);
bool guest_state(State *s, Guest *g);
bool dos_state(State *s, Dos *dos, const Sound *sound);
bool video_state(State *s, Video *v);
bool sound_state(State *s, Sound *sound);
void sound_restore(Sound *sound);
bool capture_state(State *s, Guest *g);
void capture_reset(Guest *g);
