/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "guest.h"
#include "bytes.h"
#include "exe.h"
#include <stdlib.h>
#include <zlib.h>

/* 70.09 frames per second. The vertical retrace starts each period. */
static const uint64_t frame_ns = 14268123, retrace_ns = 2 * 31778;
static const uint32_t pit_hz = 1193182;

/* 256 bytes take 512 ns, about 140 million instructions per second. */
enum { SPEED = 512, SLOWEST = 8192, CALL_NS = 1000 };

static uint64_t pit_ns(uint32_t count)
{
    return count * SDL_NS_PER_SECOND / pit_hz;
}

uint8_t *guest_at(Guest *g, uint32_t at, uint32_t size)
{
    if (at >= FRAMEBUFFER && at - FRAMEBUFFER < VIDEO_MEMORY)
        return size <= VIDEO_MEMORY - (at - FRAMEBUFFER) ? g->video.memory + (at - FRAMEBUFFER)
                                                         : NULL;
    if (at >= WINDOW && at < WINDOW + WINDOW_SIZE)
        return size <= WINDOW + WINDOW_SIZE - at
                   ? g->video.memory + g->video.bank * WINDOW_SIZE + (at - WINDOW)
                   : NULL;
    return at < RAM_SIZE && size <= RAM_SIZE - at ? g->mem + at : NULL;
}

uint8_t *guest_pointer(Guest *g, const Regs *r, uint16_t segment, uint32_t offset, uint32_t size)
{
    return guest_at(g, r->real ? segment * 16 + (offset & 0xffff) : dpmi_base(g, segment) + offset,
                    size);
}

void guest_key(Guest *g, unsigned scan, bool down)
{
    SDL_LockMutex(g->lock);
    if (g->key_write - g->key_read + 2 <= sizeof g->keys) {
        if (scan > 255)
            g->keys[g->key_write++ % sizeof g->keys] = 0xe0;
        g->keys[g->key_write++ % sizeof g->keys] = (scan & 127) | (down ? 0 : 128);
    }
    SDL_UnlockMutex(g->lock);
}

void guest_quit(Guest *g)
{
    SDL_SetAtomicInt(&g->quit, 1);
}

void guest_stop(Guest *g, int result)
{
    g->done = true;
    g->result = result;
    if (g->cpu)
        uc_emu_stop(g->cpu);
}

static void schedule(Guest *g)
{
    g->clock.due = SDL_min(g->next_frame, g->pit.due);
    if (g->sound.playing)
        g->clock.due = SDL_min(g->clock.due, g->sound.due);
}

static bool bios_int(Guest *g, unsigned num, Regs *r)
{
    unsigned ah = r->eax >> 8 & 255;
    switch (num) {
    case 0x11:
        set_low(&r->eax, 0x0021);
        return true;
    case 0x12:
        set_low(&r->eax, 640);
        return true;
    case 0x15: // No joystick, APM or extended memory services
        set_low(&r->eax, 0x8600 | (r->eax & 255));
        set_carry(r, true);
        return true;
    case 0x16:
        if (ah & 1)
            r->flags |= ZERO;
        set_low(&r->eax, 0);
        return true;
    case 0x1a:
        if (ah == 0) {
            set_low(&r->ecx, get16(g->mem + 0x46e));
            set_low(&r->edx, get16(g->mem + 0x46c));
            r->eax &= ~255u;
        }
        return true;
    default:
        return false;
    }
}

static bool multiplex_int(Guest *g, Regs *r)
{
    uint8_t *p;
    switch (r->eax & 0xffff) {
    case 0x1500:
        set_low(&r->ebx, 1);
        set_low(&r->ecx, 3);
        return true;
    case 0x150b:
        set_low(&r->ebx, 0xadad);
        set_low(&r->eax, (r->ecx & 0xffff) == 3);
        return true;
    case 0x150c:
        set_low(&r->ebx, 0x0217);
        return true;
    case 0x150d:
        if ((p = guest_pointer(g, r, r->es, r->ebx, 1)))
            *p = 3;
        return p != NULL;
    default: // Not installed
        if (g->trace)
            fprintf(stderr, "int 2f AX=%04x\n", r->eax & 0xffff);
        r->eax &= ~255u;
        return true;
    }
}

