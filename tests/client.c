/* A real wl_shm/xdg-shell client for headless lifecycle and focus testing. */
#include "layer-shell-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "client: failed: %s (line %d)\n", #x, __LINE__);                       \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
struct client {
    struct wl_display *display;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct xdg_wm_base *shell;
    struct zwlr_layer_shell_v1 *layers;
    struct wl_seat *seat;
    struct wl_pointer *pointer;
    struct wl_keyboard *keyboard;
    struct wl_surface *keyboard_focus;
    uint32_t capabilities, requested_seat_version;
    bool capabilities_seen, no_input;
    unsigned pointer_enters, pointer_motions, pointer_presses, pointer_releases, pointer_axes,
        pointer_frames;
    unsigned keyboard_enters, keyboard_presses, keyboard_releases;
    uint32_t axis_time, axis_orientation, axis_source;
    wl_fixed_t axis_value, pointer_x, pointer_y;
    int32_t axis_discrete;
    unsigned source_events, discrete_events, event_sequence, axis_sequence, frame_sequence;
    uint32_t press_serial, requested_version, negotiated_version;
    int control;
    bool disconnected;
};
struct window {
    struct wl_surface *surface;
    struct xdg_surface *xdg;
    struct xdg_toplevel *top;
    bool configured, active, closed, capabilities_received;
};
static void ping(void *data, struct xdg_wm_base *shell, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(shell, serial);
}
static const struct xdg_wm_base_listener shell_listener = {.ping = ping};
static const struct wl_seat_listener seat_listener;
static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
                   uint32_t version) {
    struct client *c = data;
    if (!strcmp(interface, wl_compositor_interface.name))
        c->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
    else if (!strcmp(interface, wl_shm_interface.name))
        c->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    else if (!strcmp(interface, zwlr_layer_shell_v1_interface.name))
        c->layers = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, 4);
    else if (!strcmp(interface, xdg_wm_base_interface.name)) {
        c->negotiated_version = version < c->requested_version ? version : c->requested_version;
        c->shell = wl_registry_bind(registry, name, &xdg_wm_base_interface, c->negotiated_version);
        CHECK(xdg_wm_base_get_version(c->shell) == c->negotiated_version);
        fprintf(stderr, "smoke-client: xdg-shell advertised=%u requested=%u bound=%u\n", version,
                c->requested_version, c->negotiated_version);
        xdg_wm_base_add_listener(c->shell, &shell_listener, c);
    } else if (!strcmp(interface, wl_seat_interface.name)) {
        uint32_t bound = version < c->requested_seat_version ? version : c->requested_seat_version;
        c->seat = wl_registry_bind(registry, name, &wl_seat_interface, bound);
        wl_seat_add_listener(c->seat, &seat_listener, c);
        fprintf(stderr, "smoke-client: seat advertised=%u requested=%u bound=%u\n", version,
                c->requested_seat_version, bound);
    }
}
static void pointer_enter(void *data, struct wl_pointer *p, uint32_t serial,
                          struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
    struct client *c = data;
    c->pointer_enters++;
    c->pointer_x = x;
    c->pointer_y = y;
    (void)p;
    (void)serial;
    (void)surface;
    (void)x;
    (void)y;
}
static void pointer_leave(void *data, struct wl_pointer *p, uint32_t serial,
                          struct wl_surface *surface) {
    (void)data;
    (void)p;
    (void)serial;
    (void)surface;
}
static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time, wl_fixed_t x,
                           wl_fixed_t y) {
    struct client *c = data;
    c->pointer_motions++;
    c->pointer_x = x;
    c->pointer_y = y;
    (void)p;
    (void)time;
    (void)x;
    (void)y;
}
static void pointer_button(void *data, struct wl_pointer *p, uint32_t serial, uint32_t time,
                           uint32_t button, uint32_t state) {
    (void)p;
    (void)time;
    (void)button;
    struct client *c = data;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        c->press_serial = serial;
        c->pointer_presses++;
    } else
        c->pointer_releases++;
}
static void pointer_axis(void *data, struct wl_pointer *p, uint32_t time, uint32_t axis,
                         wl_fixed_t value) {
    struct client *c = data;
    c->pointer_axes++;
    c->axis_time = time;
    c->axis_orientation = axis;
    c->axis_value = value;
    c->axis_sequence = ++c->event_sequence;
    (void)p;
}
static void pointer_frame(void *data, struct wl_pointer *p) {
    struct client *c = data;
    c->pointer_frames++;
    c->frame_sequence = ++c->event_sequence;
    (void)p;
}
static void pointer_axis_source(void *data, struct wl_pointer *p, uint32_t source) {
    struct client *c = data;
    c->axis_source = source;
    c->source_events++;
    (void)p;
}
static void pointer_axis_stop(void *data, struct wl_pointer *p, uint32_t time, uint32_t axis) {
    (void)data;
    (void)p;
    (void)time;
    (void)axis;
}
static void pointer_axis_discrete(void *data, struct wl_pointer *p, uint32_t axis,
                                  int32_t discrete) {
    struct client *c = data;
    c->axis_discrete = discrete;
    c->discrete_events++;
    (void)p;
    (void)axis;
}
static const struct wl_pointer_listener pointer_listener = {.enter = pointer_enter,
                                                            .leave = pointer_leave,
                                                            .motion = pointer_motion,
                                                            .button = pointer_button,
                                                            .axis = pointer_axis,
                                                            .frame = pointer_frame,
                                                            .axis_source = pointer_axis_source,
                                                            .axis_stop = pointer_axis_stop,
                                                            .axis_discrete = pointer_axis_discrete};
