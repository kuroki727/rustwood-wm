#include "log.h"
#include "server.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wlr/backend/session.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_pointer.h>
#include <xkbcommon/xkbcommon-keysyms.h>
void keyboard_focus(struct server *s, struct wlr_surface *surface) {
    struct wlr_keyboard *wlr = wlr_seat_get_keyboard(s->seat);
    struct wlr_keyboard_modifiers mods = {0};
    uint32_t codes[WLR_KEYBOARD_KEYS_CAP];
    size_t count = 0;
    struct keyboard *owner = NULL, *kb;
    wl_list_for_each(kb, &s->keyboards, link) if (kb->wlr == wlr) {
        owner = kb;
        break;
    }
    if (wlr) {
        mods = wlr->modifiers;
        for (size_t i = 0; i < wlr->num_keycodes; i++) {
            uint32_t code = wlr->keycodes[i];
            if (!owner || code >= KEY_CNT || !owner->consumed[code])
                codes[count++] = code;
        }
    }
    wlr_seat_keyboard_notify_enter(s->seat, surface, codes, count, &mods);
}
static void modifiers(struct wl_listener *listener, void *data) {
    (void)data;
    struct keyboard *kb = wl_container_of(listener, kb, modifiers);
    wlr_seat_set_keyboard(kb->server->seat, kb->wlr);
    wlr_seat_keyboard_notify_modifiers(kb->server->seat, &kb->wlr->modifiers);
}
void action_run(struct server *s, enum action action) {
    switch (action) {
    case ACT_TERMINAL:
    case ACT_LAUNCHER: {
        const char *program = action == ACT_TERMINAL ? s->config.terminal : s->config.launcher;
        pid_t pid = fork();
        if (pid < 0) {
            log_msg(LOG_ERROR, "fork failed");
            return;
        }
        if (pid == 0) {
            setsid();
            sigset_t empty;
            sigemptyset(&empty);
            sigprocmask(SIG_SETMASK, &empty, NULL);
            signal(SIGINT, SIG_DFL);
            signal(SIGTERM, SIG_DFL);
            signal(SIGCHLD, SIG_DFL);
            setenv("WAYLAND_DISPLAY", s->socket, 1);
            unsetenv("DISPLAY");
            unsetenv("WAYLAND_SOCKET");
            setenv("XDG_CURRENT_DESKTOP", "Rustwood", 1);
            setenv("XDG_SESSION_TYPE", "wayland", 1);
            setenv("XDG_SESSION_DESKTOP", "Rustwood", 1);
            setenv("DESKTOP_SESSION", "rustwood", 1);
            /* Terminal is an executable, not shell code; no inherited compositor IPC.
             */
            unsetenv("NIRI_SOCKET");
            unsetenv("SWAYSOCK");
            unsetenv("HYPRLAND_INSTANCE_SIGNATURE");
            execlp(program, program, (char *)NULL);
            perror(program);
            _exit(127);
        }
        break;
    }
    case ACT_FULLSCREEN:
        if (s->focused)
            view_set_fullscreen(s->focused, !s->focused->is_fullscreen);
        break;
    case ACT_CLOSE:
        if (s->focused)
            wlr_xdg_toplevel_send_close(s->focused->xdg);
        break;
    case ACT_CYCLE:
        view_cycle(s);
        break;
    case ACT_EXIT:
        wl_display_terminate(s->display);
        break;
    default:
        camera_action(s, action);
        break;
    }
}
static void key(struct wl_listener *listener, void *data) {
    struct keyboard *kb = wl_container_of(listener, kb, key);
    struct server *s = kb->server;
    struct wlr_keyboard_key_event *e = data;
    bool handled = false;
    if (e->keycode < KEY_CNT && kb->consumed[e->keycode]) {
        handled = true;
        if (e->state == WL_KEYBOARD_KEY_STATE_RELEASED)
            kb->consumed[e->keycode] = false;
    }
    if (e->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        /* Resolve compositor bindings in layout 0, keeping Super+Q usable in
         * Russian. */
        const xkb_keysym_t *syms = NULL;
        int n = xkb_keymap_key_get_syms_by_level(kb->wlr->keymap, e->keycode + 8, 0, 0, &syms);
        uint32_t mods =
            wlr_keyboard_get_modifiers(kb->wlr) & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
        /* VT keys are session controls; nested backends never intercept them. */
        if (s->session && (mods & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT)) ==
                              (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT)) {
            for (int j = 0; j < n; j++) {
                if (syms[j] >= XKB_KEY_F1 && syms[j] <= XKB_KEY_F12) {
                    handled = true;
                    if (!wlr_session_change_vt(s->session, syms[j] - XKB_KEY_F1 + 1))
                        log_msg(LOG_WARN, "VT switch failed");
                }
            }
        }
        for (size_t i = 0; i < s->config.binding_count && !handled; i++) {
            struct binding *b = &s->config.bindings[i];
            if (b->button || b->scroll || b->modifiers != mods)
                continue;
            for (int j = 0; j < n; j++)
                if (xkb_keysym_to_lower(syms[j]) == xkb_keysym_to_lower(b->sym)) {
                    if (e->keycode < KEY_CNT)
                        kb->consumed[e->keycode] = true;
                    if (s->config.diagnostics)
                        log_msg(LOG_INFO, "input keycode=%u modifiers=%u action=%d", e->keycode, mods, b->action);
                    action_run(s, b->action);
                    handled = true;
                    break;
                }
        }
        if (handled && e->keycode < KEY_CNT)
            kb->consumed[e->keycode] = true;
    }
    if (!handled) {
        wlr_seat_set_keyboard(s->seat, kb->wlr);
        wlr_seat_keyboard_notify_key(s->seat, e->time_msec, e->keycode, e->state);
    }
}
void input_update_capabilities(struct server *s) {
    uint32_t caps = 0;
    if (!wl_list_empty(&s->pointers))
        caps |= WL_SEAT_CAPABILITY_POINTER;
    if (!wl_list_empty(&s->keyboards))
        caps |= WL_SEAT_CAPABILITY_KEYBOARD;
    wlr_seat_set_capabilities(s->seat, caps);
}
static void destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct keyboard *kb = wl_container_of(listener, kb, destroy);
    struct server *s = kb->server;
    bool active = wlr_seat_get_keyboard(s->seat) == kb->wlr;
    if (active)
        wlr_seat_set_keyboard(s->seat, NULL);
    wl_list_remove(&kb->modifiers.link);
    wl_list_remove(&kb->key.link);
    wl_list_remove(&kb->destroy.link);
    wl_list_remove(&kb->link);
    free(kb);
    input_update_capabilities(s);
    if (active && !wl_list_empty(&s->keyboards)) {
        struct keyboard *next = wl_container_of(s->keyboards.next, next, link);
        wlr_seat_set_keyboard(s->seat, next->wlr);
    }
}
void input_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_input);
    struct wlr_input_device *device = data;
    if (s->config.diagnostics)
        log_msg(LOG_INFO, "input attached type=%u name=%s", device->type, device->name);
    if (device->type == WLR_INPUT_DEVICE_POINTER)
        pointer_add(s, device);
    else if (device->type == WLR_INPUT_DEVICE_KEYBOARD) {
        struct keyboard *kb = calloc(1, sizeof(*kb));
        if (!kb) {
            server_fail(s, "keyboard allocation failed");
            return;
        }
        kb->server = s;
        kb->wlr = wlr_keyboard_from_input_device(device);
        struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_rule_names names = {.layout = s->config.layout, .options = s->config.options};
        struct xkb_keymap *map =
            ctx ? xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
        if (!map || !wlr_keyboard_set_keymap(kb->wlr, map)) {
            server_fail(s, "keyboard keymap initialization failed");
            xkb_keymap_unref(map);
            xkb_context_unref(ctx);
            free(kb);
            return;
        }
        xkb_keymap_unref(map);
        xkb_context_unref(ctx);
        wlr_keyboard_set_repeat_info(kb->wlr, 25, 600);
        rw_listen(&kb->wlr->events.modifiers, &kb->modifiers, modifiers);
        rw_listen(&kb->wlr->events.key, &kb->key, key);
        rw_listen(&device->events.destroy, &kb->destroy, destroy);
        wl_list_insert(&s->keyboards, &kb->link);
        wlr_seat_set_keyboard(s->seat, kb->wlr);
        if (s->layer_focus)
            keyboard_focus(s, s->layer_focus);
        else if (s->focused)
            keyboard_focus(s, s->focused->xdg->base->surface);
    }
    input_update_capabilities(s);
}
