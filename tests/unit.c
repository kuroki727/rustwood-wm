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
int main(int argc, char **argv) {
    CHECK(argc == 2);

    struct config c;
    char error[512];
    CHECK(config_load(&c, argv[1], false, error, sizeof(error)));
    CHECK(c.binding_count == 33);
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
    CHECK(c.workspace_count == 9 && !c.animations);
    CHECK(load_text(&c, "[workspaces]\ncount=4\n[[rules]]\napp_id='firefox'\nworkspace=3\nx=10\ny="
                        "20\n[[monitors]]\nname='eDP-1'\nscale=1.25\nx=-1920"));
    CHECK(c.workspace_count == 4 && c.rules[0].workspace == 3 && c.rules[0].position);
    CHECK(c.monitors[0].scale == 1.25 && c.monitors[0].x == -1920);
    const char *bad[] = {"[workspaces]\ncount=0",
                         "[workspaces]\ncount=10",
                         "[animations]\nenabled=true",
                         "[appearance]\nborder_width=-1",
                         "[[rules]]\nworkspace=10",
                         "[[monitors]]\nname='eDP-1'\nscale=nan",
                         "[[monitors]]\nname='eDP-1'\nwidth=1920",
                         "[keybindings]\n'Super+1'='send_to_10'"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        struct config saved = c;
        CHECK(!load_text(&c, bad[i]));
        CHECK(!memcmp(&saved, &c, sizeof(c)));
    }
    CHECK(binding_parse("Super+Shift+9", "send_to_9", &b) && b.action == ACT_SEND9);
    CHECK(binding_parse("Super+9", "workspace_9", &b) && b.action == ACT_WORKSPACE9);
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
