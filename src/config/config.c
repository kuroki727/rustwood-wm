#include "config.h"
#include "toml.h"
#include <ctype.h>
#include <errno.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* xkb modifier bits match the wlroots keyboard modifier mask. */
#define SHIFT 1u
#define CTRL 4u
#define ALT 8u
#define SUPER 64u
static const char *action_names[] = {
    "",           "spawn_terminal", "close_window",  "cycle_focus",
    "exit",       "move_window",    "resize_window", "spawn_launcher",
    "fullscreen", "maximize",       "minimize",      "restore",
    "snap_left",  "snap_right",     "snap_up",       "snap_down",
    "reload"};
bool action_parse(const char *name, enum action *action) {
    for (size_t i = 1; i < sizeof(action_names) / sizeof(*action_names); i++)
        if (!strcmp(name, action_names[i])) {
            *action = (enum action)i;
            return true;
        }
    for (int i = 1; i <= RW_WORKSPACES; i++) {
        char text[32];
        snprintf(text, sizeof(text), "workspace_%d", i);
        if (!strcmp(name, text)) {
            *action = ACT_WORKSPACE1 + i - 1;
            return true;
        }
        snprintf(text, sizeof(text), "send_to_%d", i);
        if (!strcmp(name, text)) {
            *action = ACT_SEND1 + i - 1;
            return true;
        }
    }
    return false;
}
bool binding_parse(const char *key, const char *action, struct binding *b) {
    *b = (struct binding){0};
    if (!action_parse(action, &b->action) || !key[0] || key[0] == '+' ||
        key[strlen(key) - 1] == '+' || strstr(key, "++") || strlen(key) >= 128)
        return false;
    char copy[128];
    strcpy(copy, key);
    char *save = NULL;
    bool target = false;
    for (char *part = strtok_r(copy, "+", &save); part; part = strtok_r(NULL, "+", &save)) {
        uint32_t mod = !strcmp(part, "Super")   ? SUPER
                       : !strcmp(part, "Shift") ? SHIFT
                       : !strcmp(part, "Ctrl")  ? CTRL
                       : !strcmp(part, "Alt")   ? ALT
                                                : 0;
        if (mod) {
            if (target || (b->modifiers & mod))
                return false;
            b->modifiers |= mod;
        } else {
            if (target)
                return false;
            target = true;
            if (!strcmp(part, "Button1"))
                b->button = BTN_LEFT;
            else if (!strcmp(part, "Button2"))
                b->button = BTN_MIDDLE;
            else if (!strcmp(part, "Button3"))
                b->button = BTN_RIGHT;
            else
                b->sym =
                    xkb_keysym_to_lower(xkb_keysym_from_name(part, XKB_KEYSYM_CASE_INSENSITIVE));
            if (!b->button && b->sym == XKB_KEY_NoSymbol)
                return false;
        }
    }
    return target && ((b->action == ACT_MOVE || b->action == ACT_RESIZE) == (b->button != 0));
}
void config_defaults(struct config *c) {
    *c = (struct config){.terminal = "kitty",
                         .launcher = "fuzzel",
                         .layout = "us,ru",
                         .options = "grp:alt_shift_toggle",
                         .border_width = 2,
                         .snap_distance = 12,
                         .workspace_count = 9,
                         .background = {24 / 255.f, 22 / 255.f, 20 / 255.f, 1},
                         .active_border = {.72f, .51f, .30f, 1},
                         .inactive_border = {.25f, .24f, .23f, 1}};
    const char *keys[] = {"Super+Return",  "Super+D",       "Super+Q",       "Super+F",
                          "Super+M",       "Super+H",       "Alt+Tab",       "Super+Shift+Q",
                          "Super+Shift+R", "Super+Button1", "Super+Button3", "Super+Left",
                          "Super+Right",   "Super+Up",      "Super+Down"};
    const char *actions[] = {"spawn_terminal", "spawn_launcher", "close_window",  "fullscreen",
                             "maximize",       "minimize",       "cycle_focus",   "exit",
                             "reload",         "move_window",    "resize_window", "snap_left",
                             "snap_right",     "snap_up",        "snap_down"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++)
        binding_parse(keys[i], actions[i], &c->bindings[c->binding_count++]);
    for (int i = 1; i <= 9; i++) {
        char key[32], action[32];
        snprintf(key, sizeof(key), "Super+%d", i);
        snprintf(action, sizeof(action), "workspace_%d", i);
        binding_parse(key, action, &c->bindings[c->binding_count++]);
        snprintf(key, sizeof(key), "Super+Shift+%d", i);
        snprintf(action, sizeof(action), "send_to_%d", i);
        binding_parse(key, action, &c->bindings[c->binding_count++]);
    }
}
static bool string_value(toml_table_t *t, const char *key, char *dst, size_t cap) {
    if (!t || !toml_key_exists(t, key))
        return true;
    toml_datum_t d = toml_string_in(t, key);
    if (!d.ok)
        return false;
    bool ok = strlen(d.u.s) < cap && d.u.s[0];
    if (ok)
        strcpy(dst, d.u.s);
    free(d.u.s);
    return ok;
}
static bool keys(toml_table_t *t, const char *allowed) {
    if (!t)
        return true;
    for (int i = 0;; i++) {
        const char *k = toml_key_in(t, i);
        if (!k)
            break;
        if (strchr(k, '|'))
            return false;
        char token[256];
        if (snprintf(token, sizeof(token), "|%s|", k) >= (int)sizeof(token) ||
            !strstr(allowed, token))
            return false;
    }
    return true;
}
static bool integer(toml_table_t *t, const char *k, int *v, int lo, int hi) {
    if (!t || !toml_key_exists(t, k))
        return true;
    toml_datum_t d = toml_int_in(t, k);
    if (!d.ok || d.u.i < lo || d.u.i > hi)
        return false;
    *v = (int)d.u.i;
    return true;
}
static bool flag(toml_table_t *t, const char *k, bool *v) {
    if (!t || !toml_key_exists(t, k))
        return true;
    toml_datum_t d = toml_bool_in(t, k);
    if (!d.ok)
        return false;
    *v = d.u.b;
    return true;
}
static bool color(toml_table_t *t, const char *k, float v[4]) {
    if (!t || !toml_key_exists(t, k))
        return true;
    toml_datum_t d = toml_string_in(t, k);
    if (!d.ok)
        return false;
    bool ok = strlen(d.u.s) == 7 && d.u.s[0] == '#';
    for (int i = 1; ok && i < 7; i++)
        ok = isxdigit((unsigned char)d.u.s[i]);
    if (ok) {
        unsigned n = (unsigned)strtoul(d.u.s + 1, NULL, 16);
        v[0] = ((n >> 16) & 255) / 255.f;
        v[1] = ((n >> 8) & 255) / 255.f;
        v[2] = (n & 255) / 255.f;
        v[3] = 1;
    }
    free(d.u.s);
    return ok;
}
bool config_load(struct config *c, const char *path, bool optional, char *error, size_t size) {
    struct config next;
    config_defaults(&next);
    FILE *f = fopen(path, "r");
    if (!f) {
        if (optional && errno == ENOENT) {
            *c = next;
            return true;
        }
        snprintf(error, size, "%s: %s", path, strerror(errno));
        return false;
    }
    char detail[256];
    toml_table_t *root = toml_parse_file(f, detail, sizeof(detail));
    fclose(f);
    if (!root) {
        snprintf(error, size, "%s: %s", path, detail);
        return false;
    }
    toml_table_t *g = toml_table_in(root, "general"), *a = toml_table_in(root, "appearance"),
                 *w = toml_table_in(root, "window"), *in = toml_table_in(root, "input"),
                 *kb = in ? toml_table_in(in, "keyboard") : NULL,
                 *b = toml_table_in(root, "keybindings"), *anim = toml_table_in(root, "animations"),
                 *ws = toml_table_in(root, "workspaces");
    bool ok = keys(root, "|general||appearance||window||input||keybindings||animations||workspaces|"
                         "|rules||monitors|") &&
              keys(g, "|terminal||launcher||focus_follows_mouse||autostart|") &&
              keys(a, "|background||border_width||active_border||inactive_border|") &&
              keys(w, "|placement||snap_distance|") && keys(in, "|keyboard|") &&
              keys(kb, "|layout||options|") && keys(anim, "|enabled|") && keys(ws, "|count|");
    const char *tables[] = {"general",     "appearance", "window",    "input",
                            "keybindings", "animations", "workspaces"};
    for (size_t i = 0; i < sizeof(tables) / sizeof(*tables); i++)
        if (toml_key_exists(root, tables[i]) && !toml_table_in(root, tables[i]))
            ok = false;
    if (in && toml_key_exists(in, "keyboard") && !kb)
        ok = false;
    ok = ok && string_value(g, "terminal", next.terminal, sizeof(next.terminal)) &&
         string_value(g, "launcher", next.launcher, sizeof(next.launcher)) &&
         string_value(kb, "layout", next.layout, sizeof(next.layout)) &&
         flag(g, "focus_follows_mouse", &next.focus_follows_mouse) &&
         flag(anim, "enabled", &next.animations) &&
         integer(a, "border_width", &next.border_width, 0, 16) &&
         integer(w, "snap_distance", &next.snap_distance, 0, 128) &&
         integer(ws, "count", &next.workspace_count, 1, 9) &&
         color(a, "background", next.background) && color(a, "active_border", next.active_border) &&
         color(a, "inactive_border", next.inactive_border);
    /* Geometry transitions are immediate. Reject unsupported animation requests. */
    if (next.animations)
        ok = false;
    if (kb && toml_key_exists(kb, "options")) {
        toml_datum_t d = toml_string_in(kb, "options");
        if (!d.ok)
            ok = false;
        else {
            if (strlen(d.u.s) >= sizeof(next.options))
                ok = false;
            else
                strcpy(next.options, d.u.s);
            free(d.u.s);
        }
    }
    if (w && toml_key_exists(w, "placement")) {
        char placement[32] = "center";
        ok = ok && string_value(w, "placement", placement, sizeof(placement)) &&
             !strcmp(placement, "center");
    }
    if (g && toml_key_exists(g, "autostart")) {
        toml_array_t *arr = toml_array_in(g, "autostart");
        if (!arr || toml_array_nelem(arr) > RW_AUTOSTART)
            ok = false;
        else
            for (int i = 0; i < toml_array_nelem(arr); i++) {
                toml_datum_t d = toml_string_at(arr, i);
                if (!d.ok)
                    ok = false;
                else {
                    if (!*d.u.s || strlen(d.u.s) >= 512)
                        ok = false;
                    else
                        strcpy(next.autostart[next.autostart_count++], d.u.s);
                    free(d.u.s);
                }
            }
    }
    if (b) {
        next.binding_count = 0;
        for (int i = 0;; i++) {
            const char *k = toml_key_in(b, i);
            if (!k)
                break;
            toml_datum_t d = toml_string_in(b, k);
            if (!d.ok) {
                ok = false;
                continue;
            }
            struct binding binding;
            if (next.binding_count == RW_BINDINGS || !binding_parse(k, d.u.s, &binding))
                ok = false;
            else {
                for (size_t j = 0; j < next.binding_count; j++) {
                    struct binding *p = &next.bindings[j];
                    if (p->modifiers == binding.modifiers && p->button == binding.button &&
                        p->sym == binding.sym)
                        ok = false;
                }
                next.bindings[next.binding_count++] = binding;
            }
            free(d.u.s);
        }
    }
    const char *arrays[] = {"rules", "monitors"};
    for (int k = 0; k < 2; k++) {
        if (!toml_key_exists(root, arrays[k]))
            continue;
        toml_array_t *arr = toml_array_in(root, arrays[k]);
        if (!arr || toml_array_nelem(arr) > (k ? RW_MONITORS : RW_RULES)) {
            ok = false;
            continue;
        }
        for (int i = 0; i < toml_array_nelem(arr); i++) {
            toml_table_t *t = toml_table_at(arr, i);
            if (!t) {
                ok = false;
                continue;
            }
            if (k == 0) {
                struct window_rule *v = &next.rules[next.rule_count++];
                ok = ok &&
                     keys(t, "|app_id||title||output||workspace||x||y||width||height||maximized||"
                             "fullscreen|") &&
                     string_value(t, "app_id", v->app_id, sizeof(v->app_id)) &&
                     string_value(t, "title", v->title, sizeof(v->title)) &&
                     string_value(t, "output", v->output, sizeof(v->output)) &&
                     integer(t, "workspace", &v->workspace, 1, next.workspace_count) &&
                     integer(t, "x", &v->x, -32768, 32767) &&
                     integer(t, "y", &v->y, -32768, 32767) &&
                     integer(t, "width", &v->width, 1, 32767) &&
                     integer(t, "height", &v->height, 1, 32767) &&
                     flag(t, "maximized", &v->maximized) && flag(t, "fullscreen", &v->fullscreen);
                v->position = toml_key_exists(t, "x") || toml_key_exists(t, "y");
                if (!*v->app_id && !*v->title)
                    ok = false;
            } else {
                struct monitor_config *v = &next.monitors[next.monitor_count++];
                v->scale = 1;
                v->enabled = true;
                ok = ok && keys(t, "|name||x||y||width||height||refresh||scale||enabled|") &&
                     string_value(t, "name", v->name, sizeof(v->name)) && *v->name &&
                     integer(t, "x", &v->x, -32768, 32767) &&
                     integer(t, "y", &v->y, -32768, 32767) &&
                     integer(t, "width", &v->width, 1, 32767) &&
                     integer(t, "height", &v->height, 1, 32767) &&
                     integer(t, "refresh", &v->refresh, 1000, 1000000) &&
                     flag(t, "enabled", &v->enabled);
                if ((v->width == 0) != (v->height == 0))
                    ok = false;
                if (toml_key_exists(t, "scale")) {
                    toml_datum_t d = toml_double_in(t, "scale");
                    if (!d.ok) {
                        d = toml_int_in(t, "scale");
                        if (d.ok) {
                            int64_t n = d.u.i;
                            d.u.d = (double)n;
                        }
                    }
                    if (!d.ok || !isfinite(d.u.d) || d.u.d < 0.5 || d.u.d > 4)
                        ok = false;
                    else
                        v->scale = d.u.d;
                }
                for (size_t j = 0; j + 1 < next.monitor_count; j++)
                    if (!strcmp(next.monitors[j].name, v->name))
                        ok = false;
            }
        }
    }
    toml_free(root);
    if (!ok) {
        snprintf(error, size,
                 "%s: unknown key, wrong type, unsupported value or duplicate binding; see "
                 "config/default.toml",
                 path);
        return false;
    }
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = {.layout = next.layout, .options = next.options};
    struct xkb_keymap *map =
        ctx ? xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
    if (!map) {
        snprintf(error, size, "%s: invalid keyboard layout", path);
        xkb_context_unref(ctx);
        return false;
    }
    xkb_keymap_unref(map);
    xkb_context_unref(ctx);
    *c = next;
    return true;
}
