/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../guest.h"
#undef NDEBUG
#include <assert.h>

enum { CODE = 0x200000, STACK = 0x210000, DATA = 0x220000 };

static uint8_t *memory;
static CpuClock test_clock;
static int vector, ticks;
static uint32_t port, bad;

static void interrupt(Cpu *c, unsigned number, void *user)
{
    (void)user;
    vector = number;
    cpu_stop(c);
}

static uint32_t in(Cpu *c, uint32_t number, int size, void *user)
{
    (void)c, (void)user;
    port = number;
    return size == 1 ? test_clock.now : 0;
}

static void out(Cpu *c, uint32_t number, int size, uint32_t value, void *user)
{
    (void)c, (void)number, (void)size, (void)value, (void)user;
}

static void due(Cpu *c, void *user)
{
    (void)user;
    assert(c->eip == CODE);
    if (!ticks++) {
        assert(test_clock.now == 12);
        test_clock.scale = 384;
        test_clock.due = 21;
    } else {
        // Three more iterations, each rounded down to four ticks
        assert(test_clock.now == 24);
        cpu_stop(c);
    }
}

static void probe(Cpu *c, uint32_t address, void *user)
{
    (void)user;
    assert(address == CODE + 1 && c->eip == address);
    c->r[EBX]++;
}

static void invalid(Cpu *c, CpuAccess access, uint32_t address, void *user)
{
    (void)c, (void)user;
    assert(access == CPU_WRITE);
    bad = address;
}

static Cpu *start(const uint8_t *code, size_t size)
{
    static const CpuCalls calls = {.interrupt = interrupt, .in = in, .out = out, .due = due,
                                   .probe = probe, .invalid = invalid};
    memcpy(memory + CODE, code, size);
    memory[CODE + size] = 0xcc;
    test_clock = (CpuClock){.due = UINT64_MAX, .scale = 256};
    vector = -1;
    Cpu *c = cpu_open(memory, memory + RAM_SIZE + 2 * WINDOW_SIZE, GDT, &test_clock, &calls);
    assert(c);
    c->r[ESP] = STACK;
    return c;
}

/* The drawing routines patch their own code. */
static void check_patches(void)
{
    static const uint8_t code[] = {
        0xc6, 0x05, 0x08, 0, 0x20, 0, 5, // mov byte [CODE + 8], 5
        0xb8, 1, 0, 0, 0,                // mov eax, 1
    };
    Cpu *c = start(code, sizeof code);
    assert(!cpu_run(c, CODE) && vector == 3 && c->r[EAX] == 5);
    cpu_close(c);
}

static void check_clock(void)
{
    static const uint8_t code[] = {0x40, 0xeb, 0xfd}; // inc eax, jmp back
    Cpu *c = start(code, sizeof code);
    test_clock = (CpuClock){.due = 12, .scale = 512};
    assert(cpu_probe(c, CODE + 1));
    assert(!cpu_run(c, CODE) && ticks == 2 && test_clock.now == 24);
    assert(c->r[EAX] == 5 && c->r[EBX] == 5);
    cpu_close(c);

    // Repeated instructions take time for each round, and ports see the time.
    static const uint8_t repeat[] = {0xb9, 100, 0, 0, 0, 0xf3, 0xaa, 0xe4, 0x40};
    c = start(repeat, sizeof repeat);
    c->r[EDI] = DATA;
    assert(!cpu_run(c, CODE) && port == 0x40 && c->r[EDI] == DATA + 100 && !c->r[ECX]);
    assert(c->r[EAX] >= 5 + 200 && c->r[EAX] <= 5 + 200 + 2);
    cpu_close(c);
}

static void raise(Cpu *c, void *user)
{
    (void)user;
    ticks++;
    memory[DATA] = 1;
    test_clock.due = UINT64_MAX;
    (void)c;
}

/* Waiting for the timer takes the same time as running all rounds. */
static void check_wait(void)
{
    static const uint8_t code[] = {0x3b, 0x05, 0, 0, 0x22, 0, 0x74, 0xf8}; // cmp eax, [DATA], je
    memory[DATA] = 0;
    memset(memory + DATA + 1, 0, 3);
    Cpu *c = start(code, sizeof code);
    c->calls.due = raise;
    test_clock.due = 1001;
    ticks = 0;
    assert(!cpu_run(c, CODE) && vector == 3 && ticks == 1);
    assert(test_clock.now == 1008 + 8 + 1); // The round after the timer, and the breakpoint
    cpu_close(c);
}

/* Copies between the kinds of memory, and one that overlaps */
static void check_memory(void)
{
    static const uint8_t code[] = {0xf3, 0xa4};
    static const struct {
        uint32_t from, to;
    } copies[] = {{DATA, FRAMEBUFFER + 8}, {DATA, WINDOW + 8}, {DATA, WINDOW - 3},
                  {DATA, WINDOW + WINDOW_SIZE - 3}, {DATA, DATA + 1}, {DATA + 1, DATA}};
    for (unsigned i = 0; i < SDL_arraysize(copies); i++) {
        for (int k = 0; k < 9; k++)
            memory[DATA + k] = k + 1;
        Cpu *c = start(code, sizeof code);
        c->r[ESI] = copies[i].from;
        c->r[EDI] = copies[i].to;
        c->r[ECX] = 8;
        assert(!cpu_run(c, CODE) && vector == 3);
        for (int k = 0; k < 8; k++) {
            uint32_t at = copies[i].to + k;
            const uint8_t *p = at >= FRAMEBUFFER ? memory + RAM_SIZE + (at - FRAMEBUFFER)
                               : at >= WINDOW && at < WINDOW + WINDOW_SIZE ? c->window + (at - WINDOW)
                                                                          : memory + at;
            assert(*p == (i == 4 ? 1 : i == 5 ? k + 2 : k + 1));
        }
        cpu_close(c);
    }
    static const uint8_t store[] = {0x89, 0x07}; // mov [edi], eax
    Cpu *c = start(store, sizeof store);
    c->r[EDI] = RAM_SIZE - 2;
    // The program runs on to the end of the block, here the breakpoint.
    assert(cpu_run(c, CODE) == CPU_BAD_MEMORY && bad == RAM_SIZE);
    cpu_close(c);
}

/* The game continues elsewhere after a division fails. */
static void check_exception(void)
{
    static const uint8_t code[] = {0x90, 0xf7, 0xf9}; // nop, idiv ecx
    Cpu *c = start(code, sizeof code);
    c->r[EAX] = 7;
    assert(!cpu_run(c, CODE) && vector == 0 && c->eip == CODE + 1 && c->r[EAX] == 7);
    cpu_close(c);
}

int main(void)
{
    memory = SDL_aligned_alloc(PAGE, RAM_SIZE + VIDEO_MEMORY);
    assert(memory);
    memset(memory, 0, RAM_SIZE + VIDEO_MEMORY);
    check_patches();
    check_clock();
    check_wait();
    check_memory();
    check_exception();
    SDL_aligned_free(memory);
    return 0;
}
