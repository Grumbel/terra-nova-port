/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "bytes.h"
#include "guest.h"

typedef struct {
    uint16_t number, width, height;
} Mode;

static const Mode modes[] = {
    {0x100, 640, 400}, {0x101, 640, 480},  {0x103, 800, 600},
    {0x105, 1024, 768}, {0x150, 320, 200}, {0x151, 320, 240}, {0x152, 320, 400},
};

enum { BANK = 0x10000 };

static const Mode *find_mode(unsigned number)
{
    for (unsigned i = 0; i < SDL_arraysize(modes); i++)
        if (modes[i].number == number)
            return &modes[i];
    return NULL;
}

static void set_bank(Guest *g, uint32_t bank)
{
    Video *v = &g->video;
    if (bank == v->bank || bank * BANK >= VIDEO_MEMORY)
        return;
    v->bank = bank;
    uc_mem_unmap(g->cpu, WINDOW, WINDOW_SIZE);
    uc_mem_map_ptr(g->cpu, WINDOW, WINDOW_SIZE, UC_PROT_ALL, v->memory + bank * BANK);
}

static void set_mode(Guest *g, unsigned number, const Mode *m, bool clear)
{
    Video *v = &g->video;
    set_bank(g, 0);
    v->mode = number;
    v->start = 0;
    v->width = v->pitch = m ? m->width : 0;
    v->height = m ? m->height : 0;
    if (clear)
        memset(v->memory, 0, VIDEO_MEMORY);
    if (g->trace)
        fprintf(stderr, "video mode %x: %dx%d\n", number, v->width, v->height);
}

static bool vesa(Guest *g, Regs *r)
{
    Video *v = &g->video;
    unsigned bx = r->ebx & 0xffff, cx = r->ecx & 0xffff, dx = r->edx & 0xffff;
    uint8_t *p;
    const Mode *m;
    switch (r->eax & 255) {
    case 0x00: {
        static const char name[] = "Terra Nova host";
        if (!(p = guest_pointer(g, r, r->es, r->edi, 256)))
            return false;
        uint32_t far = (uint32_t)r->es << 16 | (r->edi & 0xffff);
        memset(p, 0, 256);
        memcpy(p, "VESA", 4);
        put16(p + 4, 0x200);
        put32(p + 6, far + 0xc0);
        put32(p + 14, far + 0x80);
        put16(p + 18, VIDEO_MEMORY >> 16);
        for (unsigned i = 0; i < SDL_arraysize(modes); i++)
            put16(p + 0x80 + 2 * i, modes[i].number);
        put16(p + 0x80 + 2 * SDL_arraysize(modes), 0xffff);
        memcpy(p + 0xc0, name, sizeof name);
        return true;
    }
    case 0x01:
        if (!(m = find_mode(cx & 0x1ff)) || !(p = guest_pointer(g, r, r->es, r->edi, 256)))
            return false;
        memset(p, 0, 256);
        put16(p, 0x9b); // Supported, color, graphics, linear framebuffer
        p[2] = 7;       // The first window is readable and writable
        put16(p + 4, BANK >> 10);
        put16(p + 6, BANK >> 10);
        put16(p + 8, WINDOW >> 4);
        put16(p + 16, m->width);
        put16(p + 18, m->width);
        put16(p + 20, m->height);
        p[22] = 8;
        p[23] = 16;
        p[24] = 1;
        p[25] = 8;
        p[26] = 1;
        p[27] = 4;
        p[29] = VIDEO_MEMORY / (m->width * m->height) - 1;
        p[30] = 1;
        put32(p + 40, FRAMEBUFFER);
        return true;
    case 0x02:
        if (!(m = find_mode(bx & 0x1ff))) {
            if ((bx & 0x1ff) != 0x13 && (bx & 0x1ff) != 3)
                return false;
            static const Mode standard = {0x13, 320, 200};
            set_mode(g, bx & 0x1ff, (bx & 0x1ff) == 0x13 ? &standard : NULL, !(bx & 0x8000));
            return true;
        }
        set_mode(g, m->number, m, !(bx & 0x8000));
        return true;
    case 0x03:
        set_low(&r->ebx, v->mode);
        return true;
    case 0x04:
        if (!(dx & 255))
            set_low(&r->ebx, 1);
        return true;
    case 0x05:
        if (bx >> 8 & 1)
            set_low(&r->edx, v->bank);
        else if (!(bx & 255))
            set_bank(g, dx);
        return !(bx & 255);
    case 0x06:
        if ((bx & 255) == 0)
            v->pitch = SDL_clamp((int)cx, v->width, 4096);
        set_low(&r->ebx, v->pitch);
        set_low(&r->ecx, v->pitch);
        set_low(&r->edx, v->pitch ? VIDEO_MEMORY / v->pitch : 0);
        return true;
    case 0x07:
        if ((bx & 0x7f) == 1) {
            set_low(&r->ebx, 0);
            set_low(&r->ecx, v->pitch ? v->start % v->pitch : 0);
            set_low(&r->edx, v->pitch ? v->start / v->pitch : 0);
        } else
            v->start = dx * v->pitch + cx;
        return true;
    case 0x08: // The DAC keeps 6 bits.
        set_low(&r->ebx, 0x600);
        return true;
    case 0x09: { // Palette entries with blue, green, red and a spare byte
        unsigned function = bx & 0x7f;
        if (function > 1 || dx + cx > 256 ||
            !(p = guest_pointer(g, r, r->es, r->edi, cx * 4)))
            return false;
        for (unsigned i = 0; i < cx; i++)
            for (unsigned c = 0; c < 3; c++) {
                uint8_t *entry = &v->dac[(dx + i) * 3 + c];
                if (function)
                    p[4 * i + 2 - c] = *entry;
                else
                    *entry = p[4 * i + 2 - c] & 63;
            }
        return true;
    }
    default:
        return false;
    }
}

