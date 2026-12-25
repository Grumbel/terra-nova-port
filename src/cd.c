/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "cd.h"
#include "bytes.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { MAX_FILES = 4096, MAX_DEPTH = 8 };

static bool read_sector(const Cd *cd, uint32_t sector, uint8_t *out)
{
    off_t at = (off_t)sector * CD_SECTOR;
    return pread(cd->fd, out, CD_SECTOR, at) == CD_SECTOR;
}

static bool read_directory(Cd *cd, const char *path, uint32_t sector, uint32_t size, int depth)
{
    uint8_t data[CD_SECTOR];
    if (depth > MAX_DEPTH)
        return false;
    for (uint32_t at = 0; at < size; at += CD_SECTOR) {
        if (!read_sector(cd, sector + at / CD_SECTOR, data))
            return false;
        for (unsigned p = 0; p + 34 <= CD_SECTOR && data[p]; p += data[p]) {
            const uint8_t *r = data + p;
            unsigned length = r[32];
            if (p + r[0] > CD_SECTOR || 33 + length > r[0])
                return false;
            if (length == 1 && r[33] < 2) // This directory and its parent
                continue;
            if (cd->count == MAX_FILES)
                return false;
            CdFile *f = &cd->files[cd->count];
            *f = (CdFile){.sector = get32(r + 2), .size = get32(r + 10), .directory = r[25] & 2};
            int n = snprintf(f->path, sizeof f->path, "%s%s%.*s", path, *path ? "/" : "",
                             (int)length, (const char *)r + 33);
            if (n >= (int)sizeof f->path)
                return false;
            f->path[strcspn(f->path, ";")] = 0;
            cd->count++;
            if (f->directory && !read_directory(cd, f->path, f->sector, f->size, depth + 1))
                return false;
        }
    }
    return true;
}

bool cd_open(Cd *cd, const char *path)
{
    *cd = (Cd){.fd = open(path, O_RDONLY | O_CLOEXEC)};
    struct stat info;
    uint8_t volume[CD_SECTOR];
    if (cd->fd < 0 || fstat(cd->fd, &info)) {
        perror(path);
        cd_close(cd);
        return false;
    }
    cd->sectors = info.st_size / CD_SECTOR;
    cd->files = calloc(MAX_FILES, sizeof *cd->files);
    if (!cd->files || !read_sector(cd, 16, volume) || memcmp(volume + 1, "CD001", 5) ||
        !read_directory(cd, "", get32(volume + 158), get32(volume + 166), 0)) {
        fprintf(stderr, "%s: no ISO 9660 file system\n", path);
        cd_close(cd);
        return false;
    }
    memcpy(cd->label, volume + 40, 11);
    return true;
}

void cd_close(Cd *cd)
{
    if (cd->fd >= 0)
        close(cd->fd);
    free(cd->files);
    *cd = (Cd){.fd = -1};
}

const CdFile *cd_find(const Cd *cd, const char *path)
{
    for (size_t i = 0; i < cd->count; i++)
        if (!strcasecmp(cd->files[i].path, path))
            return &cd->files[i];
    return NULL;
}

size_t cd_read(const Cd *cd, const CdFile *file, uint32_t offset, void *out, size_t size)
{
    if (offset >= file->size)
        return 0;
    if (size > file->size - offset)
        size = file->size - offset;
    uint8_t data[CD_SECTOR];
    size_t done = 0;
    while (done < size) {
        uint32_t at = offset + done, skip = at % CD_SECTOR;
        size_t n = CD_SECTOR - skip < size - done ? CD_SECTOR - skip : size - done;
        if (!read_sector(cd, file->sector + at / CD_SECTOR, data))
            break;
        memcpy((uint8_t *)out + done, data + skip, n);
        done += n;
    }
    return done;
}
