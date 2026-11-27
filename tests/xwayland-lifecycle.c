#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/xwayland/xwayland.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "XWayland lifecycle failed: %s\n", #x);                                \
            abort();                                                                               \
        }                                                                                          \
    } while (0)
int main(void) {
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_RENDERER", "pixman", 1);
    setenv("WLR_HEADLESS_OUTPUTS", "1", 1);
    struct server s = {0};
    config_defaults(&s.config);
    CHECK(server_init(&s, false));
    for (int i = 0; i < 1000; i++) {
        struct wlr_xwayland_surface x = {.window_id = 100 + (unsigned)i};
        struct wl_signal *events[] = {
            &x.events.associate,          &x.events.dissociate,       &x.events.destroy,
            &x.events.request_configure,  &x.events.request_activate, &x.events.request_move,
            &x.events.request_resize,     &x.events.request_minimize, &x.events.request_maximize,
            &x.events.request_fullscreen, &x.events.set_geometry};
        for (size_t j = 0; j < sizeof(events) / sizeof(*events); j++)
            wl_signal_init(events[j]);
        xwayland_new(&s.new_xsurface, &x);
        CHECK(wl_list_length(&s.xviews) == 1);
        CHECK(xwayland_visible_count(&s) == 0);
        char snapshot[256];
        xwayland_inspect(&s, snapshot, sizeof(snapshot));
        CHECK(strstr(snapshot, "\"mapped\":false"));
        wl_signal_emit_mutable(&x.events.dissociate, NULL);
        wl_signal_emit_mutable(&x.events.destroy, NULL);
        CHECK(wl_list_empty(&s.xviews));
        for (size_t j = 0; j < sizeof(events) / sizeof(*events); j++)
            CHECK(wl_list_empty(&events[j]->listener_list));
        xwayland_inspect(&s, snapshot, sizeof(snapshot));
        CHECK(!strcmp(snapshot, "[]"));
    }
    server_finish(&s);
    puts("PASS: 1000 XWayland object create/dissociate/destroy cycles, list and listener cleanup");
}
