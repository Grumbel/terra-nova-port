/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app_icon.h"
#include "game_data.h"
#include "guest.h"
#include "menu.h"
#include "render.h"
#include "script.h"
#include "stereo.h"
#include "user_dirs.h"
#include "vr.h"
#include "wear.h"
#include "platform.h"
#ifndef _WIN32
#include <sys/utsname.h>
#endif
#include <getopt.h>
#include <stdlib.h>

typedef struct {
    Guest guest;
    Script script;
    uint64_t menu_time;
    const char *load_state;
    Input input;
    bool headset;
    char arguments[128];
    int result;
    SDL_AtomicInt finished;
    SDL_Window *window;
    SDL_GLContext context;
    /* A script waits here for the thread of the window to save a picture. */
    SDL_Semaphore *saved;
    void *shot_path; // Atomic
} Host;

static void frame(Guest *g, void *user)
{
    Host *h = user;
    Script *s = &h->script;
    if (h->load_state) {
        const char *error = state_load(g, h->load_state);
        if (error) {
            fprintf(stderr, "%s: %s\n", h->load_state, error);
            guest_stop(g, 1);
            return;
        }
        h->load_state = NULL;
        h->menu_time = 0 - g->clock.now;
    }
    script_run(s, g, &h->input, g->clock.now + h->menu_time);
    // Keep host input and scripted screenshots running while guest time stands still.
    while (SDL_GetAtomicInt(&h->input.menu.paused) && !g->done && !SDL_GetAtomicInt(&g->quit)) {
        uint64_t before = g->clock.now;
        menu_request(&h->input);
        // Loading rewinds the guest, but never the script driving the menu.
        h->menu_time += before - g->clock.now;
        if (g->virtual_clock) {
            menu_finish(&h->input);
            if (!SDL_GetAtomicInt(&h->input.menu.paused))
                break;
            if (s->next == s->count) {
                fputs("Script ended in the port menu\n", stderr);
                guest_stop(g, 1);
                return;
            }
            h->menu_time = s->lines[s->next].ms * SDL_NS_PER_MS - g->clock.now;
        } else {
            uint64_t start = SDL_GetTicksNS();
            SDL_Delay(10);
            uint64_t elapsed = SDL_GetTicksNS() - start;
            h->menu_time += elapsed;
            g->wall_start += elapsed;
        }
        script_run(s, g, &h->input, g->clock.now + h->menu_time);
    }
    gamepad_update(&h->input.gamepad);
}

static int SDLCALL run(void *user)
{
    Host *h = user;
    h->result = guest_run(&h->guest, "C:\\TNOVA\\__FF.EXE", h->arguments);
    SDL_SetAtomicInt(&h->finished, 1);
    return 0;
}

/* A window with OpenGL 3.3, visible or not */
static bool open_window(Host *h, SDL_WindowFlags flags)
{
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    for (int samples = 4; !h->window && samples >= 0; samples -= 4) {
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, samples > 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples);
        h->window = SDL_CreateWindow("Terra Nova: Strike Force Centauri", 1280, 960,
                                     flags | SDL_WINDOW_OPENGL);
        if (h->window && !(h->context = SDL_GL_CreateContext(h->window))) {
            SDL_DestroyWindow(h->window);
            h->window = NULL;
        }
    }
    if (!h->window || !render_init())
        return false;
    app_icon_set(h->window);
    int w, hgt, pw, ph;
    SDL_GetWindowSize(h->window, &w, &hgt);
    SDL_GetWindowSizeInPixels(h->window, &pw, &ph);
    fprintf(stderr, "Window: %dx%d, %dx%d pixels, %s\n", w, hgt, pw, ph,
            flags & SDL_WINDOW_HIDDEN                               ? "offscreen"
            : SDL_GetWindowFlags(h->window) & SDL_WINDOW_FULLSCREEN ? "full screen"
                                                                    : "windowed");
    fprintf(stderr, "GPU: %s, %s\nGL: %s, GLSL %s\n", glGetString(GL_VENDOR),
            glGetString(GL_RENDERER), glGetString(GL_VERSION),
            glGetString(GL_SHADING_LANGUAGE_VERSION));
    return true;
}

