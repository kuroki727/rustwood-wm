#include "canvas.h"
#include "config.h"
#include "policy.h"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static unsigned checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                           \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
static bool load_text(struct config *c, const char *text) {
    char name[] = "/tmp/rustwood-config-XXXXXX";
    int fd = mkstemp(name);
    CHECK(fd >= 0);
    FILE *f = fdopen(fd, "w");
    CHECK(f);
    CHECK(fputs(text, f) >= 0);
    CHECK(fclose(f) == 0);
    char error[512];
    bool ok = config_load(c, name, false, error, sizeof(error));
    unlink(name);
    return ok;
}
static void canvas_tests(void) {
    const double zooms[] = {0.01, 0.1, 0.5, 1, 2, 4, 16};
    for (size_t i = 0; i < sizeof(zooms) / sizeof(*zooms); i++) {
        struct camera c = {-1000000000.25, -9876.5, zooms[i]};
        struct point w = {-1000000400.75, -12000.25};
        struct point p = canvas_to_screen(c, w), back = canvas_to_world(c, p);
        CHECK(fabs(back.x - w.x) < 1e-6 && fabs(back.y - w.y) < 1e-6);
        /* Negative-origin output, logical units shared by scales 1, 1.5 and 2. */
        struct point anchor = {-1450.5, 123.25};
        struct point fixed = canvas_to_world(c, anchor);
        struct camera z = canvas_zoom_at(c, anchor, 2.5);
        struct point after = canvas_to_screen(z, fixed);
        CHECK(fabs(after.x - anchor.x) < 1e-6 && fabs(after.y - anchor.y) < 1e-6);
        z = canvas_interpolate(c, z, 0.45);
        after = canvas_to_screen(z, fixed);
        CHECK(fabs(after.x - anchor.x) < 1e-6 && fabs(after.y - anchor.y) < 1e-6);
        CHECK(canvas_contains((struct canvas_box){w.x, w.y, 320, 240}, back));
        CHECK(!canvas_contains((struct canvas_box){w.x, w.y, 320, 240},
                               (struct point){w.x + 320, w.y}));
    }
    struct canvas_box bounds = {-20000, -10000, 50000, 20000};
    struct canvas_box output = {-1920, 200, 1920, 1080};
    struct camera fit = canvas_fit(bounds, output, 40, 1e-12, 1);
    struct point a = canvas_to_screen(fit, (struct point){bounds.x, bounds.y});
    struct point b =
        canvas_to_screen(fit, (struct point){bounds.x + bounds.width, bounds.y + bounds.height});
    CHECK(a.x >= output.x + 39.99 && a.y >= output.y + 39.99);
    CHECK(b.x <= output.x + output.width - 39.99 && b.y <= output.y + output.height - 39.99);
    CHECK(canvas_interpolate((struct camera){0, 0, 1}, fit, 1).zoom == fit.zoom);
    struct config c;
    CHECK(load_text(&c, "[camera]\nanimations = false\nmin_zoom = 0.25\nmax_zoom = 3\n"));
    CHECK(!c.animations && c.min_zoom == 0.25 && c.max_zoom == 3);
    CHECK(!load_text(&c, "[camera]\nmin_zoom = 0"));
    CHECK(!load_text(&c, "[camera]\nmax_zoom = nan"));
    CHECK(!load_text(&c, "[camera]\nzoom_step = 1"));
    CHECK(!load_text(&c, "[camera]\nanimations = 1"));
    CHECK(!load_text(&c, "camera = 2"));
    CHECK(!load_text(&c, "[camera]\nunknown = 1"));
    CHECK(load_text(&c, "[camera]\ndiagnostics = true"));
    CHECK(c.diagnostics);
    CHECK(!load_text(&c, "[camera]\ndiagnostics = 1"));
    CHECK(load_text(&c, "[animations]\nenabled = false\nreduced_motion = true"));
    CHECK(!c.animations && c.reduced_motion);
    CHECK(load_text(&c, "[camera]\nzoom_step = 1.2\nanimation_ms = 90"));
    CHECK(fabs(c.zoom_sensitivity - log(1.2)) < 1e-12);
    CHECK(c.pan_response_ms == 90 && c.zoom_response_ms == 90);
    CHECK(load_text(&c, "[camera]\nanimation_ms = 90\npan_response_ms = 35"));
    CHECK(c.pan_response_ms == 35 && c.zoom_response_ms == 90);
    CHECK(load_text(&c, "[camera]\nanimation_ms = 10000"));
    CHECK(c.pan_response_ms == 10000 && c.zoom_response_ms == 10000);
    const char *bad[] = {"[camera]\npan_sensitivity = 0",
                         "[camera]\npan_response_ms = -1",
                         "[camera]\nzoom_sensitivity = inf",
                         "[camera]\nzoom_response_ms = nan",
                         "[camera]\ndefault_zoom = 9",
                         "[camera]\ninertia_friction = 0",
                         "[camera]\ninertia = 1",
                         "[camera]\nzoom_to_cursor = 2",
                         "[animations]\nenabled = 1",
                         "animations = false",
                         "[animations]\nreduced_motion = 'true'"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        struct config before = c;
        CHECK(!load_text(&c, bad[i]));
        CHECK(!memcmp(&c, &before, sizeof(c)));
    }
    struct binding bind;
    CHECK(binding_parse("Alt+Button2", "pan_camera", &bind) && bind.button != 0);
    CHECK(binding_parse("Ctrl+ScrollDown", "zoom_out", &bind) && bind.scroll == 1);
    CHECK(!binding_parse("Super+Button2", "zoom_in", &bind));
}
int main(int argc, char **argv) {
    CHECK(argc == 2);
    canvas_tests();
    struct config c;
    char error[512];
    CHECK(config_load(&c, argv[1], false, error, sizeof(error)));
    CHECK(c.binding_count == 17);
    CHECK(!strcmp(c.layout, "us,ru"));
    CHECK(!strcmp(c.launcher, "fuzzel"));
    struct config before = c;
    CHECK(!config_load(&c, "/does/not/exist/rustwood.toml", false, error, sizeof(error)));
    CHECK(!memcmp(&c, &before, sizeof(c)));
    CHECK(config_load(&c, "/does/not/exist/rustwood.toml", true, error, sizeof(error)));
    CHECK(!load_text(&c, "[general\nterminal = 3"));
    CHECK(!load_text(&c, "[general]\nterminal = 42"));
    CHECK(!load_text(&c, "[general]\nfocus_follows_mouse = 'yes'"));
    CHECK(!load_text(&c, "[appearance]\nbackground = '#zzzzzz'"));
    CHECK(!load_text(&c, "[appearance]\nbackground = '#12 345'"));
    CHECK(!load_text(&c, "[window]\nplacement = 'tile'"));
    CHECK(!load_text(&c, "[general]\nunknown = true"));
    CHECK(!load_text(&c, "[\"general||appearance\"]\nignored = 1"));
    CHECK(!load_text(&c, "general = 1"));
    CHECK(!load_text(&c, "[input]\nkeyboard = false"));
    CHECK(!load_text(&c, "[keybindings]\n'Super+Q' = 'typo'"));
    CHECK(!load_text(&c, "[keybindings]\n'Super+Q' = 'move_window'"));
    CHECK(!load_text(&c, "[keybindings]\n'Super+Button1' = 'exit'"));
    CHECK(!load_text(&c, "[keybindings]\n'Super+Q' = 'exit'\n'Super+q' = 'close_window'"));
    CHECK(load_text(&c, "[general]\nterminal = '/usr/bin/kitty'\nfocus_follows_mouse = "
                        "true\n[appearance]\nbackground = '#ff0080'\n[input.keyboard]\nlayout = "
                        "'us'\noptions = ''\n[keybindings]\n'Alt+Return' = 'spawn_terminal'"));
    CHECK(c.focus_follows_mouse);
    CHECK(c.background[0] == 1.f);
    CHECK(c.binding_count == 1);
    CHECK(c.bindings[0].modifiers == 8);
    CHECK(load_text(
        &c, "[general]\nlauncher = '/usr/bin/fuzzel'\n[keybindings]\n'Alt+D' = 'spawn_launcher'"));
    CHECK(c.bindings[0].action == ACT_LAUNCHER);
    CHECK(!load_text(&c, "[general]\nlauncher = 42"));
    struct binding b;
    CHECK(!binding_parse("Super+Super+Q", "exit", &b));
    CHECK(!binding_parse("Q+Shift", "exit", &b));
    CHECK(!binding_parse("Super+", "exit", &b));
    CHECK(!binding_parse("+Super+Q", "exit", &b));
    for (int i = 0; i < 100; i++)
        CHECK(load_text(&c, "[general]\nfocus_follows_mouse = true"));
    struct geometry g = placement_center((struct geometry){100, 50, 1000, 700}, 400, 300);
    CHECK(g.x == 400 && g.y == 250);
    g = placement_center((struct geometry){-1000, 0, 1000, 700}, 1200, 800);
    CHECK(g.x == -1100 && g.y == -50);
    struct geometry start = {100, 200, 400, 300};
    g = resize_geometry(start, 500, 500, 10, 100, 100, 600, 500);
    CHECK(g.width == 600 && g.height == 500 && g.x == 100);
    g = resize_geometry(start, 500, 500, 5, 100, 80, 0, 0);
    CHECK(g.width == 100 && g.height == 80 && g.x == 400 && g.y == 420);
    g = resize_geometry(start, 50, 50, 0, 0, 0, 0, 0);
    CHECK(g.width == 400 && g.height == 300);
    g = resize_geometry(start, INT_MIN, INT_MIN, 5, 1, 1, 800, 600);
    CHECK(g.width == 800 && g.height == 600 && g.x == -300 && g.y == -100);
    g = resize_geometry(start, INT_MAX, INT_MAX, 10, 1, 1, 800, 600);
    CHECK(g.width == 800 && g.height == 600);
    g = placement_center((struct geometry){INT_MIN, INT_MIN, 10, 10}, INT_MAX, INT_MAX);
    CHECK(g.x == INT_MIN && g.y == INT_MIN);
    struct wl_list windows;
    wl_list_init(&windows);
    CHECK(focus_next(&windows, NULL) == NULL);
    struct focus_node nodes[3] = {0};
    for (size_t i = 0; i < 3; i++)
        wl_list_insert(windows.prev, &nodes[i].link);
    CHECK(focus_next(&windows, NULL) == NULL);
    nodes[0].mapped = true;
    nodes[2].mapped = true;
    CHECK(focus_next(&windows, NULL) == &nodes[0]);
    CHECK(focus_next(&windows, &nodes[0]) == &nodes[2]);
    CHECK(focus_next(&windows, &nodes[2]) == &nodes[0]);
    nodes[0].mapped = false;
    CHECK(focus_next(&windows, &nodes[0]) == &nodes[2]);
    wl_list_remove(&nodes[2].link); /* active window destroyed */
    CHECK(focus_next(&windows, NULL) == NULL);
    nodes[1].mapped = true;
    CHECK(focus_next(&windows, NULL) == &nodes[1]);
    CHECK(focus_next(&windows, &nodes[1]) == &nodes[1]);
    wl_list_remove(&nodes[0].link);
    wl_list_remove(&nodes[1].link);
    CHECK(focus_next(&windows, NULL) == NULL);
    printf("%u checks passed\n", checks);
    return 0;
}