bool guest_interrupt(Guest *g, unsigned num, Regs *r)
{
    switch (num) {
    case 0x10:
        return video_int(g, r);
    case 0x21:
        return dos_int(g, r);
    case 0x2f:
        return multiplex_int(g, r);
    case 0x31:
        return !r->real && dpmi_int(g, r);
    case 0x33:
        return mouse_int(g, r);
    case 0x66:
        return r->real && sound_int(g, r);
    default:
        return bios_int(g, num, r);
    }
}

static void interrupt(uc_engine *cpu, uint32_t num, void *user)
{
    Guest *g = user;
    Regs r = {0};
    uint32_t eip;
    uint16_t es, ds;
    int ids[] = {UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX,    UC_X86_REG_EDX, UC_X86_REG_ESI,
                 UC_X86_REG_EDI, UC_X86_REG_ES,  UC_X86_REG_EFLAGS, UC_X86_REG_DS,  UC_X86_REG_EIP};
    void *values[] = {&r.eax, &r.ebx, &r.ecx, &r.edx, &r.esi, &r.edi, &r.es, &r.flags, &r.ds, &eip};
    uc_reg_read_batch(cpu, ids, values, 10);
    es = r.es;
    ds = r.ds;
    // Loops around calls measure the speed of the machine.
    g->clock.now += CALL_NS;
    bool leave = num == 0xff && eip - EXCEPTION_RETURN <= 2;
    if (leave || (num < 32 && g->exceptions[num].offset)) {
        if (g->trace && !leave && num) // The game counts on failing divisions.
            fprintf(stderr, "Exception %02x at %08x\n", num, eip - IMAGE_DELTA);
        g->resume = eip;
        g->vector = leave ? LEAVE_EXCEPTION : EXCEPTION + (int)num;
        uc_emu_stop(cpu);
        return;
    }
    // The game may have a handler of its own.
    if (g->vectors[num].offset < STUBS || g->vectors[num].offset >= STUBS + 256) {
        g->resume = eip;
        g->vector = num;
        uc_emu_stop(cpu);
        return;
    }
    if (guest_interrupt(g, num, &r)) {
        uc_reg_write_batch(cpu, ids, values, 6);
        uc_reg_write(cpu, UC_X86_REG_EFLAGS, &r.flags);
        if (r.es != es)
            uc_reg_write(cpu, UC_X86_REG_ES, &r.es);
        if (r.ds != ds)
            uc_reg_write(cpu, UC_X86_REG_DS, &r.ds);
        return;
    }
    fprintf(stderr, "Unhandled interrupt %02x at %08x EAX=%08x EBX=%08x ECX=%08x EDX=%08x\n", num,
            eip - IMAGE_DELTA, r.eax, r.ebx, r.ecx, r.edx);
    g->failed = true;
    guest_stop(g, 1);
}

static uint8_t pit_read(Guest *g, Pit *p)
{
    if (!p->high_read && !p->latched) {
        uint64_t ticks = (g->clock.now - p->start) * pit_hz / SDL_NS_PER_SECOND;
        p->latch = p->count - ticks % p->count;
    }
    p->high_read = !p->high_read;
    if (p->high_read)
        return p->latch;
    p->latched = false;
    return p->latch >> 8;
}

static void pit_write(Guest *g, Pit *p, uint8_t v)
{
    p->high_write = !p->high_write;
    if (p->high_write) {
        p->low = v;
        return;
    }
    p->count = p->low | v << 8;
    p->count = p->count ? p->count : 65536;
    p->start = g->clock.now;
    if (p != &g->pit)
        return;
    p->due = g->clock.now + pit_ns(p->count);
    schedule(g);
}

