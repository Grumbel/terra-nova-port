/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

/* Whether somebody wears the headset, as SteamVR knows from its proximity
   sensor. OpenVR in our own process would be a second client next to the
   OpenXR session, which SteamVR rejects, so another process asks. */
typedef enum { WEAR_UNKNOWN, WEAR_ON, WEAR_OFF } Wear;

void wear_start(void);
Wear wear_poll(void);
void wear_stop(void);

/* The other process: main() calls this for the argument WEAR_OPTION. */
#define WEAR_OPTION "--openvr-wear"
int wear_report(void);
