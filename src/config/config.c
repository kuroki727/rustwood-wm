#include "config.h"
#include "toml.h"
#include <ctype.h>
#include <errno.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* xkb modifier bits match the wlroots keyboard modifier mask. */
#define SHIFT 1u
#define CTRL 4u
#define ALT 8u
#define SUPER 64u
bool binding_parse(const char *key, const char *action, struct binding *b) {
    static const char *names[] = {"",     "spawn_terminal", "close_window", "cycle_focus",
                                  "exit", "move_window",    "resize_window"};
    *b = (struct binding){0};
    for (size_t i = 1; i < sizeof(names) / sizeof(*names); ++i)
        if (!strcmp(action, names[i]))
            b->action = (enum action)i;
    if (!b->action || !key[0] || key[0] == '+' || key[strlen(key) - 1] == '+' ||
        strstr(key, "++") || strlen(key) >= 128)
        return false;
    char copy[128];
    strcpy(copy, key);
    char *save = NULL, *part = strtok_r(copy, "+", &save);
    bool target = false;
    while (part) {
        uint32_t mod = 0;
        if (!strcmp(part, "Super"))
            mod = SUPER;
        else if (!strcmp(part, "Shift"))
            mod = SHIFT;
        else if (!strcmp(part, "Ctrl"))
            mod = CTRL;
        else if (!strcmp(part, "Alt"))
            mod = ALT;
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
            else if (!strcmp(part, "Button3"))
                b->button = BTN_RIGHT;
            else
                b->sym = xkb_keysym_from_name(part, XKB_KEYSYM_CASE_INSENSITIVE);
            if (!b->button && b->sym == XKB_KEY_NoSymbol)
                return false;
        }
        part = strtok_r(NULL, "+", &save);
    }
    return target && ((b->action == ACT_MOVE || b->action == ACT_RESIZE) == (b->button != 0));
}
void config_defaults(struct config *c) {
    *c = (struct config){.terminal = "kitty",
                         .layout = "us,ru",
                         .options = "grp:alt_shift_toggle",
                         .background = {24 / 255.f, 22 / 255.f, 20 / 255.f, 1}};
    const char *keys[] = {"Super+Return",  "Super+Q",       "Super+Tab",
                          "Super+Shift+Q", "Super+Button1", "Super+Button3"};
    const char *actions[] = {"spawn_terminal", "close_window", "cycle_focus",
                             "exit",           "move_window",  "resize_window"};
    for (size_t i = 0; i < 6; i++)
        binding_parse(keys[i], actions[i], &c->bindings[c->binding_count++]);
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
static toml_table_t *table(toml_table_t *t, const char *k) {
    return t ? toml_table_in(t, k) : NULL;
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
    char parse_error[256];
    toml_table_t *root = toml_parse_file(f, parse_error, sizeof(parse_error));
    fclose(f);
    if (!root) {
        snprintf(error, size, "%s: %s", path, parse_error);
        return false;
    }
    toml_table_t *g = toml_table_in(root, "general"), *a = toml_table_in(root, "appearance"),
                 *w = toml_table_in(root, "window"), *in = toml_table_in(root, "input"),
                 *kb = table(in, "keyboard"), *b = toml_table_in(root, "keybindings");
    bool ok = keys(root, "|general||appearance||window||input||keybindings|") &&
              keys(g, "|terminal||focus_follows_mouse|") && keys(a, "|background|") &&
              keys(w, "|placement|") && keys(in, "|keyboard|") && keys(kb, "|layout||options|");
    /* Reject scalar/array substitutions for tables. */
    const char *tables[] = {"general", "appearance", "window", "input", "keybindings"};
    for (size_t i = 0; i < 5; i++)
        if (toml_key_exists(root, tables[i]) && !toml_table_in(root, tables[i]))
            ok = false;
    if (in && toml_key_exists(in, "keyboard") && !kb)
        ok = false;
    ok = ok && string_value(g, "terminal", next.terminal, sizeof(next.terminal)) &&
         string_value(kb, "layout", next.layout, sizeof(next.layout));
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
    if (g && toml_key_exists(g, "focus_follows_mouse")) {
        toml_datum_t d = toml_bool_in(g, "focus_follows_mouse");
        if (!d.ok)
            ok = false;
        else
            next.focus_follows_mouse = d.u.b;
    }
    if (w && toml_key_exists(w, "placement")) {
        toml_datum_t d = toml_string_in(w, "placement");
        if (!d.ok)
            ok = false;
        else {
            ok = ok && !strcmp(d.u.s, "center");
            free(d.u.s);
        }
    }
    if (a && toml_key_exists(a, "background")) {
        toml_datum_t d = toml_string_in(a, "background");
        if (!d.ok)
            ok = false;
        else {
            unsigned r, gg, bb;
            char tail;
            bool hex = strlen(d.u.s) == 7;
            for (size_t i = 1; hex && i < 7; i++)
                if (!isxdigit((unsigned char)d.u.s[i]))
                    hex = false;
            if (!hex || sscanf(d.u.s, "#%2x%2x%2x%c", &r, &gg, &bb, &tail) != 3)
                ok = false;
            else {
                next.background[0] = r / 255.f;
                next.background[1] = gg / 255.f;
                next.background[2] = bb / 255.f;
            }
            free(d.u.s);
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
            if (next.binding_count == 32 || !binding_parse(k, d.u.s, &binding))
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
    toml_free(root);
    if (!ok) {
        snprintf(error, size,
                 "%s: unknown key, wrong type, invalid value or binding (see "
                 "config/default.toml)",
                 path);
        return false;
    }
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = {.layout = next.layout, .options = next.options};
    struct xkb_keymap *map =
        ctx ? xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
    if (!map) {
        snprintf(error, size, "%s: cannot compile keyboard layout/options", path);
        xkb_context_unref(ctx);
        return false;
    }
    xkb_keymap_unref(map);
    xkb_context_unref(ctx);
    *c = next;
    return true;
}
