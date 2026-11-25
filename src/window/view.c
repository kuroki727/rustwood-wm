#include "server.h"
#include "xdg-shell-protocol.h"
#include <stdlib.h>
#include <wlr/util/edges.h>
void view_focus(struct view *v) {
    if (!v || !v->focus.mapped)
        return;
    struct server *s = v->server;
    if (s->focused == v)
        return;
    if (s->focused && s->focused->focus.mapped)
        wlr_xdg_toplevel_set_activated(s->focused->xdg, false);
    s->focused = v;
    wlr_scene_node_raise_to_top(&v->tree->node);
    wlr_xdg_toplevel_set_activated(v->xdg, true);
    keyboard_focus(s, v->xdg->base->surface);
}
void view_cycle(struct server *s) {
    struct focus_node *next = focus_next(&s->views, s->focused ? &s->focused->focus : NULL);
    if (next) {
        struct view *v = wl_container_of(next, v, focus);
        view_focus(v);
    }
}
struct view *view_at(struct server *s, double x, double y, struct wlr_surface **surface, double *sx,
                     double *sy) {
    *surface = NULL;
    struct wlr_scene_node *node = wlr_scene_node_at(&s->scene->tree.node, x, y, sx, sy);
    if (!node || node->type != WLR_SCENE_NODE_BUFFER)
        return NULL;
    struct wlr_scene_surface *ss =
        wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
    if (!ss)
        return NULL;
    *surface = ss->surface;
    while (node && !node->data)
        node = node->parent ? &node->parent->node : NULL;
    return node ? node->data : NULL;
}
void view_begin_interactive(struct view *v, enum action mode, uint32_t edges, uint32_t button) {
    struct server *s = v->server;
    if (!v->focus.mapped || s->grabbed)
        return;
    if (mode == ACT_RESIZE &&
        (!edges || (edges & ~15u) || ((edges & 3) == 3) || ((edges & 12) == 12)))
        return;
    s->grabbed = v;
    s->grab_mode = mode;
    s->grab_button = button;
    s->resize_edges = edges;
    s->grab_x = s->cursor->x;
    s->grab_y = s->cursor->y;
    struct wlr_box g = v->xdg->base->geometry;
    s->grab_geometry = (struct geometry){v->tree->node.x, v->tree->node.y, g.width, g.height};
    if (mode == ACT_RESIZE)
        wlr_xdg_toplevel_set_resizing(v->xdg, true);
}
static void mapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, map);
    struct server *s = v->server;
    struct wlr_box g = v->xdg->base->geometry, area;
    struct wlr_output *out = wlr_output_layout_output_at(s->layout, s->cursor->x, s->cursor->y);
    wlr_output_layout_get_box(s->layout, out, &area);
    struct geometry pos = placement_center(
        (struct geometry){area.x, area.y, area.width, area.height}, g.width, g.height);
    wlr_scene_node_set_position(&v->tree->node, pos.x, pos.y);
    wlr_scene_node_set_enabled(&v->tree->node, true);
    v->focus.mapped = true;
    view_focus(v);
}
static void unmapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, unmap);
    struct server *s = v->server;
    wlr_scene_node_set_enabled(&v->tree->node, false);
    v->focus.mapped = false;
    if (s->grabbed == v) {
        s->grabbed = NULL;
        s->grab_mode = ACT_NONE;
    }
    if (s->focused == v) {
        s->focused = NULL;
        wlr_seat_keyboard_clear_focus(s->seat);
        if (!s->shutting_down)
            view_cycle(s);
    }
}
static void commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, commit);
    if (v->xdg->base->initial_commit) {
        wlr_xdg_toplevel_set_size(v->xdg, 0, 0);
        /* Use the version bound by this client, not the advertised global. */
        if (wl_resource_get_version(v->xdg->resource) >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
            wlr_xdg_toplevel_set_wm_capabilities(v->xdg, 0);
    }
}
static void destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, destroy);
    /* unmap normally precedes destroy; defensive handling also covers partial
     * maps. */
    if (v->server->focused == v) {
        v->server->focused = NULL;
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
    if (v->xdg->base->initialized)
        wlr_xdg_surface_schedule_configure(v->xdg->base);
}
static void fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    struct view *v = wl_container_of(listener, v, fullscreen);
    if (v->xdg->base->initialized)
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
    struct wlr_xdg_surface *parent =
        xdg->parent ? wlr_xdg_surface_try_from_wlr_surface(xdg->parent) : NULL;
    if (!parent || !parent->data)
        return;
    struct wlr_scene_tree *tree = wlr_scene_xdg_surface_create(parent->data, xdg->base);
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
