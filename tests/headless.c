#define _GNU_SOURCE
/* Exercises production compositor objects with a real client over preconnected
 * Unix socketpairs. No bind(), GUI backend or production test protocol. */
#include "log.h"
#include "server.h"
#include "xdg-shell-protocol.h"
#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/multi.h>
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/interfaces/wlr_pointer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_pointer.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "driver: %s:%d: %s\n", __FILE__, __LINE__, #x);                        \
            abort();                                                                               \
        }                                                                                          \
    } while (0)
/* Keep the real wlroots call and its assertions. The link wrapper additionally
 * rejects calling this API for an old bound resource, even if wlroots would
 * silently filter the event because the global advertises a newer version. */
uint32_t __real_wlr_xdg_toplevel_set_wm_capabilities(struct wlr_xdg_toplevel *, uint32_t);
uint32_t __wrap_wlr_xdg_toplevel_set_wm_capabilities(struct wlr_xdg_toplevel *toplevel,
                                                     uint32_t caps) {
    CHECK(wl_resource_get_version(toplevel->resource) >=
          XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION);
    return __real_wlr_xdg_toplevel_set_wm_capabilities(toplevel, caps);
}
struct driver {
    struct server server;
    struct wlr_keyboard keyboard;
    struct wlr_pointer pointer;
    pid_t child;
    int control, status;
    bool reaped, stopping, pointer_live, keyboard_live;
};
static const struct wlr_keyboard_impl keyboard_impl = {.name = "rustwood-test"};
static const struct wlr_pointer_impl pointer_impl = {.name = "rustwood-test"};
static void add_keyboard(struct driver *d) {
    CHECK(!d->keyboard_live);
    wlr_keyboard_init(&d->keyboard, &keyboard_impl, "test keyboard");
    wl_signal_emit_mutable(&d->server.backend->events.new_input, &d->keyboard.base);
    d->keyboard_live = true;
}
static void add_pointer(struct driver *d) {
    CHECK(!d->pointer_live);
    wlr_pointer_init(&d->pointer, &pointer_impl, "test pointer");
    wl_signal_emit_mutable(&d->server.backend->events.new_input, &d->pointer.base);
    d->pointer_live = true;
}
static void remove_keyboard(struct driver *d) {
    CHECK(d->keyboard_live);
    wlr_keyboard_finish(&d->keyboard);
    d->keyboard_live = false;
}
static void remove_pointer(struct driver *d) {
    CHECK(d->pointer_live);
    wlr_pointer_finish(&d->pointer);
    d->pointer_live = false;
}
static void key_event(struct driver *d, uint32_t key, bool down) {
    struct wlr_keyboard_key_event e = {.time_msec = 100,
                                       .keycode = key,
                                       .update_state = true,
                                       .state = down ? WL_KEYBOARD_KEY_STATE_PRESSED
                                                     : WL_KEYBOARD_KEY_STATE_RELEASED};
    wlr_keyboard_notify_key(&d->keyboard, &e);
}
static void pointer_motion(struct driver *d, double dx, double dy) {
    struct wlr_pointer_motion_event e = {.pointer = &d->pointer,
                                         .time_msec = 100,
                                         .delta_x = dx,
                                         .delta_y = dy,
                                         .unaccel_dx = dx,
                                         .unaccel_dy = dy};
    wl_signal_emit_mutable(&d->pointer.events.motion, &e);
}
static void pointer_button(struct driver *d, uint32_t button, bool down) {
    struct wlr_pointer_button_event e = {.pointer = &d->pointer,
                                         .time_msec = 100,
                                         .button = button,
                                         .state = down ? WL_POINTER_BUTTON_STATE_PRESSED
                                                       : WL_POINTER_BUTTON_STATE_RELEASED};
    wlr_pointer_notify_button(&d->pointer, &e);
}
static struct view *focused(struct driver *d) {
    struct view *v = d->server.focused;
    CHECK(v && v->focus.mapped);
    return v;
}
static void point_at_focus(struct driver *d) {
    struct view *v = focused(d);
    wlr_cursor_warp(d->server.cursor, &d->pointer.base, v->tree->node.x + 40, v->tree->node.y + 40);
    pointer_update(&d->server, 100);
}
static void check_top(struct driver *d) {
    struct view *v = focused(d);
    struct wlr_surface *surface;
    double sx, sy;
    CHECK(view_at(&d->server, v->tree->node.x + 20, v->tree->node.y + 20, &surface, &sx, &sy) == v);
    CHECK(surface == v->xdg->base->surface);
    CHECK(v->tree->node.link.next == &d->server.windows->children);
    CHECK(v->border[0]->width == v->xdg->base->geometry.width + 4);
    CHECK(v->border[0]->color[0] > 0.7f);
    struct view *other;
    wl_list_for_each(other, &d->server.views, focus.link) if (other != v && other->focus.mapped)
        CHECK(other->border[0]->color[0] < 0.3f);
    if (d->keyboard_live)
        CHECK(d->server.seat->keyboard_state.focused_surface == v->xdg->base->surface);
}
static void find_headless(struct wlr_backend *backend, void *data);
static uint32_t rendered_pixel(struct server *s, struct wlr_output *output, double x, double y) {
    struct wlr_scene_output *scene = wlr_scene_get_scene_output(s->scene, output);
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    camera_refresh(s);
    CHECK(wlr_scene_output_build_state(scene, &state, NULL));
    CHECK(state.buffer);
    void *pixels;
    uint32_t format;
    size_t stride;
    CHECK(wlr_buffer_begin_data_ptr_access(state.buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ, &pixels,
                                           &format, &stride));
    CHECK(format == DRM_FORMAT_XRGB8888 || format == DRM_FORMAT_ARGB8888);
    int px = (int)((x - scene->x) * output->scale);
    int py = (int)((y - scene->y) * output->scale);
    CHECK(px >= 0 && py >= 0 && px < state.buffer->width && py < state.buffer->height);
    uint32_t pixel;
    memcpy(&pixel, (char *)pixels + py * stride + px * 4, 4);
    wlr_buffer_end_data_ptr_access(state.buffer);
    wlr_output_state_finish(&state);
    return pixel & 0xffffff;
}
static void canvas_pixel(struct server *s, struct wlr_output *output, double x, double y) {
    CHECK(rendered_pixel(s, output, x, y) == 0x999999);
}
static void canvas_regression(struct driver *d) {
    struct server *s = &d->server;
    struct view *v = focused(d);
    struct point saved = v->world;
    struct wlr_box geometry = v->xdg->base->geometry;
    bool animations = s->config.animations;
    s->config.animations = false;
    struct wlr_backend *headless = NULL;
    wlr_multi_for_each_backend(s->backend, find_headless, &headless);
    CHECK(headless);
    struct output *first = wl_container_of(s->outputs.next, first, link);
    struct wlr_output *extra = wlr_headless_add_output(headless, 900, 600);
    CHECK(extra);
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_scale(&state, 1.5);
    CHECK(wlr_output_commit_state(extra, &state));
    wlr_output_state_finish(&state);
    wlr_output_layout_add(s->layout, extra, -600, 100);
    const double scales[] = {0.1, 0.5, 1, 2, 4};
    for (size_t i = 0; i < sizeof(scales) / sizeof(*scales); i++) {
        double z = scales[i];
        view_set_world(v, -1000000000.25, -2000000.5);
        struct camera camera = {v->world.x + 80 / z, v->world.y - 140 / z, z};
        camera_set(s, camera, false);
        CHECK(v->xdg->base->geometry.width == geometry.width &&
              v->xdg->base->geometry.height == geometry.height);
        struct wlr_surface *surface;
        double sx, sy;
        struct point p =
            canvas_to_screen(s->camera, (struct point){v->world.x + 20, v->world.y + 20});
        CHECK(view_at(s, p.x, p.y, &surface, &sx, &sy) == v);
        CHECK(surface == v->xdg->base->surface && fabs(sx - 20) < 1e-5 && fabs(sy - 20) < 1e-5);
        /* Both halves of a window crossing logical x=0 are actually rendered. */
        if (z >= 0.5) {
            canvas_pixel(s, extra, -40, 160);
            canvas_pixel(s, first->wlr, 40, 160);
        }
        if (d->pointer_live) {
            wlr_cursor_warp_closest(s->cursor, NULL, p.x, p.y);
            pointer_update(s, 100);
            CHECK(s->seat->pointer_state.focused_surface == surface);
            CHECK(fabs(s->seat->pointer_state.sx - 20) < 1e-5);
            pointer_button(d, BTN_LEFT, true);
            pointer_motion(d, 100, 0);
            CHECK(s->seat->pointer_state.focused_surface == surface);
            CHECK(fabs(s->seat->pointer_state.sx - (20 + 100 / z)) < 1e-5);
            pointer_button(d, BTN_LEFT, false);
            wlr_cursor_warp_closest(s->cursor, NULL, p.x, p.y);
            pointer_update(s, 100);
            view_begin_interactive(v, ACT_MOVE, 0, BTN_LEFT);
            struct point start = v->world;
            pointer_motion(d, 4, 3);
            CHECK(fabs(v->world.x - start.x - 4 / z) < 1e-5);
            CHECK(fabs(v->world.y - start.y - 3 / z) < 1e-5);
            pointer_button(d, BTN_LEFT, false);
            CHECK(!s->grabbed);
            view_begin_interactive(v, ACT_RESIZE, 10, BTN_RIGHT);
            pointer_motion(d, 10, 5);
            CHECK(v->xdg->scheduled.width == geometry.width + (int)(10 / z));
            pointer_button(d, BTN_RIGHT, false);
            /* Restore scheduled size before returning to the client. */
            wlr_xdg_toplevel_set_size(v->xdg, geometry.width, geometry.height);
        }
    }
    struct point fixed = v->world;
    wlr_output_destroy(extra);
    CHECK(v->world.x == fixed.x && v->world.y == fixed.y); /* hotplug never rescues windows */
    camera_set(s, (struct camera){0, 0, 1}, false);
    camera_action(s, ACT_OVERVIEW);
    CHECK(s->overview && s->camera.zoom < s->config.min_zoom);
    struct point center =
        canvas_to_screen(s->camera, (struct point){v->world.x + geometry.width / 2.0,
                                                   v->world.y + geometry.height / 2.0});
    struct wlr_surface *surface;
    double sx, sy;
    CHECK(view_at(s, center.x, center.y, &surface, &sx, &sy) == v);
    if (d->pointer_live) {
        wlr_cursor_warp_closest(s->cursor, NULL, center.x, center.y);
        pointer_update(s, 100);
        CHECK(!s->seat->pointer_state.focused_surface);
        pointer_button(d, BTN_LEFT, true);
        pointer_button(d, BTN_LEFT, false);
        CHECK(!s->overview && s->focused == v && s->seat->pointer_state.button_count == 0);
    } else
        camera_select(s, v);
    CHECK(s->camera.zoom == 1);
    CHECK(fabs(s->camera.x) > 1000000);
    view_set_world(v, saved.x, saved.y);
    camera_set(s, (struct camera){0, 0, 1}, false);
    if (d->keyboard_live && d->pointer_live) {
        point_at_focus(d);
        struct point before = v->world;
        key_event(d, KEY_LEFTALT, true);
        pointer_button(d, BTN_LEFT, true);
        CHECK(s->grab_mode == ACT_PAN);
        pointer_motion(d, 20, 15);
        CHECK(s->camera.x == -20 && s->camera.y == -15);
        CHECK(v->world.x == before.x && v->world.y == before.y);
        CHECK(!s->seat->pointer_state.focused_surface && s->seat->pointer_state.button_count == 0);
        /* Releasing Alt must not break capture, nor can another button steal it. */
        key_event(d, KEY_LEFTALT, false);
        key_event(d, KEY_LEFTMETA, true);
        pointer_button(d, BTN_RIGHT, true);
        CHECK(s->grab_mode == ACT_PAN && !s->grabbed);
        CHECK(s->seat->pointer_state.button_count == 0);
        pointer_button(d, BTN_LEFT, false);
        CHECK(s->grab_mode == ACT_NONE && !s->pointer_consumed[BTN_LEFT]);
        pointer_button(d, BTN_RIGHT, false);
        CHECK(s->seat->pointer_state.button_count == 0 && !s->pointer_consumed[BTN_RIGHT]);
        key_event(d, KEY_LEFTMETA, false);
        key_event(d, KEY_LEFTALT, true);
        struct point anchor = {s->cursor->x, s->cursor->y};
        struct point world = canvas_to_world(s->camera, anchor);
        struct wlr_pointer_axis_event axis = {.pointer = &d->pointer,
                                              .orientation = WL_POINTER_AXIS_VERTICAL_SCROLL,
                                              .delta = -15,
                                              .source = WL_POINTER_AXIS_SOURCE_WHEEL};
        wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
        CHECK(s->camera.zoom > 1);
        axis.delta = 15;
        wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
        CHECK(fabs(s->camera.zoom - 1) < 1e-6);
        struct point after = canvas_to_world(s->camera, anchor);
        CHECK(fabs(after.x - world.x) < 1e-6 && fabs(after.y - world.y) < 1e-6);
        key_event(d, KEY_LEFTALT, false);
        /* A client implicit drag cannot be hijacked by camera controls. */
        pointer_button(d, BTN_LEFT, true);
        key_event(d, KEY_LEFTALT, true);
        pointer_button(d, BTN_MIDDLE, true);
        CHECK(s->grab_mode == ACT_NONE);
        pointer_button(d, BTN_MIDDLE, false);
        pointer_button(d, BTN_LEFT, false);
        key_event(d, KEY_LEFTALT, false);
        key_event(d, KEY_LEFTMETA, true);
        key_event(d, KEY_F, true);
        key_event(d, KEY_F, false);
        CHECK(v->is_fullscreen && v->xdg->scheduled.fullscreen);
        camera_set(s, (struct camera){900, -700, 0.5}, false);
        CHECK(view_at(s, 50, 60, &surface, &sx, &sy) == v);
        CHECK(fabs(sx - 50) < 1e-6 && fabs(sy - 60) < 1e-6);
        canvas_pixel(s, first->wlr, 50, 60);
        key_event(d, KEY_F, true);
        key_event(d, KEY_F, false);
        key_event(d, KEY_LEFTMETA, false);
        CHECK(!v->is_fullscreen && !v->xdg->scheduled.fullscreen);
        CHECK(v->world.x == saved.x && v->world.y == saved.y);
    }
    camera_set(s, (struct camera){0, 0, 1}, false);
    /* Exercise output-paced completion as well as the pure motion tests. */
    s->config.animations = true;
    double duration = s->config.zoom_response_ms;
    s->config.zoom_response_ms = 24;
    struct point anchor = {300, 200};
    struct point anchored_world = canvas_to_world(s->camera, anchor);
    struct camera target = canvas_zoom_at(s->camera, anchor, 2);
    camera_set(s, target, true);
    CHECK(s->camera_animating && s->camera.zoom == 1);
    int ticks = 0;
    while (s->camera_animating && ticks++ < 100) {
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
        struct point screen = canvas_to_screen(s->camera, anchored_world);
        CHECK(fabs(screen.x - anchor.x) < 1e-5 && fabs(screen.y - anchor.y) < 1e-5);
        struct point p =
            canvas_to_screen(s->camera, (struct point){v->world.x + 20, v->world.y + 20});
        struct wlr_surface *surface;
        double sx, sy;
        CHECK(view_at(s, p.x, p.y, &surface, &sx, &sy) == v && surface);
        CHECK(fabs(sx - 20) < 1e-5 && fabs(sy - 20) < 1e-5);
    }
    CHECK(!s->camera_animating && s->camera.zoom == 2);
    camera_set(s, (struct camera){0, 0, 1}, false);
    s->config.zoom_response_ms = duration;
    s->config.animations = animations;
    fprintf(stderr, "canvas: world/input/resize/overview/pan/zoom and scaled output pixels OK\n");
}
static void camera_capture_regression(struct driver *d) {
    struct server *s = &d->server;
    struct view *v = focused(d);
    struct point world = v->world;
    bool animations = s->config.animations;
    s->config.animations = false;
    point_at_focus(d);
    key_event(d, KEY_LEFTALT, true);
    pointer_button(d, BTN_LEFT, true);
    CHECK(s->grab_mode == ACT_PAN && !s->seat->pointer_state.focused_surface);
    key_event(d, KEY_LEFTALT, false);
    pointer_motion(d, 20, 15);
    pointer_button(d, BTN_RIGHT, true);
    struct wlr_pointer_axis_event axis = {.pointer = &d->pointer,
                                          .orientation = WL_POINTER_AXIS_VERTICAL_SCROLL,
                                          .delta = -15,
                                          .source = WL_POINTER_AXIS_SOURCE_WHEEL};
    wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
    CHECK(s->camera.zoom == 1 && s->camera.x == -20 && s->camera.y == -15);
    CHECK(s->seat->pointer_state.button_count == 0);
    CHECK(v->world.x == world.x && v->world.y == world.y);
    pointer_button(d, BTN_LEFT, false);
    pointer_button(d, BTN_RIGHT, false);
    camera_set(s, (struct camera){0, 0, 1}, false);
    point_at_focus(d);
    key_event(d, KEY_LEFTMETA, true);
    pointer_button(d, BTN_LEFT, true);
    CHECK(s->grabbed == v && s->grab_mode == ACT_MOVE);
    key_event(d, KEY_LEFTMETA, false);
    key_event(d, KEY_LEFTALT, true);
    wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
    pointer_button(d, BTN_RIGHT, true);
    CHECK(s->grabbed == v && s->grab_mode == ACT_MOVE && s->camera.zoom == 1);
    CHECK(s->seat->pointer_state.button_count == 0);
    pointer_button(d, BTN_LEFT, false);
    pointer_button(d, BTN_RIGHT, false);
    key_event(d, KEY_LEFTALT, false);
    CHECK(!s->grabbed && s->grab_mode == ACT_NONE);
    s->config.animations = animations;
}
static int command(int fd, uint32_t mask, void *data) {
    (void)mask;
    struct driver *d = data;
    struct server *s = &d->server;
    char op;
    if (read(fd, &op, 1) != 1)
        return 0;
    struct view *v = s->focused;
    switch (op) {
    case 'L': {
        CHECK(wl_list_length(&s->layer_views) == 1);
        CHECK(s->layer_focus && s->layer_focus->mapped);
        CHECK(s->seat->keyboard_state.focused_surface == s->layer_focus);
        struct wlr_surface *surface;
        double sx, sy;
        CHECK(!view_at(s, 640, 360, &surface, &sx, &sy));
        CHECK(surface == s->layer_focus);
        camera_set(s, (struct camera){-4000, 2000, 0.5}, false);
        CHECK(!view_at(s, 640, 360, &surface, &sx, &sy));
        CHECK(surface == s->layer_focus);
        camera_set(s, (struct camera){0, 0, 1}, false);
        break;
    }
    case 'J':
        CHECK(wl_list_empty(&s->layer_views) && !s->layer_focus);
        if (d->keyboard_live)
            CHECK(s->seat->keyboard_state.focused_surface == focused(d)->xdg->base->surface);
        break;
    case '-':
        remove_pointer(d);
        CHECK(s->seat->capabilities == WL_SEAT_CAPABILITY_KEYBOARD);
        break;
    case 'k':
        remove_keyboard(d);
        CHECK(s->seat->capabilities == 0);
        break;
    case '+':
        add_pointer(d);
        CHECK(s->seat->capabilities == WL_SEAT_CAPABILITY_POINTER);
        break;
    case 'K':
        add_keyboard(d);
        CHECK(s->seat->capabilities == (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD));
        break;
    case 'T': {
        key_event(d, KEY_A, true);
        key_event(d, KEY_A, false);
        point_at_focus(d);
        CHECK(!s->grabbed && !wlr_seat_pointer_has_grab(s->seat));
        CHECK(s->seat->pointer_state.focused_surface == focused(d)->xdg->base->surface);
        CHECK(wlr_keyboard_get_modifiers(&d->keyboard) == 0);
        CHECK(s->seat->pointer_state.button_count == 0 && d->pointer.button_count == 0);
        double x = s->cursor->x, y = s->cursor->y;
        /* Enter uses the current coordinates, so an identical motion can be
         * suppressed by wlroots. Generate actual motion outside any WM grab. */
        pointer_motion(d, 5, 6);
        CHECK(s->cursor->x == x + 5 && s->cursor->y == y + 6);
        CHECK(s->seat->pointer_state.focused_surface == focused(d)->xdg->base->surface);
        pointer_button(d, BTN_LEFT, true);
        CHECK(!s->grabbed && s->seat->pointer_state.button_count == 1);
        pointer_button(d, BTN_LEFT, false);
        CHECK(!s->grabbed && s->seat->pointer_state.button_count == 0 &&
              d->pointer.button_count == 0);
        fprintf(stderr,
                "driver client input: modifiers=0 grab=none focus=confirmed "
                "motion=(%.1f,%.1f)->(%.1f,%.1f) local=(%.1f,%.1f); Button1 press/release then "
                "axis/frame\n",
                x, y, s->cursor->x, s->cursor->y, s->seat->pointer_state.sx,
                s->seat->pointer_state.sy);
        struct wlr_pointer_axis_event axis = {.pointer = &d->pointer,
                                              .time_msec = 100,
                                              .orientation = WL_POINTER_AXIS_VERTICAL_SCROLL,
                                              .delta = 15,
                                              /* wlroots uses value120 units, not wheel detents. */
                                              .delta_discrete = WLR_POINTER_AXIS_DISCRETE_STEP,
                                              .source = WL_POINTER_AXIS_SOURCE_WHEEL,
                                              .relative_direction =
                                                  WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL};
        fprintf(stderr,
                "driver axis: focus=confirmed delta=%.1f discrete=%d orientation=%u source=%u "
                "relative_direction=%u time=%u; axis then frame\n",
                axis.delta, axis.delta_discrete, (unsigned)axis.orientation, (unsigned)axis.source,
                (unsigned)axis.relative_direction, axis.time_msec);
        wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
        wl_signal_emit_mutable(&d->pointer.events.frame, NULL);
        break;
    }
    case 'g':
        camera_capture_regression(d);
        break;
    case 'B':
        canvas_regression(d);
        break;
    case 'S':
        CHECK(wl_list_length(&s->views) == 2);
        check_top(d);
        break;
    case 'C':
        action_run(s, ACT_CYCLE);
        camera_set(s, (struct camera){0, 0, 1}, false);
        check_top(d);
        break;
    case 'M': {
        v = focused(d);
        point_at_focus(d);
        int x = v->tree->node.x, y = v->tree->node.y;
        key_event(d, KEY_LEFTMETA, true);
        pointer_button(d, BTN_LEFT, true);
        CHECK(s->grabbed == v && s->grab_mode == ACT_MOVE);
        pointer_motion(d, 40, 30);
        CHECK(v->tree->node.x == x + 40 && v->tree->node.y == y + 30);
        pointer_button(d, BTN_LEFT, false);
        key_event(d, KEY_LEFTMETA, false);
        CHECK(!s->grabbed && s->seat->pointer_state.button_count == 0);
        check_top(d);
        break;
    }
    case 'R':
        point_at_focus(d);
        key_event(d, KEY_LEFTMETA, true);
        pointer_button(d, BTN_RIGHT, true);
        CHECK(s->grabbed == v && s->grab_mode == ACT_RESIZE);
        pointer_motion(d, 2000, 2000);
        CHECK(v->xdg->scheduled.width == 800 && v->xdg->scheduled.height == 600);
        pointer_button(d, BTN_RIGHT, false);
        key_event(d, KEY_LEFTMETA, false);
        CHECK(!s->grabbed);
        break;
    case 'N':
        point_at_focus(d);
        key_event(d, KEY_LEFTMETA, true);
        pointer_button(d, BTN_RIGHT, true);
        pointer_motion(d, -2000, -2000);
        CHECK(v->xdg->scheduled.width == 100 && v->xdg->scheduled.height == 80);
        pointer_button(d, BTN_RIGHT, false);
        key_event(d, KEY_LEFTMETA, false);
        CHECK(!s->grabbed);
        break;
    case 'P':
        point_at_focus(d);
        pointer_button(d, BTN_LEFT, true);
        CHECK(s->seat->pointer_state.grab_serial);
        break;
    case 'V':
        CHECK(s->grabbed == v && s->grab_mode == ACT_MOVE);
        pointer_motion(d, 10, 10);
        pointer_button(d, BTN_LEFT, false);
        CHECK(!s->grabbed);
        break;
    case 'W':
        CHECK(s->grabbed == v && s->grab_mode == ACT_RESIZE);
        pointer_motion(d, 10, 10);
        pointer_button(d, BTN_LEFT, false);
        CHECK(!s->grabbed);
        break;
    case 'I':
        CHECK(!s->grabbed);
        pointer_button(d, BTN_LEFT, false);
        break;
    case 'U': {
        CHECK(!wl_list_empty(&v->xdg->base->popups));
        struct wlr_xdg_popup *popup = wl_container_of(v->xdg->base->popups.next, popup, link);
        CHECK(popup->base->surface->mapped);
        struct wlr_scene_tree *tree = popup->base->data;
        int x, y;
        CHECK(wlr_scene_node_coords(&tree->node, &x, &y));
        struct wlr_surface *surface;
        double sx, sy;
        CHECK(view_at(s, x + 5, y + 5, &surface, &sx, &sy) == v);
        CHECK(surface == popup->base->surface);
        struct point anchor = {x + 5, y + 5};
        camera_set(s, canvas_zoom_at(s->camera, anchor, 0.5), false);
        CHECK(view_at(s, anchor.x, anchor.y, &surface, &sx, &sy) == v);
        CHECK(surface == popup->base->surface);
        camera_set(s, (struct camera){0, 0, 1}, false);
        break;
    }
    case 'D':
        point_at_focus(d);
        key_event(d, KEY_LEFTMETA, true);
        pointer_button(d, BTN_LEFT, true);
        CHECK(s->grabbed == v);
        break;
    case 'E':
        CHECK(!s->grabbed);
        pointer_button(d, BTN_LEFT, false);
        key_event(d, KEY_LEFTMETA, false);
        CHECK(!s->pointer_consumed[BTN_LEFT]);
        check_top(d);
        break;
    case 'Q':
        action_run(s, ACT_CLOSE);
        break;
    case 'H':
        CHECK(wl_list_length(&s->views) == 2);
        d->stopping = true;
        wl_display_terminate(s->display);
        break;
    default:
        CHECK(false);
    }
    CHECK(write(fd, "K", 1) == 1);
    return 0;
}
static int child_exit(int sig, void *data) {
    (void)sig;
    struct driver *d = data;
    int result = waitpid(d->child, &d->status, WNOHANG);
    if (result == d->child) {
        d->reaped = true;
        wl_display_terminate(d->server.display);
    }
    return 0;
}
static int timeout(void *data) {
    struct driver *d = data;
    fprintf(stderr, "driver: timeout\n");
    kill(d->child, SIGKILL);
    wl_display_terminate(d->server.display);
    return 0;
}
static void reap_client(struct driver *d) {
    if (d->reaped)
        return;
    const struct timespec delay = {.tv_nsec = 20000000};
    for (unsigned i = 0; i < 100; i++) {
        pid_t result = waitpid(d->child, &d->status, WNOHANG);
        CHECK(result >= 0 || errno == EINTR);
        if (result == d->child) {
            d->reaped = true;
            return;
        }
        nanosleep(&delay, NULL);
    }
    fprintf(stderr, "driver: client did not exit after display teardown; killing PID %ld\n",
            (long)d->child);
    kill(d->child, SIGKILL);
    for (unsigned i = 0; i < 100; i++) {
        pid_t result = waitpid(d->child, &d->status, WNOHANG);
        if (result == d->child) {
            d->reaped = true;
            break;
        }
        nanosleep(&delay, NULL);
    }
    CHECK(false); /* A hung client is a test failure, even when forcibly reaped. */
}
static void run_client(const char *path, bool hold, const char *version, bool devices,
                       const char *seat_version) {
    struct driver d = {0};
    config_defaults(&d.server.config);
    d.server.config.pan_sensitivity = 1; /* Legacy capture fixtures use 1:1 pan. */
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_HEADLESS_OUTPUTS", "1", 1);
    setenv("WLR_RENDERER", "pixman", 1);
    CHECK(server_init(&d.server, false));
    struct wl_event_loop *loop = wl_display_get_event_loop(d.server.display);
    wl_event_source_remove(d.server.sigchld);
    d.server.sigchld = NULL;
    CHECK(d.server.seat->capabilities == 0);
    if (devices) {
        add_keyboard(&d);
        add_pointer(&d);
    }
    int pair[2], control[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, control) == 0);
    d.child = fork();
    CHECK(d.child >= 0);
    if (!d.child) {
        close(pair[0]);
        close(control[0]);
        CHECK(fcntl(pair[1], F_SETFD, 0) == 0);
        CHECK(fcntl(control[1], F_SETFD, 0) == 0);
        char fd[32];
        snprintf(fd, sizeof(fd), "%d", pair[1]);
        setenv("WAYLAND_SOCKET", fd, 1);
        snprintf(fd, sizeof(fd), "%d", control[1]);
        setenv("RUSTWOOD_TEST_CONTROL", fd, 1);
        execl(path, path, "--xdg-version", version, "--seat-version", seat_version,
              hold ? "--hold" : "--driver", devices ? "--driver" : "--no-input", (char *)NULL);
        perror("exec smoke client");
        _exit(127);
    }
    close(pair[1]);
    close(control[1]);
    d.control = control[0];
    CHECK(wl_client_create(d.server.display, pair[0]));
    struct wl_event_source *io =
        wl_event_loop_add_fd(loop, d.control, WL_EVENT_READABLE, command, &d);
    struct wl_event_source *child = wl_event_loop_add_signal(loop, SIGCHLD, child_exit, &d);
    struct wl_event_source *timer = wl_event_loop_add_timer(loop, timeout, &d);
    CHECK(io && child && timer);
    wl_event_source_timer_update(timer, 15000);
    wl_display_run(d.server.display);
    wl_event_source_remove(io);
    wl_event_source_remove(child);
    wl_event_source_remove(timer);
    close(d.control);
    if (d.pointer_live)
        remove_pointer(&d);
    if (d.keyboard_live)
        remove_keyboard(&d);
    CHECK(d.server.seat->capabilities == 0);
    server_finish(&d.server);
    CHECK(wl_list_empty(&d.server.views) && wl_list_empty(&d.server.pointers) &&
          wl_list_empty(&d.server.keyboards));
    reap_client(&d);
    CHECK(WIFEXITED(d.status) && WEXITSTATUS(d.status) == 0);
    CHECK(!hold || d.stopping);
}
static int spawned_exit(int sig, void *data) {
    (void)sig;
    struct driver *d = data;
    int status;
    pid_t child = waitpid(-1, &status, WNOHANG);
    if (child <= 0)
        return 0;
    char reply;
    CHECK(read(d->control, &reply, 1) == 1 && reply == 'K');
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    d->reaped = true;
    wl_display_terminate(d->server.display);
    return 0;
}
static int spawn_timeout(void *data) {
    struct server *s = data;
    server_fail(s, "spawn test timeout");
    return 0;
}
static void spawn_test(struct driver *d, const char *self) {
    struct server *s = &d->server;
    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    d->control = pair[0];
    char fd[32];
    snprintf(fd, sizeof(fd), "%d", pair[1]);
    setenv("RUSTWOOD_TEST_SPAWN_FD", fd, 1);
    setenv("WAYLAND_DISPLAY", "parent-mock", 1);
    setenv("WAYLAND_SOCKET", "42", 1);
    setenv("DISPLAY", ":mock", 1);
    setenv("NIRI_SOCKET", "parent-ipc", 1);
    setenv("SWAYSOCK", "parent-ipc", 1);
    setenv("HYPRLAND_INSTANCE_SIGNATURE", "parent-ipc", 1);
    snprintf(s->socket, sizeof(s->socket), "rustwood-spawn-probe");
    CHECK(strlen(self) < sizeof(s->config.terminal));
    strcpy(s->config.terminal, self);
    wl_event_source_remove(s->sigchld);
    s->sigchld = NULL;
    struct wl_event_loop *loop = wl_display_get_event_loop(s->display);
    struct wl_event_source *child = wl_event_loop_add_signal(loop, SIGCHLD, spawned_exit, d);
    struct wl_event_source *timer = wl_event_loop_add_timer(loop, spawn_timeout, s);
    CHECK(child && timer);
    CHECK(wl_event_source_timer_update(timer, 5000) == 0);
    action_run(s, ACT_TERMINAL);
    close(pair[1]);
    wl_display_run(s->display);
    CHECK(d->reaped && !s->failed);
    CHECK(!strcmp(getenv("WAYLAND_DISPLAY"), "parent-mock"));
    close(pair[0]);
    wl_event_source_remove(child);
    wl_event_source_remove(timer);
    unsetenv("RUSTWOOD_TEST_SPAWN_FD");
    unsetenv("WAYLAND_SOCKET");
}
static int spawned_child(void) {
    CHECK(!strcmp(getenv("WAYLAND_DISPLAY"), "rustwood-spawn-probe"));
    CHECK(!getenv("WAYLAND_SOCKET") && !getenv("DISPLAY") && !getenv("NIRI_SOCKET") &&
          !getenv("SWAYSOCK") && !getenv("HYPRLAND_INSTANCE_SIGNATURE"));
    CHECK(!strcmp(getenv("XDG_CURRENT_DESKTOP"), "Rustwood"));
    CHECK(!strcmp(getenv("XDG_SESSION_TYPE"), "wayland"));
    CHECK(getsid(0) == getpid());
    int fd = atoi(getenv("RUSTWOOD_TEST_SPAWN_FD"));
    CHECK(write(fd, "K", 1) == 1);
    close(fd);
    return 0;
}
struct frame_counter {
    struct wl_listener frame, commit;
    unsigned count, buffers;
};
static void count_frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct frame_counter *counter = wl_container_of(listener, counter, frame);
    counter->count++;
}
static void count_commit(struct wl_listener *listener, void *data) {
    struct frame_counter *counter = wl_container_of(listener, counter, commit);
    struct wlr_output_event_commit *event = data;
    if (!(event->state->committed & WLR_OUTPUT_STATE_BUFFER))
        return;
    counter->buffers++;
    void *pixels;
    uint32_t format;
    size_t stride;
    CHECK(wlr_buffer_begin_data_ptr_access(event->state->buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ,
                                           &pixels, &format, &stride));
    CHECK(format == DRM_FORMAT_XRGB8888 || format == DRM_FORMAT_ARGB8888);
    uint32_t pixel;
    memcpy(&pixel,
           (char *)pixels + stride * (event->state->buffer->height / 2) +
               (event->state->buffer->width / 2) * 4,
           4);
    CHECK((pixel & 0xffffff) == 0x181614);
    wlr_buffer_end_data_ptr_access(event->state->buffer);
}
static int stop_lifecycle(void *data) {
    int *sig = data;
    CHECK(kill(getpid(), *sig) == 0);
    return 0;
}
static void find_headless(struct wlr_backend *backend, void *data) {
    if (wlr_backend_is_headless(backend))
        *(struct wlr_backend **)data = backend;
}
static void output_hotplug(struct server *s) {
    struct wlr_backend *headless = NULL;
    wlr_multi_for_each_backend(s->backend, find_headless, &headless);
    CHECK(headless);
    struct wlr_output *extra = wlr_headless_add_output(headless, 800, 600);
    CHECK(extra);
    CHECK(wl_list_length(&s->outputs) == 2);
    struct output *o;
    bool found = false;
    wl_list_for_each(o, &s->outputs, link) if (o->wlr == extra) {
        CHECK(o->background->width == 800 && o->background->height == 600);
        found = true;
    }
    CHECK(found);
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_custom_mode(&state, 640, 480, 60000);
    struct wlr_output_event_request_state request = {.output = extra, .state = &state};
    wl_signal_emit_mutable(&extra->events.request_state, &request);
    wlr_output_state_finish(&state);
    CHECK(extra->width == 640 && extra->height == 480);
    wlr_output_destroy(extra);
    CHECK(wl_list_length(&s->outputs) == 1);
}
static void renderer_fallback(void) {
    /* Unknown WLR_RENDERER is nonfatal in wlroots: test fallback separately
     * from pixman's CPU-readable pixel checks (fallback may select a GPU). */
    struct server fallback = {0};
    config_defaults(&fallback.config);
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_HEADLESS_OUTPUTS", "1", 1);
    setenv("WLR_RENDERER", "rustwood-invalid", 1);
    CHECK(server_init(&fallback, false));
    CHECK(fallback.renderer);
    server_finish(&fallback);
}
static void motion_regression(struct driver *d) {
    struct server *s = &d->server;
    config_defaults(&s->config);
    add_keyboard(d);
    add_pointer(d);
    camera_set(s, (struct camera){0, 0, 1}, false);
    struct output *motion_output = wl_container_of(s->outputs.next, motion_output, link);
    struct frame_counter moving = {0};
    rw_listen(&motion_output->wlr->events.frame, &moving.frame, count_frame);
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    camera_pan(s, 100, 0, 100);
    CHECK(s->camera.x == 0 && s->camera_target.x == -65 && s->camera_animating);
    int ticks = 0;
    while (s->camera_animating && ticks++ < 300)
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
    CHECK(!s->camera_animating && s->camera.x == -65);
    clock_gettime(CLOCK_MONOTONIC, &end);
    double elapsed = end.tv_sec - start.tv_sec + (end.tv_nsec - start.tv_nsec) / 1e9;
    CHECK(moving.count > 0 && moving.count < elapsed * 120 + 5);
    rw_unlisten(&moving.frame);
    fprintf(stderr, "motion: static-scene pan %u frame callbacks in %.2f ms (no busy loop)\n",
            moving.count, elapsed * 1000);
    /* Actual v120-only input, fractional detents, and finger scroll. */
    key_event(d, KEY_LEFTALT, true);
    struct point anchor = {s->cursor->x, s->cursor->y};
    struct point world = canvas_to_world(s->camera, anchor);
    struct wlr_pointer_axis_event axis = {.pointer = &d->pointer,
                                          .orientation = WL_POINTER_AXIS_VERTICAL_SCROLL,
                                          .source = WL_POINTER_AXIS_SOURCE_WHEEL,
                                          .delta_discrete = -30};
    for (int i = 0; i < 4; i++)
        wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
    CHECK(fabs(s->camera_target.zoom - exp(s->config.zoom_sensitivity)) < 1e-12);
    double target = s->camera_target.zoom;
    axis.delta_discrete = 0;
    axis.delta = -1.5;
    axis.source = WL_POINTER_AXIS_SOURCE_FINGER;
    wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
    CHECK(fabs(s->camera_target.zoom - target * exp(0.1 * s->config.zoom_sensitivity)) < 1e-12);
    ticks = 0;
    while (s->camera.zoom == 1 && ticks++ < 100)
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
    CHECK(s->camera.zoom > 1 && s->camera_animating);
    double shown = s->camera.zoom;
    axis.delta = 1.5;
    wl_signal_emit_mutable(&d->pointer.events.axis, &axis);
    CHECK(s->camera_target.zoom < shown); /* reversal drops pending zoom distance */
    ticks = 0;
    while (s->camera_animating && ticks++ < 300) {
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
        struct point p = canvas_to_screen(s->camera, world);
        CHECK(fabs(p.x - anchor.x) < 1e-7 && fabs(p.y - anchor.y) < 1e-7);
    }
    CHECK(!s->camera_animating);
    key_event(d, KEY_LEFTALT, false);
    camera_action(s, ACT_ZOOM_RESET);
    ticks = 0;
    while (s->camera_animating && ticks++ < 300)
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
    CHECK(s->camera.zoom == 1 && !s->camera_animating);
    /* No timer or camera work remains after convergence. Headless can still
     * deliver backend frames; these must not submit fresh scene buffers. */
    for (int i = 0; i < 10; i++)
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
    struct output *o = wl_container_of(s->outputs.next, o, link);
    struct frame_counter counter = {0};
    rw_listen(&o->wlr->events.commit, &counter.commit, count_commit);
    double updated = s->camera_updated;
    for (int i = 0; i < 20; i++)
        CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(s->display), 10) >= 0);
    CHECK(counter.buffers == 0 && s->camera_updated == updated);
    rw_unlisten(&counter.commit);
    /* A new gesture cancels pending distance, and responds to reversal. */
    camera_set(s, (struct camera){0, 0, 1}, false);
    camera_pan(s, 10, 0, 1000);
    camera_pan(s, 10, 0, 1004);
    CHECK(fabs(s->camera_motion.velocity.x + 1625) < 1e-9);
    camera_pan(s, -1, 0, 1004); /* same timestamp still reverses promptly */
    CHECK(s->camera_target.x > s->camera.x);
    s->config.animations = false;
    camera_pan(s, 10, 0, 1008);
    CHECK(!s->camera_animating && s->camera.x == s->camera_target.x);
    CHECK(s->camera_velocity.x == s->camera_motion.velocity.x && s->camera_velocity.x < 0);
    camera_pan_end(s);
    CHECK(s->camera_velocity.x == 0);
    camera_set(s, (struct camera){0, 0, 1}, false);
    remove_pointer(d);
    remove_keyboard(d);
    fprintf(stderr, "motion: output-paced completion, v120/finger bursts, reversal, anchor, reset "
                    "and idle buffer commits OK\n");
}
static void lifecycle(const char *self) {
    for (int i = 0; i < 5; i++) {
        struct driver d = {0};
        config_defaults(&d.server.config);
        d.server.config.pan_sensitivity = 1; /* Legacy capture fixtures use 1:1 pan. */
        setenv("WLR_BACKENDS", "headless", 1);
        setenv("WLR_HEADLESS_OUTPUTS", "1", 1);
        setenv("WLR_RENDERER", "pixman", 1);
        CHECK(server_init(&d.server, false));
        CHECK(wl_list_length(&d.server.outputs) == 1);
        CHECK(d.server.seat->capabilities == 0);
        if (i == 1)
            motion_regression(&d);
        if (i == 0) {
            struct server *s = &d.server;
            struct output *o = wl_container_of(s->outputs.next, o, link);
            s->config.diagnostics = true;
            CHECK(rendered_pixel(s, o->wlr, 100, 100) == 0x756957);
            unsigned generation = o->grid_generation;
            camera_set(s, (struct camera){25, 10, 1}, false);
            CHECK(rendered_pixel(s, o->wlr, 75, 90) == 0x756957);
            CHECK(o->grid_generation == generation); /* pan reuses raster */
            CHECK(rendered_pixel(s, o->wlr, 100, 100) != 0x756957);
            camera_set(s, (struct camera){25, 10, 2}, false);
            CHECK(rendered_pixel(s, o->wlr, 150, 180) == 0x756957);
            CHECK(o->grid_generation == generation + 1);
            CHECK(o->grid && o->hud);
            s->config.diagnostics = false;
            camera_set(s, (struct camera){0, 0, 1}, false);
            CHECK(!o->grid && !o->hud);
        }
        if (i == 0) {
            add_keyboard(&d);
            add_pointer(&d);
            struct server *s = &d.server;
            s->config.animations = false;
            key_event(&d, KEY_LEFTALT, true);
            pointer_button(&d, BTN_LEFT, true);
            CHECK(s->grab_mode == ACT_PAN);
            key_event(&d, KEY_LEFTALT, false);
            pointer_motion(&d, 20, 15);
            CHECK(s->camera.x == -20 && s->camera.y == -15);
            pointer_button(&d, BTN_RIGHT, true);
            CHECK(s->seat->pointer_state.button_count == 0);
            pointer_button(&d, BTN_LEFT, false);
            pointer_button(&d, BTN_RIGHT, false);
            CHECK(s->grab_mode == ACT_NONE && s->seat->pointer_state.button_count == 0);
            key_event(&d, KEY_LEFTMETA, true);
            key_event(&d, KEY_RIGHT, true);
            key_event(&d, KEY_RIGHT, false);
            CHECK(s->camera.x == 180);
            key_event(&d, KEY_HOME, true);
            key_event(&d, KEY_HOME, false);
            CHECK(s->camera.x == 0 && s->camera.y == 0);
            key_event(&d, KEY_LEFTMETA, false);
            remove_pointer(&d);
            remove_keyboard(&d);
        }
        for (int n = 0; n < 3; n++) {
            add_keyboard(&d);
            CHECK(d.server.seat->capabilities == WL_SEAT_CAPABILITY_KEYBOARD);
            add_pointer(&d);
            CHECK(d.server.seat->capabilities ==
                  (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD));
            struct wlr_pointer extra_pointer;
            wlr_pointer_init(&extra_pointer, &pointer_impl, "second pointer");
            wl_signal_emit_mutable(&d.server.backend->events.new_input, &extra_pointer.base);
            CHECK(wl_list_length(&d.server.pointers) == 2);
            wlr_pointer_finish(&extra_pointer);
            CHECK(wl_list_length(&d.server.pointers) == 1 &&
                  (d.server.seat->capabilities & WL_SEAT_CAPABILITY_POINTER));
            struct wlr_keyboard extra_keyboard;
            wlr_keyboard_init(&extra_keyboard, &keyboard_impl, "second keyboard");
            wl_signal_emit_mutable(&d.server.backend->events.new_input, &extra_keyboard.base);
            CHECK(wl_list_length(&d.server.keyboards) == 2);
            wlr_keyboard_finish(&extra_keyboard);
            CHECK(wl_list_length(&d.server.keyboards) == 1 &&
                  wlr_seat_get_keyboard(d.server.seat) == &d.keyboard);
            CHECK(wlr_seat_get_keyboard(d.server.seat) == &d.keyboard);
            key_event(&d, KEY_A, true);
            key_event(&d, KEY_A, false);
            pointer_motion(&d, 10, 10);
            pointer_button(&d, BTN_LEFT, true);
            pointer_button(&d, BTN_LEFT, false);
            remove_pointer(&d);
            CHECK(d.server.seat->capabilities == WL_SEAT_CAPABILITY_KEYBOARD);
            remove_keyboard(&d);
            CHECK(d.server.seat->capabilities == 0);
            CHECK(wl_list_empty(&d.server.keyboards) && wl_list_empty(&d.server.pointers));
        }
        struct output *out = wl_container_of(d.server.outputs.next, out, link);
        output_hotplug(&d.server);
        struct frame_counter counter = {0};
        rw_listen(&out->wlr->events.frame, &counter.frame, count_frame);
        rw_listen(&out->wlr->events.commit, &counter.commit, count_commit);
        int stop_signal = i % 2 ? SIGINT : SIGTERM;
        struct wl_event_source *timer = wl_event_loop_add_timer(
            wl_display_get_event_loop(d.server.display), stop_lifecycle, &stop_signal);
        CHECK(timer);
        CHECK(wl_event_source_timer_update(timer, 80) == 0);
        wl_display_run(d.server.display);
        CHECK(counter.count > 0 && counter.buffers > 0);
        rw_unlisten(&counter.commit);
        rw_unlisten(&counter.frame);
        wl_event_source_remove(timer);
        if (i == 0)
            spawn_test(&d, self);
        server_finish(&d.server);
        CHECK(wl_list_empty(&d.server.outputs));
    }
    puts("headless lifecycle: 5 init/render/stop cycles and 15 keyboard/pointer create/destroy "
         "cycles: OK");
}
int main(int argc, char **argv) {
    if (argc == 1 && getenv("RUSTWOOD_TEST_SPAWN_FD"))
        return spawned_child();
    CHECK(argc >= 2);
    log_init(false);
    if (!strcmp(argv[1], "--renderer-fallback")) {
        renderer_fallback();
        return 0;
    }
    if (!strcmp(argv[1], "--lifecycle")) {
        lifecycle(argv[0]);
        return 0;
    }
    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    struct {
        pid_t pid;
        uid_t uid;
        gid_t gid;
    } credentials;
    socklen_t size = sizeof(credentials);
    int status = getsockopt(pair[0], SOL_SOCKET, SO_PEERCRED, &credentials, &size);
    int error = errno;
    close(pair[0]);
    close(pair[1]);
    if (status < 0 && (error == EPERM || error == EACCES)) {
        fprintf(stderr,
                "SKIP: sandbox denies SO_PEERCRED; libwayland cannot create a real wl_client\n");
        return 77;
    }
    CHECK(status == 0);
    const char *version = "3", *seat_version = "7";
    bool devices = true;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--no-input"))
            devices = false;
        else if (!strcmp(argv[i], "--seat-version") && i + 1 < argc)
            seat_version = argv[++i];
        else {
            CHECK(i == 2);
            version = argv[i];
        }
    }
    run_client(argv[1], false, version, devices, seat_version);
    run_client(argv[1], true, version, devices, seat_version);
    puts("paired headless lifecycle/input/scene/shutdown: OK");
    return 0;
}