static void pit_control(Guest *g, uint8_t v)
{
    Pit *p = v >> 6 == 0 ? &g->pit : v >> 6 == 2 ? &g->timer : NULL;
    if (!p)
        return;
    p->high_read = false;
    p->latched = false;
    if (v & 0x30)
        p->high_write = false;
    else if (p->count) {
        pit_read(g, p);
        p->high_read = false;
        p->latched = true;
    }
}

/* A write starts a pulse for each axis. Its length tells the position. */
static uint8_t gameport_read(Guest *g)
{
    enum { ACCESS_NS = 1000, SHORTEST_NS = 24200, RANGE_NS = 1100000 };
    Gameport *p = &g->gameport;
    uint8_t value = 0xf0; // No buttons
    g->clock.now += ACCESS_NS;
    SDL_LockMutex(g->lock);
    for (int i = 0; i < 4; i++)
        if (g->clock.now - p->start < SHORTEST_NS + (uint64_t)((p->axes[i] + 1) / 2 * RANGE_NS))
            value |= 1 << i;
    SDL_UnlockMutex(g->lock);
    return value;
}

void guest_joystick(Guest *g, float x, float y)
{
    SDL_LockMutex(g->lock);
    g->gameport.axes[0] = SDL_clamp(x, -1.f, 1.f);
    g->gameport.axes[1] = SDL_clamp(y, -1.f, 1.f);
    SDL_UnlockMutex(g->lock);
}

/* A program that polls this port waits for an edge. */
static uint8_t video_status(Guest *g)
{
    uint64_t phase = (g->clock.now + frame_ns - g->next_frame) % frame_ns;
    bool retrace = phase < retrace_ns;
    if (++g->status_reads > 8) {
        uint64_t edge = g->clock.now + (retrace ? retrace_ns : frame_ns) - phase;
        g->clock.now = g->clock.due > g->clock.now ? SDL_min(edge, g->clock.due) : edge;
        g->status_reads = 0;
    }
    return retrace ? 9 : 0;
}

static uint8_t in_byte(Guest *g, uint32_t port)
{
    switch (port) {
    case 0x20:
        return 0;
    case 0x21:
        return g->masks[0];
    case 0xa1:
        return g->masks[1];
    case 0x40:
        return pit_read(g, &g->pit);
    case 0x42:
        return g->timer.count ? pit_read(g, &g->timer) : 0;
    case 0x60:
        return g->scan;
    case 0x61:
        return 0;
    case 0x64: // Nothing waits, and the controller takes commands.
        return 0;
    case 0x201:
        return gameport_read(g);
    case 0x3da:
        return video_status(g);
    default:
        return port >= 0x3c0 && port < 0x3e0 ? video_in(&g->video, port) : 0xff;
    }
}

static uint32_t in_port(uc_engine *cpu, uint32_t port, int size, void *user)
{
    uint32_t value = 0;
    (void)cpu;
    for (int i = 0; i < size; i++)
        value |= (uint32_t)in_byte(user, port + i) << 8 * i;
    return value;
}

static void out_byte(Guest *g, uint32_t port, uint8_t v)
{
    switch (port) {
    case 0x21:
        g->masks[0] = v;
        break;
    case 0xa1:
        g->masks[1] = v;
        break;
    case 0x40:
        pit_write(g, &g->pit, v);
        break;
    case 0x42:
        pit_write(g, &g->timer, v);
        break;
    case 0x43:
        pit_control(g, v);
        break;
    case 0x201:
        g->gameport.start = g->clock.now;
        break;
    default:
        if (port >= 0x3c0 && port < 0x3e0)
            video_out(&g->video, port, v);
    }
}

static void out_port(uc_engine *cpu, uint32_t port, int size, uint32_t value, void *user)
{
    (void)cpu;
    for (int i = 0; i < size; i++)
        out_byte(user, port + i, value >> 8 * i);
}

/* Wait for the wall clock once per frame. A few slow frames are caught up
   with. A host that stays behind makes the guest slower too, up to a point
   where time itself falls behind. */
