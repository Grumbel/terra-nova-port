/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "input.h"

static GLuint texture;

static const struct {
    const char *title, *lines[11];
} help[] = {
    {"Movement",
     {"W / S     Forward / slow", "X         Back up", "A / D     Turn", "Z / C     Sidestep",
      "Shift     Run", "Space     Jump jets", "\x60         Crouch", "R / V     Look up / down",
      "Q / E     Look sideways", "F         Center view"}},
    {"Weapons",
     {"Aim with the mouse or", "hold LT and move the", "right stick.", "", "Left      Fire",
      "Right     Lock target", "T / Y     Prev / next", "1 - 4     Weapons",
      "5         Special gear", "I         Infrared", "+ / -     Zoom"}},
    {"Cockpit",
     {"Top strip   Compass", "Left panel  Squad", "Center      Tactical map",
      "Right       Weapon state", "", "D-pad weapon slots", "   Up          1", "   Left        2",
      "   Down        3", "   Right       4", "B key     Camera feeds"}},
    {"Squad",
     {"Hold LB for orders.", "D-pad up   Entire squad", "Left/down/right   1/2/3", "",
      "A    Follow me", "B    Hold fire", "X    Attack", "Y    Attack my target",
      "RT   Order at cursor", "RB   Attack at cursor", "Enter calls the dropship."}},
    {"Displays",
     {"M / Back  Large map", "LB + Back Objectives", "N         Center map", ", / .     Map zoom",
      "F9 - F11  Map layers", "F6        Mission layer", "B         Camera feeds",
      "G         Full view", "Tab       Toggle panels", "9 / 0     Panel pages",
      "H         Game help"}},
    {"Quarters",
     {"Use either stick to move", "the pointer in menus.", "A / RT    Click",
      "X         Right click", "Y         Enter", "B         Skip / cancel", "",
      "Save in your quarters.", "Click the locker at top", "left. You can leave the",
      "description empty."}},
    {"Shortcuts",
     {"F12 / F7  Port menu", "P         DOS pause", "O         Game options",
      "Esc       Skip video", "Ctrl+Esc  Abort mission", "Alt+X     Exit game", "",
      "Alt+Enter Full screen", "Alt+O     Switch 3D view", "Ctrl+F10  Free mouse",
      "Click to capture again."}},
    {"Headset",
     {"Look through the sight", "to aim. Look down at the", "panels to select them.", "",
      "Left grip  Squad orders", "Right grip Target lock", "RT         Fire / click",
      "LT + right stick   D-pad", "LT + menu  Map", "LT + R click  Port menu"}},
};
const int menu_topics = SDL_arraysize(help);

static const char *const labels[] = {
    [MAIN] = "PORT MENU",
    [CONTINUE] = "Continue",
    [SAVE] = "Save",
    [LOAD] = "Load",
    [GRAPHICS] = "Graphics",
    [SOUND] = "Sound",
    [CONTROLS] = "Controls",
    [HEADSET] = "Headset",
    [HELP] = "Help",
    [OPTIONS] = "Game options",
    [QUIT] = "Quit",
    [BACK] = "Back",
    [RESET] = "Reset controls",
    [RECENTER] = "Recenter",
    [RENDERER] = "3D view",
    [FULL_SCREEN] = "Full screen",
    [MUTE] = "Mute",
    [EFFECTS] = "Effects",
    [MUSIC] = "Music",
    [TURN] = "Turn speed",
    [PITCH] = "Look Y",
    [DEADZONE] = "Dead zone",
    [CURSOR] = "Cursor speed",
    [POINTER] = "Aim with",
    [SCALE] = "World size",
    [TOPIC] = "Topic",
};

