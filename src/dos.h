/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cd.h"
#include "regs.h"
#include <stdio.h>

enum { DOS_FILES = 32, DOS_FIRST = 5 };

typedef enum { FILE_FREE, FILE_HOST, FILE_CD, FILE_MEMORY } FileKind;

typedef struct {
    FileKind kind;
    int fd;
    bool writable, copied; // A file from the installation is copied before a write
    char path[128];
    const CdFile *cd;
    const uint8_t *memory; // A driver of the host
    uint32_t position;
} DosFile;

typedef struct {
    char name[13];
    uint32_t size;
    bool directory;
} DosMatch;

/* Drive C is the installation with changes kept in a separate directory.
   Drive D is the CD. */
typedef struct {
    char root[1024], saves[1024];
    const Cd *cd;
    DosFile files[DOS_FILES];
    char cwd[2][64];
    int drive;      // 2 for C and 3 for D
    uint32_t dta;   // Linear address
    /* The search for files in progress */
    DosMatch *matches;
    size_t match_count, match_next;
} Dos;

/* Replace a file on drive C. The original stays as it is. */
bool dos_save(const Dos *dos, const char *path, const uint8_t *data, size_t size);

struct Guest;
bool dos_int(struct Guest *g, Regs *r);
void dos_close_all(Dos *dos);
/* Read a whole file of drive C. The caller frees it. */
uint8_t *dos_load(Dos *dos, const char *path, size_t *size);
