/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "guest.h"
#include "input.h"
#include "script.h"
#include <errno.h>
#include <getopt.h>
#include <stdlib.h>
#include <sys/stat.h>

typedef struct {
    Guest guest;
    Script script;
    Input input;
    char arguments[128];
    int result;
    SDL_AtomicInt finished;
} Host;

static void frame(Guest *g, void *user)
{
    Host *h = user;
    script_run(&h->script, g, &h->input.gamepad);
    gamepad_update(&h->input.gamepad);
}

static int SDLCALL run(void *user)
{
    Host *h = user;
    h->result = guest_run(&h->guest, "C:\\TNOVA\\__FF.EXE", h->arguments);
    SDL_SetAtomicInt(&h->finished, 1);
    return 0;
}

static void draw(SDL_Renderer *renderer, SDL_Texture **texture, Video *v, unsigned *serial)
{
    SDL_LockMutex(v->lock);
    const Picture *p = &v->picture;
    if (*serial != v->serial && p->width) {
        *serial = v->serial;
        if (!*texture || (*texture)->w != p->width || (*texture)->h != p->height) {
            SDL_DestroyTexture(*texture);
            *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, p->width, p->height);
        }
        uint32_t colors[256];
        for (int i = 0; i < 256; i++) {
            const uint8_t *c = p->palette + 3 * i;
            colors[i] = (c[0] << 2 | c[0] >> 4) << 16 | (c[1] << 2 | c[1] >> 4) << 8 |
                        (c[2] << 2 | c[2] >> 4);
        }
        void *pixels;
        int pitch;
        if (*texture && SDL_LockTexture(*texture, NULL, &pixels, &pitch)) {
            for (int y = 0; y < p->height; y++) {
                uint32_t *out = (uint32_t *)((uint8_t *)pixels + y * pitch);
                for (int x = 0; x < p->width; x++)
                    out[x] = colors[p->pixels[y * p->width + x]];
            }
            SDL_UnlockTexture(*texture);
        }
    }
    SDL_UnlockMutex(v->lock);
    int width, height;
    SDL_GetRenderOutputSize(renderer, &width, &height);
    float w = SDL_min(width, height * 4 / 3), h = SDL_min(height, width * 3 / 4);
    SDL_RenderClear(renderer);
    if (*texture)
        SDL_RenderTexture(renderer, *texture, NULL,
                          &(SDL_FRect){(width - w) / 2, (height - h) / 2, w, h});
    SDL_RenderPresent(renderer);
}

static bool window(Host *h, bool fullscreen)
{
    SDL_Window *window;
    SDL_Renderer *renderer;
    if (!SDL_CreateWindowAndRenderer("Terra Nova: Strike Force Centauri", 1280, 960,
                                     SDL_WINDOW_RESIZABLE | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0),
                                     &window, &renderer))
        return false;
    SDL_SetRenderVSync(renderer, 1);
    h->input.window = window;
    SDL_Texture *texture = NULL;
    unsigned serial = 0;
    while (!SDL_GetAtomicInt(&h->finished)) {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            if (e.type == SDL_EVENT_QUIT)
                guest_quit(&h->guest);
            else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_RETURN &&
                     (e.key.mod & SDL_KMOD_ALT))
                SDL_SetWindowFullscreen(window,
                                        !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
            else
                input_event(&h->input, &e);
        }
        draw(renderer, &texture, &h->guest.video, &serial);
    }
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return true;
}

static void usage(void)
{
    puts("Usage: terranova [OPTION]... [GAME-DIRECTORY] [-- GAME-ARGUMENT...]\n"
         "Run Terra Nova: Strike Force Centauri from its installed files.\n\n"
         "  --cd FILE       ISO image of the CD (default: _ISO/TNF108.ISO)\n"
         "  --saves DIR     directory for saved games and settings\n"
         "  --soundfont FILE  instruments for the music\n"
         "  --fullscreen    start in full screen\n"
         "  --headless      no window, and time that does not wait\n"
         "  --script FILE   play back input and save pictures\n"
         "  --trace         log files and calls\n"
         "  --help          show this help");
}

static bool default_directory(char *out, size_t size, const char *variable, const char *fallback,
                              const char *name)
{
    const char *base = getenv(variable), *home = getenv("HOME");
    int n;
    if (base && *base == '/')
        n = snprintf(out, size, "%s/%s", base, name);
    else
        n = snprintf(out, size, "%s/%s/%s", home ? home : ".", fallback, name);
    return n < (int)size;
}

/* On the first start, copy the settings of the installation and choose the
   devices that the host provides. */
