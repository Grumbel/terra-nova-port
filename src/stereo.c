/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "stereo.h"
#include "cockpit.h"
#include <math.h>

static const float meters_per_cell = 6;   // Fine terrain grid, see docs/assets.md
static const float cockpit_distance = 10; // The aim is far away, too.
static const float screen_distance = 3, screen_width = 3.4f;
static const float menu_distance = 1.5f, menu_width = 1.9f;
static const float lens = 1.1f, pixel_aspect = 1.2f; // Of the game, see capture.c

static struct {
    const Frame *frame;
    bool world; // The scene is around the player
    GLuint panel;
    bool helmet;
    float axes[3][3];
    Eye head; // In the room
    /* The suit: position in cells and heading as the direction in front of it.
       The game draws fewer frames than the headset, so move from the last one
       to the newest. */
    float position[3], front[2], last_position[3], last_front[2];
    uint64_t arrived, interval;
    float now_position[3], now_front[2]; // The same for both eyes
    /* The picture in the room: top left corner, and its edges */
    float corner[3], across[3], down[3];
} st;

static float dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* From the room to the world, whose axes are row, minus height and column */
static void to_world(const float front[2], const float *v, float out[3])
{
    out[0] = v[0] * front[1] - v[2] * front[0];
    out[1] = -v[1];
    out[2] = -v[0] * front[0] - v[2] * front[1];
}

static float progress(void)
{
    uint64_t passed = SDL_GetTicksNS() - st.arrived;
    return st.interval && passed < st.interval ? (float)passed / st.interval : 1;
}

static void suit(float position[3], float front[2])
{
    float t = progress();
    for (int i = 0; i < 3; i++)
        position[i] = st.last_position[i] + (st.position[i] - st.last_position[i]) * t;
    for (int i = 0; i < 2; i++)
        front[i] = st.last_front[i] + (st.front[i] - st.last_front[i]) * t;
    float length = hypotf(front[0], front[1]);
    front[0] /= length;
    front[1] /= length;
}

static void move_suit(const Scene *s, bool was_there)
{
    float position[3], front[2] = {s->camera[0][2], s->camera[2][2]}, distance = 0;
    float length = hypotf(front[0], front[1]);
    uint64_t now = SDL_GetTicksNS();
    if (length <= 0)
        return;
    front[0] /= length;
    front[1] /= length;
    if (was_there)
        suit(st.last_position, st.last_front);
    memcpy(position, s->position, sizeof position);
    for (int i = 0; i < 3; i++)
        distance = fmaxf(distance, fabsf(position[i] - st.last_position[i]));
    float turned = front[0] * st.last_front[0] + front[1] * st.last_front[1];
    memcpy(st.position, position, sizeof position);
    memcpy(st.front, front, sizeof front);
    if (!was_there || distance > 5 || turned < 0.7f) { // Another place
        memcpy(st.last_position, position, sizeof position);
        memcpy(st.last_front, front, sizeof front);
    }
    st.interval = SDL_min(now - st.arrived, 100 * SDL_NS_PER_MS);
    st.arrived = now;
}

/* The interface surrounds the view of the game, where the lens without zoom
   puts each pixel. */
static void place_cockpit(const Frame *f)
{
    const Scene *s = &f->scenes[0];
    float (*axes)[3] = st.axes; // Of the camera of the game, in the room
    for (int i = 0; i < 3; i++) {
        const float v[3] = {s->camera[0][i], s->camera[1][i], s->camera[2][i]};
        float length = sqrtf(dot(v, v));
        axes[i][0] = (v[0] * st.front[1] - v[2] * st.front[0]) / length;
        axes[i][1] = -v[1] / length;
        axes[i][2] = -(v[0] * st.front[0] + v[2] * st.front[1]) / length;
    }
    float pixel = cockpit_distance / (lens * s->width / 2);
    float left = -(s->left + s->width / 2.0f) * pixel;
    float top = (s->top + s->height / 2.0f) * pixel * pixel_aspect;
    st.helmet = cockpit_prepare(f, cockpit_distance, pixel, pixel_aspect);
    for (int i = 0; i < 3; i++) {
        st.corner[i] = axes[0][i] * left + axes[1][i] * top + axes[2][i] * cockpit_distance;
        st.across[i] = axes[0][i] * f->picture.width * pixel;
        st.down[i] = -axes[1][i] * f->picture.height * pixel * pixel_aspect;
    }
}

