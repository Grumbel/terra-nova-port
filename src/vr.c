/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr.h"
#include "menu.h"
#include "wear.h"
#define XR_USE_GRAPHICS_API_OPENGL
#ifdef _WIN32
#include "platform.h"
#include <unknwn.h>
#include <epoxy/wgl.h>
#define XR_USE_PLATFORM_WIN32
#else
#include <dlfcn.h>
#include <epoxy/egl.h>
#include <epoxy/glx.h>
#define XR_USE_PLATFORM_XLIB
#define XR_USE_PLATFORM_EGL
#endif
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

enum { LEFT, RIGHT, HANDS, MAX_IMAGES = 8, SAMPLES = 4 };

/* What the controllers do */
enum {
    STICK, // Two axes
    TRIGGER,
    SQUEEZE,
    STICK_CLICK,
    PRIMARY, // A and X
    SECONDARY,
    MENU,
    AIM,
    ACTIONS
};

typedef struct {
    XrSwapchain swapchain;
    GLuint images[MAX_IMAGES];
    int width, height;
    /* The picture is drawn with several samples, joined in a texture for the
       window, and copied to the headset. */
    GLuint samples, color, depth, joined, texture, target;
} Surface;

static struct {
    Guest *guest;
    Input *input;
    SDL_Window *window;
    SDL_GLContext context;
    void *native; // The same context behind SDL
    XrInstance instance;
    XrSystemId system;
    XrSession session;
    XrSpace room, aim[HANDS];
    bool recenter;
    XrActionSet set;
    XrAction actions[ACTIONS];
    XrPath hands[HANDS];
    XrEnvironmentBlendMode blend;
    Surface surfaces[2];
    Eye left_eye;
    float mirror_x, mirror_y;
    bool active, running, focused, visible, drawn, shown, egl;
    bool senses, present; // XR_EXT_user_presence
    bool buttons[SDL_GAMEPAD_BUTTON_COUNT];
    int16_t axes[SDL_GAMEPAD_AXIS_COUNT];
    bool squeezed[HANDS], pulled;
    float point[2]; // Where the cursor went last
} vr;

static char trouble[60]; // The last one, for the menu

static bool fail(const char *what)
{
    SDL_strlcpy(trouble, what, sizeof trouble);
    fprintf(stderr, "OpenXR: %s\n", what);
    return false;
}

static bool check(XrResult result, const char *what)
{
    if (XR_SUCCEEDED(result))
        return true;
    char text[XR_MAX_RESULT_STRING_SIZE] = "";
    if (!vr.instance || XR_FAILED(xrResultToString(vr.instance, result, text)))
        snprintf(text, sizeof text, "error %d", result);
    char line[256];
    snprintf(line, sizeof line, "%s: %s", what, text);
    fail(line);
    SDL_strlcpy(trouble, what, sizeof trouble);
    return false;
}

/* The runtime of SteamVR needs these and finds them only by name, which fails
   on NixOS. One that is already loaded will do, and the Nix package has them in
   its RUNPATH. Elsewhere a failure is harmless. */
void vr_load_libraries(void)
{
#ifndef _WIN32
    static const char *const names[] = {"libuuid.so.1", "libGL.so.1", "libEGL.so.1",
                                        "libvulkan.so.1"};
    for (unsigned i = 0; i < SDL_arraysize(names); i++)
        dlopen(names[i], RTLD_NOW | RTLD_GLOBAL);
#endif
}

/* The runtime shares our OpenGL context. That of SteamVR takes an old error for
   one of its own, and drops pictures. */
static void clear_errors(void)
{
    for (int i = 0; i < 64 && glGetError(); i++)
        ;
}

static void *native_context(void)
{
#ifdef _WIN32
    return wglGetCurrentContext();
#else
    return vr.egl ? (void *)eglGetCurrentContext() : (void *)glXGetCurrentContext();
#endif
}

/* It may also leave another context current, which SDL would not notice. */
static void keep_context(void)
{
    if (native_context() == vr.native)
        return;
    SDL_GL_MakeCurrent(vr.window, NULL);
    SDL_GL_MakeCurrent(vr.window, vr.context);
}