static bool make_settings(Dos *dos)
{
    static const char path[] = "TNOVA/TN.CFG", *const names[] = {"midi_num ", "digi_num ", "joystick "};
    static const int cards[] = {12, 3, 0}; // General MIDI, Sound Blaster 16, standard joystick
    char host[1100];
    struct stat info;
    snprintf(host, sizeof host, "%s/%s", dos->saves, path);
    if (!stat(host, &info))
        return true;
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

static bool make_directories(const char *path)
{
    char part[1024];
    snprintf(part, sizeof part, "%s", path);
    for (char *p = part + 1; (p = strchr(p, '/')); p++) {
        *p = 0;
        if (mkdir(part, 0777) && errno != EEXIST)
            return false;
        *p = '/';
    }
    return !mkdir(part, 0777) || errno == EEXIST;
}

int main(int argc, char **argv)
{
    enum { CD = 256, SAVES, SOUNDFONT, RECORD, FULLSCREEN, HEADLESS, SCRIPT, TRACE, HELP };
    static const struct option options[] = {
        {"cd", 1, 0, CD},         {"saves", 1, 0, SAVES}, {"fullscreen", 0, 0, FULLSCREEN},
        {"headless", 0, 0, HEADLESS}, {"script", 1, 0, SCRIPT}, {"trace", 0, 0, TRACE},
        {"help", 0, 0, HELP},     {"soundfont", 1, 0, SOUNDFONT}, {"record", 1, 0, RECORD},
        {0}};
    static Host host;
    Host *h = &host;
    Dos *dos = &h->guest.dos;
    const char *cd = NULL, *script = NULL, *saves = NULL, *soundfont = getenv("TERRANOVA_SOUNDFONT");
    bool headless = false, fullscreen = false;
    // Arguments behind "--" are for the game.
    int own = argc;
    for (int i = 1; i < argc && own == argc; i++)
        if (!strcmp(argv[i], "--"))
            own = i;
    for (int i = own + 1; i < argc; i++) {
        size_t n = strlen(h->arguments);
        snprintf(h->arguments + n, sizeof h->arguments - n, "%s%s", n ? " " : "", argv[i]);
    }
    for (int o; (o = getopt_long(own, argv, "", options, NULL)) != -1;) {
        switch (o) {
        case CD:
            cd = optarg;
            break;
        case SAVES:
            saves = optarg;
            break;
        case SOUNDFONT:
            soundfont = optarg;
            break;
        case RECORD: // Raw samples of the game, for tests
            h->guest.sound.record = SDL_IOFromFile(optarg, "wb");
            break;
        case FULLSCREEN:
            fullscreen = true;
            break;
        case HEADLESS:
            headless = true;
            break;
        case SCRIPT:
            script = optarg;
            break;
        case TRACE:
            h->guest.trace = true;
            break;
        case HELP:
            usage();
            return 0;
        default:
            return 2;
        }
    }
    if (optind < own)
        snprintf(dos->root, sizeof dos->root, "%s", argv[optind]);
    else if (getenv("TERRANOVA_DATA"))
        snprintf(dos->root, sizeof dos->root, "%s", getenv("TERRANOVA_DATA"));
    else
        default_directory(dos->root, sizeof dos->root, "XDG_DATA_HOME", ".local/share",
                          "Steam/steamapps/common/Terra Nova Strike Force Centauri");
    if (saves)
        snprintf(dos->saves, sizeof dos->saves, "%s", saves);
    else if (!default_directory(dos->saves, sizeof dos->saves, "XDG_STATE_HOME", ".local/state",
                                "terranova"))
        return 1;
    char image[1100];
    snprintf(image, sizeof image, "%s/_ISO/TNF108.ISO", dos->root);
    if (!make_directories(dos->saves)) {
        perror(dos->saves);
        return 1;
    }
    if (!SDL_Init(headless ? 0 : SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    if (!guest_init(&h->guest) || !cd_open(&h->guest.cd, cd ? cd : image) ||
        !make_settings(dos) || (script && !script_load(&h->script, script)))
        return 1;
#ifdef SOUNDFONT_PATH
    soundfont = soundfont ? soundfont : SOUNDFONT_PATH;
#endif
    if (!sound_init(&h->guest.sound, !headless, soundfont))
        fprintf(stderr, "No sound: %s\n", SDL_GetError());
    h->guest.virtual_clock = headless;
    h->guest.frame = frame;
    h->guest.frame_user = h;
    h->input.guest = h->input.gamepad.guest = &h->guest;
    if (headless)
        run(h);
    else {
        SDL_Thread *thread = SDL_CreateThread(run, "guest", h);
        if (!thread || !window(h, fullscreen)) {
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
            guest_quit(&h->guest);
            h->result = 1;
        }
        SDL_WaitThread(thread, NULL);
    }
    if (h->guest.trace)
        fprintf(stderr, "sound: %llu bytes, peak %d, %u MIDI messages\n",
                (unsigned long long)h->guest.sound.sent, h->guest.sound.peak,
                h->guest.sound.messages);
    guest_destroy(&h->guest);
    cd_close(&h->guest.cd);
    SDL_Quit();
    return h->result < 0 ? 1 : h->result;
}
