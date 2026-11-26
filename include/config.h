#ifndef RW_CONFIG_H
#define RW_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
enum action {
    ACT_NONE,
    ACT_TERMINAL,
    ACT_CLOSE,
    ACT_CYCLE,
    ACT_EXIT,
    ACT_MOVE,
    ACT_RESIZE,
    ACT_LAUNCHER,
    ACT_PAN,
    ACT_ZOOM_IN,
    ACT_ZOOM_OUT,
    ACT_OVERVIEW,
    ACT_LEFT,
    ACT_RIGHT,
    ACT_UP,
    ACT_DOWN,
    ACT_HOME,
    ACT_ZOOM_RESET,
    ACT_FULLSCREEN
};
struct binding {
    uint32_t modifiers, button;
    int scroll;
    xkb_keysym_t sym;
    enum action action;
};
struct config {
    char terminal[512], launcher[512], layout[128], options[256];
    bool focus_follows_mouse;
    bool animations, diagnostics;
    bool reduced_motion, pan_smoothing, zoom_smoothing, zoom_to_cursor, inertia;
    double pan_sensitivity, pan_response_ms, zoom_sensitivity, zoom_response_ms;
    double default_zoom, inertia_friction;
    double min_zoom, max_zoom, zoom_step, pan_step, animation_ms, overview_padding;
    float background[4];
    struct binding bindings[32];
    size_t binding_count;
};
void config_defaults(struct config *c);
bool config_load(struct config *c, const char *path, bool optional, char *error, size_t size);
bool binding_parse(const char *key, const char *action, struct binding *b);
#endif