static void pace(Guest *g)
{
    if (g->virtual_clock)
        return;
    uint64_t wall = SDL_GetTicksNS(), due = g->wall_start + (g->clock.now - g->guest_start);
    if (wall > due + 2 * frame_ns)
        g->clock.scale = SDL_min(g->clock.scale + g->clock.scale / 4, SLOWEST);
    else
        g->clock.scale = SDL_max(g->clock.scale - g->clock.scale / 8, SPEED);
    if (due > wall)
        SDL_DelayPrecise(due - wall);
    else if (wall - due > 50 * SDL_NS_PER_MS) {
        g->wall_start = wall;
        g->guest_start = g->clock.now;
    }
}

static void frame(Guest *g)
{
    g->next_frame += frame_ns;
    if (SDL_GetAtomicInt(&g->quit)) {
        guest_stop(g, 0);
        return;
    }
    capture_retrace(g);
    if (g->frame)
        g->frame(g, g->frame_user);
    pace(g);
}

/* Update the timers before a retrace, then choose an interrupt after
   any input or state changes made during the retrace. */
static void timers(Guest *g)
{
    if (g->clock.now >= g->pit.due) {
        g->irqs |= 1;
        g->pit.due += pit_ns(g->pit.count);
        if (g->pit.due < g->clock.now)
            g->pit.due = g->clock.now + pit_ns(g->pit.count);
    }
    sound_tick(g);
}

static void deliver(Guest *g)
{
    if (g->key_read != g->key_write)
        g->irqs |= 2;
    if (!(g->irqs & 1u << 12) && mouse_report(g))
        g->irqs |= 1u << 12;
    schedule(g);
    unsigned ready = g->irqs & ~(g->masks[0] | g->masks[1] << 8);
    if (g->done || !ready)
        return;
    uint32_t flags;
    uc_reg_read(g->cpu, UC_X86_REG_EFLAGS, &flags);
    if (!(flags & INTERRUPTS)) {
        g->clock.due = SDL_min(g->clock.due, g->clock.now + 1000);
        return;
    }
    unsigned irq = 0;
    while (!(ready >> irq & 1))
        irq++;
    g->irqs &= ~(1u << irq);
    if (irq == 1) {
        SDL_LockMutex(g->lock);
        if (g->key_read != g->key_write)
            g->scan = g->keys[g->key_read++ % sizeof g->keys];
        SDL_UnlockMutex(g->lock);
    }
    g->vector = irq < 8 ? irq + 8 : irq - 8 + 0x70;
}

/* The menus have 640 pixels per line and draw some views too. */
bool guest_in_mission(const Guest *g)
{
    return g->video.width == 320 && g->drawn && g->clock.now - g->drawn < 400 * SDL_NS_PER_MS;
}

bool guest_paused(const Guest *g)
{
    return g->video.width == 320 && g->drawn && !guest_in_mission(g);
}

static void block(uc_engine *cpu, uint64_t pc, uint32_t size, void *user)
{
    Guest *g = user;
    (void)size;
    timers(g);
    if (g->clock.now >= g->next_frame)
        g->vector = RETRACE;
    else
        deliver(g);
    if (g->vector >= 0) {
        g->resume = pc; // The guest has yet to run this block.
        uc_emu_stop(cpu);
    }
}

/* Called for addresses outside of the memory only. */
static bool open_bus(uc_engine *cpu, uc_mem_type type, uint64_t at, int size, int64_t value,
                     void *user)
{
    uint32_t eip;
    (void)size;
    (void)value;
    (void)user;
    uc_reg_read(cpu, UC_X86_REG_EIP, &eip);
    fprintf(stderr, "No memory at %08x for %s, code at %08x\n", (unsigned)at,
            type == UC_MEM_READ_UNMAPPED    ? "reading"
            : type == UC_MEM_WRITE_UNMAPPED ? "writing"
                                            : "running",
            eip - IMAGE_DELTA);
    return false;
}

