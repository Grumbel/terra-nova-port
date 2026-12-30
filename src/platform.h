/* SPDX-FileCopyrightText: Ingo Ruhnke
   SPDX-License-Identifier: GPL-3.0-or-later
   The POSIX functions of the port, and what stands in for them on Windows. */
#pragma once
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef _WIN32

static inline bool absolute_path(const char *path)
{
    return path[0] == '/';
}

/* Give a finished file its name, unless another file has it. */
static inline int claim_file(const char *from, const char *to)
{
    int result = link(from, to), error = errno;
    unlink(from);
    errno = error;
    return result;
}

static inline int replace_file(const char *from, const char *to)
{
    return rename(from, to);
}

#else

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#undef near
#undef far

#define O_CLOEXEC O_NOINHERIT
#define mkdir(path, mode) _mkdir(path)
#define fsync(fd) _commit(fd)

static inline struct tm *localtime_r(const time_t *time, struct tm *out)
{
    return localtime_s(out, time) ? NULL : out;
}

static inline bool absolute_path(const char *path)
{
    return path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
}

static inline int move_file(const char *from, const char *to, DWORD flags)
{
    if (MoveFileExA(from, to, flags))
        return 0;
    DWORD error = GetLastError();
    errno = error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? EEXIST : EACCES;
    return -1;
}

static inline int claim_file(const char *from, const char *to)
{
    int result = move_file(from, to, 0), error = errno;
    unlink(from);
    errno = error;
    return result;
}

/* rename() of Windows does not replace a file. */
static inline int replace_file(const char *from, const char *to)
{
    return move_file(from, to, MOVEFILE_REPLACE_EXISTING);
}

/* The callers use a file from one thread at a time. */
static inline ssize_t pread(int fd, void *data, size_t size, off_t at)
{
    off_t before = lseek(fd, 0, SEEK_CUR);
    if (before < 0 || lseek(fd, at, SEEK_SET) < 0)
        return -1;
    ssize_t n = read(fd, data, size);
    lseek(fd, before, SEEK_SET);
    return n;
}

static inline void *reallocarray(void *p, size_t count, size_t size)
{
    if (size && count > (size_t)-1 / size) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc(p, count * size);
}

/* A whole line, as POSIX getline() reads it. */
static inline ssize_t getline(char **line, size_t *capacity, FILE *f)
{
    size_t n = 0;
    for (int c = 0; c != '\n' && (c = fgetc(f)) != EOF;) {
        if (n + 2 > *capacity) {
            size_t more = *capacity ? *capacity * 2 : 128;
            char *bigger = realloc(*line, more);
            if (!bigger)
                return -1;
            *line = bigger;
            *capacity = more;
        }
        (*line)[n++] = c;
    }
    if (!n)
        return -1;
    (*line)[n] = 0;
    return n;
}

#endif
