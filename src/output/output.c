#include "log.h"
#include "server.h"
#include <stdlib.h>
#include <time.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_output.h>
static void frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *o = wl_container_of(listener, o, frame);
    struct wlr_scene_output *scene = wlr_scene_get_scene_output(o->server->scene, o->wlr);
    if (!scene)
        return;
    if (!wlr_scene_output_commit(scene, NULL)) {
        log_msg(LOG_ERROR, "output frame commit failed");
        return;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(scene, &now);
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
    wl_list_remove(&o->frame.link);
    wl_list_remove(&o->request_state.link);
    wl_list_remove(&o->destroy.link);
    wl_list_remove(&o->link);
    wlr_scene_node_destroy(&o->background->node);
    if (!o->server->shutting_down && wl_list_empty(&o->server->outputs) && wlr_output_is_wl(o->wlr))
        wl_display_terminate(o->server->display);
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
    rw_listen(&wlr->events.frame, &o->frame, frame);
    rw_listen(&wlr->events.request_state, &o->request_state, request_state);
    rw_listen(&wlr->events.destroy, &o->destroy, destroy);
    wl_list_insert(&s->outputs, &o->link);
    log_msg(LOG_INFO, "output enabled: %s", wlr->name);
}
