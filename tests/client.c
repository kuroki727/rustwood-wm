/* A real wl_shm/xdg-shell client for headless lifecycle and focus testing. */
#include "xdg-shell-client-protocol.h"
#include <fcntl.h>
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
    struct wl_seat *seat;
};
struct window {
    struct wl_surface *surface;
    struct xdg_surface *xdg;
    struct xdg_toplevel *top;
    bool configured, active;
};
static void ping(void *data, struct xdg_wm_base *shell, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(shell, serial);
}
static const struct xdg_wm_base_listener shell_listener = {.ping = ping};
static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
                   uint32_t version) {
    struct client *c = data;
    if (!strcmp(interface, wl_compositor_interface.name))
        c->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
    else if (!strcmp(interface, wl_shm_interface.name))
        c->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    else if (!strcmp(interface, xdg_wm_base_interface.name)) {
        c->shell =
            wl_registry_bind(registry, name, &xdg_wm_base_interface, version < 3 ? version : 3);
        xdg_wm_base_add_listener(c->shell, &shell_listener, c);
    } else if (!strcmp(interface, wl_seat_interface.name))
        c->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
}
static void removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}
static const struct wl_registry_listener registry_listener = {global, removed};
static void configured(void *data, struct xdg_surface *surface, uint32_t serial) {
    struct window *w = data;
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
    wl_array_for_each(state, states) if (*state == XDG_TOPLEVEL_STATE_ACTIVATED) w->active = true;
}
static void close_window(void *data, struct xdg_toplevel *top) {
    (void)data;
    (void)top;
}
static const struct xdg_toplevel_listener top_listener = {.configure = top_configure,
                                                          .close = close_window};
static void sync_client(struct client *c) {
    for (int i = 0; i < 3; i++)
        CHECK(wl_display_roundtrip(c->display) >= 0);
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
    xdg_surface_add_listener(w->xdg, &xdg_listener, w);
    w->top = xdg_surface_get_toplevel(w->xdg);
    CHECK(w->top);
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
static void popup_test(struct client *c, struct window *parent, struct wl_buffer *buffer) {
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
    xdg_popup_destroy(popup);
    xdg_surface_destroy(p.xdg);
    wl_surface_destroy(surface);
    sync_client(c);
}
int main(void) {
    struct client c = {0};
    c.display = wl_display_connect(NULL);
    CHECK(c.display);
    struct wl_registry *registry = wl_display_get_registry(c.display);
    wl_registry_add_listener(registry, &registry_listener, &c);
    sync_client(&c);
    CHECK(c.compositor && c.shm && c.shell && c.seat);
    struct wl_buffer *buffer = buffer_create(&c);
    for (int i = 0; i < 10; i++) {
        struct window a, b;
        window_create(&c, &a, buffer);
        window_create(&c, &b, buffer);
        CHECK(!a.active && b.active);
        /* Invalid serials must never authorize interactive operations or crash. */
        xdg_toplevel_move(b.top, c.seat, 0);
        xdg_toplevel_resize(b.top, c.seat, 0, XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
        sync_client(&c);
        popup_test(&c, &b, buffer);
        window_destroy(&c, &b);
        CHECK(a.active);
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
        window_destroy(&c, &a);
    }
    wl_buffer_destroy(buffer);
    wl_seat_destroy(c.seat);
    xdg_wm_base_destroy(c.shell);
    wl_shm_destroy(c.shm);
    wl_compositor_destroy(c.compositor);
    wl_registry_destroy(registry);
    CHECK(wl_display_flush(c.display) >= 0);
    wl_display_disconnect(c.display);
    puts("xdg map/unmap/destroy, popup, invalid grabs, active-window focus restoration: OK");
    return 0;
}