static const char *const hints[][2] = {
    [CONTINUE] = {"Return to Terra Nova.", "Start or F12 also resumes."},
    [SAVE] = {"Save the current moment."},
    [LOAD] = {"Resume a saved moment."},
    [GRAPHICS] = {"Choose the original or", "enhanced 3D view."},
    [SOUND] = {"Set music and effects", "volume separately."},
    [CONTROLS] = {"Adjust both sticks and", "the speed of the cursor."},
    [HEADSET] = {"Adjust aim and the size", "of the world in VR."},
    [OPTIONS] = {"Send O to open or close", "the game's own options."},
    [HELP] = {"Keys, squad orders,", "displays and saving."},
    [QUIT] = {"Exit to the desktop.", "Unsaved progress is lost."},
    [FULL_SCREEN] = {"Alt+Enter also switches", "the window mode."},
    [RENDERER] = {"Enhanced draws the scene", "at window resolution."},
    [PITCH] = {"Vertical look with the", "right stick."},
    [DEADZONE] = {"Raise this if the suit", "moves by itself."},
    [TURN] = {"Horizontal response of", "the right stick."},
    [CURSOR] = {"100% moves one screen", "width per second."},
    [SCALE] = {"100% is six metres per", "terrain cell."},
    [POINTER] = {"Manual uses the mouse", "or gamepad to aim."},
    [RECENTER] = {"Face forward, then", "select to set the center."},
    [RESET] = {"Restore the four gamepad", "settings above."},
    [MUTE] = {"Silence both streams.", "Volume levels are kept."},
    [EFFECTS] = {"Includes speech and", "weapon sounds."},
    [MUSIC] = {"General MIDI music."},
    [BACK] = {"Return to the port menu."},
};

enum {
    INK = 0x08161d,
    PANEL = 0x0d222b,
    LINE = 0x28505b,
    AQUA = 0x75eddb,
    WHITE = 0xe9f3f5,
    MUTED = 0xa2c2ca,
    GOLD = 0xffc460
};

static void color(SDL_Renderer *r, int rgb)
{
    SDL_SetRenderDrawColor(r, rgb >> 16, rgb >> 8, rgb, 255);
}

static void box(SDL_Renderer *r, int x, int y, int w, int h, int rgb)
{
    color(r, rgb);
    SDL_RenderFillRect(r, &(SDL_FRect){x, y, w, h});
}

static void text(SDL_Renderer *r, int x, int y, int rgb, const char *line)
{
    color(r, rgb);
    SDL_RenderDebugText(r, x, y, line);
}

static void center(SDL_Renderer *r, int y, int rgb, const char *line)
{
    text(r, MENU_W / 2 - 4 * (int)strlen(line), y, rgb, line);
}

static void legend(SDL_Renderer *r, int x, const char *title, const char *const entries[][2])
{
    box(r, x, 58, 112, 249, INK);
    box(r, x, 58, 112, 2, AQUA);
    text(r, x + 7, 68, AQUA, title);
    for (int i = 0; i < 7; i++) {
        int y = 84 + 31 * i;
        box(r, x + 6, y, 100, 1, LINE);
        text(r, x + 6, y + 7, GOLD, entries[i][0]);
        text(r, x + 6, y + 18, WHITE, entries[i][1]);
    }
}

static void value_text(Input *in, MenuItem item, char out[24])
{
    static const char *const pointer[] = {"Head", "Right hand", "Manual"};
    static const char *const pitch[] = {"Inverted", "Off", "Normal"};
    if (item == TOPIC) {
        snprintf(out, 24, "< %s >", help[in->menu.topic].title);
        return;
    }
    if (item >= SETTING_COUNT) {
        SDL_strlcpy(out, item >= SAVE && item <= HELP ? ">" : "", 24);
        return;
    }
    int value = menu_value(in, item);
    const char *label = NULL;
    switch (item) {
    case RENDERER:
        label = value ? "Original" : "Enhanced";
        break;
    case FULL_SCREEN:
    case MUTE:
        label = value ? "On" : "Off";
        break;
    case PITCH:
        label = pitch[value + 1];
        break;
    case POINTER:
        label = pointer[value];
        break;
    default:
        break;
    }
    if (label)
        snprintf(out, 24, "< %s >", label);
    else
        snprintf(out, 24, "< %d%% >", value);
}

bool menu_left_arrow(Input *in, MenuItem item, float x)
{
    char value[24];
    value_text(in, item, value);
    int left = MENU_RIGHT - 12 - (int)strlen(value) * 8;
    return value[0] == '<' && x >= left - 5 && x <= left + 14;
}