static bool open_instance(void)
{
    static XrExtensionProperties known[128];
    uint32_t count = 0;
    for (unsigned i = 0; i < SDL_arraysize(known); i++)
        known[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    if (!check(xrEnumerateInstanceExtensionProperties(NULL, SDL_arraysize(known), &count, known),
               "No runtime. Start SteamVR, Monado or WiVRn first"))
        return false;
    bool opengl = false, egl = false, presence = false;
    for (uint32_t i = 0; i < count; i++) {
        opengl |= !strcmp(known[i].extensionName, XR_KHR_OPENGL_ENABLE_EXTENSION_NAME);
        presence |= !strcmp(known[i].extensionName, XR_EXT_USER_PRESENCE_EXTENSION_NAME);
#ifdef XR_USE_PLATFORM_EGL
        egl |= !strcmp(known[i].extensionName, XR_MNDX_EGL_ENABLE_EXTENSION_NAME);
#endif
    }
    if (!opengl)
        return fail("The runtime has no support for OpenGL");
    if (vr.egl && !egl)
        return fail("The runtime is too old for a Wayland window");
    const char *names[3] = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
    int used = 1;
#ifdef XR_USE_PLATFORM_EGL
    if (vr.egl)
        names[used++] = XR_MNDX_EGL_ENABLE_EXTENSION_NAME;
#endif
    if (presence)
        names[used++] = XR_EXT_USER_PRESENCE_EXTENSION_NAME;
    XrInstanceCreateInfo info = {.type = XR_TYPE_INSTANCE_CREATE_INFO,
                                 .applicationInfo = {.applicationName = "Terra Nova",
                                                     .applicationVersion = 1,
                                                     .apiVersion = XR_API_VERSION_1_0},
                                 .enabledExtensionCount = used,
                                 .enabledExtensionNames = names};
    if (!check(xrCreateInstance(&info, &vr.instance), "No connection to the runtime")) {
        fputs("SteamVR writes the reason to logs/xrclient_terranova.txt of Steam.\n", stderr);
        return false;
    }
    XrSystemGetInfo system = {.type = XR_TYPE_SYSTEM_GET_INFO,
                              .formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    if (!check(xrGetSystem(vr.instance, &system, &vr.system), "No headset"))
        return false;
    XrSystemUserPresencePropertiesEXT senses = {.type =
                                                    XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT};
    XrSystemProperties headset = {.type = XR_TYPE_SYSTEM_PROPERTIES,
                                  .next = presence ? &senses : NULL};
    XrInstanceProperties runtime = {.type = XR_TYPE_INSTANCE_PROPERTIES};
    vr.senses = XR_SUCCEEDED(xrGetSystemProperties(vr.instance, vr.system, &headset)) &&
                senses.supportsUserPresence;
    vr.present = true; // Until the runtime says otherwise
    xrGetInstanceProperties(vr.instance, &runtime);
    fprintf(stderr, "Headset: %s, %s\n", runtime.runtimeName, headset.systemName);
    if (strstr(runtime.runtimeName, "SteamVR"))
        wear_start();
    return true;
}

static bool create_session(const void *binding)
{
    XrSessionCreateInfo info = {
        .type = XR_TYPE_SESSION_CREATE_INFO, .next = binding, .systemId = vr.system};
    clear_errors();
    bool ok = check(xrCreateSession(vr.instance, &info, &vr.session), "No session");
    keep_context();
    return ok;
}

static bool open_session(void)
{
    // The runtime insists on this call.
    PFN_xrGetOpenGLGraphicsRequirementsKHR requirements;
    XrGraphicsRequirementsOpenGLKHR needs = {.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    if (!check(xrGetInstanceProcAddr(vr.instance, "xrGetOpenGLGraphicsRequirementsKHR",
                                     (PFN_xrVoidFunction *)&requirements),
               "OpenGL") ||
        !check(requirements(vr.instance, vr.system, &needs), "OpenGL"))
        return false;
#ifdef _WIN32
    return create_session(
        &(XrGraphicsBindingOpenGLWin32KHR){.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR,
                                           .hDC = wglGetCurrentDC(),
                                           .hGLRC = wglGetCurrentContext()});
#else
    if (vr.egl) {
        EGLDisplay display = eglGetCurrentDisplay();
        EGLContext context = eglGetCurrentContext();
        EGLConfig config = NULL;
        EGLint number = 0, count = 0;
        eglQueryContext(display, context, EGL_CONFIG_ID, &number);
        const EGLint wanted[] = {EGL_CONFIG_ID, number, EGL_NONE};
        eglChooseConfig(display, wanted, &config, 1, &count);
        return create_session(&(XrGraphicsBindingEGLMNDX){
            .type = XR_TYPE_GRAPHICS_BINDING_EGL_MNDX,
            .getProcAddress = (PFN_xrEglGetProcAddressMNDX)eglGetProcAddress,
            .display = display,
            .config = config,
            .context = context});
    }
    Display *display = glXGetCurrentDisplay();
    GLXContext context = glXGetCurrentContext();
    if (!display || !context)
        return fail("Neither GLX nor EGL");
    int number = 0, screen = 0, count = 0, visual = 0;
    glXQueryContext(display, context, GLX_FBCONFIG_ID, &number);
    glXQueryContext(display, context, GLX_SCREEN, &screen);
    const int wanted[] = {GLX_FBCONFIG_ID, number, None};
    GLXFBConfig *configs = glXChooseFBConfig(display, screen, wanted, &count);
    GLXFBConfig config = configs && count ? configs[0] : NULL;
    if (config)
        glXGetFBConfigAttrib(display, config, GLX_VISUAL_ID, &visual);
    if (configs)
        XFree(configs);
    return create_session(
        &(XrGraphicsBindingOpenGLXlibKHR){.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR,
                                          .xDisplay = display,
                                          .visualid = visual,
                                          .glxFBConfig = config,
                                          .glxDrawable = glXGetCurrentDrawable(),
                                          .glxContext = context});
#endif
}

/* The colors of the game are for a usual screen, as in sRGB. OpenGL writes
   them unchanged, as GL_FRAMEBUFFER_SRGB stays off. */
static int64_t choose_format(void)
{
    int64_t formats[64];
    uint32_t count = 0;
    xrEnumerateSwapchainFormats(vr.session, SDL_arraysize(formats), &count, formats);
    static const int64_t wanted[] = {GL_SRGB8_ALPHA8, GL_SRGB8, GL_RGBA8};
    for (unsigned i = 0; i < SDL_arraysize(wanted); i++)
        for (uint32_t j = 0; j < count; j++)
            if (formats[j] == wanted[i])
                return wanted[i];
    return count ? formats[0] : 0;
}

static GLuint renderbuffer(GLenum format, GLenum attachment, const Surface *s, int samples)
{
    GLuint id;
    glGenRenderbuffers(1, &id);
    glBindRenderbuffer(GL_RENDERBUFFER, id);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, format, s->width, s->height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, id);
    return id;
}

static bool open_surface(Surface *s, const XrViewConfigurationView *view, int64_t format)
{
    s->width = view->recommendedImageRectWidth;
    s->height = view->recommendedImageRectHeight;
    XrSwapchainCreateInfo info = {.type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
                                  .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
                                                XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
                                  .format = format,
                                  .sampleCount = 1,
                                  .width = s->width,
                                  .height = s->height,
                                  .faceCount = 1,
                                  .arraySize = 1,
                                  .mipCount = 1};
    XrSwapchainImageOpenGLKHR images[MAX_IMAGES];
    uint32_t count = 0;
    for (int i = 0; i < MAX_IMAGES; i++)
        images[i] = (XrSwapchainImageOpenGLKHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR};
    if (!check(xrCreateSwapchain(vr.session, &info, &s->swapchain), "No pictures") ||
        !check(xrEnumerateSwapchainImages(s->swapchain, MAX_IMAGES, &count,
                                          (XrSwapchainImageBaseHeader *)images),
               "No pictures"))
        return false;
    for (uint32_t i = 0; i < count; i++)
        s->images[i] = images[i].image;
    GLint most;
    glGetIntegerv(GL_MAX_SAMPLES, &most);
    int samples = SDL_min(SAMPLES, most);
    glGenFramebuffers(1, &s->samples);
    glBindFramebuffer(GL_FRAMEBUFFER, s->samples);
    s->color = renderbuffer(GL_RGBA8, GL_COLOR_ATTACHMENT0, s, samples);
    s->depth = renderbuffer(GL_DEPTH_COMPONENT24, GL_DEPTH_ATTACHMENT, s, samples);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenTextures(1, &s->texture);
    glBindTexture(GL_TEXTURE_2D, s->texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s->width, s->height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &s->joined);
    glBindFramebuffer(GL_FRAMEBUFFER, s->joined);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->texture, 0);
    ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &s->target);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok || fail("No framebuffer");
}