static void close_window(Host *h)
{
    if (h->context) {
        vr_close();
        menu_quit();
        stereo_quit();
        render_quit();
        SDL_GL_DestroyContext(h->context);
    }
    SDL_DestroyWindow(h->window);
}

/* For scripts: draw what the window or the headset would show. */
static void shot(void *user, const char *path, int eye)
{
    Host *h = user;
    int width, height;
    if (h->saved) {
        if (eye) {
            fprintf(stderr, "Scripted eyes need --headless\n");
            return;
        }
        SDL_SetAtomicPointer(&h->shot_path, (void *)path);
        SDL_WaitSemaphoreTimeout(h->saved, 5000);
        SDL_SetAtomicPointer(&h->shot_path, NULL);
        return;
    }
    if (!h->window && !open_window(h, SDL_WINDOW_HIDDEN)) {
        fprintf(stderr, "No OpenGL: %s\n", SDL_GetError());
        return;
    }
    SDL_GetWindowSizeInPixels(h->window, &width, &height);
    if (eye) {
        Eye view = stereo_preview(&h->guest.capture, eye);
        Eye head = view;
        SDL_zeroa(head.position);
        if (h->headset)
            vr_head_pointer(&h->input, &head);
        Suit suit = menu_suit(&h->input.menu);
        stereo_draw(&h->guest.capture, &view, width, height, &suit);
        menu_draw(&h->input, width, height, &view);
    } else {
        render_draw(&h->guest.capture, width, height);
        menu_draw(&h->input, width, height, NULL);
    }
    if (!render_save(path, width, height))
        fprintf(stderr, "%s: %s\n", path, SDL_GetError());
}

static void draw(Host *h)
{
    int width, height;
    bool ok, headset = vr_active() && vr_frame();
    static bool waiting;
    const char *path = SDL_GetAtomicPointer(&h->shot_path);
    SDL_GetWindowSizeInPixels(h->window, &width, &height);
    if (headset)
        vr_mirror(width, height);
    else {
        render_draw(&h->guest.capture, width, height);
        menu_draw(&h->input, width, height, NULL);
    }
    if (waiting == headset) // The headset sets the pace.
        SDL_GL_SetSwapInterval(waiting = !headset);
    if (path && (headset || h->input.menu.headset != HEADSET_ON)) {
        ok = headset ? vr_save(path) : render_save(path, width, height);
        if (!ok)
            fprintf(stderr, "%s: %s\n", path, SDL_GetError());
        SDL_SetAtomicPointer(&h->shot_path, NULL);
        SDL_SignalSemaphore(h->saved);
    }
    SDL_GL_SwapWindow(h->window);
}

static void window(Host *h)
{
    h->input.window = h->window;
    SDL_AtomicInt *original = &h->guest.capture.original;
    while (!SDL_GetAtomicInt(&h->finished)) {
        menu_finish(&h->input);
        for (SDL_Event e; SDL_PollEvent(&e);) {
            bool alt = e.type == SDL_EVENT_KEY_DOWN && (e.key.mod & SDL_KMOD_ALT) &&
                       !SDL_GetAtomicInt(&h->input.menu.paused);
            if (e.type == SDL_EVENT_QUIT)
                guest_quit(&h->guest);
            else if (alt && e.key.key == SDLK_RETURN)
                SDL_SetWindowFullscreen(h->window,
                                        !(SDL_GetWindowFlags(h->window) & SDL_WINDOW_FULLSCREEN));
            else if (alt && e.key.key == SDLK_G) {
                if (!e.key.repeat)
                    SDL_SetAtomicInt(original, !SDL_GetAtomicInt(original));
            } else
                input_event(&h->input, &e);
        }
        vr_switch(&h->input);
        draw(h);
    }
}

