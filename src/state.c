/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guest.h"
#include "platform.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include <zstd.h>

/* Both supported targets are little-endian LP64. Never persist the
   Cpu structure, host pointers, descriptors or renderer caches. */
enum { STATE_VERSION = 1, MEMORY = RAM_SIZE + VIDEO_MEMORY, LIMIT = MEMORY + 1024 * 1024 };
typedef struct {
    char magic[8];
    int64_t time; // Unix nanoseconds, for saves in the same second
    uint32_t version, program, size, crc, compressed, mission;
    Preview preview;
    uint32_t header_crc;
} Header;
#define HEADER_SIZE (offsetof(Header, header_crc) + sizeof(uint32_t))
static const char magic[8] = "TNSTATE";

void state_bytes(State *s, void *data, size_t size)
{
    if (s->failed || size > s->left) {
        s->failed = true;
        return;
    }
    if (s->loading)
        memcpy(data, s->next, size);
    else
        memcpy(s->next, data, size);
    s->next += size;
    s->left -= size;
}

static bool devices(State *s, Guest *g)
{
    return guest_state(s, g) && video_state(s, &g->video) && sound_state(s, &g->sound) &&
           capture_state(s, g);
}

/* PC is Guest.resume, the block that has yet to execute. The GDTR is
   constant, and segment caches are rebuilt from the restored GDT. */
static bool registers(State *s, Cpu *cpu)
{
    static const uint8_t general[] = {EAX, EBX, ECX, EDX, ESI, EDI, EBP, ESP};
    static const uint8_t segments[] = {CS, SS, DS, ES, FS, GS};
    /* Each register has 16 bytes. The last five tell the place of the last
       FPU instruction, which the CPU does not keep. */
    enum { SEGMENTS = 8, FLAGS = 14, CONTROL, STATUS, TAGS, REAL, PLACE = REAL + 8, COUNT = PLACE + 5 };
    uint64_t values[COUNT][2] = {0};
    CpuFpu fpu = {0};
    if (!s->loading) {
        for (unsigned i = 0; i < SDL_arraysize(general); i++)
            values[i][0] = cpu->r[general[i]];
        for (unsigned i = 0; i < SDL_arraysize(segments); i++)
            values[SEGMENTS + i][0] = cpu->selector[segments[i]];
        values[FLAGS][0] = cpu_flags(cpu);
        fpu = cpu_fpu(cpu);
        values[CONTROL][0] = fpu.control;
        values[STATUS][0] = fpu.status;
        values[TAGS][0] = fpu.tags;
        for (int i = 0; i < 8; i++)
            memcpy(values[REAL + i], fpu.registers[i], sizeof fpu.registers[i]);
    }
    FIELD(s, values);
    if (s->failed || !s->loading)
        return !s->failed;
    for (unsigned i = 0; i < SDL_arraysize(general); i++)
        cpu->r[general[i]] = values[i][0];
    for (unsigned i = 0; i < SDL_arraysize(segments); i++)
        cpu_set_segment(cpu, segments[i], values[SEGMENTS + i][0]);
    cpu_set_flags(cpu, values[FLAGS][0]);
    fpu.control = values[CONTROL][0];
    fpu.status = values[STATUS][0];
    fpu.tags = values[TAGS][0];
    for (int i = 0; i < 8; i++)
        memcpy(fpu.registers[i], values[REAL + i], sizeof fpu.registers[i]);
    cpu_set_fpu(cpu, &fpu);
    return true;
}

static bool write_file(const char *path, const Header *h, const void *compressed, bool replace)
{
    char temp[STATE_PATH + 16];
    snprintf(temp, sizeof temp, "%s.XXXXXX", path);
    int fd = mkstemp(temp);
    if (fd < 0)
        return false;
    FILE *f = fdopen(fd, "wb");
    bool ok = f && fwrite(h, HEADER_SIZE, 1, f) == 1 &&
              fwrite(compressed, h->compressed, 1, f) == 1 && !fflush(f) && !fsync(fd);
    if (f ? fclose(f) : close(fd))
        ok = false;
    // Two instances choosing the same new number must not overwrite one another.
    if (ok && replace) {
        if (!replace_file(temp, path))
            return true;
        ok = false;
    } else if (ok)
        return !claim_file(temp, path);
    unlink(temp);
    return ok;
}