static bool open_surfaces(void)
{
    XrViewConfigurationView views[2] = {{.type = XR_TYPE_VIEW_CONFIGURATION_VIEW},
                                        {.type = XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t count = 0;
    if (!check(xrEnumerateViewConfigurationViews(vr.instance, vr.system,
                                                 XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                                 &count, views),
               "No stereo"))
        return false;
    if (count != 2)
        return fail("No stereo");
    XrEnvironmentBlendMode modes[4];
    count = 0;
    xrEnumerateEnvironmentBlendModes(vr.instance, vr.system,
                                     XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     SDL_arraysize(modes), &count, modes);
    vr.blend = count ? modes[0] : XR_ENVIRONMENT_BLEND_MODE_OPAQUE; // The runtime prefers it.
    for (uint32_t i = 0; i < count; i++)
        if (modes[i] == XR_ENVIRONMENT_BLEND_MODE_OPAQUE)
            vr.blend = modes[i];
    int64_t format = choose_format();
    return open_surface(&vr.surfaces[LEFT], &views[LEFT], format) &&
           open_surface(&vr.surfaces[RIGHT], &views[RIGHT], format);
}

typedef struct {
    int action, hand;
    const char *input; // Behind /user/hand/left/input/
} Binding;

static bool suggest(const char *profile, const Binding *bindings, int count)
{
    XrActionSuggestedBinding list[2 * ACTIONS];
    for (int i = 0; i < count; i++) {
        char path[96];
        snprintf(path, sizeof path, "/user/hand/%s/input/%s",
                 bindings[i].hand == LEFT ? "left" : "right", bindings[i].input);
        list[i].action = vr.actions[bindings[i].action];
        if (!check(xrStringToPath(vr.instance, path, &list[i].binding), path))
            return false;
    }
    char path[96];
    snprintf(path, sizeof path, "/interaction_profiles/%s", profile);
    XrInteractionProfileSuggestedBinding info = {.type =
                                                     XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
                                                 .countSuggestedBindings = count,
                                                 .suggestedBindings = list};
    // A runtime may refuse a profile, and the others still work.
    if (check(xrStringToPath(vr.instance, path, &info.interactionProfile), path))
        check(xrSuggestInteractionProfileBindings(vr.instance, &info), path);
    return true;
}

#define SUGGEST(profile, list) suggest(profile, list, SDL_arraysize(list))
#define BOTH(action, input)                                                                        \
    {action, LEFT, input},                                                                         \
    {                                                                                              \
        action, RIGHT, input                                                                       \
    }

static bool open_actions(void)
{
    static const struct {
        const char *name, *shown;
        XrActionType type;
    } kinds[ACTIONS] = {
        [STICK] = {"stick", "Walk and turn", XR_ACTION_TYPE_VECTOR2F_INPUT},
        [TRIGGER] = {"trigger", "Fire, and weapons", XR_ACTION_TYPE_FLOAT_INPUT},
        [SQUEEZE] = {"squeeze", "Squad, and lock on", XR_ACTION_TYPE_FLOAT_INPUT},
        [STICK_CLICK] = {"stick_click", "Run, and center the view", XR_ACTION_TYPE_BOOLEAN_INPUT},
        [PRIMARY] = {"primary", "Equipment, and jump jets", XR_ACTION_TYPE_BOOLEAN_INPUT},
        [SECONDARY] = {"secondary", "Next target, and crouch", XR_ACTION_TYPE_BOOLEAN_INPUT},
        [MENU] = {"menu", "Pause, and map", XR_ACTION_TYPE_BOOLEAN_INPUT},
        [AIM] = {"aim", "Cursor", XR_ACTION_TYPE_POSE_INPUT},
    };
    static const Binding touch[] = {
        BOTH(STICK, "thumbstick"),      BOTH(TRIGGER, "trigger/value"),
        BOTH(SQUEEZE, "squeeze/value"), BOTH(STICK_CLICK, "thumbstick/click"),
        {PRIMARY, LEFT, "x/click"},     {PRIMARY, RIGHT, "a/click"},
        {SECONDARY, LEFT, "y/click"},   {SECONDARY, RIGHT, "b/click"},
        {MENU, LEFT, "menu/click"},     BOTH(AIM, "aim/pose")};
    static const Binding index[] = {
        BOTH(STICK, "thumbstick"),      BOTH(TRIGGER, "trigger/value"),
        BOTH(SQUEEZE, "squeeze/force"), BOTH(STICK_CLICK, "thumbstick/click"),
        BOTH(PRIMARY, "a/click"),       BOTH(SECONDARY, "b/click"),
        BOTH(MENU, "trackpad/force"),   BOTH(AIM, "aim/pose")};
    static const Binding mixed[] = {BOTH(STICK, "thumbstick"),
                                    BOTH(TRIGGER, "trigger/value"),
                                    BOTH(SQUEEZE, "squeeze/click"),
                                    BOTH(STICK_CLICK, "thumbstick/click"),
                                    BOTH(PRIMARY, "trackpad/click"),
                                    BOTH(MENU, "menu/click"),
                                    BOTH(AIM, "aim/pose")};
    static const Binding vive[] = {BOTH(STICK, "trackpad"),        BOTH(TRIGGER, "trigger/value"),
                                   BOTH(SQUEEZE, "squeeze/click"), BOTH(PRIMARY, "trackpad/click"),
                                   BOTH(MENU, "menu/click"),       BOTH(AIM, "aim/pose")};
    static const Binding simple[] = {BOTH(TRIGGER, "select/click"), BOTH(MENU, "menu/click"),
                                     BOTH(AIM, "aim/pose")};
    XrActionSetCreateInfo set = {.type = XR_TYPE_ACTION_SET_CREATE_INFO,
                                 .actionSetName = "game",
                                 .localizedActionSetName = "Game"};
    xrStringToPath(vr.instance, "/user/hand/left", &vr.hands[LEFT]);
    xrStringToPath(vr.instance, "/user/hand/right", &vr.hands[RIGHT]);
    if (!check(xrCreateActionSet(vr.instance, &set, &vr.set), "Controllers"))
        return false;
    for (int i = 0; i < ACTIONS; i++) {
        XrActionCreateInfo info = {.type = XR_TYPE_ACTION_CREATE_INFO,
                                   .actionType = kinds[i].type,
                                   .countSubactionPaths = HANDS,
                                   .subactionPaths = vr.hands};
        SDL_strlcpy(info.actionName, kinds[i].name, sizeof info.actionName);
        SDL_strlcpy(info.localizedActionName, kinds[i].shown, sizeof info.localizedActionName);
        if (!check(xrCreateAction(vr.set, &info, &vr.actions[i]), "Controllers"))
            return false;
    }
    if (!SUGGEST("oculus/touch_controller", touch) || !SUGGEST("valve/index_controller", index) ||
        !SUGGEST("microsoft/motion_controller", mixed) || !SUGGEST("htc/vive_controller", vive) ||
        !SUGGEST("khr/simple_controller", simple))
        return false;
    XrSessionActionSetsAttachInfo attach = {.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO,
                                            .countActionSets = 1,
                                            .actionSets = &vr.set};
    if (!check(xrAttachSessionActionSets(vr.session, &attach), "Controllers"))
        return false;
    for (int hand = 0; hand < HANDS; hand++) {
        XrActionSpaceCreateInfo info = {.type = XR_TYPE_ACTION_SPACE_CREATE_INFO,
                                        .action = vr.actions[AIM],
                                        .subactionPath = vr.hands[hand],
                                        .poseInActionSpace.orientation.w = 1};
        if (!check(xrCreateActionSpace(vr.session, &info, &vr.aim[hand]), "Controllers"))
            return false;
    }
    return true;
}

static bool open_room(void)
{
    XrReferenceSpaceCreateInfo info = {.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
                                       .referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL,
                                       .poseInReferenceSpace.orientation.w = 1};
    return check(xrCreateReferenceSpace(vr.session, &info, &vr.room), "No room");
}

bool vr_open(Input *input)
{
    /* The player looks at the headset, whatever window has the focus. */
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    vr.guest = input->guest;
    vr.input = input;
    vr.point[0] = vr.point[1] = -1;
    stereo_reset(); // The last frame may be from long ago.
    vr.window = SDL_GL_GetCurrentWindow();
    vr.context = SDL_GL_GetCurrentContext();
    // SDL uses GLX or EGL, depending on the driver for the window.
#ifndef _WIN32
    vr.egl = SDL_EGL_GetCurrentDisplay() != NULL;
#endif
    vr_load_libraries();
    vr.native = native_context();
    vr.active =
        open_instance() && open_session() && open_room() && open_surfaces() && open_actions();
    if (!vr.active)
        vr_close();
    return vr.active;
}

static void close_surface(Surface *s)
{
    const GLuint framebuffers[] = {s->samples, s->joined, s->target};
    const GLuint renderbuffers[] = {s->color, s->depth};
    glDeleteFramebuffers(3, framebuffers);
    glDeleteRenderbuffers(2, renderbuffers);
    glDeleteTextures(1, &s->texture);
    if (s->swapchain)
        xrDestroySwapchain(s->swapchain);
}

static void press(int button, bool down)
{
    if (vr.buttons[button] == down)
        return;
    vr.buttons[button] = down;
    SDL_Event e = {
        .gbutton = {.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP,
                    .button = button}};
    input_event(vr.input, &e);
}

static void move(int axis, float value)
{
    int16_t v = SDL_clamp(value, -1.f, 1.f) * 32767;
    if (vr.axes[axis] == v)
        return;
    vr.axes[axis] = v;
    SDL_Event e = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .axis = axis, .value = v}};
    input_event(vr.input, &e);
}

