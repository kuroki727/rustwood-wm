#include "log.h"
#include "server.h"
#include <math.h>
#include <stdlib.h>
#include <time.h>
#include <wlr/backend/session.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_output.h>
static int motion_frame(void *data) {
    struct output *o = data;
    if (o->server->camera_animating && o->wlr->enabled &&
        (!o->server->session || o->server->session->active))
        wlr_output_schedule_frame(o->wlr);
    return 0;
}
static void continue_motion(struct output *o) {
    if (!o->server->camera_animating)
        return;
    if (o->wlr->frame_pending) {
        /* A submitted buffer provides the next backend/presentation clock. */
        wlr_output_schedule_frame(o->wlr);
    } else {
        /* Empty damage can skip submission entirely. Queue at the output's
         * period rather than repeatedly scheduling immediate idle frames.
         * No pixels need redrawing just to advance an invisible transform. */
        double period_ms = o->wlr->refresh > 0 ? 1000000.0 / o->wlr->refresh : 1000.0 / 60;
        wl_event_source_timer_update(o->motion_frame_timer, (int)ceil(period_ms));
    }
}
static void frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *o = wl_container_of(listener, o, frame);
    wl_event_source_timer_update(o->motion_frame_timer, 0);
    struct wlr_scene_output *scene = wlr_scene_get_scene_output(o->server->scene, o->wlr);
    if (!scene || (o->server->session && !o->server->session->active))
        return;
    struct timespec frame_time;
    clock_gettime(CLOCK_MONOTONIC, &frame_time);
    double frame_ms = frame_time.tv_sec * 1000.0 + frame_time.tv_nsec / 1000000.0;
    if (o->frame_updated > 0)
        o->frame_ms = frame_ms - o->frame_updated;
    o->frame_updated = frame_ms;
    /* A shared monotonic clock counts elapsed time once even when outputs have
     * different rates. No output becomes dependent on another output's frame
     * callbacks (e.g. a minimized nested output or a disabled DRM connector). */
    camera_frame(o->server);
    camera_refresh(o->server);
    if (!wlr_scene_output_commit(scene, NULL)) {
        log_msg(LOG_ERROR, "output frame commit failed");
        continue_motion(o);
        return;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(scene, &now);
    continue_motion(o);
}
static void request_state(struct wl_listener *listener, void *data) {
    struct output *o = wl_container_of(listener, o, request_state);
    struct wlr_output_event_request_state *e = data;
    if (!wlr_output_commit_state(o->wlr, e->state))
        log_msg(LOG_WARN, "output state request rejected");
    struct wlr_box box;
    wlr_output_layout_get_box(o->server->layout, o->wlr, &box);
    wlr_scene_node_set_position(&o->background->node, box.x, box.y);
    wlr_scene_rect_set_size(o->background, box.width, box.height);
}
static void destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *o = wl_container_of(listener, o, destroy);
    wl_event_source_remove(o->motion_frame_timer);
    wl_list_remove(&o->frame.link);
    wl_list_remove(&o->request_state.link);
    wl_list_remove(&o->destroy.link);
    wl_list_remove(&o->link);
    wlr_scene_node_destroy(&o->background->node);
    if (!o->server->shutting_down && wl_list_empty(&o->server->outputs) && wlr_output_is_wl(o->wlr))
        wl_display_terminate(o->server->display);
    if (o->grid)
        wlr_scene_node_destroy(&o->grid->node);
    if (o->hud)
        wlr_scene_node_destroy(&o->hud->node);
    free(o);
}
void output_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_output);
    struct wlr_output *wlr = data;
    if (!wlr_output_init_render(wlr, s->allocator, s->renderer)) {
        server_fail(s, "output renderer init failed");
        return;
    }
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr);
    if (mode)
        wlr_output_state_set_mode(&state, mode);
    bool ok = wlr_output_commit_state(wlr, &state);
    wlr_output_state_finish(&state);
    if (!ok) {
        server_fail(s, "output mode commit failed");
        return;
    }
    struct output *o = calloc(1, sizeof(*o));
    if (!o) {
        server_fail(s, "output allocation failed");
        return;
    }
    o->server = s;
    o->wlr = wlr;
    struct wlr_output_layout_output *lo = wlr_output_layout_add_auto(s->layout, wlr);
    struct wlr_scene_output *so = wlr_scene_output_create(s->scene, wlr);
    if (!lo || !so) {
        free(o);
        server_fail(s, "output allocation failed");
        return;
    }
    wlr_scene_output_layout_add_output(s->scene_layout, lo, so);
    struct wlr_box box;
    wlr_output_layout_get_box(s->layout, wlr, &box);
    o->background =
        wlr_scene_rect_create(s->backgrounds, box.width, box.height, s->config.background);
    if (!o->background) {
        free(o);
        server_fail(s, "output allocation failed");
        return;
    }
    wlr_scene_node_set_position(&o->background->node, box.x, box.y);
    o->motion_frame_timer =
        wl_event_loop_add_timer(wl_display_get_event_loop(s->display), motion_frame, o);
    if (!o->motion_frame_timer) {
        free(o);
        server_fail(s, "output motion scheduling allocation failed");
        return;
    }
    rw_listen(&wlr->events.frame, &o->frame, frame);
    rw_listen(&wlr->events.request_state, &o->request_state, request_state);
    rw_listen(&wlr->events.destroy, &o->destroy, destroy);
    wl_list_insert(&s->outputs, &o->link);
    wlr_cursor_warp_closest(s->cursor, NULL, s->cursor->x, s->cursor->y);
    wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
    wlr_output_schedule_frame(wlr);
    layers_arrange(s);
    log_msg(LOG_INFO, "output enabled: %s %dx%d at %d,%d", wlr->name, box.width, box.height, box.x,
            box.y);
}
