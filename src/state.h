/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PREVIEW_W = 160, PREVIEW_H = 120, STATE_PATH = 1100 };
typedef struct {
    uint8_t rgb[PREVIEW_H][PREVIEW_W][3];
} Preview;

typedef struct {
    unsigned number;
    int64_t time;
    char label[32];
} Slot;

struct Guest;
const char *state_list(const char *root, Slot **slots, int *count, unsigned *next);
void state_path(char path[STATE_PATH], const char *root, unsigned number);
bool state_preview(const char *path, Preview *preview);
const char *state_save(struct Guest *g, const char *path, const Preview *preview, bool replace);
const char *state_load(struct Guest *g, const char *path);

/* A bounded stream of pointer-free fields. Bump STATE_VERSION for layout changes. */
typedef struct {
    uint8_t *next;
    size_t left;
    bool loading, failed;
} State;

void state_bytes(State *s, void *data, size_t size);
#define FIELD(s, field) state_bytes(s, &(field), sizeof(field))