static void place_screen(void)
{
    const float height = screen_width * 3 / 4;
    memcpy(st.corner, (float[3]){-screen_width / 2, height / 2, -screen_distance},
           sizeof st.corner);
    memcpy(st.across, (float[3]){screen_width, 0, 0}, sizeof st.across);
    memcpy(st.down, (float[3]){0, -height, 0}, sizeof st.down);
}

Eye stereo_head(const Eye eyes[2])
{
    Eye head = {0};
    for (int i = 0; i < 3; i++) {
        head.position[i] = (eyes[0].position[i] + eyes[1].position[i]) / 2;
        float *axis = head.axes[i];
        for (int j = 0; j < 3; j++)
            axis[j] = eyes[0].axes[i][j] + eyes[1].axes[i][j];
        float length = sqrtf(dot(axis, axis));
        for (int j = 0; j < 3; j++)
            axis[j] /= length;
    }
    return head;
}

static void look(Capture *c, const Eye eyes[2], const Eye *head)
{
    const float *back = head->axes[2];
    float tangent = 0;
    for (int i = 0; i < 2; i++) {
        tangent = fmaxf(tangent, fmaxf(-eyes[i].left, eyes[i].right));
        tangent = fmaxf(tangent, fmaxf(-eyes[i].bottom, eyes[i].top));
    }
    // Some more, as the head goes on turning until the frame is there
    tangent = fminf(fmaxf(tangent * 1.25f, 1), 2);
    capture_look(c, (Look){true, atan2f(-back[0], back[2]) / (2 * SDL_PI_F),
                           asinf(SDL_clamp(-back[1], -1.f, 1.f)) / (2 * SDL_PI_F), tangent});
}

static void arrange(Capture *c)
{
    const Scene *s = &st.frame->scenes[0];
    bool was_there = st.world, zoomed = false;
    st.world = s->valid;
    st.helmet = false;
    if (s->valid) {
        // With zoom, the view is a picture in the cockpit.
        float zoom = hypotf(hypotf(s->camera[0][0], s->camera[1][0]), s->camera[2][0]) /
                     hypotf(hypotf(s->camera[0][2], s->camera[1][2]), s->camera[2][2]) / lens;
        zoomed = zoom < 0.95f || zoom > 1.05f;
        move_suit(s, was_there);
        place_cockpit(st.frame);
    } else
        place_screen();
    st.panel = render_panel(c, st.frame, !zoomed);
}

static void take_frame(Capture *c)
{
    bool fresh;
    const Frame *frame = render_update(c, &fresh);
    if (fresh || frame != st.frame || !st.panel) {
        st.frame = frame;
        arrange(c);
    }
    render_cursor(-1, -1);
}

void stereo_update(Capture *c, const Eye eyes[2], const Eye *head)
{
    st.head = *head;
    look(c, eyes, head);
    take_frame(c);
    if (st.world)
        suit(st.now_position, st.now_front);
}

static void draw_world(Capture *c, const Eye *eye, const float window[4], float scale)
{
    RenderView v = {.left = eye->left,
                    .right = eye->right,
                    .bottom = eye->bottom,
                    .top = eye->top,
                    .near = 0.1f};
    to_world(st.now_front, eye->position, v.offset);
    for (int i = 0; i < 3; i++) {
        float axis[3];
        to_world(st.now_front, eye->axes[i], axis);
        for (int j = 0; j < 3; j++)
            v.matrix[j][i] = i == 2 ? -axis[j] : axis[j];
        v.offset[i] =
            v.offset[i] / (meters_per_cell * scale) + (st.now_position[i] - st.position[i]);
    }
    memcpy(v.window, window, sizeof v.window);
    render_scene(c, st.frame, &v);
}

static void to_suit(const float v[3], float out[3])
{
    for (int i = 0; i < 3; i++)
        out[i] = dot(v, st.axes[i]);
}

static Eye eye_in_suit(const Eye *eye)
{
    Eye local = *eye;
    to_suit(eye->position, local.position);
    for (int i = 0; i < 3; i++)
        to_suit(eye->axes[i], local.axes[i]);
    return local;
}

static void projection(const Eye *eye, float window[4])
{
    float w = eye->right - eye->left, h = eye->top - eye->bottom;
    window[0] = 2 / w;
    window[1] = 2 / h;
    window[2] = -(eye->right + eye->left) / w;
    window[3] = -(eye->top + eye->bottom) / h;
}

