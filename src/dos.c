/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "bytes.h"
#include "exe.h"
#include "guest.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { NOT_FOUND = 2, NO_PATH = 3, TOO_MANY = 4, DENIED = 5, BAD_HANDLE = 6 };

/* Resolve a DOS path to uppercase components separated by slashes. Parent
   directories never lead out of the drive. */
static int resolve(const Dos *dos, const char *path, char out[128])
{
    int drive = dos->drive;
    if (path[0] && path[1] == ':') {
        drive = toupper((unsigned char)path[0]) - 'A';
        path += 2;
    }
    if (drive != 2 && drive != 3)
        return -1;
    size_t n = 0;
    if (*path != '\\' && *path != '/') {
        n = strlen(dos->cwd[drive - 2]);
        memcpy(out, dos->cwd[drive - 2], n);
    }
    out[n] = 0;
    while (*path) {
        size_t length = strcspn(path, "\\/");
        // The game pads some names with spaces.
        size_t used = length;
        while (used && path[used - 1] == ' ')
            used--;
        if (used == 2 && !memcmp(path, "..", 2)) {
            char *slash = strrchr(out, '/');
            n = slash ? slash - out : 0;
        } else if (used && !(used == 1 && *path == '.')) {
            if (n + used + 2 > 128)
                return -1;
            if (n)
                out[n++] = '/';
            for (size_t i = 0; i < used; i++)
                out[n++] = toupper((unsigned char)path[i]);
        }
        out[n] = 0;
        path += length;
        path += *path != 0;
    }
    return drive;
}

/* Find a path below a directory of the host, whatever its case. */
static bool find_host(const char *root, const char *path, char *out, size_t size)
{
    if ((size_t)snprintf(out, size, "%s", root) >= size)
        return false;
    while (*path) {
        size_t length = strcspn(path, "/"), n = strlen(out);
        DIR *dir = opendir(out);
        if (!dir)
            return false;
        bool found = false;
        for (struct dirent *e; !found && (e = readdir(dir));)
            if (strlen(e->d_name) == length && !strncasecmp(e->d_name, path, length)) {
                if (n + length + 2 > size)
                    break;
                snprintf(out + n, size - n, "/%s", e->d_name);
                found = true;
            }
        closedir(dir);
        if (!found)
            return false;
        path += length;
        path += *path != 0;
    }
    return true;
}