static void enter_interrupt(Guest *g)
{
    uint32_t flags, esp;
    uint16_t cs, ss;
    int ids[] = {UC_X86_REG_EFLAGS, UC_X86_REG_ESP, UC_X86_REG_CS, UC_X86_REG_SS};
    void *values[] = {&flags, &esp, &cs, &ss};
    uc_reg_read_batch(g->cpu, ids, values, 4);
    unsigned vector = g->vector;
    g->vector = -1;
    esp -= 12;
    uint8_t *stack = guest_at(g, dpmi_base(g, ss) + esp, 12);
    if (!stack) {
        g->failed = g->done = true;
        return;
    }
    put32(stack, g->resume);
    put32(stack + 4, cs);
    put32(stack + 8, flags);
    g->resume = g->vectors[vector].offset;
    flags &= ~INTERRUPTS;
    uc_reg_write_batch(g->cpu, ids, values, 2);
}

/* Call the function that the game has set through DPMI. It gets a frame that it
   may change: the way back, an error code, and EIP, CS, EFLAGS, ESP and SS. */
static void enter_exception(Guest *g)
{
    uint32_t flags, esp;
    uint16_t cs, ss, data = DATA_SELECTOR;
    int ids[] = {UC_X86_REG_EFLAGS, UC_X86_REG_ESP, UC_X86_REG_SS, UC_X86_REG_CS};
    void *values[] = {&flags, &esp, &ss, &cs};
    uc_reg_read_batch(g->cpu, ids, values, 4);
    unsigned number = g->vector - EXCEPTION;
    g->vector = NO_VECTOR;
    uint32_t at = EXCEPTION_STACK + EXCEPTION_STACK_SIZE;
    if (esp > EXCEPTION_STACK && esp < at) // An exception in the handler
        at = esp;
    at -= 32;
    if (at < EXCEPTION_STACK + 512) {
        fputs("Too many nested exceptions\n", stderr);
        g->failed = g->done = true;
        return;
    }
    const uint32_t frame[] = {EXCEPTION_RETURN, CODE_SELECTOR, 0, g->resume, cs, flags, esp, ss};
    for (unsigned i = 0; i < SDL_arraysize(frame); i++)
        put32(g->mem + at + 4 * i, frame[i]);
    flags &= ~INTERRUPTS;
    esp = at;
    ss = data;
    g->resume = g->exceptions[number].offset;
    uc_reg_write_batch(g->cpu, ids, values, 3);
}

static void leave_exception(Guest *g)
{
    uint32_t at, flags, esp;
    uint16_t cs, ss;
    g->vector = NO_VECTOR;
    uc_reg_read(g->cpu, UC_X86_REG_ESP, &at); // Behind the way back
    const uint8_t *frame = guest_at(g, at, 24);
    if (!frame) {
        g->failed = g->done = true;
        return;
    }
    g->resume = get32(frame + 4);
    cs = get16(frame + 8);
    flags = get32(frame + 12);
    esp = get32(frame + 16);
    ss = get16(frame + 20);
    int ids[] = {UC_X86_REG_EFLAGS, UC_X86_REG_ESP, UC_X86_REG_SS, UC_X86_REG_CS};
    void *values[] = {&flags, &esp, &ss, &cs};
    uc_reg_write_batch(g->cpu, ids, values, 4);
}

/* The drawing routines patch operands in their own code. In the file, most of
   them have a placeholder. */
static void find_operands(Guest *g)
{
    static const uint32_t marks[] = {0xdeadbeef, 0xbabebeac};
    for (uint32_t i = 0; i + 4 <= IMAGE_SIZE; i++) {
        uint32_t value = get32(g->mem + IMAGE_DELTA + i);
        g->operands[i] = value == marks[0] || value == marks[1] ? 4 : 0;
    }
    // The visibility test switches JG between the first hit and later hits.
    g->operands[0xe3f9f] = 1;
    // The polygon rasterizer patches a near JNE and two edge increments.
    g->operands[0xfa9b2] = 4;
    g->operands[0xfb804] = 4;
    g->operands[0xfb80d] = 2;
}