static void keyboard_keymap(void *data, struct wl_keyboard *kb, uint32_t format, int32_t fd,
                            uint32_t size) {
    (void)data;
    (void)kb;
    (void)format;
    (void)size;
    close(fd);
}
static void keyboard_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                           struct wl_surface *surface, struct wl_array *keys) {
    (void)kb;
    (void)serial;
    (void)keys;
    struct client *c = data;
    c->keyboard_focus = surface;
    c->keyboard_enters++;
}
static void keyboard_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                           struct wl_surface *surface) {
    (void)kb;
    (void)serial;
    (void)surface;
    struct client *c = data;
    c->keyboard_focus = NULL;
}
static void keyboard_key(void *data, struct wl_keyboard *kb, uint32_t serial, uint32_t time,
                         uint32_t key, uint32_t state) {
    (void)kb;
    (void)serial;
    (void)time;
    (void)key;
    struct client *c = data;
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
        c->keyboard_presses++;
    else
        c->keyboard_releases++;
}
static void keyboard_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                               uint32_t depressed, uint32_t latched, uint32_t locked,
                               uint32_t group) {
    (void)data;
    (void)kb;
    (void)serial;
    (void)depressed;
    (void)latched;
    (void)locked;
    (void)group;
}
static void keyboard_repeat(void *data, struct wl_keyboard *kb, int32_t rate, int32_t delay) {
    (void)data;
    (void)kb;
    (void)rate;
    (void)delay;
}
static const struct wl_keyboard_listener keyboard_listener = {.keymap = keyboard_keymap,
                                                              .enter = keyboard_enter,
                                                              .leave = keyboard_leave,
                                                              .key = keyboard_key,
                                                              .modifiers = keyboard_modifiers,
                                                              .repeat_info = keyboard_repeat};
