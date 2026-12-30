/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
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
     {"Hold RB for orders.", "D-pad up   Entire squad", "Left/down/right   1/2/3", "",
      "A    Follow me", "B    Hold fire", "X    Attack", "Y    Attack my target",
      "RT   Order at cursor", "LB   Attack at cursor", "Enter calls the dropship."}},
    {"Displays",
     {"M / Back  Large map", "RB + Back Objectives", "N         Center map", ", / .     Map zoom",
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
      "Alt+Enter Full screen", "Alt+G     Switch 3D view", "Ctrl+F10  Free mouse",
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
    [SWITCH] = "VR headset",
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
    [STYLE] = "Suit style",
    [COCKPIT] = "Cockpit size",
    [TOPIC] = "Topic",
};

static const char *const hints[][2] = {
    [CONTINUE] = {"Return to Terra Nova.", "Start or F12 also resumes."},
    [SAVE] = {"Save the current moment."},
    [LOAD] = {"Resume a saved moment."},
    [GRAPHICS] = {"3D view, full screen and", "the VR headset."},
    [SOUND] = {"Set music and effects", "volume separately."},
    [CONTROLS] = {"Adjust both sticks and", "the speed of the cursor."},
    [HEADSET] = {"Adjust aim, the style of", "the suit and sizes."},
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
    [STYLE] = {"A helmet faces ahead or", "turns with your head."},
    [COCKPIT] = {"30% is a real helmet.", "Larger is less tight."},
    [POINTER] = {"Manual uses the mouse", "or gamepad to aim."},
    [SWITCH] = {"Auto uses the window", "while you take it off."},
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

static void disk(SDL_Renderer *r, int x, int y, int radius, int rgb)
{
    for (int i = -radius; i <= radius; i++) {
        int half = SDL_roundf(SDL_sqrtf(radius * radius - i * i));
        box(r, x - half, y + i, 2 * half + 1, 1, rgb);
    }
}

/* SDL supplies physical button labels. Draw them in the same pixel grid
   as the font, including on controllers with shapes instead of letters. */
static void face(SDL_Renderer *r, SDL_Gamepad *pad, int button, int x, int y)
{
    static const int colors[] = {0x82e6a8, 0xff867a, 0x7bbaff, GOLD};
    SDL_GamepadButtonLabel label =
        pad ? SDL_GetGamepadButtonLabel(pad, button) : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    if (!label)
        label = SDL_GAMEPAD_BUTTON_LABEL_A + button;
    int rgb = label >= SDL_GAMEPAD_BUTTON_LABEL_CROSS ? colors[button]
                                                      : colors[label - SDL_GAMEPAD_BUTTON_LABEL_A];
    disk(r, x, y + 1, 7, LINE);
    disk(r, x, y, 7, rgb);
    color(r, INK);
    switch (label) {
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        SDL_RenderLine(r, x - 3, y - 3, x + 3, y + 3);
        SDL_RenderLine(r, x - 3, y + 3, x + 3, y - 3);
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
        disk(r, x, y, 4, INK);
        disk(r, x, y, 3, rgb);
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
        SDL_RenderRect(r, &(SDL_FRect){x - 3, y - 3, 7, 7});
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        SDL_RenderLines(r, (SDL_FPoint[]){{x, y - 4}, {x - 4, y + 3}, {x + 4, y + 3}, {x, y - 4}},
                        4);
        break;
    default:
        text(r, x - 3, y - 3, INK, (char[]){"ABXY"[label - SDL_GAMEPAD_BUTTON_LABEL_A], 0});
    }
}

enum {
    LEFT_STICK = 10,
    RIGHT_STICK,
    LEFT_CLICK,
    RIGHT_CLICK,
    MAP_BUTTON,
    AIM,
    FIRE_BUTTON,
    LOCK_BUTTON,
    WEAPONS,
    ORDERS
};

static void stick(SDL_Renderer *r, int x, int y, const char *name)
{
    disk(r, x, y, 7, AQUA);
    disk(r, x, y, 6, LINE);
    text(r, x - 3, y - 3, WHITE, name);
}

static void glyph(SDL_Renderer *r, SDL_Gamepad *pad, int x, int y, int button)
{
    if (button < 4)
        face(r, pad, button, x, y);
    else if (button <= RIGHT_CLICK) {
        stick(r, x, y, button == LEFT_STICK || button == LEFT_CLICK ? "L" : "R");
        if (button >= LEFT_CLICK)
            text(r, x + 13, y - 3, GOLD, "Click");
    } else if (button == MAP_BUTTON) {
        color(r, AQUA);
        SDL_RenderRect(r, &(SDL_FRect){x - 7, y - 5, 10, 8});
        box(r, x - 3, y - 2, 10, 8, INK);
        color(r, AQUA);
        SDL_RenderRect(r, &(SDL_FRect){x - 3, y - 2, 10, 8});
        text(r, x + 13, y - 3, GOLD, "Back");
    } else if (button == WEAPONS) {
        box(r, x - 7, y - 2, 15, 5, AQUA);
        box(r, x - 2, y - 7, 5, 15, AQUA);
        box(r, x - 1, y - 1, 3, 3, LINE);
    } else {
        const char *name = button == AIM           ? "LT"
                           : button == FIRE_BUTTON ? "RT"
                           : button == LOCK_BUTTON ? "LB"
                                                   : "RB";
        int h = button == AIM || button == FIRE_BUTTON ? 14 : 11;
        box(r, x - 7, y - h / 2, 17, h, AQUA);
        box(r, x - 9, y - h / 2 + 2, 21, h - 4, AQUA);
        text(r, x - 6, y - 3, INK, name);
        if (button == ORDERS)
            text(r, x + 16, y - 3, GOLD, "Hold");
        if (button == AIM) {
            text(r, x + 16, y - 3, GOLD, "+");
            stick(r, x + 35, y, "R");
        }
    }
}

typedef struct {
    int button;
    const char *action;
} Binding;

static void legend(SDL_Renderer *r, SDL_Gamepad *pad, int x, const char *title,
                   const Binding *entries)
{
    box(r, x, 58, 112, 249, INK);
    box(r, x, 58, 112, 2, AQUA);
    text(r, x + 6, 68, AQUA, title);
    for (int i = 0; i < 7; i++) {
        int y = 82 + 32 * i;
        box(r, x + 5, y, 102, 1, LINE);
        glyph(r, pad, x + 14, y + 10, entries[i].button);
        text(r, x + 5, y + 21, WHITE, entries[i].action);
    }
}

static void value_text(Input *in, MenuItem item, char out[24])
{
    static const char *const pointer[] = {"Head", "Right hand", "Manual"};
    static const char *const style[] = {"Cockpit", "Helmet", "On head", "No helmet"};
    static const char *const mode[] = {"Off", "On", "Auto"};
    static const char *const pitch[] = {"Inverted", "Off", "Normal"};
    if (item == TOPIC) {
        snprintf(out, 24, "< %s >", help[in->menu.topic].title);
        return;
    }
    if (item == SWITCH) {
        snprintf(out, 24, "< %s >", mode[in->menu.headset]);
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
    case STYLE:
        label = style[value];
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

/* Keep the 480x360 panel centered. Extend the transparent margins on
   desktop so the two legends stay at the edges even in very wide windows. */
static bool paint(Input *in, int width)
{
    static const Binding suit[] = {{LEFT_STICK, "Walk / strafe"},
                                   {LEFT_CLICK, "Run"},
                                   {RIGHT_STICK, "Turn / look"},
                                   {RIGHT_CLICK, "Center view"},
                                   {SDL_GAMEPAD_BUTTON_SOUTH, "Jump jets"},
                                   {SDL_GAMEPAD_BUTTON_EAST, "Crouch"},
                                   {MAP_BUTTON, "Map"}};
    static const Binding combat[] = {
        {AIM, "Aim cursor"},          {FIRE_BUTTON, "Fire"},
        {LOCK_BUTTON, "Lock target"}, {SDL_GAMEPAD_BUTTON_NORTH, "Next target"},
        {WEAPONS, "Weapon 1-4"},      {SDL_GAMEPAD_BUTTON_WEST, "Special gear"},
        {ORDERS, "Squad orders"}};
    Menu *m = &in->menu;
    SDL_Gamepad *pad = m->pad ? SDL_GetGamepadFromID(m->pad) : NULL;
    bool states = m->page == SAVE || m->page == LOAD;
    SDL_Surface *surface = SDL_CreateSurface(width, MENU_H, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        return false;
    SDL_Renderer *r = SDL_CreateSoftwareRenderer(surface);
    if (!r) {
        SDL_DestroySurface(surface);
        return false;
    }
    SDL_SetRenderDrawColor(r, 0, 0, 0, 90);
    SDL_RenderClear(r);
    if (!states) {
        legend(r, pad, 0, "MOVEMENT", suit);
        legend(r, pad, width - 112, "COMBAT", combat);
    }
    box(r, (width - 228) / 2, 8, 228, 44, INK);
    SDL_SetRenderScale(r, 2, 2);
    text(r, width / 4 - 40, 7, WHITE, "TERRA NOVA");
    SDL_SetRenderScale(r, 1, 1);
    SDL_SetRenderViewport(r, &(SDL_Rect){(width - MENU_W) / 2, 0, MENU_W, MENU_H});
    center(r, 36, AQUA, "STRIKE FORCE CENTAURI");
    for (int i = 0; i < 3; i++) {
        box(r, 134 + i * 6, 16, 3, 10, AQUA);
        box(r, 331 + i * 6, 16, 3, 10, AQUA);
    }
    if (states)
        slots(in, r);
    else
        panel(in, r);
    box(r, 7, 314, 466, 30, INK);
    if (*m->message)
        center(r, 325, GOLD, m->message);
    else {
        if (states && menu_slot(m, m->row)) {
            face(r, pad, SDL_GAMEPAD_BUTTON_WEST, 52, 329);
            text(r, 65, 325, AQUA, "/ Del  Remove");
        } else
            text(r, 21, 325, AQUA, states ? "Up/Down Move" : "Up/Down Move   L/R Set");
        face(r, pad, SDL_GAMEPAD_BUTTON_SOUTH, 232, 329);
        text(r, 245, 325, WHITE, "/ Enter Select");
        face(r, pad, SDL_GAMEPAD_BUTTON_EAST, 367, 329);
        text(r, 380, 325, WHITE, "/ Esc Back");
    }
    SDL_DestroyRenderer(r);
    SDL_FlipSurface(surface, SDL_FLIP_VERTICAL);
    if (!texture)
        glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, MENU_H, 0, GL_RGBA, GL_UNSIGNED_BYTE,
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

void menu_draw(Input *in, int width, int height, const Eye *eye)
{
    if (!in->menu.open || width <= 0 || height <= 0)
        return;
    static int painted;
    float scale = menu_scale(width, height);
    int logical = eye ? MENU_W : SDL_max(MENU_W, (int)SDL_roundf(width / scale));
    if (!eye)
        menu_picture(&in->menu, width, height);
    if (in->menu.dirty || !texture || painted != logical) {
        if (!paint(in, logical)) {
            fprintf(stderr, "Port menu: %s\n", SDL_GetError());
            menu_resume(in);
            return;
        }
        painted = logical;
        in->menu.dirty = false;
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, eye ? GL_LINEAR : GL_NEAREST);
    glViewport(0, 0, width, height);
    if (eye)
        stereo_overlay(eye, texture, (float)MENU_W / MENU_H);
    else {
        float x = 1, y = MENU_H * scale / height;
        const float corners[4][4] = {{-x, -y, 0, 1}, {x, -y, 0, 1}, {-x, y, 0, 1}, {x, y, 0, 1}};
        render_texture(texture, corners);
    }
}

void menu_quit(void)
{
    glDeleteTextures(1, &texture);
    texture = 0;
}
