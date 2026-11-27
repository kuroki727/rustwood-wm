#include "scene.h"
#include "server.h"
#include <stdlib.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_output_v1.h>
struct inhibitor {
    struct server *server;
    struct wlr_idle_inhibitor_v1 *wlr;
    struct wl_listener destroy;
};
struct visibility {
    struct wlr_surface *surface;
    bool visible;
};
static void visible_buffer(struct wlr_scene_buffer *b, int x, int y, void *data) {
    (void)x;
    (void)y;
    struct visibility *v = data;
    struct wlr_scene_surface *surface = wlr_scene_surface_try_from_buffer(b);
    if (surface && surface->surface == v->surface && b->primary_output)
        v->visible = true;
}
void idle_refresh(struct server *s) {
    if (!s->idle || !s->idle_inhibit)
        return;
    struct wlr_idle_inhibitor_v1 *inhibitor;
    bool inhibited = false;
    wl_list_for_each(inhibitor, &s->idle_inhibit->inhibitors, link) {
        if (!inhibitor->data)
            continue;
        struct visibility v = {.surface = inhibitor->surface};
        wlr_scene_node_for_each_buffer(&s->scene->tree.node, visible_buffer, &v);
        inhibited |= v.visible;
    }
    wlr_idle_notifier_v1_set_inhibited(s->idle, inhibited && !s->locked);
}
void input_activity(struct server *s) {
    if (s->idle)
        wlr_idle_notifier_v1_notify_activity(s->idle, s->seat);
}
static void inhibitor_destroy(struct wl_listener *l, void *data) {
    (void)data;
    struct inhibitor *v = wl_container_of(l, v, destroy);
    struct server *s = v->server;
    v->wlr->data = NULL;
    rw_unlisten(&v->destroy);
    idle_refresh(s);
    free(v);
}
static void new_inhibitor(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_inhibitor);
    struct wlr_idle_inhibitor_v1 *wlr = data;
    struct inhibitor *v = calloc(1, sizeof(*v));
    if (!v) {
        server_fail(s, "idle inhibitor allocation failed");
        return;
    }
    v->server = s;
    v->wlr = wlr;
    wlr->data = v;
    rw_listen(&wlr->events.destroy, &v->destroy, inhibitor_destroy);
    idle_refresh(s);
}
struct lock_surface {
    struct server *server;
    struct wl_list link;
    struct wlr_session_lock_surface_v1 *surface;
    struct scene_tree_ref scene;
    struct wl_listener map, destroy;
};
void lock_reflow(struct server *s) {
    if (!s->lock_background)
        return;
    struct wlr_box box;
    wlr_output_layout_get_box(s->layout, NULL, &box);
    wlr_scene_node_set_position(&s->lock_background->node, box.x, box.y);
    wlr_scene_rect_set_size(s->lock_background, box.width, box.height);
    struct lock_surface *v;
    wl_list_for_each(v, &s->lock_surfaces, link) {
        wlr_output_layout_get_box(s->layout, v->surface->output, &box);
        if (v->scene.tree)
            wlr_scene_node_set_position(&v->scene.tree->node, box.x, box.y);
        wlr_session_lock_surface_v1_configure(v->surface, box.width, box.height);
    }
}
void lock_check_presented(struct server *s) {
    if (!s->lock || s->lock_acknowledged)
        return;
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) if (o->wlr->enabled && !o->lock_presented) return;
    wlr_session_lock_v1_send_locked(s->lock);
    s->lock_acknowledged = true;
}
static void lock_surface_map(struct wl_listener *l, void *data) {
    (void)data;
    struct lock_surface *v = wl_container_of(l, v, map);
    keyboard_focus(v->server, v->surface->surface);
}
static void lock_surface_destroy(struct wl_listener *l, void *data) {
    (void)data;
    struct lock_surface *v = wl_container_of(l, v, destroy);
    if (v->server->seat->keyboard_state.focused_surface == v->surface->surface)
        wlr_seat_keyboard_clear_focus(v->server->seat);
    rw_unlisten(&v->map);
    rw_unlisten(&v->destroy);
    wl_list_remove(&v->link);
    scene_tree_ref_finish(&v->scene);
    free(v);
}
static void lock_new_surface(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, lock_surface);
    struct wlr_session_lock_surface_v1 *surface = data;
    struct lock_surface *v = calloc(1, sizeof(*v));
    if (!v) {
        wl_client_post_no_memory(wl_resource_get_client(surface->resource));
        return;
    }
    v->server = s;
    v->surface = surface;
    scene_tree_ref_init(&v->scene,
                        wlr_scene_subsurface_tree_create(s->lock_tree, surface->surface));
    if (!v->scene.tree) {
        free(v);
        wl_client_post_no_memory(wl_resource_get_client(surface->resource));
        return;
    }
    wl_list_insert(&s->lock_surfaces, &v->link);
    rw_listen(&surface->surface->events.map, &v->map, lock_surface_map);
    rw_listen(&surface->events.destroy, &v->destroy, lock_surface_destroy);
    lock_reflow(s);
}
static void lock_unlock(struct wl_listener *l, void *data) {
    (void)data;
    struct server *s = wl_container_of(l, s, lock_unlock);
    s->locked = false;
    wlr_scene_node_set_enabled(&s->lock_tree->node, false);
    layer_restore_focus(s);
    idle_refresh(s);
    pointer_update(s, 0);
}
static void lock_destroy(struct wl_listener *l, void *data) {
    (void)data;
    struct server *s = wl_container_of(l, s, lock_destroy);
    rw_unlisten(&s->lock_surface);
    rw_unlisten(&s->lock_unlock);
    rw_unlisten(&s->lock_destroy);
    s->lock = NULL;
    /* A crashed locker leaves the opaque tree enabled and input blocked. */
}
static void new_lock(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, new_lock);
    struct wlr_session_lock_v1 *lock = data;
    if (s->lock) {
        wlr_session_lock_v1_destroy(lock);
        return;
    }
    s->lock = lock;
    s->locked = true;
    s->lock_acknowledged = false;
    if (s->grabbed)
        wlr_xdg_toplevel_set_resizing(s->grabbed->xdg, false);
    s->grabbed = NULL;
    s->xgrabbed = NULL;
    s->grab_mode = ACT_NONE;
    wlr_seat_keyboard_clear_focus(s->seat);
    wlr_seat_pointer_notify_clear_focus(s->seat);
    wlr_cursor_unset_image(s->cursor);
    wlr_scene_node_set_enabled(&s->lock_tree->node, true);
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) {
        o->lock_presented = false;
        o->lock_commit_seq = o->wlr->commit_seq + 1;
        struct wlr_scene_output *so = wlr_scene_get_scene_output(s->scene, o->wlr);
        if (so)
            wlr_damage_ring_add_whole(&so->damage_ring);
        wlr_output_schedule_frame(o->wlr);
    }
    rw_listen(&lock->events.new_surface, &s->lock_surface, lock_new_surface);
    rw_listen(&lock->events.unlock, &s->lock_unlock, lock_unlock);
    rw_listen(&lock->events.destroy, &s->lock_destroy, lock_destroy);
    lock_reflow(s);
    idle_refresh(s);
    lock_check_presented(s);
}
static void output_request(struct server *s, struct wlr_output_configuration_v1 *config,
                           bool test) {
    size_t n = 0;
    struct wlr_backend_output_state *states = wlr_output_configuration_v1_build_state(config, &n);
    struct wlr_output_configuration_head_v1 *head;
    bool any = false;
    wl_list_for_each(head, &config->heads, link) any |= head->state.enabled;
    bool ok = !s->locked && states && any &&
              (test ? wlr_backend_test(s->backend, states, n) : outputs_commit(s, states, n));
    if (ok && !test) {
        wl_list_for_each(head, &config->heads, link) {
            if (head->state.enabled) {
                struct wlr_output_layout_output *lo = wlr_output_layout_add(
                    s->layout, head->state.output, head->state.x, head->state.y);
                struct wlr_scene_output *so =
                    wlr_scene_get_scene_output(s->scene, head->state.output);
                if (lo && so)
                    wlr_scene_output_layout_add_output(s->scene_layout, lo, so);
            } else
                wlr_output_layout_remove(s->layout, head->state.output);
        }
        layers_arrange(s);
        views_reflow(s);
        output_publish(s);
    }
    if (states) {
        for (size_t i = 0; i < n; i++)
            wlr_output_state_finish(&states[i].base);
        free(states);
    }
    if (ok)
        wlr_output_configuration_v1_send_succeeded(config);
    else
        wlr_output_configuration_v1_send_failed(config);
    wlr_output_configuration_v1_destroy(config);
}
static void output_apply(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, output_apply);
    output_request(s, data, false);
}
static void output_test(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, output_test);
    output_request(s, data, true);
}
static void cursor_shape(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, cursor_shape);
    struct wlr_cursor_shape_manager_v1_request_set_shape_event *e = data;
    if (!s->grabbed && s->seat->pointer_state.focused_client == e->seat_client &&
        wlr_seat_client_validate_event_serial(e->seat_client, e->serial))
        wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, wlr_cursor_shape_v1_name(e->shape));
}
static void primary_selection(struct wl_listener *l, void *data) {
    struct server *s = wl_container_of(l, s, primary_selection);
    struct wlr_seat_request_set_primary_selection_event *e = data;
    wlr_seat_set_primary_selection(s->seat, e->source, e->serial);
}
bool protocols_init(struct server *s) {
    s->idle = wlr_idle_notifier_v1_create(s->display);
    s->idle_inhibit = wlr_idle_inhibit_v1_create(s->display);
    if (!s->idle || !s->idle_inhibit)
        return false;
    rw_listen(&s->idle_inhibit->events.new_inhibitor, &s->new_inhibitor, new_inhibitor);
    if (!wlr_presentation_create(s->display, s->backend, 2))
        return false;
    s->foreign_manager = wlr_foreign_toplevel_manager_v1_create(s->display);
    s->output_manager = wlr_output_manager_v1_create(s->display);
    struct wlr_session_lock_manager_v1 *lock = wlr_session_lock_manager_v1_create(s->display);
    struct wlr_cursor_shape_manager_v1 *shape = wlr_cursor_shape_manager_v1_create(s->display, 1);
    if (!s->foreign_manager || !s->output_manager || !lock || !shape)
        return false;
    rw_listen(&s->output_manager->events.apply, &s->output_apply, output_apply);
    rw_listen(&s->output_manager->events.test, &s->output_test, output_test);
    rw_listen(&lock->events.new_lock, &s->new_lock, new_lock);
    rw_listen(&shape->events.request_set_shape, &s->cursor_shape, cursor_shape);
    rw_listen(&s->seat->events.request_set_primary_selection, &s->primary_selection,
              primary_selection);
    if (!wlr_viewporter_create(s->display) ||
        !wlr_fractional_scale_manager_v1_create(s->display, 1) ||
        !wlr_single_pixel_buffer_manager_v1_create(s->display) ||
        !wlr_xdg_output_manager_v1_create(s->display, s->layout) ||
        !wlr_data_control_manager_v1_create(s->display) ||
        !wlr_ext_data_control_manager_v1_create(s->display, 1) ||
        !wlr_primary_selection_v1_device_manager_create(s->display) ||
        !wlr_screencopy_manager_v1_create(s->display) ||
        !wlr_ext_output_image_capture_source_manager_v1_create(s->display, 1) ||
        !wlr_ext_image_copy_capture_manager_v1_create(s->display, 1))
        return false;
    if (wlr_renderer_get_texture_formats(s->renderer, WLR_BUFFER_CAP_DMABUF)) {
        struct wlr_linux_dmabuf_v1 *dmabuf =
            wlr_linux_dmabuf_v1_create_with_renderer(s->display, 5, s->renderer);
        if (dmabuf)
            wlr_scene_set_linux_dmabuf_v1(s->scene, dmabuf);
    }
    return true;
}
void protocols_finish(struct server *s) {
    rw_unlisten(&s->new_inhibitor);
    rw_unlisten(&s->output_apply);
    rw_unlisten(&s->output_test);
    rw_unlisten(&s->new_lock);
    rw_unlisten(&s->cursor_shape);
    rw_unlisten(&s->primary_selection);
    rw_unlisten(&s->lock_surface);
    rw_unlisten(&s->lock_unlock);
    rw_unlisten(&s->lock_destroy);
}