static void release_pointer(struct client *c) {
    if (!c->pointer)
        return;
    if (wl_pointer_get_version(c->pointer) >= WL_POINTER_RELEASE_SINCE_VERSION)
        wl_pointer_release(c->pointer);
    else
        wl_pointer_destroy(c->pointer);
    c->pointer = NULL;
}
static void release_keyboard(struct client *c) {
    if (!c->keyboard)
        return;
    if (wl_keyboard_get_version(c->keyboard) >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
        wl_keyboard_release(c->keyboard);
    else
        wl_keyboard_destroy(c->keyboard);
    c->keyboard = NULL;
    c->keyboard_focus = NULL;
}
static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
    struct client *c = data;
    c->capabilities = caps;
    c->capabilities_seen = true;
    if (caps & WL_SEAT_CAPABILITY_POINTER) {
        if (!c->pointer) {
            c->pointer = wl_seat_get_pointer(seat);
            CHECK(c->pointer);
            wl_pointer_add_listener(c->pointer, &pointer_listener, c);
        }
    } else
        release_pointer(c);
    if (caps & WL_SEAT_CAPABILITY_KEYBOARD) {
        if (!c->keyboard) {
            c->keyboard = wl_seat_get_keyboard(seat);
            CHECK(c->keyboard);
            wl_keyboard_add_listener(c->keyboard, &keyboard_listener, c);
        }
    } else
        release_keyboard(c);
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {
    (void)data;
    (void)seat;
    (void)name;
}
static const struct wl_seat_listener seat_listener = {.capabilities = seat_capabilities,
                                                      .name = seat_name};
static void removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}
static const struct wl_registry_listener registry_listener = {global, removed};
static void configured(void *data, struct xdg_surface *surface, uint32_t serial) {
    struct window *w = data;
    CHECK(w->capabilities_received ==
          (xdg_toplevel_get_version(w->top) >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION));
    w->configured = true;
    xdg_surface_ack_configure(surface, serial);
}
static const struct xdg_surface_listener xdg_listener = {.configure = configured};
static void top_configure(void *data, struct xdg_toplevel *top, int32_t width, int32_t height,
                          struct wl_array *states) {
    (void)top;
    (void)width;
    (void)height;
    struct window *w = data;
    w->active = false;
    uint32_t *state;
    wl_array_for_each(state, states) {
        uint32_t version = xdg_toplevel_get_version(top);
        if (*state >= XDG_TOPLEVEL_STATE_TILED_LEFT && *state <= XDG_TOPLEVEL_STATE_TILED_BOTTOM)
            CHECK(version >= XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION);
        if (*state == XDG_TOPLEVEL_STATE_SUSPENDED)
            CHECK(version >= XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION);
        if (*state >= XDG_TOPLEVEL_STATE_CONSTRAINED_LEFT &&
            *state <= XDG_TOPLEVEL_STATE_CONSTRAINED_BOTTOM)
            CHECK(version >= XDG_TOPLEVEL_STATE_CONSTRAINED_LEFT_SINCE_VERSION);
        if (*state == XDG_TOPLEVEL_STATE_ACTIVATED)
            w->active = true;
    }
}
static void close_window(void *data, struct xdg_toplevel *top) {
    struct window *w = data;
    w->closed = true;
    (void)top;
}
static void configure_bounds(void *data, struct xdg_toplevel *top, int32_t width, int32_t height) {
    (void)data;
    (void)width;
    (void)height;
    CHECK(xdg_toplevel_get_version(top) >= XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION);
}
static void wm_capabilities(void *data, struct xdg_toplevel *top, struct wl_array *capabilities) {
    struct window *w = data;
    CHECK(xdg_toplevel_get_version(top) >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION);
    CHECK(capabilities->size == 3 * sizeof(uint32_t));

    w->capabilities_received = true;
}
static const struct xdg_toplevel_listener top_listener = {.configure = top_configure,
                                                          .close = close_window,
                                                          .configure_bounds = configure_bounds,
                                                          .wm_capabilities = wm_capabilities};