static void original_preview(Capture *c, Preview *preview)
{
    static Picture scratch;
    SDL_LockMutex(c->lock);
    const Picture *p = capture_original(c->fresh ? c->ready : c->front, &scratch);
    if (p->width && p->height)
        for (int y = 0; y < PREVIEW_H; y++)
            for (int x = 0; x < PREVIEW_W; x++) {
                int i =
                    p->pixels[(y * p->height / PREVIEW_H) * p->width + x * p->width / PREVIEW_W];
                for (int j = 0; j < 3; j++) {
                    uint8_t v = p->palette[3 * i + j];
                    preview->rgb[y][x][j] = v << 2 | v >> 4;
                }
            }
    SDL_UnlockMutex(c->lock);
}

const char *state_save(Guest *g, const char *path, const Preview *preview, bool replace)
{
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now); // Nanoseconds since 1970
    Header h = {.version = STATE_VERSION,
                .program = g->program_crc,
                .time = now,
                .mission = guest_in_mission(g) || guest_paused(g)};
    memcpy(h.magic, magic, sizeof magic);
    if (preview)
        h.preview = *preview;
    else
        original_preview(&g->capture, &h.preview);
    uint8_t *raw = malloc(LIMIT);
    if (!raw)
        return "Not enough memory to save";
    memcpy(raw, g->mem, MEMORY);
    State s = {.next = raw + MEMORY, .left = LIMIT - MEMORY};
    SDL_LockMutex(g->lock);
    bool ok = devices(&s, g) && registers(&s, g->cpu) && dos_state(&s, &g->dos, &g->sound);
    SDL_UnlockMutex(g->lock);
    if (!ok) {
        free(raw);
        return "Could not capture the machine";
    }
    h.size = LIMIT - s.left;
    h.crc = crc32_z(0, raw, h.size);
    size_t bound = ZSTD_compressBound(h.size);
    void *compressed = malloc(bound);
    size_t size = compressed ? ZSTD_compress(compressed, bound, raw, h.size, 3) : 0;
    free(raw);
    if (!size || ZSTD_isError(size)) {
        free(compressed);
        return "Could not compress the state";
    }
    h.compressed = size;
    h.header_crc = crc32_z(0, (const void *)&h, offsetof(Header, header_crc));
    ok = write_file(path, &h, compressed, replace);
    free(compressed);
    if (ok)
        fprintf(stderr, "Saved %s (%zu bytes)\n", path, HEADER_SIZE + size);
    return ok ? NULL : "Could not write savestate";
}

static const char damaged[] = "Damaged savestate";
static const char *read_header(FILE *f, Header *h)
{
    if (fread(h, HEADER_SIZE, 1, f) != 1 || memcmp(h->magic, magic, sizeof magic))
        return damaged;
    if (h->version != STATE_VERSION)
        return "Savestate from another version";
    if (h->size <= MEMORY || h->size > LIMIT || !h->compressed ||
        h->compressed > ZSTD_compressBound(h->size) ||
        h->header_crc != crc32_z(0, (const void *)h, offsetof(Header, header_crc)))
        return damaged;
    return NULL;
}

static const char *read_state(FILE *f, Guest *t, uint32_t program, State *s)
{
    Header h;
    const char *error = read_header(f, &h);
    if (error)
        return error;
    if (h.program != program)
        return "Savestate belongs to another program";
    struct stat st;
    if (fstat(fileno(f), &st) || st.st_size != (off_t)(HEADER_SIZE + h.compressed))
        return damaged;
    t->mem = SDL_aligned_alloc(PAGE, h.size);
    void *compressed = malloc(h.compressed);
    if (!t->mem || !compressed) {
        free(compressed);
        return "Not enough memory to load";
    }
    bool ok = fread(compressed, h.compressed, 1, f) == 1 &&
              ZSTD_findFrameCompressedSize(compressed, h.compressed) == h.compressed &&
              ZSTD_decompress(t->mem, h.size, compressed, h.compressed) == h.size &&
              crc32_z(0, t->mem, h.size) == h.crc;
    free(compressed);
    if (!ok)
        return damaged;
    t->video.memory = t->mem + RAM_SIZE;
    *s = (State){.next = t->mem + MEMORY, .left = h.size - MEMORY, .loading = true};
    return NULL;
}

