/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CD_SECTOR = 2048 };

typedef struct {
    char path[64]; // Uppercase, separated by slashes, without a version
    uint32_t sector, size;
    bool directory;
} CdFile;

/* An ISO 9660 image with sectors of 2048 bytes */
typedef struct {
    int fd;
    uint32_t sectors;
    char label[12];
    CdFile *files;
    size_t count;
} Cd;

bool cd_open(Cd *cd, const char *path);
void cd_close(Cd *cd);
const CdFile *cd_find(const Cd *cd, const char *path);
/* Returns the number of bytes read. Safe to call from any thread. */
size_t cd_read(const Cd *cd, const CdFile *file, uint32_t offset, void *out, size_t size);
