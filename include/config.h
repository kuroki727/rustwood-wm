#ifndef RW_CONFIG_H
#define RW_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
enum action { ACT_NONE, ACT_TERMINAL, ACT_CLOSE, ACT_CYCLE, ACT_EXIT, ACT_MOVE, ACT_RESIZE };
struct binding {
    uint32_t modifiers, button;
    xkb_keysym_t sym;
    enum action action;
};
struct config {
    char terminal[512], layout[128], options[256];
    bool focus_follows_mouse;
    float background[4];
    struct binding bindings[32];
    size_t binding_count;
};
void config_defaults(struct config *c);
bool config_load(struct config *c, const char *path, bool optional, char *error, size_t size);
bool binding_parse(const char *key, const char *action, struct binding *b);
#endif
