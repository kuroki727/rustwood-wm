/* Isolate backend/EGL/driver allocations: this target links no Rustwood objects. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/gles2.h>
#include <wlr/render/wlr_renderer.h>
int main(int argc, char **argv) {
    int repeat = 1;
    bool renderer_first = argc == 2 && !strcmp(argv[1], "--renderer-first");
    if (argc == 3 && !strcmp(argv[1], "--repeat"))
        repeat = atoi(argv[2]);
    else if (argc != 1 && !renderer_first)
        return 2;
    if (repeat < 1 || repeat > 10)
        return 2;
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_RENDERER", "rustwood-invalid", 1);
    for (int i = 0; i < repeat; i++) {
        struct wl_display *display = wl_display_create();
        if (!display)
            return 1;
        struct wlr_backend *backend =
            wlr_backend_autocreate(wl_display_get_event_loop(display), NULL);
        if (!backend) {
            wl_display_destroy(display);
            return 1;
        }
        struct wlr_renderer *renderer = wlr_renderer_autocreate(backend);
        bool created = renderer != NULL;
        fprintf(stderr, "driver probe iteration=%d renderer=%s\n", i + 1,
                !renderer                         ? "none"
                : wlr_renderer_is_gles2(renderer) ? "gles2"
                                                  : "other");
        if (!renderer_first)
            wlr_backend_destroy(backend);
        if (renderer)
            wlr_renderer_destroy(renderer);
        if (renderer_first)
            wlr_backend_destroy(backend);
        wl_display_destroy(display);
        if (!created)
            return 1;
    }
    puts("renderer lifecycle complete");
    return 0;
}
