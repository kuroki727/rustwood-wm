#include "server.h"
#include "xdg-shell-protocol.h"
#include <fnmatch.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/util/edges.h>
static void borders(struct view *v) {
    struct wlr_box g = v->xdg->base->geometry;
    struct config *c = &v->server->config;
    const float *color = v->server->focused == v ? c->active_border : c->inactive_border;
    int t = c->border_width;
    int width = g.width > 0 ? g.width : 1, height = g.height > 0 ? g.height : 1;
    if (width > INT_MAX - 2 * t)
        width = INT_MAX - 2 * t;
    int x[4] = {-t, -t, -t, width};
    int y[4] = {-t, height, 0, 0};
    for (int i = 0; i < 4; i++) {
        wlr_scene_rect_set_size(v->border[i], i < 2 ? width + 2 * t : t, i < 2 ? t : height);
        wlr_scene_rect_set_color(v->border[i], color);
        wlr_scene_node_set_enabled(&v->border[i]->node, t > 0 && !v->is_fullscreen);
        wlr_scene_node_set_position(&v->border[i]->node, x[i], y[i]);
    }
}
void view_redecorate(struct server *s) {
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) borders(v);
}
void view_focus(struct view *v) {
    if (!v || !view_visible(v) || v->server->locked)
        return;
    struct server *s = v->server;
    if (s->focused == v)
        return;
    xwayland_unfocus(s);
    struct view *previous = s->focused;
    if (previous && previous->focus.mapped)
        wlr_xdg_toplevel_set_activated(previous->xdg, false);
    s->focused = v;
    if (previous) {
        borders(previous);
        if (previous->foreign)
            wlr_foreign_toplevel_handle_v1_set_activated(previous->foreign, false);
    }
    borders(v);
    if (v->foreign)
        wlr_foreign_toplevel_handle_v1_set_activated(v->foreign, true);
    wlr_scene_node_raise_to_top(&v->tree->node);

    wlr_xdg_toplevel_set_activated(v->xdg, true);
    if (!s->layer_focus)
        keyboard_focus(s, v->xdg->base->surface);
}
void view_cycle(struct server *s) {
    if (s->locked)
        return;
    struct wl_list *head = &s->views, *start = s->focused ? &s->focused->focus.link : head;
    struct wl_list *it = start;
    do {
        it = it->next;
        if (it == head && s->focused && xwayland_cycle(s))
            return;
        if (it != head) {
            struct view *v = wl_container_of(it, v, focus.link);
            if (v->focus.mapped && v->workspace == s->workspace && v->output &&
                v->output->wlr->enabled) {
                view_set_minimized(v, false);
                view_focus(v);
                return;
            }
        }
    } while (it != start);
    if (!s->focused)
        xwayland_cycle(s);
}
struct view *view_at(struct server *s, double x, double y, struct wlr_surface **surface, double *sx,
                     double *sy) {
    *surface = NULL;
    struct wlr_scene_node *node = wlr_scene_node_at(&s->scene->tree.node, x, y, sx, sy);
    if (!node)
        return NULL;
    struct view *hit = NULL;
    for (struct wlr_scene_node *p = node; p; p = p->parent ? &p->parent->node : NULL)
        if (p->data) {
            hit = p->data;
            break;
        }
    if (node->type == WLR_SCENE_NODE_BUFFER) {
        struct wlr_scene_surface *ss =
            wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
        if (ss)
            *surface = ss->surface;
    }
    return hit;
}
void view_begin_interactive(struct view *v, enum action mode, uint32_t edges, uint32_t button) {
    struct server *s = v->server;
    if (!view_visible(v) || v->is_fullscreen || s->grabbed || s->locked)
        return;
    if (mode == ACT_RESIZE &&
        (!edges || (edges & ~15u) || ((edges & 3) == 3) || ((edges & 12) == 12)))
        return;
    if (v->maximized)
        view_set_maximized(v, false);
    v->snapped = false;
    s->grabbed = v;
    s->grab_mode = mode;
    s->grab_button = button;
    s->resize_edges = edges;
    s->grab_x = s->cursor->x;
    s->grab_y = s->cursor->y;
    s->grab_view_x = v->x;
    s->grab_view_y = v->y;
    struct wlr_box g = v->xdg->base->geometry;
    s->grab_geometry = (struct geometry){0, 0, g.width, g.height};
    if (mode == ACT_RESIZE)
        wlr_xdg_toplevel_set_resizing(v->xdg, true);
}
static void foreign_activate(struct wl_listener *l, void *data) {
    (void)data;
    struct view *v = wl_container_of(l, v, foreign_activate);
    if (v->server->locked)
        return;
    workspace_switch(v->server, v->workspace);
    view_set_minimized(v, false);
    view_focus(v);
}
static void foreign_close(struct wl_listener *l, void *data) {
    (void)data;
    struct view *v = wl_container_of(l, v, foreign_close);
    if (!v->server->locked)
        wlr_xdg_toplevel_send_close(v->xdg);
}
static void foreign_minimize(struct wl_listener *l, void *data) {
    struct view *v = wl_container_of(l, v, foreign_minimize);
    struct wlr_foreign_toplevel_handle_v1_minimized_event *e = data;
    if (!v->server->locked)
        view_set_minimized(v, e->minimized);
}
static void foreign_maximize(struct wl_listener *l, void *data) {
    struct view *v = wl_container_of(l, v, foreign_maximize);
    struct wlr_foreign_toplevel_handle_v1_maximized_event *e = data;
    if (!v->server->locked)
        view_set_maximized(v, e->maximized);
}
static void foreign_fullscreen(struct wl_listener *l, void *data) {
    struct view *v = wl_container_of(l, v, foreign_fullscreen);
    struct wlr_foreign_toplevel_handle_v1_fullscreen_event *e = data;
    if (!v->server->locked)
        view_set_fullscreen(v, e->fullscreen);
}
static void metadata(struct wl_listener *listener, void *data);
static void mapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, map);
    struct server *s = v->server;
    v->output = output_at(s, s->cursor->x, s->cursor->y);
    v->workspace = s->workspace;
    v->focus.mapped = true;
    v->minimized = false;
    struct wlr_box g = v->xdg->base->geometry;
    struct wlr_box area = v->output ? v->output->usable : (struct wlr_box){0, 0, 1280, 720};
    struct wlr_box box = {0};
    if (v->output)
        wlr_output_layout_get_box(s->layout, v->output->wlr, &box);
    struct geometry center =
        placement_center((struct geometry){area.x - box.x, area.y - box.y, area.width, area.height},
                         g.width, g.height);
    v->x = center.x;
    v->y = center.y;
    const struct window_rule *matched = NULL;
    for (size_t i = 0; i < s->config.rule_count; i++) {
        const struct window_rule *rule = &s->config.rules[i];
        if ((*rule->app_id && fnmatch(rule->app_id, v->xdg->app_id ? v->xdg->app_id : "", 0)) ||
            (*rule->title && fnmatch(rule->title, v->xdg->title ? v->xdg->title : "", 0)))
            continue;
        matched = rule;
        if (rule->workspace)
            v->workspace = rule->workspace - 1;
        struct output *o;
        wl_list_for_each(o, &s->outputs, link) if (!strcmp(o->wlr->name, rule->output) &&
                                                   o->wlr->enabled) v->output = o;
        if (rule->position) {
            v->x = rule->x;
            v->y = rule->y;
        }
        if (rule->width || rule->height)
            wlr_xdg_toplevel_set_size(v->xdg, rule->width ? rule->width : g.width,
                                      rule->height ? rule->height : g.height);
        break;
    }
    v->foreign = wlr_foreign_toplevel_handle_v1_create(s->foreign_manager);
    if (v->foreign) {
        metadata(&v->title, NULL);
        rw_listen(&v->foreign->events.request_activate, &v->foreign_activate, foreign_activate);
        rw_listen(&v->foreign->events.request_close, &v->foreign_close, foreign_close);
        rw_listen(&v->foreign->events.request_minimize, &v->foreign_minimize, foreign_minimize);
        rw_listen(&v->foreign->events.request_maximize, &v->foreign_maximize, foreign_maximize);
        rw_listen(&v->foreign->events.request_fullscreen, &v->foreign_fullscreen,
                  foreign_fullscreen);
        if (v->output)
            wlr_foreign_toplevel_handle_v1_output_enter(v->foreign, v->output->wlr);
    }
    view_refresh(v);
    if (v->xdg->requested.maximized || (matched && matched->maximized))
        view_set_maximized(v, true);
    if (v->xdg->requested.fullscreen || (matched && matched->fullscreen))
        view_set_fullscreen(v, true);
    if (view_visible(v))
        view_focus(v);
}
static void unmapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, unmap);
    struct server *s = v->server;
    wlr_scene_node_set_enabled(&v->tree->node, false);
    v->focus.mapped = false;
    if (v->is_fullscreen) {
        v->is_fullscreen = false;
        wlr_xdg_toplevel_set_fullscreen(v->xdg, false);
    }
    if (v->foreign) {
        rw_unlisten(&v->foreign_activate);
        rw_unlisten(&v->foreign_close);
        rw_unlisten(&v->foreign_minimize);
        rw_unlisten(&v->foreign_maximize);
        rw_unlisten(&v->foreign_fullscreen);
        wlr_foreign_toplevel_handle_v1_destroy(v->foreign);
        v->foreign = NULL;
    }
    v->maximized = v->snapped = false;
    if (s->grabbed == v) {
        s->grabbed = NULL;
        s->grab_mode = ACT_NONE;
    }
    if (s->focused == v) {
        s->focused = NULL;
        if (!s->layer_focus)
            wlr_seat_keyboard_clear_focus(s->seat);
        if (!s->shutting_down)
            view_cycle(s);
    }
    idle_refresh(s);
}
static void commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, commit);
    borders(v);

    if (v->xdg->base->initial_commit) {
        wlr_xdg_toplevel_set_size(v->xdg, 0, 0);
        /* Use the version bound by this client, not the advertised global. */
        if (wl_resource_get_version(v->xdg->resource) >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
            wlr_xdg_toplevel_set_wm_capabilities(v->xdg,
                                                 WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN |
                                                     WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE |
                                                     WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE);
    }
}
static void destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, destroy);
    /* unmap normally precedes destroy; defensive handling also covers partial
     * maps. */
    if (v->server->focused == v) {
        v->server->focused = NULL;
        if (!v->server->layer_focus)
            wlr_seat_keyboard_clear_focus(v->server->seat);
    }
    if (v->server->grabbed == v)
        v->server->grabbed = NULL;
    wl_list_remove(&v->map.link);
    wl_list_remove(&v->unmap.link);
    wl_list_remove(&v->commit.link);
    wl_list_remove(&v->destroy.link);
    wl_list_remove(&v->move.link);
    wl_list_remove(&v->resize.link);
    wl_list_remove(&v->maximize.link);
    wl_list_remove(&v->fullscreen.link);
    rw_unlisten(&v->minimize);
    rw_unlisten(&v->title);
    rw_unlisten(&v->app_id);
    wl_list_remove(&v->focus.link);
    v->xdg->base->data = NULL;
    wlr_scene_node_destroy(&v->tree->node);
    free(v);
}
static bool valid_request(struct view *v, struct wlr_seat_client *client, uint32_t serial) {
    struct server *s = v->server;
    return client && client->seat == s->seat && v->focus.mapped &&
           s->seat->pointer_state.focused_surface &&
           wlr_surface_get_root_surface(s->seat->pointer_state.focused_surface) ==
               v->xdg->base->surface &&
           wlr_seat_validate_pointer_grab_serial(s->seat, s->seat->pointer_state.focused_surface,
                                                 serial);
}
static void move(struct wl_listener *listener, void *data) {
    struct view *v = wl_container_of(listener, v, move);
    struct wlr_xdg_toplevel_move_event *e = data;
    if (valid_request(v, e->seat, e->serial)) {
        view_focus(v);
        view_begin_interactive(v, ACT_MOVE, 0, v->server->seat->pointer_state.grab_button);
    }
}
static void resize(struct wl_listener *listener, void *data) {
    struct view *v = wl_container_of(listener, v, resize);
    struct wlr_xdg_toplevel_resize_event *e = data;
    if (valid_request(v, e->seat, e->serial)) {
        view_focus(v);
        view_begin_interactive(v, ACT_RESIZE, e->edges, v->server->seat->pointer_state.grab_button);
    }
}
static void maximize(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, maximize);
    if (v->focus.mapped)
        view_set_maximized(v, v->xdg->requested.maximized);
    else if (v->xdg->base->initialized)
        wlr_xdg_surface_schedule_configure(v->xdg->base);
}
static void minimize(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, minimize);
    view_set_minimized(v, true);
}
static void metadata(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, title);
    if (!v->foreign)
        return;
    wlr_foreign_toplevel_handle_v1_set_title(v->foreign, v->xdg->title ? v->xdg->title : "");
    wlr_foreign_toplevel_handle_v1_set_app_id(v->foreign, v->xdg->app_id ? v->xdg->app_id : "");
}
static void app_id(struct wl_listener *listener, void *data) {
    struct view *v = wl_container_of(listener, v, app_id);
    metadata(&v->title, data);
}
static void fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, fullscreen);
    if (v->focus.mapped)
        view_set_fullscreen(v, v->xdg->requested.fullscreen);
    else if (v->xdg->base->initialized)
        wlr_xdg_surface_schedule_configure(v->xdg->base);
}
void toplevel_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_toplevel);
    struct wlr_xdg_toplevel *xdg = data;
    struct view *v = calloc(1, sizeof(*v));
    if (!v) {
        wl_client_post_no_memory(wl_resource_get_client(xdg->resource));
        return;
    }
    v->server = s;
    v->xdg = xdg;
    v->tree = wlr_scene_tree_create(s->windows);
    if (!v->tree || !wlr_scene_xdg_surface_create(v->tree, xdg->base)) {
        if (v->tree)
            wlr_scene_node_destroy(&v->tree->node);
        free(v);
        wl_client_post_no_memory(wl_resource_get_client(xdg->resource));
        return;
    }
    const float color[4] = {0.25f, 0.24f, 0.23f, 1.f};
    for (int i = 0; i < 4; i++) {
        v->border[i] = wlr_scene_rect_create(v->tree, 1, 1, color);
        if (!v->border[i]) {
            wlr_scene_node_destroy(&v->tree->node);
            free(v);
            wl_client_post_no_memory(wl_resource_get_client(xdg->resource));
            return;
        }
    }
    wlr_scene_node_set_enabled(&v->tree->node, false);
    v->tree->node.data = v;
    xdg->base->data = v->tree;
    wl_list_insert(s->views.prev, &v->focus.link);
    rw_listen(&xdg->base->surface->events.map, &v->map, mapped);
    rw_listen(&xdg->base->surface->events.unmap, &v->unmap, unmapped);
    rw_listen(&xdg->base->surface->events.commit, &v->commit, commit);
    rw_listen(&xdg->events.destroy, &v->destroy, destroyed);
    rw_listen(&xdg->events.request_move, &v->move, move);
    rw_listen(&xdg->events.request_resize, &v->resize, resize);
    rw_listen(&xdg->events.request_maximize, &v->maximize, maximize);
    rw_listen(&xdg->events.request_fullscreen, &v->fullscreen, fullscreen);
    rw_listen(&xdg->events.request_minimize, &v->minimize, minimize);
    rw_listen(&xdg->events.set_title, &v->title, metadata);
    rw_listen(&xdg->events.set_app_id, &v->app_id, app_id);
}
struct popup {
    struct server *server;
    struct wlr_xdg_popup *xdg;
    struct wlr_scene_tree *tree;
    struct wl_listener commit, destroy, reposition, tree_destroy;
};
static void popup_position(struct popup *p) {
    struct wlr_xdg_surface *root = wlr_xdg_surface_try_from_wlr_surface(p->xdg->parent);
    while (root && root->role == WLR_XDG_SURFACE_ROLE_POPUP && root->popup)
        root = wlr_xdg_surface_try_from_wlr_surface(root->popup->parent);
    if (!root || !root->data)
        return;
    struct wlr_scene_tree *tree = root->data;
    int x, y;
    wlr_scene_node_coords(&tree->node, &x, &y);
    struct wlr_box box;
    struct wlr_output *out = wlr_output_layout_output_at(p->server->layout, x, y);
    wlr_output_layout_get_box(p->server->layout, out, &box);
    box.x += root->geometry.x - x;
    box.y += root->geometry.y - y;
    wlr_xdg_popup_unconstrain_from_box(p->xdg, &box);
}
static void popup_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *p = wl_container_of(listener, p, commit);
    if (p->xdg->base->initial_commit) {
        popup_position(p);
        wlr_xdg_surface_schedule_configure(p->xdg->base);
    }
}
static void popup_reposition(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *p = wl_container_of(listener, p, reposition);
    popup_position(p);
}
static void popup_tree_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *p = wl_container_of(listener, p, tree_destroy);
    rw_unlisten(&p->tree_destroy);
    p->tree = NULL;
    p->xdg->base->data = NULL;
}
static void popup_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup *p = wl_container_of(listener, p, destroy);
    if (p->tree)
        wlr_scene_node_destroy(&p->tree->node);
    p->xdg->base->data = NULL;
    wl_list_remove(&p->commit.link);
    wl_list_remove(&p->destroy.link);
    wl_list_remove(&p->reposition.link);
    free(p);
}
void popup_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_popup);
    struct wlr_xdg_popup *xdg = data;
    if (xdg->base->data)
        return;
    struct wlr_xdg_surface *parent =
        xdg->parent ? wlr_xdg_surface_try_from_wlr_surface(xdg->parent) : NULL;
    struct wlr_layer_surface_v1 *layer =
        xdg->parent ? wlr_layer_surface_v1_try_from_wlr_surface(xdg->parent) : NULL;
    struct wlr_scene_tree *parent_tree = parent ? parent->data : layer ? layer->data : NULL;
    if (!parent_tree)
        return;
    struct wlr_scene_tree *tree = wlr_scene_xdg_surface_create(parent_tree, xdg->base);
    if (!tree) {
        wl_client_post_no_memory(wl_resource_get_client(xdg->resource));
        return;
    }
    xdg->base->data = tree;
    struct popup *p = calloc(1, sizeof(*p));
    if (!p) {
        xdg->base->data = NULL;
        wlr_scene_node_destroy(&tree->node);
        wl_client_post_no_memory(wl_resource_get_client(xdg->resource));
        return;
    }
    p->server = s;
    p->xdg = xdg;
    p->tree = tree;
    rw_listen(&tree->node.events.destroy, &p->tree_destroy, popup_tree_destroy);
    rw_listen(&xdg->base->surface->events.commit, &p->commit, popup_commit);
    rw_listen(&xdg->events.destroy, &p->destroy, popup_destroy);
    rw_listen(&xdg->events.reposition, &p->reposition, popup_reposition);
}