static void release(void)
{
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        press(i, false);
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        move(i, 0);
}

/* Give the picture to the headset or back to the window. */
static void show(bool on)
{
    if (vr.shown == on)
        return;
    vr.shown = on;
    if (!on) {
        release();
        capture_look(&vr.guest->capture, (Look){0});
    }
    Menu *m = &vr.input->menu;
    m->other_view = SDL_SetAtomicInt(&vr.guest->capture.original, m->other_view);
    fprintf(stderr, "Picture: %s\n", on ? "headset" : "window");
    menu_refresh(vr.input);
}

void vr_close(void)
{
    if (vr.input) {
        release();
        show(false);
        vr.input->menu.headset = HEADSET_OFF;
        SDL_SetAtomicInt(&vr.input->menu.wanted, HEADSET_OFF);
    }
    wear_stop();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    close_surface(&vr.surfaces[LEFT]);
    close_surface(&vr.surfaces[RIGHT]);
    if (vr.session)
        xrDestroySession(vr.session);
    if (vr.instance) {
        xrDestroyInstance(vr.instance); // With all that belongs to it
        keep_context();
    }
    memset(&vr, 0, sizeof vr);
}

/* The runtime ended it. The game goes on in the window. */
static void lose(void)
{
    Input *input = vr.input;
    vr_close();
    SDL_strlcpy(input->menu.message, "The headset is gone", sizeof input->menu.message);
    menu_refresh(input);
}