static void usage(void)
{
    puts("Usage: terranova [OPTION]... [GAME-DIRECTORY] [-- GAME-ARGUMENT...]\n"
         "Run Terra Nova: Strike Force Centauri from its installed files.\n\n"
         "  --cd FILE       ISO image of the CD (default: _ISO/TNF108.ISO)\n"
         "  --state-dir DIR   saved games and DOS settings (default: ~/.local/state/terranova)\n"
         "  --load-state FILE  resume a savestate at startup\n"
         "  --config-dir DIR  port settings (default: ~/.config/terranova)\n"
         "  --soundfont FILE  instruments for the music\n"
         "  -f, --fullscreen  start in full screen\n"
         "  --vr            start with a headset, through OpenXR. The menu can\n"
         "                  also turn it on, off or to auto\n"
         "  --original      start with the 3D view as the game draws it (Alt+G)\n"
         "  --headless      no window, and time that does not wait\n"
         "  --script FILE   play back input and save pictures\n"
         "  --trace         log files and calls\n"
         "  --show-paths    print paths and exit without starting the game\n"
         "  -h, --help      show this help\n"
         "  -v, --version   show the version");
}

/* The game's directory: the argument, $TERRANOVA_DATA, or where Steam puts it. */
static bool game_directory(char *out, size_t size, const char *path, const char **source)
{
    const char *base = getenv("XDG_DATA_HOME"), *between = "";
    if (!path) {
        *source = "XDG_DATA_HOME";
        if (!base || !absolute_path(base)) {
            *source = "default";
#ifdef _WIN32
            base = getenv("ProgramFiles(x86)");
#else
            base = getenv("HOME");
            between = "/.local/share";
#endif
        }
        if (!base || !absolute_path(base)) {
            fputs("No game directory given, and no home directory to look in\n", stderr);
            return false;
        }
    }
    int n = path ? snprintf(out, size, "%s", path)
                 : snprintf(out, size, "%s%s/Steam/steamapps/common/Terra Nova Strike Force Centauri",
                            base, between);
    if (n > 0 && n < (int)size)
        return true;
    fprintf(stderr, "Empty or too long path from %s\n", *source);
    return false;
}

static bool is_game(const char *path, void *user)
{
    (void)user;
    static Cd cd;
    char image[1100];
    snprintf(image, sizeof image, "%.1000s/_ISO/TNF108.ISO", path);
    bool found = cd_open(&cd, image);
    if (found)
        cd_close(&cd);
    return found;
}

static void show_path(FILE *out, const char *label, const char *path, const char *source)
{
    char *cwd = absolute_path(path) ? NULL : SDL_GetCurrentDirectory();
    fprintf(out, "%s: %s%s (%s)\n", label, cwd ? cwd : "", path, source);
    SDL_free(cwd);
}

static void report_system(void)
{
    int v = SDL_GetVersion();
    fprintf(stderr, "Terra Nova: Strike Force Centauri " TERRANOVA_VERSION " for %s\n", SDL_GetPlatform());
#ifndef _WIN32
    struct utsname system;
    if (!uname(&system))
        fprintf(stderr, "System: %s %s %s, %d CPUs, %d MiB RAM\n", system.sysname, system.release,
                system.machine, SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
#else
    fprintf(stderr, "System: %d CPUs, %d MiB RAM\n", SDL_GetNumLogicalCPUCores(),
            SDL_GetSystemRAM());
#endif
    fprintf(stderr, "SDL: %d.%d.%d (built with %d.%d.%d)\n", SDL_VERSIONNUM_MAJOR(v),
            SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v), SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
            SDL_MICRO_VERSION);
}

static void report_audio(const Sound *s)
{
    SDL_AudioSpec spec;
    int frames;
    if (!s->device || !SDL_GetAudioDeviceFormat(s->device, &spec, &frames))
        return;
    const char *name = SDL_GetAudioDeviceName(s->device);
    fprintf(stderr, "Audio: %s, %s, %d Hz, %d channels, %d frames\n", SDL_GetCurrentAudioDriver(),
            name ? name : "default", spec.freq, spec.channels, frames);
}

/* Before gamepad support we copied the installation's "joystick 3",
   which ignores both axes. Change just that digit in the saved copy. */
