#include "server.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_input_device.h>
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
void pointer_update(struct server *s, uint32_t time) {
    if (s->grabbed) {
        struct view *v = s->grabbed;
        int dx = pointer_delta(s->cursor->x - s->grab_x),
            dy = pointer_delta(s->cursor->y - s->grab_y);
        if (s->grab_mode == ACT_MOVE)
            wlr_scene_node_set_position(&v->tree->node, coordinate_add(s->grab_geometry.x, dx),
                                        coordinate_add(s->grab_geometry.y, dy));
        else {
            struct wlr_xdg_toplevel_state *state = &v->xdg->current;
            struct geometry g =
                resize_geometry(s->grab_geometry, dx, dy, s->resize_edges, state->min_width,
                                state->min_height, state->max_width, state->max_height);
            wlr_scene_node_set_position(&v->tree->node, g.x, g.y);
            wlr_xdg_toplevel_set_size(v->xdg, g.width, g.height);
        }
        return;
    }
    double sx, sy;
    struct wlr_surface *surface;
    struct view *v = view_at(s, s->cursor->x, s->cursor->y, &surface, &sx, &sy);
    if (!surface) {
        wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
        wlr_seat_pointer_notify_clear_focus(s->seat);
        return;
    }
    if (v && s->config.focus_follows_mouse)
        view_focus(v);
    wlr_seat_pointer_notify_enter(s->seat, surface, sx, sy);
    wlr_seat_pointer_notify_motion(s->seat, time, sx, sy);
}
static void motion(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, motion);
    struct wlr_pointer_motion_event *e = data;
    wlr_cursor_move(s->cursor, &e->pointer->base, e->delta_x, e->delta_y);
    pointer_update(s, e->time_msec);
}
static void absolute(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, motion_absolute);
    struct wlr_pointer_motion_absolute_event *e = data;
    wlr_cursor_warp_absolute(s->cursor, &e->pointer->base, e->x, e->y);
    pointer_update(s, e->time_msec);
}
static void button(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, button);
    struct wlr_pointer_button_event *e = data;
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
    if (e->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        struct wlr_surface *surface;
        double sx, sy;
        struct view *v = view_at(s, s->cursor->x, s->cursor->y, &surface, &sx, &sy);
        if (v)
            view_focus(v);
        for (size_t i = 0; v && i < s->config.binding_count; i++) {
            struct binding *b = &s->config.bindings[i];
            if (b->button == e->button && b->modifiers == modifiers(s)) {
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
