#include "log.h"
#include "server.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/util/edges.h>
static void pointer_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct pointer_device *p = wl_container_of(listener, p, destroy);
    struct server *s = p->server;
    rw_unlisten(&p->destroy);
    wl_list_remove(&p->link);
    free(p);
    if (wl_list_empty(&s->pointers)) {
        if (s->grabbed && s->grab_mode == ACT_RESIZE)
            wlr_xdg_toplevel_set_resizing(s->grabbed->xdg, false);
        s->grabbed = NULL;
        s->grab_mode = ACT_NONE;
        memset(s->pointer_consumed, 0, sizeof(s->pointer_consumed));
        wlr_seat_pointer_notify_clear_focus(s->seat);
    }
    input_update_capabilities(s);
}
void pointer_add(struct server *s, struct wlr_input_device *device) {
    struct pointer_device *p = calloc(1, sizeof(*p));
    if (!p) {
        server_fail(s, "pointer allocation failed");
        return;
    }
    p->server = s;
    wl_list_insert(&s->pointers, &p->link);
    rw_listen(&device->events.destroy, &p->destroy, pointer_destroy);
    wlr_cursor_attach_input_device(s->cursor, device);
}
static int pointer_delta(double delta) {
    if (isnan(delta))
        return 0;
    return delta <= INT_MIN ? INT_MIN : delta >= INT_MAX ? INT_MAX : (int)delta;
}
static uint32_t modifiers(struct server *s) {
    struct wlr_keyboard *kb = wlr_seat_get_keyboard(s->seat);
    return kb ? wlr_keyboard_get_modifiers(kb) & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2) : 0;
}
struct surface_position {
    struct wlr_surface *surface;
    bool found;
    int x, y;
};
static void find_surface(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
    struct surface_position *p = data;
    struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(buffer);
    if (ss && ss->surface == p->surface) {
        p->found = true;
        p->x = x;
        p->y = y;
    }
}
/* Implicit client grabs keep their original surface even outside its input region. */
static bool grab_coordinates(struct server *s, struct wlr_surface *surface, double *sx,
                             double *sy) {
    struct surface_position p = {.surface = surface};
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) {
        wlr_scene_node_for_each_buffer(&v->tree->node, find_surface, &p);
        if (p.found) {
            *sx = s->cursor->x - p.x;
            *sy = s->cursor->y - p.y;
            return true;
        }
    }
    for (int i = 0; i < 4; i++) {
        wlr_scene_node_for_each_buffer(&s->layers[i]->node, find_surface, &p);
        if (p.found) {
            *sx = s->cursor->x - p.x;
            *sy = s->cursor->y - p.y;
            return true;
        }
    }
    return false;
}
void pointer_update(struct server *s, uint32_t time) {
    if (xwayland_pointer(s, time))
        return;
    if (s->grabbed) {
        struct view *v = s->grabbed;
        int dx = pointer_delta(s->cursor->x - s->grab_x),
            dy = pointer_delta(s->cursor->y - s->grab_y);
        if (s->grab_mode == ACT_MOVE) {
            int x = coordinate_add(s->grab_view_x, dx), y = coordinate_add(s->grab_view_y, dy);
            struct output *o = output_at(s, s->cursor->x, s->cursor->y);
            if (o && v->output && o != v->output) {
                struct wlr_box old, box;
                wlr_output_layout_get_box(s->layout, v->output->wlr, &old);
                wlr_output_layout_get_box(s->layout, o->wlr, &box);
                s->grab_view_x = coordinate_add(s->grab_view_x, old.x - box.x);
                s->grab_view_y = coordinate_add(s->grab_view_y, old.y - box.y);
                if (v->foreign) {
                    wlr_foreign_toplevel_handle_v1_output_leave(v->foreign, v->output->wlr);
                    wlr_foreign_toplevel_handle_v1_output_enter(v->foreign, o->wlr);
                }
                v->output = o;
                x = coordinate_add(s->grab_view_x, dx);
                y = coordinate_add(s->grab_view_y, dy);
            }
            if (v->output) {
                struct wlr_box box, area = v->output->usable;
                wlr_output_layout_get_box(s->layout, v->output->wlr, &box);
                int t = s->config.border_width, snap = s->config.snap_distance;
                int left = area.x - box.x + t, top = area.y - box.y + t;
                int right = area.x - box.x + area.width - v->xdg->base->geometry.width - t;
                int bottom = area.y - box.y + area.height - v->xdg->base->geometry.height - t;
                if (llabs((long long)x - left) <= snap)
                    x = left;
                else if (llabs((long long)x - right) <= snap)
                    x = right;
                if (llabs((long long)y - top) <= snap)
                    y = top;
                else if (llabs((long long)y - bottom) <= snap)
                    y = bottom;
            }
            view_set_position(v, x, y);
        } else {
            struct wlr_xdg_toplevel_state *state = &v->xdg->current;
            struct geometry g =
                resize_geometry(s->grab_geometry, dx, dy, s->resize_edges, state->min_width,
                                state->min_height, state->max_width, state->max_height);
            view_set_position(v, coordinate_add(s->grab_view_x, g.x),
                              coordinate_add(s->grab_view_y, g.y));
            wlr_xdg_toplevel_set_size(v->xdg, g.width, g.height);
        }
        return;
    }
    double sx, sy;
    if (s->seat->pointer_state.button_count > 0 && s->seat->pointer_state.focused_surface &&
        grab_coordinates(s, s->seat->pointer_state.focused_surface, &sx, &sy)) {
        wlr_seat_pointer_notify_motion(s->seat, time, sx, sy);
        return;
    }
    struct wlr_surface *surface;
    struct view *v = view_at(s, s->cursor->x, s->cursor->y, &surface, &sx, &sy);
    if (!surface) {
        wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
        wlr_seat_pointer_notify_clear_focus(s->seat);
        return;
    }
    if (!v)
        xwayland_pointer_focus(s, surface);
    if (v && s->config.focus_follows_mouse)
        view_focus(v);
    wlr_seat_pointer_notify_enter(s->seat, surface, sx, sy);
    wlr_seat_pointer_notify_motion(s->seat, time, sx, sy);
}
static void motion(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, motion);
    struct wlr_pointer_motion_event *e = data;
    input_activity(s);
    wlr_cursor_move(s->cursor, &e->pointer->base, e->delta_x, e->delta_y);
    pointer_update(s, e->time_msec);
}
static void absolute(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, motion_absolute);
    struct wlr_pointer_motion_absolute_event *e = data;
    input_activity(s);
    wlr_cursor_warp_absolute(s->cursor, &e->pointer->base, e->x, e->y);
    pointer_update(s, e->time_msec);
}
static void button(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, button);
    struct wlr_pointer_button_event *e = data;
    input_activity(s);
    struct wlr_surface *xsurface = NULL;
    double xs, ys;
    view_at(s, s->cursor->x, s->cursor->y, &xsurface, &xs, &ys);
    if (xwayland_button(s, xsurface, e->button, e->state == WL_POINTER_BUTTON_STATE_PRESSED,
                        modifiers(s)))
        return;
    bool consumed = e->button < KEY_CNT && s->pointer_consumed[e->button];
    if (e->state == WL_POINTER_BUTTON_STATE_RELEASED && consumed)
        s->pointer_consumed[e->button] = false;
    if (e->state == WL_POINTER_BUTTON_STATE_RELEASED && s->grabbed && e->button == s->grab_button) {
        if (s->grab_mode == ACT_RESIZE)
            wlr_xdg_toplevel_set_resizing(s->grabbed->xdg, false);
        s->grabbed = NULL;
        s->grab_mode = ACT_NONE;
        /* Forward release only for a client initiated grab whose press was
         * delivered. */
        if (!consumed)
            wlr_seat_pointer_notify_button(s->seat, e->time_msec, e->button, e->state);
        pointer_update(s, e->time_msec);
        return;
    }
    if (consumed)
        return;
    if (s->grabbed && s->grab_button < KEY_CNT && s->pointer_consumed[s->grab_button]) {
        if (e->state == WL_POINTER_BUTTON_STATE_PRESSED && e->button < KEY_CNT)
            s->pointer_consumed[e->button] = true;
        return;
    }
    if (e->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        struct wlr_surface *surface;
        double sx, sy;
        struct view *v = view_at(s, s->cursor->x, s->cursor->y, &surface, &sx, &sy);
        struct wlr_layer_surface_v1 *focused_layer =
            s->layer_focus ? wlr_layer_surface_v1_try_from_wlr_surface(s->layer_focus) : NULL;
        bool exclusive =
            focused_layer && focused_layer->current.keyboard_interactive ==
                                 ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
        struct wlr_layer_surface_v1 *clicked_layer =
            surface
                ? wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface_get_root_surface(surface))
                : NULL;
        if (!exclusive && clicked_layer &&
            clicked_layer->current.keyboard_interactive ==
                ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
            s->layer_focus = clicked_layer->surface;
            keyboard_focus(s, s->layer_focus);
        } else if (!exclusive && v) {
            s->layer_focus = NULL;
            view_focus(v);
            keyboard_focus(s, v->xdg->base->surface);
        }
        for (size_t i = 0; !s->locked && v && i < s->config.binding_count; i++) {
            struct binding *b = &s->config.bindings[i];
            if (!v->is_fullscreen && (b->action == ACT_MOVE || b->action == ACT_RESIZE) &&
                b->button == e->button && b->modifiers == modifiers(s)) {
                if (!s->grabbed && !wlr_seat_pointer_has_grab(s->seat)) {
                    view_begin_interactive(v, b->action, WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT,
                                           e->button);
                    if (e->button < KEY_CNT)
                        s->pointer_consumed[e->button] = true;
                    return;
                }
            }
        }
    }
    wlr_seat_pointer_notify_button(s->seat, e->time_msec, e->button, e->state);
}
static void axis(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, axis);
    struct wlr_pointer_axis_event *e = data;
    input_activity(s);
    if (s->grabbed)
        return;
    wlr_seat_pointer_notify_axis(s->seat, e->time_msec, e->orientation, e->delta, e->delta_discrete,
                                 e->source, e->relative_direction);
}
static void frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, frame);
    wlr_seat_pointer_notify_frame(s->seat);
}
static void request_cursor(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, request_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *e = data;
    if (!s->grabbed && s->seat->pointer_state.focused_client == e->seat_client)
        wlr_cursor_set_surface(s->cursor, e->surface, e->hotspot_x, e->hotspot_y);
}
static void request_selection(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, request_selection);
    struct wlr_seat_request_set_selection_event *e = data;
    wlr_seat_set_selection(s->seat, e->source, e->serial);
}
bool input_init(struct server *s) {
    s->seat = wlr_seat_create(s->display, "seat0");
    s->cursor = wlr_cursor_create();
    s->cursor_mgr = wlr_xcursor_manager_create(NULL, 24);
    if (!s->seat || !s->cursor || !s->cursor_mgr)
        return false;
    wlr_cursor_attach_output_layout(s->cursor, s->layout);
    if (!wlr_xcursor_manager_load(s->cursor_mgr, 1))
        return false;
    wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
    rw_listen(&s->cursor->events.motion, &s->motion, motion);
    rw_listen(&s->cursor->events.motion_absolute, &s->motion_absolute, absolute);
    rw_listen(&s->cursor->events.button, &s->button, button);
    rw_listen(&s->cursor->events.axis, &s->axis, axis);
    rw_listen(&s->cursor->events.frame, &s->frame, frame);
    rw_listen(&s->seat->events.request_set_cursor, &s->request_cursor, request_cursor);
    rw_listen(&s->seat->events.request_set_selection, &s->request_selection, request_selection);
    return true;
}