void vr_switch(Input *input)
{
    static const char *const names[] = {"VR headset off", "VR headset on", "VR headset auto"};
    Menu *m = &input->menu;
    int mode = SDL_GetAtomicInt(&m->wanted);
    if (mode == (int)m->headset)
        return;
    const char *message = names[mode];
    if (!mode)
        vr_close();
    else if (vr.active || vr_open(input))
        m->headset = mode;
    else
        message = trouble;
    SDL_strlcpy(m->message, message, sizeof m->message);
    menu_refresh(input);
}

bool vr_active(void)
{
    return vr.active;
}

bool vr_shown(void)
{
    return vr.shown;
}

static XrActionStateGetInfo state_of(int action, int hand)
{
    return (XrActionStateGetInfo){.type = XR_TYPE_ACTION_STATE_GET_INFO,
                                  .action = vr.actions[action],
                                  .subactionPath = vr.hands[hand]};
}

static bool clicked(int action, int hand)
{
    XrActionStateGetInfo info = state_of(action, hand);
    XrActionStateBoolean state = {.type = XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(xrGetActionStateBoolean(vr.session, &info, &state)) && state.isActive &&
           state.currentState;
}

static float pulled(int action, int hand)
{
    XrActionStateGetInfo info = state_of(action, hand);
    XrActionStateFloat state = {.type = XR_TYPE_ACTION_STATE_FLOAT};
    bool ok = XR_SUCCEEDED(xrGetActionStateFloat(vr.session, &info, &state)) && state.isActive;
    return ok ? state.currentState : 0;
}

static XrVector2f pushed(int hand)
{
    XrActionStateGetInfo info = state_of(STICK, hand);
    XrActionStateVector2f state = {.type = XR_TYPE_ACTION_STATE_VECTOR2F};
    bool ok = XR_SUCCEEDED(xrGetActionStateVector2f(vr.session, &info, &state)) && state.isActive;
    return ok ? state.currentState : (XrVector2f){0, 0};
}

static void axes_of(XrQuaternionf q, float axes[3][3])
{
    const float m[3][3] = {
        {1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z), 2 * (q.x * q.z - q.w * q.y)},
        {2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)},
        {2 * (q.x * q.z + q.w * q.y), 2 * (q.y * q.z - q.w * q.x),
         1 - 2 * (q.x * q.x + q.y * q.y)}};
    memcpy(axes, m, sizeof m);
}

