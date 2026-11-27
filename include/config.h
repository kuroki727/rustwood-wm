#ifndef RW_CONFIG_H
#define RW_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
#define RW_WORKSPACES 9
#define RW_BINDINGS 64
#define RW_RULES 32
#define RW_MONITORS 16
#define RW_AUTOSTART 16
enum action {
    ACT_NONE,
    ACT_TERMINAL,
    ACT_CLOSE,
    ACT_CYCLE,
    ACT_EXIT,
    ACT_MOVE,
    ACT_RESIZE,
    ACT_LAUNCHER,
    ACT_FULLSCREEN,
    ACT_MAXIMIZE,
    ACT_MINIMIZE,
    ACT_RESTORE,
    ACT_LEFT,
    ACT_RIGHT,
    ACT_UP,
    ACT_DOWN,
    ACT_RELOAD,
    ACT_WORKSPACE1,
    ACT_WORKSPACE9 = ACT_WORKSPACE1 + 8,
    ACT_SEND1,
    ACT_SEND9 = ACT_SEND1 + 8
};
struct binding {
    uint32_t modifiers, button;
    xkb_keysym_t sym;
    enum action action;
};
struct window_rule {
    char app_id[128], title[128], output[128];
    int workspace, x, y, width, height;
    bool position, maximized, fullscreen;
};
struct monitor_config {
    char name[128];
    int x, y, width, height, refresh;
    double scale;
    bool enabled;
};
struct config {
    char terminal[512], launcher[512], layout[128], options[256];
    bool focus_follows_mouse, animations;
    int border_width, snap_distance, workspace_count;
    float background[4], active_border[4], inactive_border[4];
    struct binding bindings[RW_BINDINGS];
    size_t binding_count;
    struct window_rule rules[RW_RULES];
    size_t rule_count;
    struct monitor_config monitors[RW_MONITORS];
    size_t monitor_count;
    char autostart[RW_AUTOSTART][512];
    size_t autostart_count;
};
void config_defaults(struct config *c);
bool config_load(struct config *c, const char *path, bool optional, char *error, size_t size);
bool binding_parse(const char *key, const char *action, struct binding *b);
bool action_parse(const char *name, enum action *action);
#endif
