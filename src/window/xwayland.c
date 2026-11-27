#include "scene.h"
#include "server.h"
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/xwayland/xwayland.h>
struct xview {
    struct server *server;
    struct wl_list link;
    struct wlr_xwayland_surface *x;
    struct scene_tree_ref scene;
    struct output *output;
    unsigned workspace;
    bool mapped, minimized, maximized, fullscreen;
    struct geometry restore;
    struct wl_listener associate, dissociate, map, unmap, destroy, configure, activate, move,
        resize, minimize, maximize, full, geometry;
};
static void refresh(struct xview *v) {
    if (v->scene.tree) {
        wlr_scene_node_set_position(&v->scene.tree->node, v->x->x, v->x->y);
        wlr_scene_node_set_enabled(&v->scene.tree->node, v->mapped && !v->minimized &&
                                                             v->workspace == v->server->workspace &&
                                                             v->output && v->output->wlr->enabled);
        wlr_scene_node_reparent(&v->scene.tree->node,
                                v->fullscreen ? v->server->fullscreen_windows : v->server->windows);
    }
}
static void focus(struct xview *v) {
    struct server *s = v->server;
    if (s->locked || !v->mapped || v->x->override_redirect || v->workspace != s->workspace)
        return;
    if (s->xfocused && s->xfocused != v)
        wlr_xwayland_surface_activate(s->xfocused->x, false);
    if (s->focused) {
        wlr_xdg_toplevel_set_activated(s->focused->xdg, false);
        s->focused = NULL;
    }
    v->minimized = false;
    wlr_xwayland_surface_set_minimized(v->x, false);
    s->xfocused = v;
    refresh(v);
    wlr_xwayland_surface_activate(v->x, true);
    if (!s->layer_focus)
        keyboard_focus(s, v->x->surface);
    wlr_scene_node_raise_to_top(&v->scene.tree->node);
}
unsigned xwayland_visible_count(struct server *s) {
    unsigned count = 0;
    struct xview *v;
    wl_list_for_each(v, &s->xviews, link) if (v->mapped && !v->minimized &&
                                              v->workspace == s->workspace && v->output &&
                                              v->output->wlr->enabled) count++;
    return count;
}
void xwayland_inspect(struct server *s, char *text, size_t size) {
    size_t used = 0;
    struct xview *v;
    if (size < 3)
        return;
    text[used++] = '[';
    bool first = true;
    wl_list_for_each(v, &s->xviews, link) {
        char entry[160];
        int n =
            snprintf(entry, sizeof(entry),
                     "%s{\"id\":%u,\"mapped\":%s,\"associated\":%s,\"override_redirect\":%s}",
                     first ? "" : ",", v->x->window_id, v->mapped ? "true" : "false",
                     v->x->surface ? "true" : "false", v->x->override_redirect ? "true" : "false");
        if (n < 0 || (size_t)n >= sizeof(entry) || used + (size_t)n + 2 >= size) {
            snprintf(text, size, "error: XWayland snapshot exceeds reply capacity");
            return;
        }
        memcpy(text + used, entry, n);
        used += n;
        first = false;
    }
    text[used++] = ']';
    text[used] = 0;
}
bool xwayland_cycle(struct server *s) {
    struct xview *v;
    wl_list_for_each(v, &s->xviews, link) {
        if (v->mapped && v->workspace == s->workspace && !v->x->override_redirect) {
            focus(v);
            return true;
        }
    }
    return false;
}
void xwayland_pointer_focus(struct server *s, struct wlr_surface *surface) {
    if (!s->config.focus_follows_mouse || s->locked || s->layer_focus)
        return;
    struct xview *v;
    wl_list_for_each(v, &s->xviews,
                     link) if (v->x->surface == wlr_surface_get_root_surface(surface)) {
        focus(v);
        return;
    }
}
void xwayland_unfocus(struct server *s) {
    if (s->xfocused)
        wlr_xwayland_surface_activate(s->xfocused->x, false);
    s->xfocused = NULL;
}
struct wlr_surface *xwayland_focus(struct server *s) {
    return s->xfocused ? s->xfocused->x->surface : NULL;
}
static void configure(struct xview *v, struct geometry g) {
    if (g.x < -32768)
        g.x = -32768;
    if (g.x > 32767)
        g.x = 32767;
    if (g.y < -32768)
        g.y = -32768;
    if (g.y > 32767)
        g.y = 32767;
    if (g.width < 1)
        g.width = 1;
    if (g.width > 65535)
        g.width = 65535;
    if (g.height < 1)
        g.height = 1;
    if (g.height > 65535)
        g.height = 65535;
    wlr_xwayland_surface_configure(v->x, g.x, g.y, g.width, g.height);
    if (v->scene.tree)
        wlr_scene_node_set_position(&v->scene.tree->node, g.x, g.y);
}
static struct geometry geometry(struct xview *v) {
    return (struct geometry){v->x->x, v->x->y, v->x->width, v->x->height};
}
static void arrange(struct xview *v) {
    if (!v->output)
        return;
    struct wlr_box b = v->output->usable;
    if (v->fullscreen)
        wlr_output_layout_get_box(v->server->layout, v->output->wlr, &b);
    configure(v, (struct geometry){b.x, b.y, b.width, b.height});
    refresh(v);
}
static void set_full(struct xview *v, bool full) {
    if (full == v->fullscreen)
        return;
    if (full && !v->maximized)
        v->restore = geometry(v);
    v->fullscreen = full;
    wlr_xwayland_surface_set_fullscreen(v->x, full);
    if (full || v->maximized)
        arrange(v);
    else {
        configure(v, v->restore);
        refresh(v);
    }
}
static void set_max(struct xview *v, bool max) {
    if (max == v->maximized)
        return;
    if (max && !v->fullscreen)
        v->restore = geometry(v);
    v->maximized = max;
    wlr_xwayland_surface_set_maximized(v->x, max, max);
    if (!v->fullscreen) {
        if (max)
            arrange(v);
        else
            configure(v, v->restore);
    }
}
static void set_min(struct xview *v, bool min) {
    v->minimized = min;
    wlr_xwayland_surface_set_minimized(v->x, min);
    refresh(v);
    if (min && v->server->xfocused == v) {
        xwayland_unfocus(v->server);
        wlr_seat_keyboard_clear_focus(v->server->seat);
        struct view *other;
        wl_list_for_each(other, &v->server->views, focus.link) if (view_visible(other)) {
            view_focus(other);
            return;
        }
        struct xview *next;
        wl_list_for_each(next, &v->server->xviews,
                         link) if (next != v && next->mapped && !next->minimized &&
                                   next->workspace == v->server->workspace) {
            focus(next);
            return;
        }
    }
}
void xwayland_reflow(struct server *s) {
    struct xview *v;
    wl_list_for_each(v, &s->xviews, link) {
        bool found = false;
        struct output *o;
        wl_list_for_each(o, &s->outputs, link) if (o == v->output && o->wlr->enabled) found = true;
        if (!found) {
            v->output = output_at(s, 0, 0);
            if (v->output && v->mapped) {
                struct wlr_box b = v->output->usable;
                configure(v, placement_center((struct geometry){b.x, b.y, b.width, b.height},
                                              v->x->width, v->x->height));
            }
        }
        if (v->workspace >= (unsigned)s->config.workspace_count)
            v->workspace = s->config.workspace_count - 1;
        if (v->mapped && (v->fullscreen || v->maximized))
            arrange(v);
        else
            refresh(v);
    }
    if (s->xfocused && (s->xfocused->workspace != s->workspace || !s->xfocused->output)) {
        xwayland_unfocus(s);
        if (!s->focused && !s->locked)
            layer_restore_focus(s);
    }
    if (!s->xfocused && !s->focused && !s->locked && !s->layer_focus) {
        wl_list_for_each(v, &s->xviews, link) if (v->mapped && !v->minimized &&
                                                  v->workspace == s->workspace && v->output &&
                                                  v->output->wlr->enabled &&
                                                  !v->x->override_redirect) {
            focus(v);
            break;
        }
    }
}
void xwayland_action(struct server *s, enum action action) {
    struct xview *v = s->xfocused;
    if (action == ACT_NONE) {
        xwayland_reflow(s);
        return;
    }
    if (s->locked || !v)
        return;
    if (action >= ACT_SEND1 && action <= ACT_SEND9) {
        unsigned ws = action - ACT_SEND1;
        if (ws < (unsigned)s->config.workspace_count) {
            v->workspace = ws;
            xwayland_reflow(s);
        }
        return;
    }
    switch (action) {
    case ACT_CLOSE:
        wlr_xwayland_surface_close(v->x);
        break;
    case ACT_FULLSCREEN:
        set_full(v, !v->fullscreen);
        break;
    case ACT_MAXIMIZE:
        set_max(v, !v->maximized);
        break;
    case ACT_MINIMIZE:
        set_min(v, true);
        break;
    case ACT_RESTORE:
        set_full(v, false);
        set_max(v, false);
        break;
    case ACT_CYCLE: {
        struct xview *next;
        for (struct wl_list *it = v->link.next; it != &v->link; it = it->next) {
            if (it == &s->xviews)
                continue;
            next = wl_container_of(it, next, link);
            if (next->mapped && !next->x->override_redirect && next->workspace == s->workspace) {
                focus(next);
                return;
            }
        }
        xwayland_unfocus(s);
        view_cycle(s);
        break;
    }
    case ACT_LEFT:
    case ACT_RIGHT:
    case ACT_UP:
    case ACT_DOWN: {
        if (!v->output || v->fullscreen)
            break;
        if (!v->maximized)
            v->restore = geometry(v);
        struct wlr_box b = v->output->usable;
        if (action == ACT_LEFT || action == ACT_RIGHT) {
            int half = b.width / 2;
            if (action == ACT_RIGHT) {
                b.x += half;
                b.width -= half;
            } else
                b.width = half;
        } else {
            int half = b.height / 2;
            if (action == ACT_DOWN) {
                b.y += half;
                b.height -= half;
            } else
                b.height = half;
        }
        configure(v, (struct geometry){b.x, b.y, b.width, b.height});
        break;
    }
    default:
        break;
    }
}
static void begin(struct xview *v, enum action mode, uint32_t button, uint32_t edges) {
    struct server *s = v->server;
    if (s->locked || v->fullscreen || s->grabbed || s->xgrabbed || v->x->override_redirect)
        return;
    if (v->maximized)
        set_max(v, false);
    s->xgrabbed = v;
    s->grab_mode = mode;
    s->grab_button = button;
    s->resize_edges = edges;
    s->grab_x = s->cursor->x;
    s->grab_y = s->cursor->y;
    s->grab_geometry = geometry(v);
}
bool xwayland_pointer(struct server *s, uint32_t time) {
    (void)time;
    struct xview *v = s->xgrabbed;
    if (!v)
        return false;
    int dx = s->cursor->x - s->grab_x, dy = s->cursor->y - s->grab_y;
    struct geometry g = s->grab_geometry;
    if (s->grab_mode == ACT_MOVE) {
        g.x = coordinate_add(g.x, dx);
        g.y = coordinate_add(g.y, dy);
    } else {
        xcb_size_hints_t *h = v->x->size_hints;
        g = resize_geometry(g, dx, dy, s->resize_edges, h ? h->min_width : 1, h ? h->min_height : 1,
                            h ? h->max_width : 0, h ? h->max_height : 0);
    }
    configure(v, g);
    if (s->grab_mode == ACT_MOVE)
        v->output = output_at(s, s->cursor->x, s->cursor->y);
    return true;
}
bool xwayland_button(struct server *s, struct wlr_surface *surface, uint32_t button, bool pressed,
                     uint32_t mods) {
    if (s->locked || s->layer_focus)
        return false;
    if (s->xgrabbed && !pressed && button == s->grab_button) {
        s->xgrabbed = NULL;
        s->grab_mode = ACT_NONE;
        bool consumed = button < KEY_CNT && s->pointer_consumed[button];
        if (consumed)
            s->pointer_consumed[button] = false;
        return consumed;
    }
    if (!pressed || !surface)
        return false;
    struct xview *v;
    wl_list_for_each(v, &s->xviews,
                     link) if (v->x->surface == wlr_surface_get_root_surface(surface)) {
        s->layer_focus = NULL;
        focus(v);
        for (size_t i = 0; i < s->config.binding_count; i++) {
            struct binding *b = &s->config.bindings[i];
            if (b->button == button && b->modifiers == mods && !v->fullscreen) {
                begin(v, b->action, button, 10);
                if (s->xgrabbed) {
                    if (button < KEY_CNT)
                        s->pointer_consumed[button] = true;
                    return true;
                }
            }
        }
        return false;
    }
    return false;
}
static void map(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, map);
    struct server *s = v->server;
    v->mapped = true;
    v->workspace = s->workspace;
    v->output = output_at(s, s->cursor->x, s->cursor->y);
    if (!v->x->override_redirect && v->output) {
        struct wlr_box b = v->output->usable;
        configure(v, placement_center((struct geometry){b.x, b.y, b.width, b.height}, v->x->width,
                                      v->x->height));
    }
    if (!v->x->override_redirect) {
        for (size_t i = 0; i < s->config.rule_count; i++) {
            const struct window_rule *rule = &s->config.rules[i];
            if ((*rule->app_id && fnmatch(rule->app_id, v->x->class ? v->x->class : "", 0)) ||
                (*rule->title && fnmatch(rule->title, v->x->title ? v->x->title : "", 0)))
                continue;
            if (rule->workspace)
                v->workspace = rule->workspace - 1;
            struct output *o;
            wl_list_for_each(o, &s->outputs, link) if (!strcmp(o->wlr->name, rule->output) &&
                                                       o->wlr->enabled) v->output = o;
            struct geometry g = geometry(v);
            struct wlr_box box = {0};
            if (v->output)
                wlr_output_layout_get_box(s->layout, v->output->wlr, &box);
            if (rule->position) {
                g.x = box.x + rule->x;
                g.y = box.y + rule->y;
            }
            if (rule->width)
                g.width = rule->width;
            if (rule->height)
                g.height = rule->height;
            configure(v, g);
            if (rule->maximized)
                set_max(v, true);
            if (rule->fullscreen)
                set_full(v, true);
            break;
        }
    }
    refresh(v);
    if (!v->x->override_redirect)
        focus(v);
}
static void unmap(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, unmap);
    v->mapped = false;
    refresh(v);
    if (v->server->xgrabbed == v) {
        v->server->xgrabbed = NULL;
        v->server->grab_mode = ACT_NONE;
    }
    if (v->server->xfocused == v) {
        /* The X11 window may already be destroyed. Do not send it properties. */
        v->server->xfocused = NULL;
        wlr_seat_keyboard_clear_focus(v->server->seat);
        if (!v->server->shutting_down)
            view_cycle(v->server);
    }
}
static void associate(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, associate);
    scene_tree_ref_init(&v->scene,
                        wlr_scene_subsurface_tree_create(v->server->windows, v->x->surface));
    if (!v->scene.tree) {
        server_fail(v->server, "XWayland scene allocation failed");
        return;
    }
    wlr_scene_node_set_enabled(&v->scene.tree->node, false);
    rw_listen(&v->x->surface->events.map, &v->map, map);
    rw_listen(&v->x->surface->events.unmap, &v->unmap, unmap);
}
static void dissociate(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, dissociate);
    rw_unlisten(&v->map);
    rw_unlisten(&v->unmap);
    scene_tree_ref_finish(&v->scene);
}
static void destroy(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, destroy);
    dissociate(&v->dissociate, NULL);
    if (v->server->xfocused == v)
        v->server->xfocused = NULL;
    if (v->server->xgrabbed == v)
        v->server->xgrabbed = NULL;
    rw_unlisten(&v->associate);
    rw_unlisten(&v->dissociate);
    rw_unlisten(&v->destroy);
    rw_unlisten(&v->geometry);
    rw_unlisten(&v->configure);
    rw_unlisten(&v->activate);
    rw_unlisten(&v->move);
    rw_unlisten(&v->resize);
    rw_unlisten(&v->minimize);
    rw_unlisten(&v->maximize);
    rw_unlisten(&v->full);
    wl_list_remove(&v->link);
    free(v);
}
static void geometry_changed(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, geometry);
    refresh(v);
}
static void request_configure(struct wl_listener *l, void *data) {
    struct xview *v = wl_container_of(l, v, configure);
    struct wlr_xwayland_surface_configure_event *e = data;
    struct geometry g = geometry(v);
    if (v->fullscreen || v->maximized) {
        arrange(v);
        return;
    }
    if (e->mask & XCB_CONFIG_WINDOW_X)
        g.x = e->x;
    if (e->mask & XCB_CONFIG_WINDOW_Y)
        g.y = e->y;
    if (e->mask & XCB_CONFIG_WINDOW_WIDTH)
        g.width = e->width;
    if (e->mask & XCB_CONFIG_WINDOW_HEIGHT)
        g.height = e->height;
    configure(v, g);
}
static void activate(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, activate);
    focus(v);
}
static void move(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, move);
    if (v->server->seat->pointer_state.button_count)
        begin(v, ACT_MOVE, v->server->seat->pointer_state.grab_button, 0);
}
static void resize(struct wl_listener *l, void *data) {
    struct xview *v = wl_container_of(l, v, resize);
    struct wlr_xwayland_resize_event *e = data;
    if (v->server->seat->pointer_state.button_count)
        begin(v, ACT_RESIZE, v->server->seat->pointer_state.grab_button, e->edges);
}
static void minimize(struct wl_listener *l, void *data) {
    struct xview *v = wl_container_of(l, v, minimize);
    struct wlr_xwayland_minimize_event *e = data;
    set_min(v, e->minimize);
}
static void maximize(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, maximize);
    set_max(v, v->x->maximized_horz && v->x->maximized_vert);
}
static void full(struct wl_listener *l, void *data) {
    (void)data;
    struct xview *v = wl_container_of(l, v, full);
    set_full(v, v->x->fullscreen);
}
void xwayland_new(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_xsurface);
    struct wlr_xwayland_surface *x = data;
    struct xview *v = calloc(1, sizeof(*v));
    if (!v) {
        server_fail(s, "XWayland allocation failed");
        return;
    }
    v->server = s;
    v->x = x;
    wl_list_insert(s->xviews.prev, &v->link);
    rw_listen(&x->events.associate, &v->associate, associate);
    rw_listen(&x->events.dissociate, &v->dissociate, dissociate);
    rw_listen(&x->events.destroy, &v->destroy, destroy);
    rw_listen(&x->events.set_geometry, &v->geometry, geometry_changed);
    rw_listen(&x->events.request_configure, &v->configure, request_configure);
    rw_listen(&x->events.request_activate, &v->activate, activate);
    rw_listen(&x->events.request_move, &v->move, move);
    rw_listen(&x->events.request_resize, &v->resize, resize);
    rw_listen(&x->events.request_minimize, &v->minimize, minimize);
    rw_listen(&x->events.request_maximize, &v->maximize, maximize);
    rw_listen(&x->events.request_fullscreen, &v->full, full);
}
