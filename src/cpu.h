/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* An interpreter for 32-bit protected-mode programs in ring 0. */

/* In the order of the instruction encoding */
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
enum { ES, CS, SS, DS, FS, GS };

typedef enum {
    CPU_OK,
    CPU_BAD_MEMORY,
    CPU_BAD_INSTRUCTION,
} CpuError;

typedef enum { CPU_READ, CPU_WRITE, CPU_FETCH } CpuAccess;

/* Time in nanoseconds. It advances with the size of the code that runs. */
typedef struct {
    uint64_t now, due;
    uint32_t scale; // Nanoseconds per 256 bytes of code
} CpuClock;

typedef struct {
    double value;
    // Programs copy 64-bit integers through the FPU, which needs all bits.
    int64_t integer;
    bool exact;
} CpuReal;

/* The registers of the FPU as the processor stores them */
typedef struct {
    uint16_t control, status, tags;
    uint8_t registers[8][10]; // By number, not from the top of the stack
} CpuFpu;

typedef struct Cpu Cpu;

/* What the CPU calls. Any of these may call cpu_stop(). */
typedef struct {
    void *user;
    /* Software interrupts and exceptions. EIP is behind the first, and at the
       instruction that raised the second. */
    void (*interrupt)(Cpu *cpu, unsigned number, void *user);
    uint32_t (*in)(Cpu *cpu, uint32_t port, int size, void *user);
    void (*out)(Cpu *cpu, uint32_t port, int size, uint32_t value, void *user);
    /* Before a block, once the clock has reached the time that is due. */
    void (*due)(Cpu *cpu, void *user);
    /* Before the instruction at an address given to cpu_probe() */
    void (*probe)(Cpu *cpu, uint32_t address, void *user);
    /* Outside of the memory. EIP is at the start of the block. */
    void (*invalid)(Cpu *cpu, CpuAccess access, uint32_t address, void *user);
} CpuCalls;

enum { CPU_FILTER = 4096 };

struct Cpu {
    uint32_t r[8];
    uint32_t eip;
    uint32_t base[6];      // Of the segments, see cpu_set_segment()
    uint16_t selector[6];
    bool small;            // A 16-bit code segment
    bool stop;
    CpuError error;
    /* Flags are kept as the last result, sign-extended, and carries. Bit 31
       of the carries is CF and bit 30 is CF ^ OF. Bit 3 is AF. Bit 0 inverts
       SF and bits 8 to 15 change the byte whose parity is PF. */
    uint32_t result, carries;
    uint32_t other_flags; // The rest, in place

    uint8_t *memory; // The RAM and behind it the video memory
    uint8_t *window; // The bank of the video memory at WINDOW
    uint32_t gdt;
    CpuClock *clock;
    CpuCalls calls;
    uint8_t probes[CPU_FILTER]; // By the low bits of the address
    uint32_t *probe_list;
    int probe_count;

    CpuReal st[8];
    unsigned top;
    uint8_t empty; // A bit for each register
    uint16_t control, status;
};

/* Returns a null pointer without memory. The guest's memory must start at a
   multiple of CPU_FILTER. The clock stays with the caller. */
Cpu *cpu_open(uint8_t *memory, uint8_t *window, uint32_t gdt, CpuClock *clock,
              const CpuCalls *calls);
void cpu_close(Cpu *c);
bool cpu_probe(Cpu *c, uint32_t address);
/* Run from an address until cpu_stop() or an error. */
CpuError cpu_run(Cpu *c, uint32_t eip);
static inline void cpu_stop(Cpu *c) { c->stop = true; }
const char *cpu_error(CpuError error);

uint32_t cpu_flags(const Cpu *c);
void cpu_set_flags(Cpu *c, uint32_t flags);
/* Load a segment register and its base from the GDT. */
void cpu_set_segment(Cpu *c, unsigned index, uint16_t selector);
CpuFpu cpu_fpu(const Cpu *c);
void cpu_set_fpu(Cpu *c, const CpuFpu *fpu);