static void panel(Input *in, SDL_Renderer *r)
{
    Menu *m = &in->menu;
    box(r, MENU_X, 58, MENU_RIGHT - MENU_X, 249, PANEL);
    box(r, MENU_X, 58, MENU_RIGHT - MENU_X, 2, GOLD);
    text(r, MENU_X + 10, 68, GOLD, labels[m->page]);
    text(r, MENU_RIGHT - 58, 68, MUTED, "PAUSED");
    box(r, MENU_X + 8, 82, MENU_RIGHT - MENU_X - 16, 1, LINE);
    for (int i = 0; i < m->count; i++) {
        int y = FIRST_ROW + i * ROW_HEIGHT;
        MenuItem item = m->items[i];
        bool active = m->row == i;
        if (active)
            box(r, MENU_X + 5, y, MENU_RIGHT - MENU_X - 10, ROW_HEIGHT - 2, GOLD);
        text(r, MENU_X + 12, y + 5, active ? INK : WHITE, labels[item]);
        char value[24];
        value_text(in, item, value);
        text(r, MENU_RIGHT - 12 - (int)strlen(value) * 8, y + 5, active ? INK : AQUA, value);
    }
    if (m->page == HELP) {
        box(r, MENU_X + 8, 137, MENU_RIGHT - MENU_X - 16, 1, LINE);
        for (int i = 0; i < 11 && help[m->topic].lines[i]; i++)
            text(r, MENU_X + 12, 146 + i * 14, WHITE, help[m->topic].lines[i]);
    } else if (m->count <= 9) {
        MenuItem item = m->items[m->row];
        box(r, MENU_X + 8, 274, MENU_RIGHT - MENU_X - 16, 1, LINE);
        for (int i = 0; i < 2 && hints[item][i]; i++)
            center(r, 282 + i * 12, MUTED, hints[item][i]);
    }
}

static void slots(Input *in, SDL_Renderer *r)
{
    Menu *m = &in->menu;
    box(r, 24, 58, 432, 249, PANEL);
    box(r, 24, 58, 432, 2, GOLD);
    text(r, 36, 68, GOLD, m->page == SAVE ? "SAVE" : "LOAD");
    text(r, 280, 68, AQUA, "PREVIEW");
    box(r, 32, 82, 416, 1, LINE);
    if (!m->slot_count)
        text(r, 280, 144, MUTED, "No savestates yet");
    for (int i = 0; i < SLOT_ROWS && i + m->first < m->count; i++) {
        int row = m->first + i, y = FIRST_ROW + i * ROW_HEIGHT;
        const Slot *slot = menu_slot(m, row);
        const char *label = slot ? slot->label : row == m->count - 1 ? "Back" : "New save";
        bool active = m->row == row;
        if (active)
            box(r, SLOT_LEFT, y, SLOT_RIGHT - SLOT_LEFT, ROW_HEIGHT - 2, GOLD);
        char line[27];
        SDL_strlcpy(line, label, sizeof line);
        text(r, SLOT_LEFT + 6, y + 5, active ? INK : WHITE, line);
    }
    const Slot *slot = menu_slot(m, m->row);
    if (slot) {
        char path[STATE_PATH], line[32];
        state_path(path, in->guest->dos.saves, slot->number);
        Preview preview;
        if (state_preview(path, &preview)) {
            SDL_Surface *surface = SDL_CreateSurfaceFrom(
                PREVIEW_W, PREVIEW_H, SDL_PIXELFORMAT_RGB24, preview.rgb, PREVIEW_W * 3);
            SDL_Texture *image = surface ? SDL_CreateTextureFromSurface(r, surface) : NULL;
            if (image) {
                box(r, 279, 90, 162, 122, LINE);
                SDL_RenderTexture(r, image, NULL, &(SDL_FRect){280, 91, PREVIEW_W, PREVIEW_H});
                SDL_DestroyTexture(image);
            }
            SDL_DestroySurface(surface);
        } else
            text(r, 280, 144, MUTED, "Preview unavailable");
        snprintf(line, sizeof line, "STATE %03u", slot->number);
        text(r, 280, 223, AQUA, line);
    }
    if (m->count > SLOT_ROWS) {
        char line[40];
        snprintf(line, sizeof line, "%d / %d", m->row + 1, m->count);
        text(r, 38, 291, MUTED, line);
    }
}

