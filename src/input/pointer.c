#include "log.h"
#include "server.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_data_device.h>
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
            struct point w = canvas_to_world(s->camera, (struct point){s->cursor->x, s->cursor->y});
            if (v->is_fullscreen)
                w = (struct point){s->cursor->x - v->fullscreen_box.x + v->world.x,
                                   s->cursor->y - v->fullscreen_box.y + v->world.y};
            *sx = w.x - v->world.x - (p.x - v->tree->node.x);
            *sy = w.y - v->world.y - (p.y - v->tree->node.y);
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
    if (s->grab_mode == ACT_PAN) {
        camera_pan(s, s->cursor->x - s->grab_x, s->cursor->y - s->grab_y, time);
        s->grab_x = s->cursor->x;
        s->grab_y = s->cursor->y;
        return;
    }
    if (s->grabbed) {
        struct view *v = s->grabbed;
        int dx = pointer_delta((s->cursor->x - s->grab_x) / s->camera.zoom),
            dy = pointer_delta((s->cursor->y - s->grab_y) / s->camera.zoom);
        if (s->grab_mode == ACT_MOVE)
            view_set_world(v, s->grab_world.x + (s->cursor->x - s->grab_x) / s->camera.zoom,
                           s->grab_world.y + (s->cursor->y - s->grab_y) / s->camera.zoom);
        else {
            struct wlr_xdg_toplevel_state *state = &v->xdg->current;
            struct geometry g =
                resize_geometry(s->grab_geometry, dx, dy, s->resize_edges, state->min_width,
                                state->min_height, state->max_width, state->max_height);
            view_set_world(v, s->grab_world.x + g.x, s->grab_world.y + g.y);
            wlr_xdg_toplevel_set_size(v->xdg, g.width, g.height);
        }
        camera_refresh(s);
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
    if (s->overview && v) {
        wlr_seat_pointer_notify_clear_focus(s->seat);
        wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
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
    if (s->config.diagnostics)
        log_msg(LOG_INFO, "input button=%u state=%u modifiers=%u grab=%d client_buttons=%zu",
                e->button, e->state, modifiers(s), s->grab_mode,
                s->seat->pointer_state.button_count);
    bool consumed = e->button < KEY_CNT && s->pointer_consumed[e->button];
    if (e->state == WL_POINTER_BUTTON_STATE_RELEASED && consumed)
        s->pointer_consumed[e->button] = false;
    if (e->state == WL_POINTER_BUTTON_STATE_RELEASED && s->grab_mode == ACT_PAN &&
        e->button == s->grab_button) {
        s->grab_mode = ACT_NONE;
        camera_pan_end(s);
        if (s->config.diagnostics)
            log_msg(LOG_INFO, "camera pan end at=%.2f,%.2f zoom=%.4f", s->camera.x, s->camera.y,
                    s->camera.zoom);
        pointer_update(s, e->time_msec);
        return;
    }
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
    /* A camera grab owns every pointer button until its initiating release.
     * Remember extra presses so their later releases cannot reach a client. */
    if (s->grab_mode == ACT_PAN ||
        (s->grabbed && s->grab_button < KEY_CNT && s->pointer_consumed[s->grab_button])) {
        if (e->state == WL_POINTER_BUTTON_STATE_PRESSED && e->button < KEY_CNT)
            s->pointer_consumed[e->button] = true;
        return;
    }
    if (e->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        struct wlr_surface *surface;
        double sx, sy;
        struct view *v = view_at(s, s->cursor->x, s->cursor->y, &surface, &sx, &sy);
        if (s->overview && (v || !surface)) {
            if (e->button == BTN_LEFT && v)
                camera_select(s, v);
            if (e->button < KEY_CNT)
                s->pointer_consumed[e->button] = true;
            return;
        }
        for (size_t i = 0; i < s->config.binding_count; i++) {
            struct binding *b = &s->config.bindings[i];
            if (b->action == ACT_PAN && b->button == e->button && b->modifiers == modifiers(s) &&
                !s->grabbed && s->seat->pointer_state.button_count == 0 &&
                !wlr_seat_pointer_has_grab(s->seat)) {
                camera_set(s, s->camera, false);
                s->overview = false;
                s->grab_mode = ACT_PAN;
                if (s->config.diagnostics)
                    log_msg(LOG_INFO, "camera pan begin button=%u modifiers=%u at=%.2f,%.2f",
                            e->button, modifiers(s), s->cursor->x, s->cursor->y);
                s->camera_input_time = 0;
                s->grab_x = s->cursor->x;
                s->grab_y = s->cursor->y;
                s->grab_button = e->button;
                wlr_seat_pointer_notify_clear_focus(s->seat);
                if (e->button < KEY_CNT)
                    s->pointer_consumed[e->button] = true;
                return;
            }
        }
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
        for (size_t i = 0; v && i < s->config.binding_count; i++) {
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
    if (s->config.diagnostics)
        log_msg(LOG_INFO, "input axis orientation=%u delta=%.4f discrete=%d modifiers=%u grab=%d",
                e->orientation, e->delta, e->delta_discrete, modifiers(s), s->grab_mode);
    if (s->grab_mode == ACT_PAN || s->grabbed)
        return;
    if (e->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        double delta = e->delta_discrete ? e->delta_discrete : e->delta;
        for (size_t i = 0; i < s->config.binding_count; i++) {
            struct binding *b = &s->config.bindings[i];
            if (b->scroll && b->modifiers == modifiers(s) &&
                (delta == 0 || b->scroll == (delta < 0 ? -1 : 1))) {
                /* wlroots discrete values use v120 (120 per wheel detent).
                 * Continuous/finger sources use logical scroll distance. */
                double steps =
                    e->delta_discrete ? fabs(e->delta_discrete / 120.0) : fabs(e->delta / 15.0);
                if (steps > 0)
                    camera_zoom(s, steps * (b->action == ACT_ZOOM_IN ? 1 : -1));
                return;
            }
        }
    }
    if (s->overview || s->grab_mode == ACT_PAN)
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
    if (!s->grabbed && !s->overview && s->grab_mode != ACT_PAN &&
        s->seat->pointer_state.focused_client == e->seat_client)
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
