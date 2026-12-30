/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE // pipe2()
#include "wear.h"
#include "vr.h"

#ifdef HAVE_OPENVR
#include <errno.h>
#include <fcntl.h>
#include <openvr_capi.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

/* The header has these only as a comment. */
intptr_t VR_InitInternal(EVRInitError *error, EVRApplicationType type);
void VR_ShutdownInternal(void);
intptr_t VR_GetGenericInterface(const char *version, EVRInitError *error);

/* One byte for each change */
enum {
    SAMPLE = 1, // Always set
    SENSOR = 2,
    COVERED = 4,
    ACTIVITY = 8, // Without a sensor: whether standby is known
    STANDBY = 16
};

static struct {
    pid_t pid;
    int fd;
    unsigned char state;
    bool covered; // At least once. A sensor stuck at clear must not hide the headset.
} wear = {.fd = -1};

void wear_start(void)
{
    int ends[2];
    if (wear.pid || pipe2(ends, O_CLOEXEC))
        return;
    char *args[] = {"terranova", WEAR_OPTION, NULL};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    int error = posix_spawn(&wear.pid, "/proc/self/exe", &actions, NULL, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    if (error) {
        fprintf(stderr, "Proximity sensor: %s\n", strerror(error));
        close(ends[0]);
        wear.pid = 0;
        return;
    }
    wear.fd = ends[0];
    fcntl(wear.fd, F_SETFL, O_NONBLOCK);
}

void wear_stop(void)
{
    if (wear.pid) {
        kill(wear.pid, SIGTERM);
        waitpid(wear.pid, NULL, 0);
        close(wear.fd);
    }
    memset(&wear, 0, sizeof wear);
    wear.fd = -1;
}

Wear wear_poll(void)
{
    if (!wear.pid)
        return WEAR_UNKNOWN;
    unsigned char next;
    ssize_t n;
    while ((n = read(wear.fd, &next, 1)) == 1)
        if (next & SAMPLE) {
            wear.state = next;
            wear.covered |= next & COVERED;
        }
    if (!n || (errno != EAGAIN && errno != EINTR)) {
        fputs("Proximity sensor: not readable\n", stderr);
        wear_stop();
        return WEAR_UNKNOWN;
    }
    if (wear.state & SENSOR)
        return wear.state & COVERED ? WEAR_ON : wear.covered ? WEAR_OFF : WEAR_UNKNOWN;
    if (wear.state & ACTIVITY)
        return wear.state & STANDBY ? WEAR_OFF : WEAR_ON;
    return WEAR_UNKNOWN;
}

static unsigned char sample(const struct VR_IVRSystem_FnTable *system)
{
    ETrackedPropertyError error = 0;
    bool sensor = system->GetBoolTrackedDeviceProperty(
        k_unTrackedDeviceIndex_Hmd, ETrackedDeviceProperty_Prop_ContainsProximitySensor_Bool,
        &error);
    if (error)
        return 0;
    if (sensor) {
        VRControllerState_t state = {0};
        bool covered =
            system->GetControllerState(k_unTrackedDeviceIndex_Hmd, &state, sizeof state) &&
            state.ulButtonPressed >> EVRButtonId_k_EButton_ProximitySensor & 1;
        return SAMPLE | SENSOR | (covered ? COVERED : 0);
    }
    EDeviceActivityLevel level = system->GetTrackedDeviceActivityLevel(k_unTrackedDeviceIndex_Hmd);
    if (level == EDeviceActivityLevel_k_EDeviceActivityLevel_Unknown)
        return SAMPLE;
    return SAMPLE | ACTIVITY |
           (level == EDeviceActivityLevel_k_EDeviceActivityLevel_Standby ? STANDBY : 0);
}

int wear_report(void)
{
    pid_t parent = getppid();
    // Keep what the libraries print out of the pipe.
    int out = dup(STDOUT_FILENO);
    dup2(STDERR_FILENO, STDOUT_FILENO);
    vr_load_libraries();
    EVRInitError error = 0;
    VR_InitInternal(&error, EVRApplicationType_VRApplication_Background);
    if (error)
        return 1;
    char version[64];
    snprintf(version, sizeof version, "FnTable:%s", IVRSystem_Version);
    const struct VR_IVRSystem_FnTable *system =
        (const struct VR_IVRSystem_FnTable *)VR_GetGenericInterface(version, &error);
    unsigned char last = 0;
    while (!error && system && getppid() == parent) {
        bool quit = false;
        for (struct VREvent_t e; system->PollNextEvent(&e, sizeof e);)
            quit |= e.eventType == EVREventType_VREvent_Quit;
        if (quit)
            break;
        unsigned char now = sample(system);
        if (now && now != last && write(out, &now, 1) != 1)
            break;
        if (now)
            last = now;
        usleep(20000);
    }
    VR_ShutdownInternal();
    return 0;
}

#else

void wear_start(void) {}

void wear_stop(void) {}

Wear wear_poll(void)
{
    return WEAR_UNKNOWN;
}

int wear_report(void)
{
    return 1;
}

#endif