static bool hit(const Input *input, const Eye *pose, float *x, float *y)
{
    const float *back = pose->axes[2];
    const float direction[3] = {-back[0], -back[1], -back[2]};
    Suit suit = menu_suit(&input->menu);
    return stereo_point(pose->position, direction, &suit, x, y);
}

void vr_head_pointer(Input *input, const Eye *head)
{
    float x, y;
    if (SDL_GetAtomicInt(&input->menu.paused) || input->menu.settings[POINTER] != POINTER_HEAD ||
        !hit(input, head, &x, &y))
        return;
    Guest *g = input->guest;
    SDL_LockMutex(g->lock);
    if (!input->gamepad.aiming) {
        render_cursor(x, y);
        guest_mouse_point(g, x, y);
    }
    SDL_UnlockMutex(g->lock);
}

/* A controller at rest leaves the cursor to the mouse. */
static void hand_pointer(XrTime time)
{
    XrSpaceLocation at = {.type = XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags needed =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (XR_FAILED(xrLocateSpace(vr.aim[RIGHT], vr.room, time, &at)) ||
        (at.locationFlags & needed) != needed)
        return;
    Eye hand = {.position = {at.pose.position.x, at.pose.position.y, at.pose.position.z}};
    axes_of(at.pose.orientation, hand.axes);
    float x, y;
    if (!hit(vr.input, &hand, &x, &y) ||
        (SDL_fabsf(x - vr.point[0]) < 0.001f && SDL_fabsf(y - vr.point[1]) < 0.0015f))
        return;
    vr.point[0] = x;
    vr.point[1] = y;
    guest_mouse_point(vr.guest, x, y);
}

/* The controllers act like a gamepad. The left trigger turns the right stick
   into the directional pad and the menu button into the back button. */
static void read_controllers(XrTime time)
{
    XrActiveActionSet set = {.actionSet = vr.set};
    XrActionsSyncInfo info = {
        .type = XR_TYPE_ACTIONS_SYNC_INFO, .countActiveActionSets = 1, .activeActionSets = &set};
    if (!vr.focused || xrSyncActions(vr.session, &info) != XR_SUCCESS) {
        release();
        return;
    }
    if (!SDL_GetAtomicInt(&vr.input->menu.paused) &&
        vr.input->menu.settings[POINTER] == POINTER_HAND)
        hand_pointer(time);
    else
        vr.point[0] = vr.point[1] = -1;
    XrVector2f left = pushed(LEFT), right = pushed(RIGHT);
    float pull = pulled(TRIGGER, LEFT);
    vr.pulled = pull > (vr.pulled ? 0.3f : 0.5f);
    for (int i = 0; i < HANDS; i++)
        vr.squeezed[i] = pulled(SQUEEZE, i) > (vr.squeezed[i] ? 0.3f : 0.5f);
    float x = vr.pulled ? right.x : 0, y = vr.pulled ? right.y : 0;
    bool across = SDL_fabsf(x) > SDL_fabsf(y);
    // The hand that does not fire holds the orders.
    press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, vr.squeezed[LEFT]);
    press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, vr.squeezed[RIGHT]);
    press(SDL_GAMEPAD_BUTTON_DPAD_LEFT, across && x < -0.6f);
    press(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, across && x > 0.6f);
    press(SDL_GAMEPAD_BUTTON_DPAD_UP, !across && y > 0.6f);
    press(SDL_GAMEPAD_BUTTON_DPAD_DOWN, !across && y < -0.6f);
    press(SDL_GAMEPAD_BUTTON_SOUTH, clicked(PRIMARY, RIGHT));
    press(SDL_GAMEPAD_BUTTON_EAST, clicked(SECONDARY, RIGHT));
    press(SDL_GAMEPAD_BUTTON_WEST, clicked(PRIMARY, LEFT));
    press(SDL_GAMEPAD_BUTTON_NORTH, clicked(SECONDARY, LEFT));
    press(SDL_GAMEPAD_BUTTON_LEFT_STICK, clicked(STICK_CLICK, LEFT));
    bool stick = clicked(STICK_CLICK, RIGHT);
    bool shortcut = vr.buttons[SDL_GAMEPAD_BUTTON_MISC1];
    bool center = vr.buttons[SDL_GAMEPAD_BUTTON_RIGHT_STICK];
    press(SDL_GAMEPAD_BUTTON_MISC1, stick && !center && (shortcut || vr.pulled));
    press(SDL_GAMEPAD_BUTTON_RIGHT_STICK, stick && !shortcut && (center || !vr.pulled));
    // Once down, it stays the same button until it is up.
    bool menu = clicked(MENU, LEFT), other = clicked(MENU, RIGHT);
    bool back = vr.buttons[SDL_GAMEPAD_BUTTON_BACK], start = vr.buttons[SDL_GAMEPAD_BUTTON_START];
    press(SDL_GAMEPAD_BUTTON_START, menu && !back && (start || !vr.pulled));
    press(SDL_GAMEPAD_BUTTON_BACK, other || (menu && !start && (back || vr.pulled)));
    move(SDL_GAMEPAD_AXIS_LEFTX, left.x);
    move(SDL_GAMEPAD_AXIS_LEFTY, -left.y);
    move(SDL_GAMEPAD_AXIS_RIGHTX, vr.pulled ? 0 : right.x);
    move(SDL_GAMEPAD_AXIS_RIGHTY, vr.pulled ? 0 : -right.y);
    move(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, pulled(TRIGGER, RIGHT));
}

