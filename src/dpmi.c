/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bytes.h"
#include "exe.h"
#include "guest.h"

enum { BIOS_DATA = 0x40 };

/* Descriptors follow the three fixed ones: null, code and data. */
static void write_descriptor(Guest *g, unsigned index)
{
    const Selector *s = &g->selectors[index];
    uint32_t limit = s->limit;
    bool pages = limit > 0xfffff;
    if (pages)
        limit >>= 12;
    uint8_t *d = g->mem + GDT + index * 8;
    put16(d, limit);
    put16(d + 2, s->base);
    d[4] = s->base >> 16;
    d[5] = s->used ? s->rights : 0;
    d[6] = (limit >> 16 & 15) | (s->rights >> 8 & 0x70) | pages << 7;
    d[7] = s->base >> 24;
}

uint16_t dpmi_selector(Guest *g, uint32_t base, uint32_t limit)
{
    for (unsigned i = 3; i < SELECTORS; i++) {
        if (!g->selectors[i].used) {
            g->selectors[i] = (Selector){base, limit, 0x4093, true};
            write_descriptor(g, i);
            return i * 8;
        }
    }
    return 0;
}

static Selector *find(Guest *g, uint16_t selector)
{
    unsigned i = selector / 8;
    return i && i < SELECTORS && g->selectors[i].used ? &g->selectors[i] : NULL;
}

uint32_t dpmi_base(const Guest *g, uint16_t selector)
{
    unsigned i = selector / 8;
    return i < SELECTORS && g->selectors[i].used ? g->selectors[i].base : 0;
}

void dpmi_init(Guest *g)
{
    SDL_zeroa(g->selectors);
    SDL_zeroa(g->blocks);
    g->selectors[1] = (Selector){0, UINT32_MAX, 0x409b, true};
    g->selectors[2] = (Selector){0, UINT32_MAX, 0x4093, true};
    // DOS/4GW has the data of the BIOS at its segment in real mode.
    g->selectors[BIOS_DATA / 8] = (Selector){0x400, 0xffff, 0x4093, true};
    for (unsigned i = 0; i < SELECTORS; i++)
        write_descriptor(g, i);
    g->heap_count = 0;
}

uint16_t dos_allocate(Guest *g, uint16_t paragraphs, uint16_t *largest)
{
    uint32_t at = DOS_START, best = 0;
    for (unsigned i = 0; i <= SDL_arraysize(g->blocks); i++) {
        // The blocks are sorted by address, unused ones have no size.
        DosBlock *b = i < SDL_arraysize(g->blocks) && g->blocks[i].size ? &g->blocks[i] : NULL;
        uint32_t end = b ? b->start : DOS_END;
        if (end - at >= paragraphs && paragraphs &&
            !g->blocks[SDL_arraysize(g->blocks) - 1].size) {
            memmove(&g->blocks[i + 1], &g->blocks[i],
                    (SDL_arraysize(g->blocks) - i - 1) * sizeof *b);
            g->blocks[i] = (DosBlock){at, paragraphs, 0};
            return at;
        }
        best = SDL_max(best, end - at);
        if (!b)
            break;
        at = b->start + b->size;
    }
    *largest = best;
    return 0;
}

bool dos_release(Guest *g, uint16_t segment)
{
    for (unsigned i = 0; i < SDL_arraysize(g->blocks); i++) {
        if (g->blocks[i].size && g->blocks[i].start == segment) {
            memmove(&g->blocks[i], &g->blocks[i + 1],
                    (SDL_arraysize(g->blocks) - i - 1) * sizeof *g->blocks);
            SDL_zero(g->blocks[SDL_arraysize(g->blocks) - 1]);
            return true;
        }
    }
    return false;
}

uint16_t dos_resize(Guest *g, uint16_t segment, uint16_t paragraphs)
{
    for (unsigned i = 0; i < SDL_arraysize(g->blocks); i++) {
        DosBlock *b = &g->blocks[i];
        if (!b->size || b->start != segment)
            continue;
        bool last = i + 1 == SDL_arraysize(g->blocks) || !b[1].size;
        uint16_t largest = (last ? DOS_END : b[1].start) - segment;
        if (paragraphs && paragraphs <= largest)
            b->size = paragraphs;
        return largest;
    }
    return 0;
}

static void free_selector(Guest *g, uint16_t selector)
{
    SDL_zero(g->selectors[selector / 8]);
    write_descriptor(g, selector / 8);
}