static int create(const Dos *dos, const char *path)
{
    char host[2048];
    if (snprintf(host, sizeof host, "%s/%s", dos->saves, path) >= (int)sizeof host)
        return -1;
    for (char *p = host + strlen(dos->saves); (p = strchr(p, '/')); p++) {
        *p = 0;
        if (mkdir(host, 0777) && errno != EEXIST)
            return -1;
        *p = '/';
    }
    return open(host, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
}

static int open_host(const Dos *dos, const char *path, bool *saved)
{
    char host[2048];
    *saved = find_host(dos->saves, path, host, sizeof host);
    if (!*saved && !find_host(dos->root, path, host, sizeof host))
        return -1;
    struct stat info;
    int fd = open(host, (*saved ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (fd >= 0 && (fstat(fd, &info) || !S_ISREG(info.st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool write_all(int fd, const uint8_t *data, size_t size)
{
    for (size_t done = 0; done < size;) {
        ssize_t n = write(fd, data + done, size - done);
        if (n <= 0)
            return false;
        done += n;
    }
    return true;
}

bool dos_save(const Dos *dos, const char *path, const uint8_t *data, size_t size)
{
    int fd = create(dos, path);
    if (fd < 0)
        return false;
    bool ok = write_all(fd, data, size);
    return !close(fd) && ok;
}

static bool is_directory(const Dos *dos, int drive, const char *path)
{
    if (!*path)
        return true;
    if (drive == 3) {
        const CdFile *f = cd_find(dos->cd, path);
        return f && f->directory;
    }
    char host[2048];
    struct stat info;
    return (find_host(dos->root, path, host, sizeof host) ||
            find_host(dos->saves, path, host, sizeof host)) &&
           !stat(host, &info) && S_ISDIR(info.st_mode);
}

/* Changes go to a copy in the save directory. */
static bool make_writable(const Dos *dos, DosFile *f)
{
    if (f->copied)
        return true;
    off_t position = lseek(f->fd, 0, SEEK_CUR), at = 0;
    int fd = create(dos, f->path);
    if (fd < 0)
        return false;
    uint8_t data[4096];
    for (ssize_t n; (n = pread(f->fd, data, sizeof data, at)) > 0; at += n)
        if (!write_all(fd, data, n)) {
            close(fd);
            return false;
        }
    close(f->fd);
    f->fd = fd;
    f->copied = true;
    return lseek(fd, position, SEEK_SET) == position;
}

static void close_file(DosFile *f)
{
    if (f->kind == FILE_HOST)
        close(f->fd);
    f->kind = FILE_FREE;
}

void dos_close_all(Dos *dos)
{
    for (int i = 0; i < DOS_FILES; i++)
        close_file(&dos->files[i]);
    SDL_free(dos->matches);
    dos->matches = NULL;
    dos->match_count = dos->match_next = 0;
}

uint8_t *dos_load(Dos *dos, const char *path, size_t *size)
{
    bool saved;
    char resolved[128];
    int fd = resolve(dos, path, resolved) == 2 ? open_host(dos, resolved, &saved) : -1;
    struct stat info;
    if (fd < 0)
        return NULL;
    uint8_t *data = NULL;
    if (!fstat(fd, &info) && info.st_size < 1 << 26 && (data = malloc(info.st_size + 1))) {
        *size = info.st_size;
        if (pread(fd, data, *size, 0) != (ssize_t)*size) {
            free(data);
            data = NULL;
        }
    }
    close(fd);
    return data;
}

static int fail(Regs *r, int error)
{
    set_low(&r->eax, error);
    set_carry(r, true);
    return error;
}

static const char *string(Guest *g, const Regs *r, uint16_t segment, uint32_t offset)
{
    for (uint32_t n = 0; n < 256; n++) {
        const uint8_t *p = guest_pointer(g, r, segment, offset + n, 1);
        if (!p)
            return NULL;
        if (!*p)
            return (const char *)p - n;
    }
    return NULL;
}

static void open_file(Guest *g, Regs *r, bool new)
{
    Dos *dos = &g->dos;
    const char *name = string(g, r, r->ds, r->edx);
    char path[128];
    int drive, handle = 0;
    while (handle < DOS_FILES && dos->files[handle].kind)
        handle++;
    if (!name) {
        fail(r, NOT_FOUND);
        return;
    }
    if (handle == DOS_FILES) {
        fail(r, TOO_MANY);
        return;
    }
    DosFile *f = &dos->files[handle];
    *f = (DosFile){0};
    if ((drive = resolve(dos, name, path)) < 0) {
        fail(r, NO_PATH);
        return;
    } else if (!new && (f->memory = sound_driver(&g->sound, path))) {
        f->kind = FILE_MEMORY;
    } else if (drive == 3) {
        if (new || !(f->cd = cd_find(dos->cd, path)) || f->cd->directory) {
            if (g->trace)
                fprintf(stderr, "missing D:%s\n", path);
            fail(r, new ? DENIED : NOT_FOUND);
            return;
        }
        f->kind = FILE_CD;
    } else {
        f->fd = new ? create(dos, path) : open_host(dos, path, &f->copied);
        if (f->fd < 0) {
            if (g->trace)
                fprintf(stderr, "missing C:%s\n", path);
            fail(r, NOT_FOUND);
            return;
        }
        f->copied |= new;
        f->writable = new || (r->eax & 3);
        f->kind = FILE_HOST;
    }
    strcpy(f->path, path);
    if (g->trace)
        fprintf(stderr, "%s %c:%s\n", new ? "create" : "open", 'A' + drive, path);
    r->eax = r->real ? (r->eax & 0xffff0000) | (handle + DOS_FIRST) : (uint32_t)handle + DOS_FIRST;
    set_carry(r, false);
}

static DosFile *file(Dos *dos, const Regs *r)
{
    unsigned handle = (r->ebx & 0xffff) - DOS_FIRST;
    return handle < DOS_FILES && dos->files[handle].kind ? &dos->files[handle] : NULL;
}

static void transfer(Guest *g, Regs *r, bool out)
{
    uint32_t size = r->real ? r->ecx & 0xffff : r->ecx;
    unsigned handle = r->ebx & 0xffff;
    DosFile *f = file(&g->dos, r);
    uint8_t *data = guest_pointer(g, r, r->ds, r->edx, size);
    ssize_t done = -1;
    if (!data || (!f && handle >= DOS_FIRST)) {
        fail(r, data ? BAD_HANDLE : DENIED);
        return;
    }
    if (!f) // Standard streams
        done = out ? (ssize_t)fwrite(data, 1, size, stdout) : 0;
    else if (f->kind == FILE_MEMORY && !out) {
        done = f->position < DRIVER_SIZE ? SDL_min(size, DRIVER_SIZE - f->position) : 0;
        memcpy(data, f->memory + f->position, done);
        f->position += done;
    } else if (f->kind == FILE_CD && !out) {
        done = cd_read(&g->cd, f->cd, f->position, data, size);
        f->position += done;
    } else if (f->kind == FILE_HOST && !out)
        done = read(f->fd, data, size);
    else if (f->kind == FILE_HOST && f->writable && make_writable(&g->dos, f)) {
        if (size)
            done = write_all(f->fd, data, size) ? (ssize_t)size : -1;
        else
            done = ftruncate(f->fd, lseek(f->fd, 0, SEEK_CUR));
    }
    if (done < 0) {
        fail(r, DENIED);
        return;
    }
    if (!out) // The CPU caches translated code, and overlays may replace it.
        uc_ctl_remove_cache(g->cpu, data - g->mem, data - g->mem + size);
    if (r->real)
        set_low(&r->eax, done);
    else
        r->eax = done;
    set_carry(r, false);
}

static void seek(Dos *dos, Regs *r)
{
    DosFile *f = file(dos, r);
    int64_t offset = (int32_t)((r->ecx & 0xffff) << 16 | (r->edx & 0xffff));
    int whence = r->eax & 255;
    if (!f || whence > 2) {
        fail(r, BAD_HANDLE);
        return;
    }
    if (f->kind != FILE_HOST) {
        uint32_t size = f->kind == FILE_CD ? f->cd->size : DRIVER_SIZE;
        offset += whence == 1 ? f->position : whence == 2 ? size : 0;
        if (offset < 0) {
            fail(r, DENIED);
            return;
        }
        f->position = offset;
    } else if ((offset = lseek(f->fd, offset, whence)) < 0) {
        fail(r, DENIED);
        return;
    }
    set_low(&r->eax, offset);
    set_low(&r->edx, offset >> 16);
    set_carry(r, false);
}

/* Create a directory, delete a file, or read attributes. */
static void change_file(const Dos *dos, Regs *r, unsigned function, int drive, const char *path)
{
    char host[2048];
    set_carry(r, false);
    if (drive < 0) {
        fail(r, NO_PATH);
        return;
    }
    if (function == 0x43) {
        bool directory = is_directory(dos, drive, path);
        if (!directory && !(drive == 3 ? cd_find(dos->cd, path) != NULL
                                       : find_host(dos->saves, path, host, sizeof host) ||
                                             find_host(dos->root, path, host, sizeof host)))
            fail(r, NOT_FOUND);
        else if (!(r->eax & 255))
            set_low(&r->ecx, directory ? 0x10 : drive == 3 ? 1 : 0x20);
    } else if (drive != 2)
        fail(r, DENIED);
    else if (function == 0x39) {
        if (snprintf(host, sizeof host, "%s/%s", dos->saves, path) >= (int)sizeof host ||
            mkdir(host, 0777))
            fail(r, DENIED);
    } else if (!find_host(dos->saves, path, host, sizeof host) || unlink(host))
        fail(r, find_host(dos->root, path, host, sizeof host) ? DENIED : NOT_FOUND);
}

/* Match one path component with the wildcards of DOS. */
static bool matches(const char *pattern, const char *name)
{
    if (!strcmp(pattern, "*.*"))
        return true;
    for (; *pattern; pattern++) {
        if (*pattern == '*') {
            while (*name && *name != '.')
                name++;
        } else if (*pattern == '?') {
            name += *name && *name != '.';
        } else {
            if (toupper((unsigned char)*name) != toupper((unsigned char)*pattern))
                return *pattern == '.' && !*name && (!pattern[1] || pattern[1] == '*');
            name++;
        }
    }
    return !*name;
}

static bool add_match(Dos *dos, const char *name, uint32_t size, bool directory)
{
    DosMatch *more = SDL_realloc(dos->matches, (dos->match_count + 1) * sizeof *more);
    if (!more)
        return false;
    dos->matches = more;
    DosMatch *m = &more[dos->match_count++];
    snprintf(m->name, sizeof m->name, "%s", name);
    m->size = size;
    m->directory = directory;
    return true;
}

/* Collect the files of a directory: the CD, or saves and then the installation. */
static void list_matches(Dos *dos, int drive, const char *directory, const char *pattern,
                         bool directories)
{
    size_t length = strlen(directory);
    dos->match_count = dos->match_next = 0;
    for (size_t i = 0; drive == 3 && i < dos->cd->count; i++) {
        const CdFile *f = &dos->cd->files[i];
        if (strncasecmp(f->path, directory, length) || (length && f->path[length] != '/'))
            continue;
        const char *rest = f->path + length + (length != 0);
        if (!strchr(rest, '/') && (directories || !f->directory) && matches(pattern, rest))
            add_match(dos, rest, f->size, f->directory);
    }
    for (int pass = 0; drive == 2 && pass < 2; pass++) {
        char host[2048], file[2600];
        if (!find_host(pass ? dos->root : dos->saves, directory, host, sizeof host))
            continue;
        DIR *dir = opendir(host);
        for (struct dirent *e; dir && (e = readdir(dir));) {
            struct stat info;
            char relative[400], other[2048];
            if (e->d_name[0] == '.' || strlen(e->d_name) > 12 || !matches(pattern, e->d_name))
                continue;
            snprintf(relative, sizeof relative, "%s%s%s", directory, length ? "/" : "", e->d_name);
            snprintf(file, sizeof file, "%s/%s", host, e->d_name);
            if ((!pass || !find_host(dos->saves, relative, other, sizeof other)) &&
                !stat(file, &info) && (directories || !S_ISDIR(info.st_mode)))
                add_match(dos, e->d_name, info.st_size, S_ISDIR(info.st_mode));
        }
        if (dir)
            closedir(dir);
    }
}

static void find_file(Guest *g, Regs *r, bool first)
{
    Dos *dos = &g->dos;
    uint8_t *dta = guest_at(g, dos->dta, 43);
    if (!dta) {
        fail(r, NO_PATH);
        return;
    }
    if (first) {
        const char *name = string(g, r, r->ds, r->edx);
        char path[128];
        int drive = name ? resolve(dos, name, path) : -1;
        if (drive < 0) {
            fail(r, NO_PATH);
            return;
        }
        char *slash = strrchr(path, '/');
        const char *pattern = slash ? slash + 1 : path, *directory = slash ? path : "";
        if (slash)
            *slash = 0;
        list_matches(dos, drive, directory, pattern, r->ecx & 0x10);
    }
    if (dos->match_next < dos->match_count) {
        const DosMatch *m = &dos->matches[dos->match_next++];
        dta[21] = m->directory ? 0x10 : 0x20;
        put16(dta + 22, 0);
        put16(dta + 24, 0x2041);
        put32(dta + 26, m->size);
        for (int i = 0; i < 13; i++)
            dta[30 + i] = i < (int)strlen(m->name) ? toupper((unsigned char)m->name[i]) : 0;
        set_carry(r, false);
        return;
    }
    fail(r, first ? NOT_FOUND : 18);
}

bool dos_int(Guest *g, Regs *r)
{
    Dos *dos = &g->dos;
    unsigned ah = r->eax >> 8 & 255, al = r->eax & 255;
    char path[128];
    const char *name;
    uint8_t *p;
    switch (ah) {
    case 0x02:
        putchar(r->edx & 255);
        break;
    case 0x09:
        for (uint32_t at = r->edx; (p = guest_pointer(g, r, r->ds, at, 1)) && *p != '$'; at++)
            if (*p != '\r')
                putchar(*p);
        fflush(stdout);
        break;
    case 0x0b:
        r->eax &= ~255u;
        break;
    case 0x0c: // Flush the keyboard. AL = FFh asks for no further input.
        break;
    case 0x0e:
        if ((r->edx & 255) == 2 || (r->edx & 255) == 3)
            dos->drive = r->edx & 255;
        r->eax = (r->eax & ~255u) | 4;
        break;
    case 0x19:
        r->eax = (r->eax & ~255u) | dos->drive;
        break;
    case 0x25:
        if (!r->real) {
            g->vectors[al].selector = r->ds;
            g->vectors[al].offset = r->edx;
            break;
        }
        put16(g->mem + al * 4, r->edx);
        put16(g->mem + al * 4 + 2, r->ds);
        break;
    case 0x35:
        if (!r->real) {
            r->es = g->vectors[al].selector;
            r->ebx = g->vectors[al].offset;
            break;
        }
        set_low(&r->ebx, get16(g->mem + al * 4));
        r->es = get16(g->mem + al * 4 + 2);
        break;
    case 0x2a:
        set_low(&r->ecx, 1996);
        set_low(&r->edx, 0x0601);
        r->eax = (r->eax & ~255u) | 6;
        break;
    case 0x2c: {
        uint64_t cs = g->clock.now / 10000000;
        set_low(&r->ecx, (cs / 360000 % 24) << 8 | cs / 6000 % 60);
        set_low(&r->edx, (cs / 100 % 60) << 8 | cs % 100);
        break;
    }
    case 0x30:
        set_low(&r->eax, 6);
        set_low(&r->ebx, 0);
        break;
    case 0x3b: {
        int drive = -1;
        if ((name = string(g, r, r->ds, r->edx)))
            drive = resolve(dos, name, path);
        if (drive < 0 || strlen(path) >= sizeof dos->cwd[0] || !is_directory(dos, drive, path)) {
            fail(r, NO_PATH);
            break;
        }
        strcpy(dos->cwd[drive - 2], path);
        set_carry(r, false);
        break;
    }
    case 0x3c:
    case 0x3d:
        open_file(g, r, ah == 0x3c);
        break;
    case 0x3e: {
        DosFile *f = file(dos, r);
        if (!f) {
            fail(r, BAD_HANDLE);
            break;
        }
        close_file(f);
        set_carry(r, false);
        break;
    }
    case 0x3f:
    case 0x40:
        transfer(g, r, ah == 0x40);
        break;
    case 0x42:
        seek(dos, r);
        break;
    case 0x44: {
        const DosFile *f = file(dos, r);
        if (al == 0) { // Device or file on drive C
            set_low(&r->edx, !f ? 0x80d3 : f->kind == FILE_CD ? 3 : 2);
            set_carry(r, false);
        } else
            fail(r, 1);
        break;
    }
    case 0x48: {
        uint16_t largest, segment = dos_allocate(g, r->ebx, &largest);
        if (segment)
            set_low(&r->eax, segment);
        else {
            fail(r, 8);
            set_low(&r->ebx, largest);
            break;
        }
        set_carry(r, false);
        break;
    }
    case 0x49:
        set_carry(r, !dos_release(g, r->es));
        break;
    case 0x4a: {
        uint16_t largest = dos_resize(g, r->es, r->ebx);
        set_carry(r, false);
        if (largest < (r->ebx & 0xffff)) {
            fail(r, 8);
            set_low(&r->ebx, largest);
        }
        break;
    }
    case 0x1a:
        dos->dta = r->real ? r->ds * 16 + (r->edx & 0xffff) : dpmi_base(g, r->ds) + r->edx;
        break;
    case 0x2f:
        r->es = DATA_SELECTOR;
        r->ebx = dos->dta;
        break;
    case 0x33:
        r->edx &= ~255u;
        break;
    case 0x36: // Sectors per cluster, free clusters, bytes per sector, clusters
        set_low(&r->eax, 64);
        set_low(&r->ebx, 0x7000);
        set_low(&r->ecx, 512);
        set_low(&r->edx, 0x7fff);
        break;
    case 0x37:
        r->eax &= ~255u;
        r->edx = (r->edx & ~255u) | '/';
        break;
    case 0x39:
    case 0x41:
    case 0x43: {
        name = string(g, r, r->ds, r->edx);
        int drive = name ? resolve(dos, name, path) : -1;
        change_file(dos, r, ah, drive, path);
        break;
    }
    case 0x47: {
        unsigned drive = r->edx & 255 ? (r->edx & 255) - 1 : (unsigned)dos->drive;
        if ((drive != 2 && drive != 3) || !(p = guest_pointer(g, r, r->ds, r->esi, 64))) {
            fail(r, 15);
            break;
        }
        snprintf((char *)p, 64, "%s", dos->cwd[drive - 2]);
        for (; *p; p++)
            if (*p == '/')
                *p = '\\';
        set_carry(r, false);
        break;
    }
    case 0x4e:
    case 0x4f:
        find_file(g, r, ah == 0x4e);
        break;
    case 0x57:
        if (!al) {
            set_low(&r->ecx, 0);
            set_low(&r->edx, 0x2041);
        }
        set_carry(r, !file(dos, r));
        break;
    case 0xff: // DOS/4GW
        r->eax = (r->eax & ~255u) | 1;
        break;
    case 0x4b: // There are no other programs.
        if (g->trace)
            fprintf(stderr, "exec %s\n", (name = string(g, r, r->ds, r->edx)) ? name : "?");
        fail(r, NOT_FOUND);
        break;
    case 0x4c:
    case 0x00:
        guest_stop(g, ah ? al : 0);
        break;
    default:
        return false;
    }
    return true;
}

/* Only accept paths that resolve() could have produced, including the
   working directories used as prefixes in subsequent DOS calls. */
static bool canonical(const Dos *dos, const char *path, size_t size)
{
    char absolute[132], checked[128];
    if (!memchr(path, 0, size))
        return false;
    snprintf(absolute, sizeof absolute, "C:/%s", path);
    return resolve(dos, absolute, checked) == 2 && !strcmp(path, checked);
}

bool dos_state(State *s, Dos *d, const Sound *sound)
{
    FIELD(s, d->drive);
    FIELD(s, d->cwd);
    FIELD(s, d->dta);
    FIELD(s, d->match_count);
    FIELD(s, d->match_next);
    if (s->failed || (d->drive != 2 && d->drive != 3) ||
        !canonical(d, d->cwd[0], sizeof d->cwd[0]) || !canonical(d, d->cwd[1], sizeof d->cwd[1]) ||
        d->match_next > d->match_count || d->match_count > s->left / sizeof(d->matches[0].name))
        return false;
    if (s->loading && d->match_count &&
        !(d->matches = SDL_calloc(d->match_count, sizeof(DosMatch))))
        return false;
    for (size_t i = 0; i < d->match_count; i++) {
        DosMatch *m = &d->matches[i];
        FIELD(s, m->name);
        FIELD(s, m->size);
        FIELD(s, m->directory);
        if (!memchr(m->name, 0, sizeof m->name))
            return false;
    }
    for (int i = 0; i < DOS_FILES; i++) {
        DosFile *f = &d->files[i];
        FileKind kind = f->kind;
        FIELD(s, kind);
        if (kind == FILE_FREE)
            continue;
        int64_t offset = f->position;
        if (!s->loading && kind == FILE_HOST)
            offset = lseek(f->fd, 0, SEEK_CUR);
        FIELD(s, f->path);
        FIELD(s, f->writable);
        FIELD(s, offset);
        if (s->failed || offset < 0 || !canonical(d, f->path, sizeof f->path))
            return false;
        if (!s->loading)
            continue;
        // Never create or truncate a file while preparing a load.
        if (kind == FILE_HOST) {
            f->fd = open_host(d, f->path, &f->copied);
            if (f->fd < 0)
                return false;
            f->kind = kind;
            if (lseek(f->fd, offset, SEEK_SET) != offset)
                return false;
        } else {
            if (offset > UINT32_MAX)
                return false;
            f->position = offset;
            if (kind == FILE_CD) {
                f->cd = cd_find(d->cd, f->path);
                if (!f->cd || f->cd->directory)
                    return false;
            } else if (kind != FILE_MEMORY || !(f->memory = sound_driver(sound, f->path)))
                return false;
            f->kind = kind;
        }
    }
    return !s->failed;
}