const char *state_load(Guest *g, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return "Cannot open savestate";
    Guest t = {0};
    State s;
    const char *error = read_state(f, &t, g->program_crc, &s);
    fclose(f);
    if (error)
        goto done;
    State fields = s;
    t.dos.cd = &g->cd;
    strcpy(t.dos.root, g->dos.root);
    strcpy(t.dos.saves, g->dos.saves);
    if (!devices(&s, &t) || !guest_cpu(&t, g) || !registers(&s, t.cpu)) {
        error = damaged;
        goto done;
    }
    if (!dos_state(&s, &t.dos, &g->sound) || s.left) {
        error = "Damaged state or missing game file";
        goto done;
    }

    // Everything that can fail has succeeded. Reuse the checked field list
    // to install device state without touching locks, callbacks or settings.
    SDL_LockMutex(g->lock);
    cpu_close(g->cpu);
    SDL_aligned_free(g->mem);
    dos_close_all(&g->dos);
    g->cpu = t.cpu;
    g->mem = t.mem;
    g->video.memory = t.video.memory;
    g->dos = t.dos;
    devices(&fields, g);
    g->wall_start = SDL_GetTicksNS();
    g->guest_start = g->clock.now;
    SDL_UnlockMutex(g->lock);
    sound_restore(&g->sound);
    capture_reset(g);
    fprintf(stderr, "Loaded %s\n", path);
    return NULL;
done:
    cpu_close(t.cpu);
    SDL_aligned_free(t.mem);
    dos_close_all(&t.dos);
    return error;
}

void state_path(char path[STATE_PATH], const char *root, unsigned number)
{
    snprintf(path, STATE_PATH, "%s/savestates/state-%03u.sav", root, number);
}

bool state_preview(const char *path, Preview *preview)
{
    Header h;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = !read_header(f, &h);
    if (ok)
        *preview = h.preview;
    fclose(f);
    return ok;
}

static int newest(const void *a, const void *b)
{
    const Slot *x = a, *y = b;
    if (x->time != y->time)
        return x->time > y->time ? -1 : 1;
    return (x->number < y->number) - (x->number > y->number);
}

const char *state_list(const char *root, Slot **slots, int *count, unsigned *next)
{
    char dir[STATE_PATH];
    snprintf(dir, sizeof dir, "%s/savestates", root);
    free(*slots);
    *slots = NULL;
    *count = 0;
    *next = 1;
    DIR *d = opendir(dir);
    if (!d)
        return errno == ENOENT ? NULL : "Cannot read savestates directory";
    for (struct dirent *e; (e = readdir(d));) {
        unsigned number;
        char path[STATE_PATH];
        if (sscanf(e->d_name, "state-%10u", &number) != 1 || !number || number == UINT32_MAX)
            continue;
        state_path(path, root, number);
        if (strcmp(strrchr(path, '/') + 1, e->d_name))
            continue;
        Slot *more = reallocarray(*slots, *count + 1, sizeof(Slot));
        if (!more) {
            closedir(d);
            return "Not enough memory for savestate list";
        }
        *slots = more;
        Slot *slot = &more[(*count)++];
        *slot = (Slot){.number = number, .label = "Unreadable state"};
        if (number >= *next)
            *next = number + 1;
        Header h;
        FILE *f = fopen(path, "rb");
        if (!f)
            continue;
        const char *error = read_header(f, &h);
        fclose(f);
        if (error) {
            SDL_strlcpy(slot->label, error == damaged ? damaged : "Incompatible version",
                        sizeof slot->label);
            continue;
        }
        slot->time = h.time;
        time_t seconds = h.time / SDL_NS_PER_SECOND;
        struct tm local;
        if (localtime_r(&seconds, &local))
            strftime(slot->label, sizeof slot->label,
                     h.mission ? "%Y-%m-%d %H:%M  Mission" : "%Y-%m-%d %H:%M", &local);
    }
    closedir(d);
    if (*count)
        qsort(*slots, *count, sizeof(Slot), newest);
    return NULL;
}