static void change_state(XrSessionState state)
{
    XrSessionBeginInfo info = {.type = XR_TYPE_SESSION_BEGIN_INFO,
                               .primaryViewConfigurationType =
                                   XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
    vr.focused = state == XR_SESSION_STATE_FOCUSED;
    vr.visible = vr.focused || state == XR_SESSION_STATE_VISIBLE;
    if (state == XR_SESSION_STATE_READY)
        vr.running = check(xrBeginSession(vr.session, &info), "The session does not start");
    else if (state == XR_SESSION_STATE_STOPPING) {
        vr.running = false;
        xrEndSession(vr.session);
    } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
        vr.active = false;
}

static void read_events(void)
{
    XrEventDataBuffer e = {.type = XR_TYPE_EVENT_DATA_BUFFER};
    XrResult result = XR_SUCCESS;
    while (vr.active && (result = xrPollEvent(vr.instance, &e)) == XR_SUCCESS) {
        if (e.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
            change_state(((const XrEventDataSessionStateChanged *)&e)->state);
        else if (e.type == XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT)
            vr.present = ((const XrEventDataUserPresenceChangedEXT *)&e)->isUserPresent;
        else if (e.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
            vr.active = false;
        e = (XrEventDataBuffer){.type = XR_TYPE_EVENT_DATA_BUFFER};
    }
    if (XR_FAILED(result)) { // It has crashed.
        vr.active = false;
    }
}

static void copy(GLuint from, GLuint to, const Surface *s)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    glBlitFramebuffer(0, 0, s->width, s->height, 0, 0, s->width, s->height, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
}

static bool draw_eye(const Surface *s, const Eye *eye)
{
    XrSwapchainImageAcquireInfo acquire = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrSwapchainImageWaitInfo wait = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
                                     .timeout = XR_INFINITE_DURATION};
    XrSwapchainImageReleaseInfo done = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    uint32_t number;
    if (!check(xrAcquireSwapchainImage(s->swapchain, &acquire, &number), "No picture") ||
        !check(xrWaitSwapchainImage(s->swapchain, &wait), "No picture"))
        return false;
    glBindFramebuffer(GL_FRAMEBUFFER, s->samples);
    Menu *menu = &vr.input->menu;
    Suit suit = menu_suit(menu);
    stereo_draw(&vr.guest->capture, eye, s->width, s->height, &suit);
    if (s == &vr.surfaces[LEFT] && menu->open && menu->page == SAVE && !menu->pictured) {
        copy(s->samples, s->joined, s);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, s->joined);
        menu_picture(menu, s->width, s->height);
        glBindFramebuffer(GL_FRAMEBUFFER, s->samples);
    }
    menu_draw(vr.input, s->width, s->height, eye);
    copy(s->samples, s->joined, s);
    glBindFramebuffer(GL_FRAMEBUFFER, s->target);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->images[number],
                           0);
    copy(s->joined, s->target, s);
    return check(xrReleaseSwapchainImage(s->swapchain, &done), "No picture");
}

