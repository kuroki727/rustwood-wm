#include "server.h"
#include <stdlib.h>
#include <wlr/types/wlr_layer_shell_v1.h>

struct layer_view {
    struct server *server;
    struct wl_list link;
    struct wlr_layer_surface_v1 *surface;
    struct wlr_scene_layer_surface_v1 *scene;
    struct wl_listener commit, map, unmap, destroy, output_destroy, new_popup;
};

void layer_restore_focus(struct server *s) {
    if (s->locked)
        return;
    s->layer_focus = NULL;
    /* Overlay takes precedence over top; most recently mapped peer wins. */
    for (int level = 3; level >= 0; level--) {
        struct layer_view *v;
        wl_list_for_each_reverse(v, &s->layer_views, link) {
            if (v->surface->surface->mapped && (int)v->surface->current.layer == level &&
                v->surface->current.keyboard_interactive ==
                    ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
                s->layer_focus = v->surface->surface;
                keyboard_focus(s, s->layer_focus);
                return;
            }
        }
    }
    if (xwayland_focus(s))
        keyboard_focus(s, xwayland_focus(s));
    else if (s->focused)
        keyboard_focus(s, s->focused->xdg->base->surface);
    else
        wlr_seat_keyboard_clear_focus(s->seat);
}

void layers_arrange(struct server *s) {
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) {
        struct wlr_box full, usable;
        wlr_output_layout_get_box(s->layout, o->wlr, &full);
        usable = full;
        /* Reserve exclusive zones before arranging non-exclusive surfaces. */
        for (int exclusive = 1; exclusive >= 0; exclusive--) {
            for (int level = 3; level >= 0; level--) {
                struct layer_view *v;
                wl_list_for_each(v, &s->layer_views, link) {
                    if (v->surface->output != o->wlr || !v->surface->initialized ||
                        (int)v->surface->current.layer != level ||
                        (v->surface->current.exclusive_zone > 0) != exclusive)
                        continue;
                    wlr_scene_node_reparent(&v->scene->tree->node, s->layers[level]);
                    wlr_scene_layer_surface_v1_configure(v->scene, &full, &usable);
                }
            }
        }
        o->usable = usable;
    }
    views_reflow(s);
}
static void commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer_view *v = wl_container_of(listener, v, commit);
    if (v->surface->initial_commit || v->surface->current.committed)
        layers_arrange(v->server);
    if (v->surface->surface->mapped &&
        (v->surface->current.committed & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY))
        layer_restore_focus(v->server);
}
static void map(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer_view *v = wl_container_of(listener, v, map);
    wl_list_remove(&v->link);
    wl_list_insert(v->server->layer_views.prev, &v->link);
    wlr_scene_node_raise_to_top(&v->scene->tree->node);
    layer_restore_focus(v->server);
}
static void unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer_view *v = wl_container_of(listener, v, unmap);
    if (v->server->layer_focus == v->surface->surface)
        layer_restore_focus(v->server);
    idle_refresh(v->server);
    /* wlroots resets configure serials after unmap listeners return.
     * Arrange on the following commit, after that reset has completed. */
}
static void destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer_view *v = wl_container_of(listener, v, destroy);
    struct server *s = v->server;
    rw_unlisten(&v->commit);
    rw_unlisten(&v->map);
    rw_unlisten(&v->unmap);
    rw_unlisten(&v->destroy);
    rw_unlisten(&v->output_destroy);
    rw_unlisten(&v->new_popup);
    wl_list_remove(&v->link);
    v->surface->data = NULL;
    /* The wlroots scene helper owns its tree and destroys it with the role. */
    free(v);
    if (!s->shutting_down)
        layers_arrange(s);
}
static void output_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct layer_view *v = wl_container_of(listener, v, output_destroy);
    wlr_layer_surface_v1_destroy(v->surface);
}
static void new_popup(struct wl_listener *listener, void *data) {
    struct layer_view *v = wl_container_of(listener, v, new_popup);
    popup_new(&v->server->new_popup, data);
}
void layer_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_layer);
    struct wlr_layer_surface_v1 *surface = data;
    if (!surface->output) {
        surface->output = wlr_output_layout_output_at(s->layout, s->cursor->x, s->cursor->y);
        if (!surface->output && !wl_list_empty(&s->outputs)) {
            struct output *o = wl_container_of(s->outputs.next, o, link);
            surface->output = o->wlr;
        }
    }
    if (!surface->output) {
        wlr_layer_surface_v1_destroy(surface);
        return;
    }
    struct layer_view *v = calloc(1, sizeof(*v));
    if (!v) {
        wl_client_post_no_memory(wl_resource_get_client(surface->resource));
        return;
    }
    v->server = s;
    v->surface = surface;
    v->scene = wlr_scene_layer_surface_v1_create(s->layers[surface->pending.layer], surface);
    if (!v->scene) {
        free(v);
        wl_client_post_no_memory(wl_resource_get_client(surface->resource));
        return;
    }
    surface->data = v->scene->tree;
    wl_list_insert(s->layer_views.prev, &v->link);
    rw_listen(&surface->surface->events.commit, &v->commit, commit);
    rw_listen(&surface->surface->events.map, &v->map, map);
    rw_listen(&surface->surface->events.unmap, &v->unmap, unmap);
    rw_listen(&surface->events.destroy, &v->destroy, destroy);
    rw_listen(&surface->events.new_popup, &v->new_popup, new_popup);
    rw_listen(&surface->output->events.destroy, &v->output_destroy, output_destroy);
}
