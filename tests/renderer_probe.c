/* Isolate driver allocations from Rustwood: no scene, input, clients or camera. */
#include <stdlib.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/wlr_renderer.h>
int main(void) {
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_RENDERER", "rustwood-invalid", 1);
    struct wl_display *display = wl_display_create();
    if (!display)
        return 1;
    struct wlr_backend *backend = wlr_backend_autocreate(wl_display_get_event_loop(display), NULL);
    if (!backend) {
        wl_display_destroy(display);
        return 1;
    }
    struct wlr_renderer *renderer = wlr_renderer_autocreate(backend);
    wlr_backend_destroy(backend);
    if (renderer)
        wlr_renderer_destroy(renderer);
    wl_display_destroy(display);
    return renderer ? 0 : 1;
}