static void sync_client(struct client *c) {
    if (c->disconnected)
        return;
    for (int i = 0; i < 3; i++)
        CHECK(wl_display_roundtrip(c->display) >= 0);
}
static void driver_command(struct client *c, char command) {
    if (c->control < 0)
        return;
    CHECK(wl_display_flush(c->display) >= 0);
    CHECK(write(c->control, &command, 1) == 1);
    char reply;
    CHECK(read(c->control, &reply, 1) == 1 && reply == 'K');
    if (command != 'H')
        sync_client(c);
}
static void buffer_release(void *data, struct wl_buffer *buffer) {
    (void)data;
    (void)buffer;
}
static const struct wl_buffer_listener buffer_listener = {.release = buffer_release};
static struct wl_buffer *buffer_create(struct client *c) {
    char path[] = "/tmp/rustwood-shm-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    unlink(path);
    const size_t size = 320 * 240 * 4;
    CHECK(ftruncate(fd, (off_t)size) == 0);
    void *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(pixels != MAP_FAILED);
    memset(pixels, 0x99, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(c->shm, fd, (int32_t)size);
    CHECK(pool);
    struct wl_buffer *buffer =
        wl_shm_pool_create_buffer(pool, 0, 320, 240, 320 * 4, WL_SHM_FORMAT_XRGB8888);
    CHECK(buffer);
    wl_buffer_add_listener(buffer, &buffer_listener, NULL);
    wl_shm_pool_destroy(pool);
    munmap(pixels, size);
    close(fd);
    return buffer;
}
static void frame_done(void *data, struct wl_callback *cb, uint32_t time) {
    (void)time;
    bool *done = data;
    *done = true;
    wl_callback_destroy(cb);
}
static const struct wl_callback_listener frame_listener = {.done = frame_done};
static void window_create(struct client *c, struct window *w, struct wl_buffer *buffer) {
    memset(w, 0, sizeof(*w));
    w->surface = wl_compositor_create_surface(c->compositor);
    CHECK(w->surface);
    w->xdg = xdg_wm_base_get_xdg_surface(c->shell, w->surface);
    CHECK(w->xdg);
    CHECK(xdg_surface_get_version(w->xdg) == c->negotiated_version);
    xdg_surface_add_listener(w->xdg, &xdg_listener, w);
    w->top = xdg_surface_get_toplevel(w->xdg);
    CHECK(w->top);
    CHECK(xdg_toplevel_get_version(w->top) == c->negotiated_version);
    xdg_toplevel_add_listener(w->top, &top_listener, w);
    xdg_toplevel_set_app_id(w->top, "rustwood-smoke");
    xdg_toplevel_set_min_size(w->top, 100, 80);
    xdg_toplevel_set_max_size(w->top, 800, 600);
    wl_surface_commit(w->surface);
    sync_client(c);
    CHECK(w->configured);
    bool frame_received = false;
    struct wl_callback *cb = wl_surface_frame(w->surface);
    wl_callback_add_listener(cb, &frame_listener, &frame_received);
    wl_surface_attach(w->surface, buffer, 0, 0);
    wl_surface_damage(w->surface, 0, 0, 320, 240);
    wl_surface_commit(w->surface);
    sync_client(c);
    CHECK(w->active);
    while (!frame_received)
        CHECK(wl_display_dispatch(c->display) >= 0);
}
static void window_destroy(struct client *c, struct window *w) {
    xdg_toplevel_destroy(w->top);
    xdg_surface_destroy(w->xdg);
    wl_surface_destroy(w->surface);
    sync_client(c);
}
struct popup_state {
    struct xdg_surface *xdg;
    bool configured;
};
static void popup_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
    struct popup_state *p = data;
    p->configured = true;
    xdg_surface_ack_configure(surface, serial);
}
static const struct xdg_surface_listener popup_listener = {.configure = popup_configure};
static void popup_geometry(void *data, struct xdg_popup *popup, int32_t x, int32_t y, int32_t width,
                           int32_t height) {
    (void)data;
    (void)popup;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}
static void popup_done(void *data, struct xdg_popup *popup) {
    (void)data;
    (void)popup;
}
static void popup_repositioned(void *data, struct xdg_popup *popup, uint32_t token) {
    (void)data;
    (void)popup;
    (void)token;
}
static const struct xdg_popup_listener popup_events = {
    .configure = popup_geometry, .popup_done = popup_done, .repositioned = popup_repositioned};