static void panel(const Eye *eye, const float window[4], GLuint texture, const float corner[3],
                  const float across[3], const float down[3])
{
    float corners[4][4];
    for (int i = 0; i < 4; i++) {
        float p[3];
        for (int j = 0; j < 3; j++)
            p[j] = corner[j] + (i & 1) * across[j] + (i < 2) * down[j] - eye->position[j];
        float z = -dot(p, eye->axes[2]);
        corners[i][0] = dot(p, eye->axes[0]) * window[0] + z * window[2];
        corners[i][1] = dot(p, eye->axes[1]) * window[1] + z * window[3];
        corners[i][2] = 0;
        corners[i][3] = z;
    }
    render_texture(texture, corners);
}

void stereo_overlay(const Eye *eye, GLuint texture, float aspect)
{
    const float height = menu_width / aspect;
    const float corner[3] = {-menu_width / 2, height / 2, -menu_distance};
    const float across[3] = {menu_width, 0, 0}, down[3] = {0, -height, 0};
    float window[4];
    projection(eye, window);
    panel(eye, window, texture, corner, across, down);
}

bool stereo_overlay_point(const Eye *eye, float aspect, float *x, float *y)
{
    float u = eye->left + *x * (eye->right - eye->left);
    float v = eye->top + *y * (eye->bottom - eye->top);
    float ray[3];
    for (int i = 0; i < 3; i++)
        ray[i] = u * eye->axes[0][i] + v * eye->axes[1][i] - eye->axes[2][i];
    if (ray[2] >= 0 || eye->position[2] <= -menu_distance)
        return false;
    float t = (-menu_distance - eye->position[2]) / ray[2];
    *x = .5f + (eye->position[0] + t * ray[0]) / menu_width;
    *y = .5f - (eye->position[1] + t * ray[1]) * aspect / menu_width;
    return *x >= 0 && *x <= 1 && *y >= 0 && *y <= 1;
}

void stereo_draw(Capture *c, const Eye *eye, int width, int height, const Suit *suit)
{
    float window[4];
    projection(eye, window);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!st.frame || !st.frame->picture.width)
        return;
    if (st.world)
        draw_world(c, eye, window, suit->world);
    if (st.helmet) {
        Eye local = eye_in_suit(eye), head = eye_in_suit(&st.head);
        cockpit_draw(&local, &head, window, st.panel, suit);
        return;
    }
    panel(eye, window, st.panel, st.corner, st.across, st.down);
}

bool stereo_point(const float origin[3], const float direction[3], const Suit *suit, float *x,
                  float *y)
{
    if (st.helmet) {
        float from[3], ray[3], head[3];
        to_suit(origin, from);
        to_suit(direction, ray);
        to_suit(st.head.position, head);
        if (cockpit_point(from, ray, head, suit, x, y))
            return true;
    }
    const float *a = st.across, *d = st.down, margin = 0.15f;
    float normal[3], p[3];
    for (int i = 0; i < 3; i++)
        normal[i] = a[(i + 1) % 3] * d[(i + 2) % 3] - a[(i + 2) % 3] * d[(i + 1) % 3];
    float slope = dot(direction, normal);
    if (!slope)
        return false;
    float distance = (dot(st.corner, normal) - dot(origin, normal)) / slope;
    for (int i = 0; i < 3; i++)
        p[i] = origin[i] + direction[i] * distance - st.corner[i];
    *x = dot(p, a) / dot(a, a);
    *y = dot(p, d) / dot(d, d);
    if (distance <= 0 || *x < -margin || *x > 1 + margin || *y < -margin || *y > 1 + margin)
        return false;
    if (st.helmet)
        return cockpit_on_sight(*x, *y);
    *x = SDL_clamp(*x, 0.f, 1.f);
    *y = SDL_clamp(*y, 0.f, 1.f);
    return true;
}

Eye stereo_preview(Capture *c, int side)
{
    float yaw = c->look.yaw * 2 * SDL_PI_F, pitch = c->look.pitch * 2 * SDL_PI_F;
    float x = sinf(yaw), z = cosf(yaw), y = sinf(pitch), h = cosf(pitch);
    Eye eye = {.position = {side * 0.032f * z, 0, side * 0.032f * x},
               .axes = {{z, 0, x}, {-x * y, h, z * y}, {-x * h, -y, z * h}},
               .left = -1.2f,
               .right = 1.2f,
               .bottom = -0.9f,
               .top = 0.9f};
    st.head = eye;
    SDL_zeroa(st.head.position);
    take_frame(c);
    // No interpolation between scripted frames.
    memcpy(st.now_position, st.position, sizeof st.position);
    memcpy(st.now_front, st.front, sizeof st.front);
    return eye;
}

void stereo_reset(void)
{
    SDL_zero(st);
}

void stereo_quit(void)
{
    cockpit_quit();
    stereo_reset();
}