/* The blocks are sorted by address. */
static uint32_t heap_largest(const Guest *g)
{
    uint32_t at = HEAP, best = 0;
    for (unsigned i = 0; i < g->heap_count; i++) {
        best = SDL_max(best, g->heap[i].start - at);
        at = g->heap[i].start + g->heap[i].size;
    }
    return SDL_max(best, HEAP + HEAP_SIZE - at);
}

static uint32_t heap_allocate(Guest *g, uint32_t size)
{
    uint32_t at = HEAP;
    if (!size || size > HEAP_SIZE || g->heap_count == SDL_arraysize(g->heap))
        return 0;
    size = (size + PAGE - 1) & ~(PAGE - 1u);
    for (unsigned i = 0; i <= g->heap_count; i++) {
        uint32_t end = i < g->heap_count ? g->heap[i].start : HEAP + HEAP_SIZE;
        if (end - at >= size) {
            memmove(&g->heap[i + 1], &g->heap[i], (g->heap_count - i) * sizeof *g->heap);
            g->heap[i] = (HeapBlock){at, size};
            g->heap_count++;
            return at;
        }
        at = g->heap[i].start + g->heap[i].size;
    }
    return 0;
}

static bool heap_release(Guest *g, uint32_t start)
{
    for (unsigned i = 0; i < g->heap_count; i++)
        if (g->heap[i].start == start) {
            g->heap_count--;
            memmove(&g->heap[i], &g->heap[i + 1], (g->heap_count - i) * sizeof *g->heap);
            return true;
        }
    return false;
}

/* Function 0300h. The structure has the layout of the DPMI specification. */
static bool real_interrupt(Guest *g, Regs *r)
{
    uint8_t *s = guest_pointer(g, r, r->es, r->edi, 0x32);
    if (!s)
        return false;
    Regs real = {.edi = get32(s),
                 .esi = get32(s + 4),
                 .ebx = get32(s + 16),
                 .edx = get32(s + 20),
                 .ecx = get32(s + 24),
                 .eax = get32(s + 28),
                 .flags = get16(s + 32),
                 .es = get16(s + 34),
                 .ds = get16(s + 36),
                 .sp = get16(s + 46),
                 .ss = get16(s + 48),
                 .real = true};
    if (!guest_interrupt(g, r->ebx & 255, &real))
        return false;
    put32(s, real.edi);
    put32(s + 4, real.esi);
    put32(s + 16, real.ebx);
    put32(s + 20, real.edx);
    put32(s + 24, real.ecx);
    put32(s + 28, real.eax);
    put16(s + 32, real.flags);
    put16(s + 34, real.es);
    put16(s + 36, real.ds);
    return true;
}