static bool draw_eyes(XrTime time, XrCompositionLayerProjectionView layers[2])
{
    XrViewLocateInfo info = {.type = XR_TYPE_VIEW_LOCATE_INFO,
                             .viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                             .displayTime = time,
                             .space = vr.room};
    XrViewState state = {.type = XR_TYPE_VIEW_STATE};
    XrView views[2] = {{.type = XR_TYPE_VIEW}, {.type = XR_TYPE_VIEW}};
    uint32_t count = 0;
    if (!check(xrLocateViews(vr.session, &info, &state, 2, &count, views), "Where is the head?") ||
        count != 2 || !(state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
        return false;
    Eye eyes[2];
    for (int i = 0; i < 2; i++) {
        bool placed = state.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT;
        XrVector3f p = placed ? views[i].pose.position : (XrVector3f){0, 0, 0};
        if (!placed)
            views[i].pose.position = p;
        eyes[i] = (Eye){.position = {p.x, p.y, p.z},
                        .left = SDL_tanf(views[i].fov.angleLeft),
                        .right = SDL_tanf(views[i].fov.angleRight),
                        .bottom = SDL_tanf(views[i].fov.angleDown),
                        .top = SDL_tanf(views[i].fov.angleUp)};
        axes_of(views[i].pose.orientation, eyes[i].axes);
    }
    Eye head = stereo_head(eyes);
    vr.left_eye = eyes[LEFT];
    stereo_update(&vr.guest->capture, eyes, &head);
    // Use this frame's geometry and predicted pose before delivering clicks.
    if (vr.focused)
        vr_head_pointer(vr.input, &head);
    read_controllers(time);
    for (int i = 0; i < 2; i++) {
        const Surface *s = &vr.surfaces[i];
        if (!draw_eye(s, &eyes[i]))
            return false;
        layers[i] = (XrCompositionLayerProjectionView){
            .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
            .pose = views[i].pose,
            .fov = views[i].fov,
            .subImage = {.swapchain = s->swapchain,
                         .imageRect.extent = {.width = s->width, .height = s->height}}};
    }
    return true;
}

void vr_recenter(void)
{
    vr.recenter = vr.active;
}

/* Place a new local space at the current head position, keeping the horizon level.
   Do this between frames so both eyes and the submitted layer use the same space. */
static bool recenter(XrTime time)
{
    XrReferenceSpaceCreateInfo info = {.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
                                       .referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL,
                                       .poseInReferenceSpace.orientation.w = 1};
    XrSpace local, view, room;
    if (XR_FAILED(xrCreateReferenceSpace(vr.session, &info, &local)))
        return false;
    info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XrSpaceLocation head = {.type = XR_TYPE_SPACE_LOCATION};
    if (XR_SUCCEEDED(xrCreateReferenceSpace(vr.session, &info, &view))) {
        if (XR_FAILED(xrLocateSpace(view, local, time, &head)))
            head.locationFlags = 0;
        xrDestroySpace(view);
    }
    xrDestroySpace(local);
    if (!(head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))
        return false;
    float axes[3][3];
    axes_of(head.pose.orientation, axes);
    float angle = SDL_atan2f(axes[2][0], axes[2][2]) / 2;
    info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    info.poseInReferenceSpace.orientation = (XrQuaternionf){0, SDL_sinf(angle), 0, SDL_cosf(angle)};
    if (head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)
        info.poseInReferenceSpace.position = head.pose.position;
    if (XR_FAILED(xrCreateReferenceSpace(vr.session, &info, &room)))
        return false;
    xrDestroySpace(vr.room);
    vr.room = room;
    return true;
}

/* The sensor of SteamVR is quicker than what it tells through OpenXR. */
static bool worn(void)
{
    Wear wear = wear_poll();
    if (wear != WEAR_UNKNOWN)
        return wear == WEAR_ON;
    return vr.senses ? vr.present : vr.visible;
}

bool vr_frame(void)
{
    vr.drawn = false;
    clear_errors();
    read_events();
    keep_context();
    if (!vr.active) {
        lose();
        return false;
    }
    bool wear = worn();
    if (!vr.running) {
        show(false);
        return false;
    }
    XrFrameWaitInfo wait = {.type = XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState state = {.type = XR_TYPE_FRAME_STATE};
    XrFrameBeginInfo begin = {.type = XR_TYPE_FRAME_BEGIN_INFO};
    if (!check(xrWaitFrame(vr.session, &wait, &state), "Lost") ||
        !check(xrBeginFrame(vr.session, &begin), "Lost")) {
        lose();
        return false;
    }
    keep_context();
    // Wait for the headset in any case, so that the runtime keeps the session.
    bool used = vr.input->menu.headset != HEADSET_AUTO || wear;
    show(used);
    if (vr.recenter) {
        vr.recenter = false;
        Menu *m = &vr.input->menu;
        SDL_strlcpy(m->message,
                    used && recenter(state.predictedDisplayTime) ? "View centered"
                                                                 : "Could not center the view",
                    sizeof m->message);
        m->dirty = true;
    }
    XrCompositionLayerProjectionView views[2];
    XrCompositionLayerProjection layer = {.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION,
                                          .space = vr.room,
                                          .viewCount = 2,
                                          .views = views};
    const XrCompositionLayerBaseHeader *layers[] = {(const XrCompositionLayerBaseHeader *)&layer};
    vr.drawn = used && state.shouldRender && draw_eyes(state.predictedDisplayTime, views);
    if (!vr.drawn)
        release();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    clear_errors();
    XrFrameEndInfo end = {.type = XR_TYPE_FRAME_END_INFO,
                          .displayTime = state.predictedDisplayTime,
                          .environmentBlendMode = vr.blend,
                          .layerCount = vr.drawn ? 1 : 0,
                          .layers = layers};
    bool ended = check(xrEndFrame(vr.session, &end), "Lost");
    keep_context();
    if (!ended) {
        lose();
        return false;
    }
    return vr.drawn;
}

void vr_mirror(int width, int height)
{
    const Surface *s = &vr.surfaces[LEFT];
    // Fill the window, and cut off what does not fit.
    float wide = (float)s->width / s->height * height / width;
    float x = SDL_max(wide, 1.f), y = SDL_max(1 / wide, 1.f);
    vr.mirror_x = x;
    vr.mirror_y = y;
    const float corners[4][4] = {{-x, -y, 0, 1}, {x, -y, 0, 1}, {-x, y, 0, 1}, {x, y, 0, 1}};
    glViewport(0, 0, width, height);
    render_texture(s->texture, corners);
}

const Eye *vr_mirror_eye(float *x, float *y)
{
    if (!vr.drawn)
        return NULL;
    *x = .5f + (*x - .5f) / vr.mirror_x;
    *y = .5f + (*y - .5f) / vr.mirror_y;
    return &vr.left_eye;
}

bool vr_save(const char *path)
{
    const Surface *s = vr.surfaces;
    if (!vr.drawn)
        return SDL_SetError("nothing was drawn");
    SDL_Surface *out =
        SDL_CreateSurface(s[0].width + s[1].width, s[0].height, SDL_PIXELFORMAT_RGBA32);
    if (!out)
        return false;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ROW_LENGTH, out->pitch / 4);
    for (int i = 0; i < 2; i++) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, s[i].joined);
        glReadPixels(0, 0, s[i].width, SDL_min(s[i].height, s[0].height), GL_RGBA, GL_UNSIGNED_BYTE,
                     (uint8_t *)out->pixels + 4 * i * s[0].width);
    }
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    bool ok = SDL_FlipSurface(out, SDL_FLIP_VERTICAL) && SDL_SavePNG(out, path);
    SDL_DestroySurface(out);
    return ok;
}