/* Build a replacement CPU against private memory. Hooks and the clock
   must still point at the permanent host when it starts running. */
uc_err guest_cpu(Guest *g, Guest *host)
{
    uc_hook hook;
    uc_err e = uc_open(UC_ARCH_X86, UC_MODE_32, &g->cpu);
    if (e)
        return e;
    const uint32_t behind = WINDOW + WINDOW_SIZE;
    if ((e = uc_mem_map_ptr(g->cpu, 0, WINDOW, UC_PROT_ALL, g->mem)) ||
        (e = uc_mem_map_ptr(g->cpu, WINDOW, WINDOW_SIZE, UC_PROT_ALL,
                            g->video.memory + g->video.bank * WINDOW_SIZE)) ||
        (e = uc_mem_map_ptr(g->cpu, behind, RAM_SIZE - behind, UC_PROT_ALL, g->mem + behind)) ||
        (e = uc_mem_map_ptr(g->cpu, FRAMEBUFFER, VIDEO_MEMORY, UC_PROT_ALL, g->video.memory)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INTR, interrupt, host, 1, 0)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INSN, in_port, host, 1, 0, UC_X86_INS_IN)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_INSN, out_port, host, 1, 0, UC_X86_INS_OUT)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_MEM_UNMAPPED, open_bus, host, RAM_SIZE,
                         UINT32_MAX)) ||
        (e = uc_hook_add(g->cpu, &hook, UC_HOOK_BLOCK, block, host, 1, 0)) ||
        (e = capture_hook(g->cpu, host)))
        return e;
    uc_x86_block_clock(g->cpu, &host->clock);
    uc_x86_patched_operands(g->cpu, host->operands, IMAGE_DELTA, IMAGE_SIZE);
    const uc_x86_mmr gdt = {.base = GDT, .limit = SELECTORS * 8 - 1};
    if ((e = uc_reg_write(g->cpu, UC_X86_REG_GDTR, &gdt)))
        return e;
    return UC_ERR_OK;
}

static uc_err open_cpu(Guest *g, const Program *p, uint16_t psp)
{
    find_operands(g);
    uc_err e = guest_cpu(g, g);
    if (e)
        return e;
    uint32_t flags = 0x202, esp = p->esp;
    uint16_t cs = CODE_SELECTOR, data = DATA_SELECTOR;
    int ids[] = {UC_X86_REG_CS, UC_X86_REG_SS, UC_X86_REG_DS,  UC_X86_REG_ES,
                 UC_X86_REG_FS, UC_X86_REG_GS, UC_X86_REG_ESP, UC_X86_REG_EFLAGS};
    void *values[] = {&cs, &data, &data, &psp, &data, &data, &esp, &flags};
    return uc_reg_write_batch(g->cpu, ids, values, SDL_arraysize(ids));
}

/* Build the PSP and the environment, and return the selector of the PSP. */
static uint16_t make_psp(Guest *g, const char *path, const char *arguments)
{
    enum { PSP = DOS_START * 16, ENVIRONMENT = PSP + 0x100, ENVIRONMENT_SIZE = 0x200 };
    uint8_t *psp = g->mem + PSP, *e = g->mem + ENVIRONMENT;
    g->blocks[0] = (DosBlock){DOS_START, (0x100 + ENVIRONMENT_SIZE) / 16, 0};
    put16(psp, 0x20cd);
    put16(psp + 2, DOS_END);
    put16(psp + 0x2c, dpmi_selector(g, ENVIRONMENT, ENVIRONMENT_SIZE - 1));
    int n = *arguments ? snprintf((char *)psp + 0x81, 126, " %s", arguments) : 0;
    n = SDL_min(n, 125);
    psp[0x80] = n;
    psp[0x81 + n] = '\r';
    static const char variables[] = "PATH=C:\\\0COMSPEC=C:\\COMMAND.COM\0\0\1";
    memcpy(e, variables, sizeof variables);
    snprintf((char *)e + sizeof variables, 128, "%s", path);
    return dpmi_selector(g, PSP, 0xff);
}