bool dpmi_int(Guest *g, Regs *r)
{
    bool ok = true;
    uint16_t bx = r->ebx;
    uint8_t bl = r->ebx;
    Selector *s;
    uint8_t *p;
    switch (r->eax & 0xffff) {
    case 0x0000: {
        uint16_t first = 0;
        for (unsigned i = 0; i < (r->ecx & 0xffff); i++) {
            uint16_t selector = dpmi_selector(g, 0, 0);
            first = first ? first : selector;
            ok &= selector != 0;
        }
        if (ok)
            set_low(&r->eax, first);
        break;
    }
    case 0x0001:
        if ((ok = find(g, bx) != NULL))
            free_selector(g, bx);
        break;
    case 0x0002: {
        uint16_t selector = 0;
        for (unsigned i = 3; i < SELECTORS && !selector; i++)
            if (g->selectors[i].used && g->selectors[i].base == bx * 16u &&
                g->selectors[i].limit == 0xffff)
                selector = i * 8;
        selector = selector ? selector : dpmi_selector(g, bx * 16, 0xffff);
        if ((ok = selector != 0))
            set_low(&r->eax, selector);
        break;
    }
    case 0x0003:
        set_low(&r->eax, 8);
        break;
    case 0x0006:
        if ((ok = (s = find(g, bx)) != NULL)) {
            set_low(&r->ecx, s->base >> 16);
            set_low(&r->edx, s->base);
        }
        break;
    case 0x0007:
    case 0x0008:
    case 0x0009:
        if ((ok = (s = find(g, bx)) != NULL)) {
            uint32_t value = (r->ecx & 0xffff) << 16 | (r->edx & 0xffff);
            if ((r->eax & 15) == 7)
                s->base = value;
            else if ((r->eax & 15) == 8)
                s->limit = value;
            else
                s->rights = r->ecx;
            write_descriptor(g, bx / 8);
        }
        break;
    case 0x0100: {
        uint16_t largest, segment = dos_allocate(g, bx, &largest);
        uint16_t selector = segment ? dpmi_selector(g, segment * 16, bx * 16 - 1) : 0;
        if ((ok = selector != 0)) {
            set_low(&r->eax, segment);
            set_low(&r->edx, selector);
            for (unsigned i = 0; i < SDL_arraysize(g->blocks); i++)
                if (g->blocks[i].start == segment)
                    g->blocks[i].selector = selector;
        } else
            set_low(&r->ebx, largest);
        break;
    }
    case 0x0101:
        ok = false;
        for (unsigned i = 0; i < SDL_arraysize(g->blocks) && !ok; i++) {
            const DosBlock b = g->blocks[i];
            if (b.size && b.selector == (r->edx & 0xffff)) {
                free_selector(g, b.selector);
                ok = dos_release(g, b.start);
            }
        }
        break;
    case 0x0200:
        set_low(&r->ecx, get16(g->mem + (bx & 255) * 4 + 2));
        set_low(&r->edx, get16(g->mem + (bx & 255) * 4));
        break;
    case 0x0201:
        put16(g->mem + (bx & 255) * 4 + 2, r->ecx);
        put16(g->mem + (bx & 255) * 4, r->edx);
        break;
    case 0x0202:
        if ((ok = bl < SDL_arraysize(g->exceptions))) {
            bool set = g->exceptions[bl].offset;
            set_low(&r->ecx, set ? g->exceptions[bl].selector : CODE_SELECTOR);
            r->edx = set ? g->exceptions[bl].offset : STUBS;
        }
        break;
    case 0x0203: // Setting the default again ends the program at an exception.
        if ((ok = bl < SDL_arraysize(g->exceptions))) {
            g->exceptions[bl].selector = r->ecx;
            g->exceptions[bl].offset = r->edx == STUBS ? 0 : r->edx;
        }
        break;
    case 0x0400: // Version 0.90, 32 bits, a Pentium, interrupts at 08h and 70h
        set_low(&r->eax, 0x005a);
        set_low(&r->ebx, 5);
        r->ecx = (r->ecx & ~255u) | 5;
        set_low(&r->edx, 0x0870);
        break;
    case 0x0204:
        set_low(&r->ecx, g->vectors[r->ebx & 255].selector);
        r->edx = g->vectors[r->ebx & 255].offset;
        break;
    case 0x0205:
        g->vectors[r->ebx & 255].selector = r->ecx;
        g->vectors[r->ebx & 255].offset = r->edx;
        break;
    case 0x0300:
        ok = real_interrupt(g, r);
        break;
    case 0x0500:
        if ((ok = (p = guest_pointer(g, r, r->es, r->edi, 0x30)) != NULL)) {
            uint32_t largest = heap_largest(g);
            memset(p, 0xff, 0x30);
            put32(p, largest);
            for (int i = 1; i < 9; i++)
                put32(p + 4 * i, largest / PAGE);
        }
        break;
    case 0x0501: {
        uint32_t at = heap_allocate(g, bx << 16 | (r->ecx & 0xffff));
        if ((ok = at != 0)) {
            set_low(&r->ebx, at >> 16);
            set_low(&r->ecx, at);
            set_low(&r->esi, at >> 16);
            set_low(&r->edi, at);
        }
        break;
    }
    case 0x0502:
        ok = heap_release(g, (r->esi & 0xffff) << 16 | (r->edi & 0xffff));
        break;
    case 0x0600: // Nothing is swapped.
    case 0x0601:
    case 0x0602:
    case 0x0603:
    case 0x0702:
    case 0x0703:
        break;
    case 0x0604:
        set_low(&r->ebx, 0);
        set_low(&r->ecx, PAGE);
        break;
    case 0x0800: // Physical addresses equal linear ones.
        set_low(&r->ebx, bx);
        break;
    case 0x0801:
        break;
    case 0x0900:
    case 0x0901:
    case 0x0902: {
        bool enabled = r->flags & INTERRUPTS;
        if ((r->eax & 255) == 0)
            r->flags &= ~INTERRUPTS;
        else if ((r->eax & 255) == 1)
            r->flags |= INTERRUPTS;
        r->eax = (r->eax & ~255u) | enabled;
        break;
    }
    default:
        return false;
    }
    set_carry(r, !ok);
    return true;
}