bool video_int(Guest *g, Regs *r)
{
    Video *v = &g->video;
    unsigned ah = r->eax >> 8 & 255, al = r->eax & 255;
    static const Mode standard = {0x13, 320, 200};
    switch (ah) {
    case 0x00:
        set_mode(g, al & 127, (al & 127) == 0x13 ? &standard : NULL, !(al & 128));
        g->mem[0x449] = al & 127;
        return true;
    case 0x0f:
        set_low(&r->eax, (v->mode == 0x13 ? 0x2800 : 0x5000) | (v->mode & 255));
        r->ebx &= ~0xff00u;
        return true;
    case 0x10: {
        uint8_t *p;
        unsigned first = r->ebx & 255, count = r->ecx & 0xffff;
        if (al == 0x12 && first + count <= 256 &&
            (p = guest_pointer(g, r, r->es, r->edx, count * 3)))
            for (unsigned i = 0; i < count * 3; i++)
                v->dac[first * 3 + i] = p[i] & 63;
        else if (al == 0x17 && first + count <= 256 &&
                 (p = guest_pointer(g, r, r->es, r->edx, count * 3)))
            memcpy(p, v->dac + first * 3, count * 3);
        return true;
    }
    case 0x11: // Font information
        set_low(&r->ecx, 16);
        r->edx = (r->edx & ~255u) | 24;
        return true;
    case 0x12:
        if ((r->ebx & 255) == 0x10) {
            set_low(&r->ebx, 0x0003);
            set_low(&r->ecx, 9);
        }
        return true;
    case 0x1a: // VGA with a color monitor
        r->eax = (r->eax & ~255u) | 0x1a;
        set_low(&r->ebx, 8);
        return true;
    case 0x1b:
        return true;
    case 0x4f: {
        bool ok = vesa(g, r);
        if (g->trace && al != 5 && al != 7 && (al != 9 || !ok))
            fprintf(stderr, "VESA %02x: %s\n", al, ok ? "ok" : "refused");
        set_low(&r->eax, ok ? 0x004f : 0x014f);
        return true;
    }
    default:
        return ah < 0x10;
    }
}

uint8_t video_in(Video *v, unsigned port)
{
    switch (port) {
    case 0x3c9: {
        uint8_t value = v->dac[v->dac_read];
        v->dac_read = (v->dac_read + 1) % sizeof v->dac;
        return value;
    }
    case 0x3c5:
        return v->sequencer[v->index[0] & 7];
    case 0x3d5:
        return v->crtc[v->index[1] & 31];
    case 0x3cc:
        return 0x63;
    default:
        return v->ports[port - 0x3c0];
    }
}

void video_out(Video *v, unsigned port, uint8_t value)
{
    v->ports[port - 0x3c0] = value;
    switch (port) {
    case 0x3c4:
        v->index[0] = value;
        break;
    case 0x3c5:
        v->sequencer[v->index[0] & 7] = value;
        break;
    case 0x3d4:
        v->index[1] = value;
        break;
    case 0x3d5:
        v->crtc[v->index[1] & 31] = value;
        break;
    case 0x3c7:
        v->dac_read = value * 3;
        break;
    case 0x3c8:
        v->dac_index = value * 3;
        break;
    case 0x3c9:
        v->dac[v->dac_index] = value & 63;
        v->dac_index = (v->dac_index + 1) % sizeof v->dac;
        break;
    }
}

bool video_copy(const Video *v, Picture *p)
{
    if (!v->width || v->width > VIDEO_MAX_WIDTH || v->height > VIDEO_MAX_HEIGHT)
        return false;
    p->width = v->width;
    p->height = v->height;
    for (int y = 0; y < v->height; y++) {
        uint32_t at = v->start + y * v->pitch;
        if (at + v->width <= VIDEO_MEMORY)
            memcpy(p->pixels + y * v->width, v->memory + at, v->width);
    }
    memcpy(p->palette, v->dac, sizeof v->dac);
    return true;
}

bool picture_save(const Picture *p, const char *path)
{
    SDL_Surface *s = SDL_CreateSurface(p->width, p->height, SDL_PIXELFORMAT_RGB24);
    if (!s)
        return false;
    for (int y = 0; y < p->height; y++) {
        uint8_t *out = (uint8_t *)s->pixels + y * s->pitch;
        for (int x = 0; x < p->width * 3; x++) {
            uint8_t v = p->palette[p->pixels[y * p->width + x / 3] * 3 + x % 3];
            out[x] = v << 2 | v >> 4;
        }
    }
    bool ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

bool video_state(State *s, Video *v)
{
    FIELD(s, v->mode);
    FIELD(s, v->width);
    FIELD(s, v->height);
    FIELD(s, v->pitch);
    FIELD(s, v->start);
    FIELD(s, v->bank);
    FIELD(s, v->dac);
    FIELD(s, v->dac_index);
    FIELD(s, v->dac_read);
    FIELD(s, v->ports);
    FIELD(s, v->index);
    FIELD(s, v->sequencer);
    FIELD(s, v->crtc);
    return !s->failed && (unsigned)v->width <= VIDEO_MAX_WIDTH &&
           (unsigned)v->height <= VIDEO_MAX_HEIGHT && v->pitch >= v->width && v->pitch <= 4096 &&
           v->bank < VIDEO_MEMORY / BANK && v->dac_index < sizeof v->dac &&
           v->dac_read < sizeof v->dac;
}