/* Vectors without a handler of the game: the timer counts, and hardware
   interrupts are acknowledged. */
static void make_stubs(Guest *g)
{
    static const uint8_t timer[] = {0x1e, 0x50, 0x66, 0xb8, DATA_SELECTOR, 0, // push, mov ax
                                    0x8e, 0xd8, 0xff, 0x05, 0x6c, 4, 0, 0,    // inc [46ch]
                                    0xb0, 0x20, 0xe6, 0x20, 0x58, 0x1f, 0xcf};
    static const uint8_t other[] = {0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf};
    memcpy(g->mem + STUBS, other, sizeof other);
    memcpy(g->mem + STUBS + 16, timer, sizeof timer);
    put16(g->mem + EXCEPTION_RETURN, 0xffcd); // int FFh, for leave_exception()
    /* pusha, push ds, push es, ds = es = data, load the registers from
       MOUSE_CALL, call far, and back again */
    uint8_t *p = g->mem + MOUSE_STUB;
    static const uint8_t enter[] = {0x60, 0x1e, 0x06, 0x66, 0xb8, DATA_SELECTOR, 0,
                                    0x8e, 0xd8, 0x8e, 0xc0};
    static const uint8_t load[] = {0x05, 0x1d, 0x0d, 0x15, 0x35, 0x3d}; // eax, ebx, ecx, edx, esi, edi
    memcpy(p, enter, sizeof enter);
    p += sizeof enter;
    for (unsigned i = 0; i < sizeof load; i++, p += 6) {
        p[0] = 0x8b;
        p[1] = load[i];
        put32(p + 2, MOUSE_CALL + 4 * i);
    }
    p[0] = 0xff;
    p[1] = 0x1d;
    put32(p + 2, MOUSE_CALL + 24);
    static const uint8_t leave[] = {0x07, 0x1f, 0x61, 0xcf};
    memcpy(p + 6, leave, sizeof leave);
    for (unsigned i = 0; i < 256; i++) {
        g->vectors[i].selector = CODE_SELECTOR;
        g->vectors[i].offset = i == 8 ? STUBS + 16 : i == 0x74 ? MOUSE_STUB : STUBS;
        put16(g->mem + i * 4, i);
        put16(g->mem + i * 4 + 2, STUBS / 16);
    }
}

