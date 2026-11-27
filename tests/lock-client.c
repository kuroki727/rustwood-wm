#define _POSIX_C_SOURCE 200809L
/* Test locker: one wl_output, explicit unlock or deliberate client disconnect. */
#include "session-lock-client.h"
#include <assert.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
struct client {
    struct wl_display *display;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_output *output;
    struct ext_session_lock_manager_v1 *manager;
    struct ext_session_lock_v1 *lock;
    struct ext_session_lock_surface_v1 *role;
    struct wl_surface *surface;
    struct wl_buffer *buffer;
    bool locked, configured;
};
static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
                   uint32_t version) {
    (void)version;
    struct client *c = data;
    if (!strcmp(interface, "wl_compositor"))
        c->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
    if (!strcmp(interface, "wl_shm"))
        c->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    if (!strcmp(interface, "wl_output") && !c->output)
        c->output = wl_registry_bind(registry, name, &wl_output_interface, 1);
    if (!strcmp(interface, "ext_session_lock_manager_v1"))
        c->manager = wl_registry_bind(registry, name, &ext_session_lock_manager_v1_interface, 1);
}
static void removed(void *data, struct wl_registry *r, uint32_t name) {
    (void)data;
    (void)r;
    (void)name;
}
static const struct wl_registry_listener registry_listener = {global, removed};
static void locked(void *data, struct ext_session_lock_v1 *lock) {
    (void)lock;
    ((struct client *)data)->locked = true;
}
static void finished(void *data, struct ext_session_lock_v1 *lock) {
    (void)data;
    (void)lock;
    abort();
}
static const struct ext_session_lock_v1_listener lock_listener = {locked, finished};
static void configured(void *data, struct ext_session_lock_surface_v1 *role, uint32_t serial,
                       uint32_t width, uint32_t height) {
    struct client *c = data;
    ext_session_lock_surface_v1_ack_configure(role, serial);
    assert(width > 0 && height > 0 && width <= 32768 && height <= 32768);
    char path[] = "/tmp/rustwood-lock-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    unlink(path);
    size_t size = (size_t)width * height * 4;
    assert(ftruncate(fd, size) == 0);
    void *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(pixels != MAP_FAILED);
    memset(pixels, 0, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(c->shm, fd, size);
    struct wl_buffer *buffer =
        wl_shm_pool_create_buffer(pool, 0, width, height, width * 4, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    munmap(pixels, size);
    close(fd);
    if (c->buffer)
        wl_buffer_destroy(c->buffer);
    c->buffer = buffer;
    wl_surface_attach(c->surface, buffer, 0, 0);
    wl_surface_damage(c->surface, 0, 0, width, height);
    wl_surface_commit(c->surface);
    c->configured = true;
}
static const struct ext_session_lock_surface_v1_listener surface_listener = {configured};
int main(int argc, char **argv) {
    alarm(10);
    struct client c = {0};
    c.display = wl_display_connect(NULL);
    assert(c.display);
    struct wl_registry *registry = wl_display_get_registry(c.display);
    wl_registry_add_listener(registry, &registry_listener, &c);
    assert(wl_display_roundtrip(c.display) >= 0);
    assert(c.compositor && c.shm && c.output && c.manager);
    c.lock = ext_session_lock_manager_v1_lock(c.manager);
    ext_session_lock_v1_add_listener(c.lock, &lock_listener, &c);
    c.surface = wl_compositor_create_surface(c.compositor);
    c.role = ext_session_lock_v1_get_lock_surface(c.lock, c.surface, c.output);
    ext_session_lock_surface_v1_add_listener(c.role, &surface_listener, &c);
    while (!c.locked || !c.configured)
        assert(wl_display_dispatch(c.display) >= 0);
    puts("locked");
    fflush(stdout);
    char command;
    assert(read(STDIN_FILENO, &command, 1) == 1);
    bool crash = argc > 1 && !strcmp(argv[1], "--crash");
    if (crash) {
        struct wl_proxy *proxies[] = {(struct wl_proxy *)c.role,    (struct wl_proxy *)c.surface,
                                      (struct wl_proxy *)c.buffer,  (struct wl_proxy *)c.lock,
                                      (struct wl_proxy *)c.manager, (struct wl_proxy *)c.output,
                                      (struct wl_proxy *)c.shm,     (struct wl_proxy *)c.compositor,
                                      (struct wl_proxy *)registry};
        for (size_t i = 0; i < sizeof(proxies) / sizeof(*proxies); i++)
            wl_proxy_destroy(proxies[i]);
        wl_display_disconnect(c.display);
        return 0;
    }
    ext_session_lock_surface_v1_destroy(c.role);
    wl_surface_destroy(c.surface);
    wl_buffer_destroy(c.buffer);
    ext_session_lock_v1_unlock_and_destroy(c.lock);
    ext_session_lock_manager_v1_destroy(c.manager);
    wl_output_destroy(c.output);
    wl_shm_destroy(c.shm);
    wl_compositor_destroy(c.compositor);
    wl_registry_destroy(registry);
    if (!crash)
        assert(wl_display_roundtrip(c.display) >= 0);
    wl_display_disconnect(c.display);
    return 0;
}