/* The same bitmap goes to the desktop and both eyes. */
static bool paint(Input *in)
{
    static const char *const suit[][2] = {
        {"L stick", "Walk / strafe"},
        {"L stick click", "Run"},
        {"R stick", "Turn / look"},
        {"R stick click", "Center view"},
        {"A", "Jump jets"},
        {"B", "Crouch"},
        {"Back", "Map"},
    };
    static const char *const combat[][2] = {
        {"LT + R stick", "Aim cursor"}, {"RT", "Fire"},          {"RB", "Lock target"},
        {"Y", "Next target"},           {"D-pad", "Weapon 1-4"}, {"X", "Special gear"},
        {"Hold LB", "Squad orders"},
    };
    SDL_Surface *surface = SDL_CreateSurface(MENU_W, MENU_H, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        return false;
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surface);
    if (!r) {
        SDL_DestroySurface(surface);
        return false;
    }
    SDL_SetRenderDrawColor(r, 0, 0, 0, 90);
    SDL_RenderClear(r);
    box(r, 126, 8, 228, 44, INK);
    SDL_SetRenderScale(r, 2, 2);
    text(r, 80, 7, WHITE, "TERRA NOVA");
    SDL_SetRenderScale(r, 1, 1);
    center(r, 36, AQUA, "STRIKE FORCE CENTAURI");
    for (int i = 0; i < 3; i++) {
        box(r, 134 + i * 6, 16, 3, 10, AQUA);
        box(r, 331 + i * 6, 16, 3, 10, AQUA);
    }
    if (in->menu.page == SAVE || in->menu.page == LOAD)
        slots(in, r);
    else {
        legend(r, 7, "MOVEMENT", suit);
        legend(r, 361, "COMBAT", combat);
        panel(in, r);
    }
    box(r, 7, 314, 466, 30, INK);
    if (*in->menu.message)
        center(r, 325, GOLD, in->menu.message);
    else if (menu_slot(&in->menu, in->menu.row) &&
             (in->menu.page == SAVE || in->menu.page == LOAD))
        center(r, 325, AQUA, "X/Del Remove   A/Enter Select   B/Esc Back");
    else
        center(r, 325, AQUA, "Up/Down Move  Left/Right Set  A/Enter Select  B/Esc Back");
    SDL_DestroyRenderer(r);
    SDL_FlipSurface(surface, SDL_FLIP_VERTICAL);
    if (!texture)
        glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                    in->menu.headset ? GL_LINEAR : GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, MENU_W, MENU_H, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 surface->pixels);
    SDL_DestroySurface(surface);
    return true;
}

/* Read the clean game image once, before drawing the Save page. */
void menu_picture(Menu *m, int width, int height)
{
    if (!m->open || m->page != SAVE || m->pictured)
        return;
    int w = SDL_min(width, height * 4 / 3), h = SDL_min(height, width * 3 / 4);
    SDL_Surface *pixels = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!pixels)
        return;
    glReadPixels((width - w) / 2, (height - h) / 2, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                 pixels->pixels);
    SDL_Surface *out = SDL_CreateSurfaceFrom(PREVIEW_W, PREVIEW_H, SDL_PIXELFORMAT_RGB24,
                                             m->picture.rgb, PREVIEW_W * 3);
    m->pictured = out && SDL_FlipSurface(pixels, SDL_FLIP_VERTICAL) &&
                  SDL_BlitSurfaceScaled(pixels, NULL, out, NULL, SDL_SCALEMODE_LINEAR);
    SDL_DestroySurface(out);
    SDL_DestroySurface(pixels);
}

float menu_scale(int width, int height)
{
    float scale = SDL_min((float)width / MENU_W, (float)height / MENU_H);
    return scale >= 2 ? SDL_floorf(scale) : scale;
}

void menu_draw(Input *in, int width, int height, const Eye *head, const Eye *eye)
{
    if (!in->menu.open || width <= 0 || height <= 0)
        return;
    if (!eye)
        menu_picture(&in->menu, width, height);
    if (in->menu.dirty || !texture) {
        if (!paint(in)) {
            fprintf(stderr, "Port menu: %s\n", SDL_GetError());
            menu_resume(in);
            return;
        }
        in->menu.dirty = false;
    }
    glViewport(0, 0, width, height);
    if (eye)
        stereo_overlay(head, eye, texture, (float)MENU_W / MENU_H);
    else {
        float scale = menu_scale(width, height);
        float x = MENU_W * scale / width, y = MENU_H * scale / height;
        const float corners[4][4] = {{-x, -y, 0, 1}, {x, -y, 0, 1}, {-x, y, 0, 1}, {x, y, 0, 1}};
        render_texture(texture, corners);
    }
}

void menu_quit(void)
{
    glDeleteTextures(1, &texture);
    texture = 0;
}