int guest_run(Guest *g, const char *path, const char *arguments)
{
    size_t size;
    uint8_t *file = dos_load(&g->dos, path, &size);
    Program p = {0};
    const char *error = "Not found";
    if (file)
        error = exe_load(file, size, g->mem, RAM_SIZE, IMAGE_DELTA, 0x2000, &p);
    if (!error)
        g->program_crc = crc32_z(0, file, size);
    free(file);
    if (!error && !p.flat)
        error = "Not a DOS/4GW program";
    if (error) {
        fprintf(stderr, "%s: %s\n", path, error);
        return -1;
    }
    dpmi_init(g);
    g->mem[0x449] = 3;
    put16(g->mem + 0x44a, 80);
    put16(g->mem + 0x463, 0x3d4);
    make_stubs(g);
    uint16_t psp = make_psp(g, path, arguments);
    g->dos.dta = DOS_START * 16 + 0x80;
    g->pit = (Pit){.count = 65536, .start = g->clock.now, .due = g->clock.now + pit_ns(65536)};
    schedule(g);
    uc_err e = open_cpu(g, &p, psp);
    g->resume = p.eip;
    while (!e && !g->done) {
        e = uc_emu_start(g->cpu, g->resume, 0xffffffff, 0, 0);
        if (g->done || e)
            break;
        /* Stop before the first instruction of a frame. A state may
           replace the whole engine here, outside of a Unicorn hook. */
        if (g->vector == RETRACE) {
            g->vector = NO_VECTOR;
            frame(g);
            if (g->done)
                break;
            deliver(g);
            if (g->vector == NO_VECTOR)
                continue;
        }
        if (g->vector < 0) {
            e = UC_ERR_EXCEPTION;
            break;
        }
        if (g->vector == JUMP)
            g->vector = NO_VECTOR;
        else if (g->vector == LEAVE_EXCEPTION)
            leave_exception(g);
        else if (g->vector >= EXCEPTION)
            enter_exception(g);
        else
            enter_interrupt(g);
    }
    if (e) {
        int ids[] = {UC_X86_REG_EIP, UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX,
                     UC_X86_REG_ESI, UC_X86_REG_EDI, UC_X86_REG_EBP, UC_X86_REG_ESP};
        uint32_t v[9];
        void *values[9];
        for (int i = 0; i < 9; i++)
            values[i] = &v[i];
        uc_reg_read_batch(g->cpu, ids, values, 9);
        fprintf(stderr,
                "Stopped at %08x: %s\nEAX=%08x EBX=%08x ECX=%08x EDX=%08x ESI=%08x EDI=%08x "
                "EBP=%08x ESP=%08x\n",
                v[0] - IMAGE_DELTA, uc_strerror(e), v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
        const uint8_t *stack = guest_at(g, v[8], 64);
        for (int i = 0; stack && i < 16; i++)
            fprintf(stderr, "%08x%c", get32(stack + 4 * i), i % 8 == 7 ? '\n' : ' ');
        g->failed = true;
    }
    uc_close(g->cpu);
    g->cpu = NULL;
    dos_close_all(&g->dos);
    return g->failed ? -1 : g->result;
}

bool guest_init(Guest *g)
{
    g->mem = SDL_aligned_alloc(PAGE, RAM_SIZE + VIDEO_MEMORY);
    g->lock = SDL_CreateMutex();
    g->operands = SDL_calloc(IMAGE_SIZE, 1);
    if (!g->mem || !g->operands || !g->lock || !capture_init(&g->capture))
        return false;
    memset(g->mem, 0, RAM_SIZE + VIDEO_MEMORY);
    g->video.memory = g->mem + RAM_SIZE;
    g->video.mode = 3;
    g->dos.cd = &g->cd;
    g->dos.drive = 2;
    strcpy(g->dos.cwd[0], "TNOVA");
    g->clock.scale = SPEED;
    g->vector = -1;
    g->next_frame = frame_ns;
    g->wall_start = SDL_GetTicksNS();
    return true;
}

void guest_destroy(Guest *g)
{
    sound_destroy(&g->sound);
    capture_destroy(&g->capture);
    dos_close_all(&g->dos);
    SDL_DestroyMutex(g->lock);
    SDL_free(g->operands);
    SDL_aligned_free(g->mem);
}

bool guest_state(State *s, Guest *g)
{
    FIELD(s, g->clock.now);
    FIELD(s, g->clock.scale);
    FIELD(s, g->next_frame);
    FIELD(s, g->resume);
    FIELD(s, g->status_reads);
    FIELD(s, g->scan);
    FIELD(s, g->masks);
    FIELD(s, g->pit);
    FIELD(s, g->timer);
    FIELD(s, g->gameport);
    FIELD(s, g->drawn);
    FIELD(s, g->irqs);
    FIELD(s, g->vectors);
    FIELD(s, g->exceptions);
    FIELD(s, g->selectors);
    FIELD(s, g->blocks);
    FIELD(s, g->heap);
    FIELD(s, g->heap_count);
    FIELD(s, g->keys);
    FIELD(s, g->key_read);
    FIELD(s, g->key_write);
    FIELD(s, g->mouse);
    return !s->failed && g->clock.scale >= SPEED && g->clock.scale <= SLOWEST &&
           g->resume < RAM_SIZE && g->pit.count && g->pit.count <= 65536 &&
           g->timer.count <= 65536 && !(g->irqs & ~0x1003u) &&
           g->heap_count <= SDL_arraysize(g->heap) && g->key_write - g->key_read <= sizeof g->keys;
}