static bool upgrade_joystick(FILE *file)
{
    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;
    bool ok = true;
    while ((length = getline(&line, &capacity, file)) >= 0) {
        const char *space = " \t\r\n";
        char *name = strtok(line, space);
        char *value = strtok(NULL, space);
        if (name && !strcmp(name, "joystick") && value && !strcmp(value, "3")) {
            ok = !fseek(file, value - line - length, SEEK_CUR) && fputc('0', file) != EOF;
            break;
        }
    }
    free(line);
    return ok && !ferror(file);
}

/* On the first start, copy the settings of the installation and choose the
   devices that the host provides. */
static bool make_settings(Dos *dos)
{
    static const char path[] = "TNOVA/TN.CFG", *const names[] = {"midi_num ", "digi_num ",
                                                                 "joystick "};
    static const int cards[] = {12, 3, 0}; // General MIDI, Sound Blaster 16, standard joystick
    char host[1100];
    snprintf(host, sizeof host, "%s/%s", dos->saves, path);
    FILE *saved = fopen(host, "r+b");
    if (saved) {
        bool ok = upgrade_joystick(saved);
        if (fclose(saved))
            ok = false;
        if (!ok)
            perror(host);
        return ok;
    }
    if (errno != ENOENT) {
        perror(host);
        return false;
    }
    size_t size;
    char *text = (char *)dos_load(dos, "C:\\TNOVA\\TN.CFG", &size);
    if (!text) {
        fprintf(stderr, "%s: no game in this directory\n", dos->root);
        return false;
    }
    text[size] = 0;
    char out[4096];
    size_t n = 0;
    for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        const char *value = line;
        char changed[32];
        for (int i = 0; i < 3; i++)
            if (!strncmp(line, names[i], strlen(names[i]))) {
                snprintf(changed, sizeof changed, "%s%d", names[i], cards[i]);
                value = changed;
            }
        n += snprintf(out + n, sizeof out - n, "%s\r\n", value);
        if (n >= sizeof out)
            break;
    }
    free(text);
    return n < sizeof out && dos_save(dos, path, (const uint8_t *)out, n);
}