static void popup_test(struct client *c, struct window *parent, struct wl_buffer *buffer,
                       bool hold) {
    struct wl_surface *surface = wl_compositor_create_surface(c->compositor);
    struct popup_state p = {.xdg = xdg_wm_base_get_xdg_surface(c->shell, surface)};
    xdg_surface_add_listener(p.xdg, &popup_listener, &p);
    struct xdg_positioner *positioner = xdg_wm_base_create_positioner(c->shell);
    xdg_positioner_set_size(positioner, 100, 80);
    xdg_positioner_set_anchor_rect(positioner, 10, 10, 10, 10);
    xdg_positioner_set_constraint_adjustment(positioner,
                                             XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                                 XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
    struct xdg_popup *popup = xdg_surface_get_popup(p.xdg, parent->xdg, positioner);
    xdg_popup_add_listener(popup, &popup_events, &p);
    xdg_positioner_destroy(positioner);
    wl_surface_commit(surface);
    sync_client(c);
    CHECK(p.configured);
    wl_surface_attach(surface, buffer, 0, 0);
    wl_surface_damage(surface, 0, 0, 320, 240);
    wl_surface_commit(surface);
    sync_client(c);
    driver_command(c, 'U');
    if (hold) {
        driver_command(c, 'H');
        while (wl_display_dispatch(c->display) >= 0) {
        }
        c->disconnected = true;
    }
    xdg_popup_destroy(popup);
    xdg_surface_destroy(p.xdg);
    wl_surface_destroy(surface);
    sync_client(c);
}
struct layer_state {
    bool configured;
    uint32_t width, height;
};
static void layer_configure(void *data, struct zwlr_layer_surface_v1 *surface, uint32_t serial,
                            uint32_t width, uint32_t height) {
    struct layer_state *state = data;
    state->configured = true;
    state->width = width;
    state->height = height;
    zwlr_layer_surface_v1_ack_configure(surface, serial);
}
static void layer_closed(void *data, struct zwlr_layer_surface_v1 *surface) {
    (void)data;
    (void)surface;
    CHECK(false);
}
static const struct zwlr_layer_surface_v1_listener layer_events = {
    .configure = layer_configure,
    .closed = layer_closed,
};
static void layer_test(struct client *c, struct wl_buffer *buffer, struct window *parent,
                       bool interactive) {
    CHECK(c->layers);
    struct wl_surface *surface = wl_compositor_create_surface(c->compositor);
    struct zwlr_layer_surface_v1 *layer = zwlr_layer_shell_v1_get_layer_surface(
        c->layers, surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "rustwood-test-launcher");
    struct layer_state state = {0};
    zwlr_layer_surface_v1_add_listener(layer, &layer_events, &state);
    zwlr_layer_surface_v1_set_size(layer, 320, 240);
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(surface);
    sync_client(c);
    CHECK(state.configured && state.width == 320 && state.height == 240);
    for (int i = 0; i < 2; i++) {
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, 320, 240);
        wl_surface_commit(surface);
        sync_client(c);
        if (interactive)
            CHECK(c->keyboard_focus == surface);
        driver_command(c, 'L');
        wl_surface_attach(surface, NULL, 0, 0);
        wl_surface_commit(surface);
        sync_client(c);
        if (interactive)
            CHECK(c->keyboard_focus == parent->surface);
        if (i == 0) {
            state.configured = false;
            zwlr_layer_surface_v1_set_size(layer, 320, 240);
            zwlr_layer_surface_v1_set_keyboard_interactivity(
                layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
            wl_surface_commit(surface);
            sync_client(c);
            CHECK(state.configured);
        }
    }
    zwlr_layer_surface_v1_destroy(layer);
    wl_surface_destroy(surface);
    sync_client(c);
    driver_command(c, 'J');
}
static void timeout_client(int sig) {
    (void)sig;
    static const char message[] =
        "smoke-client: timed out waiting for protocol/control/frame progress\n";
    (void)write(STDERR_FILENO, message, sizeof(message) - 1);
    _exit(124);
}
int main(int argc, char **argv) {
    signal(SIGALRM, timeout_client);
    alarm(10);
    bool hold = false, persistent = false;
    struct client c = {.control = -1, .requested_version = 3, .requested_seat_version = 7};
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--persistent"))
            persistent = true;
        else if (!strcmp(argv[i], "--hold"))
            hold = true;
        else if (!strcmp(argv[i], "--driver")) {
        } else if (!strcmp(argv[i], "--no-input"))
            c.no_input = true;
        else if (!strcmp(argv[i], "--seat-version") && i + 1 < argc) {
            char *end;
            unsigned long version = strtoul(argv[++i], &end, 10);
            CHECK(!*end && version >= 1 && version <= 7);
            c.requested_seat_version = (uint32_t)version;
        } else if (!strcmp(argv[i], "--xdg-version") && i + 1 < argc) {
            char *end;
            unsigned long version = strtoul(argv[++i], &end, 10);
            CHECK(!*end && version >= 1 && version <= (unsigned)xdg_wm_base_interface.version);
            c.requested_version = (uint32_t)version;
        } else
            CHECK(false);
    }
    const char *fd = getenv("RUSTWOOD_TEST_CONTROL");
    if (fd)
        c.control = atoi(fd);
    c.display = wl_display_connect(NULL);
    CHECK(c.display);
    struct wl_registry *registry = wl_display_get_registry(c.display);
    wl_registry_add_listener(registry, &registry_listener, &c);
    sync_client(&c);
    CHECK(c.compositor && c.shm && c.shell && c.seat);
    CHECK(c.negotiated_version == (c.requested_version < 5 ? c.requested_version : 5));
    bool interactive = c.control >= 0 && !c.no_input;
    CHECK(c.capabilities_seen);
    if (interactive)
        CHECK(c.pointer && c.keyboard &&
              c.capabilities == (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD));
    else if (!persistent)
        CHECK(!c.pointer && !c.keyboard && c.capabilities == 0);
    struct wl_buffer *buffer = buffer_create(&c);
    if (persistent) {
        struct window w;
        window_create(&c, &w, buffer);
        puts("mapped");
        fflush(stdout);
        while (!w.closed)
            CHECK(wl_display_dispatch(c.display) >= 0);
        window_destroy(&c, &w);
    }
    for (int i = 0; i < (persistent ? 0 : hold ? 1 : 10); i++) {
        struct window a, b;
        window_create(&c, &a, buffer);
        window_create(&c, &b, buffer);
        CHECK(!a.active && b.active);
        if (hold) {
            popup_test(&c, &b, buffer, true);
            window_destroy(&c, &b);
            window_destroy(&c, &a);
            break;
        }
        driver_command(&c, 'S');
        if (i == 0 && interactive) {
            unsigned presses = c.pointer_presses, releases = c.pointer_releases,
                     axes = c.pointer_axes;
            /* Pointer capture is covered by move/resize requests below. */
            CHECK(c.pointer_presses == presses && c.pointer_releases == releases &&
                  c.pointer_axes == axes);
        }
        if (i == 0)
            driver_command(&c, 'B');
        driver_command(&c, 'C');
        if (c.control >= 0)
            CHECK(a.active && !b.active);
        if (interactive) {
            CHECK(c.keyboard_focus == a.surface);
            if (i == 0) {
                driver_command(&c, '-');
                CHECK(!c.pointer && c.keyboard && c.capabilities == WL_SEAT_CAPABILITY_KEYBOARD);
                driver_command(&c, 'k');
                CHECK(!c.pointer && !c.keyboard && c.capabilities == 0);
                driver_command(&c, '+');
                CHECK(c.pointer && !c.keyboard && c.capabilities == WL_SEAT_CAPABILITY_POINTER);
                driver_command(&c, 'K');
                CHECK(c.pointer && c.keyboard &&
                      c.capabilities == (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD));
            }
            driver_command(&c, 'M');
            driver_command(&c, 'R');
            driver_command(&c, 'N');
            driver_command(&c, 'P');
            CHECK(c.press_serial);
            xdg_toplevel_move(a.top, c.seat, c.press_serial);
            sync_client(&c);
            driver_command(&c, 'V');
            driver_command(&c, 'P');
            xdg_toplevel_resize(a.top, c.seat, c.press_serial, XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT);
            sync_client(&c);
            driver_command(&c, 'W');
            driver_command(&c, 'C');
            CHECK(b.active && !a.active && c.keyboard_focus == b.surface);
            xdg_toplevel_move(b.top, c.seat, 0);
            xdg_toplevel_resize(b.top, c.seat, 0, XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
            sync_client(&c);
            driver_command(&c, 'I');
            unsigned presses = c.keyboard_presses, releases = c.keyboard_releases;
            unsigned axes = c.pointer_axes, frames = c.pointer_frames;
            unsigned enters = c.pointer_enters, motions = c.pointer_motions;
            unsigned button_presses = c.pointer_presses, button_releases = c.pointer_releases;
            driver_command(&c, 'T');
            fprintf(stderr,
                    "client pointer: enter=%u motion=%u press=%u release=%u; before=(%u,%u,%u,%u) "
                    "expected=(enter>=1,motion>%u,press=%u,release=%u) local=(%.1f,%.1f)\n",
                    c.pointer_enters, c.pointer_motions, c.pointer_presses, c.pointer_releases,
                    enters, motions, button_presses, button_releases, motions, button_presses + 1,
                    button_releases + 1, wl_fixed_to_double(c.pointer_x),
                    wl_fixed_to_double(c.pointer_y));
            CHECK(c.keyboard_presses == presses + 1 && c.keyboard_releases == releases + 1);
            CHECK(c.pointer_motions > motions);
            CHECK(c.pointer_presses == button_presses + 1 &&
                  c.pointer_releases == button_releases + 1);
            fprintf(stderr,
                    "client axis: pointer=v%u before=%u expected=%u actual=%u frames=%u->%u "
                    "time=%u orientation=%u delta=%.1f source_events=%u source=%u "
                    "discrete_events=%u discrete=%d axis_seq=%u frame_seq=%u\n",
                    wl_pointer_get_version(c.pointer), axes, axes + 1, c.pointer_axes, frames,
                    c.pointer_frames, c.axis_time, c.axis_orientation,
                    wl_fixed_to_double(c.axis_value), c.source_events, c.axis_source,
                    c.discrete_events, c.axis_discrete, c.axis_sequence, c.frame_sequence);
            CHECK(c.pointer_axes == axes + 1);
            CHECK(c.axis_time == 100 && c.axis_orientation == WL_POINTER_AXIS_VERTICAL_SCROLL);
            CHECK(c.axis_value == wl_fixed_from_int(15));
            if (wl_pointer_get_version(c.pointer) >= WL_POINTER_FRAME_SINCE_VERSION)
                CHECK(c.frame_sequence > c.axis_sequence);
            if (wl_pointer_get_version(c.pointer) >= WL_POINTER_FRAME_SINCE_VERSION)
                CHECK(c.pointer_frames > frames); /* Focus changes may also emit a frame. */
            CHECK(c.pointer_enters && c.pointer_motions && c.pointer_presses && c.pointer_releases);
        } else {
            driver_command(&c, 'C');
            CHECK(c.capabilities == 0 && !c.pointer && !c.keyboard);
        }
        layer_test(&c, buffer, &b, interactive);
        popup_test(&c, &b, buffer, false);
        if (interactive)
            driver_command(&c, 'D');
        window_destroy(&c, &b);
        CHECK(a.active);
        if (interactive)
            driver_command(&c, 'E');
        /* Reuse an xdg role across unmap/remap with a fresh initial handshake. */
        wl_surface_attach(a.surface, NULL, 0, 0);
        wl_surface_commit(a.surface);
        sync_client(&c);
        a.configured = false;
        wl_surface_commit(a.surface);
        sync_client(&c);
        CHECK(a.configured);
        wl_surface_attach(a.surface, buffer, 0, 0);
        wl_surface_commit(a.surface);
        sync_client(&c);
        CHECK(a.active);
        driver_command(&c, 'Q');
        if (c.control >= 0)
            CHECK(a.closed);
        window_destroy(&c, &a);
    }
    wl_buffer_destroy(buffer);
    release_pointer(&c);
    release_keyboard(&c);
    if (wl_seat_get_version(c.seat) >= WL_SEAT_RELEASE_SINCE_VERSION)
        wl_seat_release(c.seat);
    else
        wl_seat_destroy(c.seat);
    zwlr_layer_shell_v1_destroy(c.layers);
    xdg_wm_base_destroy(c.shell);
    wl_shm_destroy(c.shm);
    wl_compositor_destroy(c.compositor);
    wl_registry_destroy(registry);
    if (!c.disconnected)
        CHECK(wl_display_flush(c.display) >= 0);
    wl_display_disconnect(c.display);
    if (c.control >= 0)
        close(c.control);
    puts("xdg map/unmap/destroy, popup, invalid grabs, active-window focus restoration: OK");
    return 0;
}