int main(int argc, char **argv)
{
    enum {
        CD = 256,
        VERSION,
        USER_DIRECTORY,
        LOAD_STATE,
        SOUNDFONT,
        RECORD,
        FULLSCREEN,
        HEADLESS,
        SCRIPT,
        TRACE,
        ORIGINAL,
        VR,
        PATHS,
        HELP
    };
    static const struct option options[] = {{"cd", 1, 0, CD},
                                            {"load-state", 1, 0, LOAD_STATE},
                                            {"state-dir", 1, 0, USER_DIRECTORY},
                                            {"config-dir", 1, 0, USER_DIRECTORY},
                                            {"version", 0, 0, VERSION},
                                            {"fullscreen", 0, 0, FULLSCREEN},
                                            {"headless", 0, 0, HEADLESS},
                                            {"script", 1, 0, SCRIPT},
                                            {"trace", 0, 0, TRACE},
                                            {"show-paths", 0, 0, PATHS},
                                            {"help", 0, 0, HELP},
                                            {"soundfont", 1, 0, SOUNDFONT},
                                            {"record", 1, 0, RECORD},
                                            {"original", 0, 0, ORIGINAL},
                                            {"vr", 0, 0, VR},
                                            {0}};
#ifdef _WIN32
    _set_fmode(_O_BINARY); // The files of the game and its saves hold bytes.
#endif
    if (argc > 1 && !strcmp(argv[1], WEAR_OPTION))
        return wear_report();
    static Host host;
    Host *h = &host;
    Dos *dos = &h->guest.dos;
    const char *cd = NULL, *script = NULL,
               *soundfont = getenv("TERRANOVA_SOUNDFONT");
    int given = 0;
    user_dirs_init("terranova");
    const char *record = NULL, *font_source = "TERRANOVA_SOUNDFONT";
    bool headless = false, fullscreen = false, paths = false;
    // Arguments behind "--" are for the game.
    int own = argc;
    for (int i = 1; i < argc && own == argc; i++)
        if (!strcmp(argv[i], "--"))
            own = i;
    for (int i = own + 1; i < argc; i++) {
        size_t n = strlen(h->arguments);
        snprintf(h->arguments + n, sizeof h->arguments - n, "%s%s", n ? " " : "", argv[i]);
    }
    for (int o; (o = getopt_long(own, argv, "fhv", options, &given)) != -1;) {
        switch (o) {
        case CD:
            cd = optarg;
            break;
        case USER_DIRECTORY: {
            char name[32];
            snprintf(name, sizeof name, "--%s", options[given].name);
            user_dirs_option(name, optarg);
        }
            break;
        case LOAD_STATE:
            h->load_state = optarg;
            break;
        case SOUNDFONT:
            soundfont = optarg;
            font_source = "--soundfont";
            break;
        case RECORD: // Raw samples of the game, for tests
            record = optarg;
            break;
        case FULLSCREEN:
        case 'f':
            fullscreen = true;
            break;
        case HEADLESS:
            headless = true;
            break;
        case VR:
            h->headset = true;
            break;
        case ORIGINAL:
            SDL_SetAtomicInt(&h->guest.capture.original, 1);
            break;
        case SCRIPT:
            script = optarg;
            break;
        case TRACE:
            h->guest.trace = true;
            break;
        case PATHS:
            paths = true;
            break;
        case VERSION:
        case 'v':
            puts("terranova " TERRANOVA_VERSION);
            return 0;
        case HELP:
        case 'h':
            usage();
            return 0;
        default:
            return 2;
        }
    }
    const char *data = optind < own ? argv[optind] : getenv("TERRANOVA_DATA");
    const char *root_source = optind < own ? "argument" : "TERRANOVA_DATA";
    char config_file[1100], usual[1100];
    if (optind == own && !paths && !cd) {
        const GameData wanted = {
            .title = "Terra Nova: Strike Force Centauri",
            .expected = "Choose the directory where the version from Steam or GOG is installed. "
                        "It has the file _ISO/TNF108.ISO.",
            .variable = "TERRANOVA_DATA",
            .settings = user_dir(USER_CONFIG),
            .key = "game",
            .fullscreen = fullscreen,
            .valid = is_game,
        };
        const char *ignored;
        const char *const places[] = {
            game_directory(usual, sizeof usual, NULL, &ignored) ? usual : NULL, NULL};
        SDL_SetAppMetadata("Terra Nova: Strike Force Centauri", TERRANOVA_VERSION, "terranova");
        if (!(data = game_data_find(&wanted, places, !headless)))
            return 1;
        root_source = "found";
    }
    const char *config = user_dir(USER_CONFIG), *state = user_dir(USER_STATE);
    if (!config || !state || !game_directory(dos->root, sizeof dos->root, data, &root_source)) {
        if (paths)
            user_dirs_show(stdout);
        return !paths;
    }
    if (SDL_strlcpy(dos->saves, state, sizeof dos->saves) >= sizeof dos->saves) {
        fprintf(stderr, "Too long path: %s\n", state);
        return 1;
    }
    char image[1100], settings[1100];
    snprintf(config_file, sizeof config_file, "%s/settings.conf", config);
    snprintf(image, sizeof image, "%s/_ISO/TNF108.ISO", dos->root);
    snprintf(settings, sizeof settings, "%s/TNOVA/TN.CFG", dos->saves);
#ifdef _WIN32
    char bundled[1100]; // The SoundFont that comes next to the program
    if (!soundfont) {
        snprintf(bundled, sizeof bundled, "%sGeneralUser-GS.sf2", SDL_GetBasePath());
        soundfont = bundled;
        font_source = "default";
    }
#endif
#ifdef SOUNDFONT_PATH
    if (!soundfont) {
        soundfont = SOUNDFONT_PATH;
        font_source = "default";
    }
#endif
    if (!paths)
        report_system();
    FILE *out = paths ? stdout : stderr;
    show_path(out, "Game data", dos->root, root_source);
    show_path(out, "CD image", cd ? cd : image, cd ? "--cd" : "game data");
    user_dirs_show(out);
    show_path(out, "DOS configuration", settings, "state");
    show_path(out, "Port configuration", config_file, "config");
    if (soundfont && *soundfont)
        show_path(out, "SoundFont", soundfont, font_source);
    else
        fputs("SoundFont: none\n", out);
    if (script)
        show_path(out, "Script", script, "--script");
    if (record)
        show_path(out, "Recording", record, "--record");
    if (paths)
        return 0;
    if (record && !(h->guest.sound.record = SDL_IOFromFile(record, "wb"))) {
        fprintf(stderr, "Recording: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_CreateDirectory(dos->saves)) {
        fprintf(stderr, "%s: %s\n", dos->saves, SDL_GetError());
        return 1;
    }
    if (headless) { // Shots need a window, but no screen.
#ifndef _WIN32 // Windows has no OpenGL there, so its window is just hidden.
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
#endif
        SDL_SetAtomicInt(&h->guest.capture.original, 1); // Until the script says "view 1"
    }
    SDL_SetAppMetadata("Terra Nova: Strike Force Centauri", TERRANOVA_VERSION, "terranova");
    if (!SDL_Init(headless ? SDL_INIT_VIDEO : SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    fprintf(stderr, "Video: %s, %s\n", SDL_GetCurrentVideoDriver(),
            headless     ? "headless"
            : h->headset ? "OpenXR"
                         : "desktop");
    if (!guest_init(&h->guest) || !cd_open(&h->guest.cd, cd ? cd : image) || !make_settings(dos) ||
        (script && !script_load(&h->script, script)))
        return 1;
    if (!sound_init(&h->guest.sound, !headless, soundfont))
        fprintf(stderr, "No sound: %s\n", SDL_GetError());
    else if (headless)
        fputs("Audio: disabled in headless mode\n", stderr);
    else
        report_audio(&h->guest.sound);
    h->guest.virtual_clock = headless;
    h->script.shot = shot;
    h->script.shot_user = h;
    h->guest.frame = frame;
    h->guest.frame_user = h;
    input_init(&h->input, &h->guest, config_file);
    if (h->headset) {
        h->input.menu.headset = HEADSET_ON;
        SDL_SetAtomicInt(&h->input.menu.wanted, HEADSET_ON);
    }
    h->input.menu.other_view = SDL_GetAtomicInt(&h->guest.capture.original);
    fullscreen |= h->input.menu.settings[FULL_SCREEN];
    if (!(h->headset && headless) && h->input.menu.settings[RENDERER])
        SDL_SetAtomicInt(&h->guest.capture.original, 1);
    fprintf(stderr, "3D view: %s\n",
            SDL_GetAtomicInt(&h->guest.capture.original) ? "original" : "enhanced");
    if (!headless)
        fputs("Port menu: Start / Guide / F12\n", stderr);
    if (headless)
        run(h);
    else {
        SDL_Thread *thread = NULL;
        h->result = 1;
        h->saved = SDL_CreateSemaphore(0);
        if (!open_window(h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                (fullscreen ? SDL_WINDOW_FULLSCREEN : 0)))
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
        else if (!h->headset || vr_open(&h->input))
            thread = SDL_CreateThread(run, "guest", h);
        if (thread)
            window(h);
        SDL_WaitThread(thread, NULL);
    }
    if (h->guest.trace)
        fprintf(stderr, "sound: %llu bytes, peak %d, %u MIDI messages\n",
                (unsigned long long)h->guest.sound.sent, h->guest.sound.peak,
                h->guest.sound.messages);
    free(h->input.menu.slots);
    close_window(h);
    if (h->saved) // SDL crashes on NULL on Windows, if it never made one.
        SDL_DestroySemaphore(h->saved);
    guest_destroy(&h->guest);
    cd_close(&h->guest.cd);
    SDL_Quit();
    return h->result < 0 ? 1 : h->result;
}
