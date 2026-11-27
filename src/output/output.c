#include "log.h"
#include "server.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wlr/backend/session.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_management_v1.h>
static void output_commit(struct wl_listener *l, void *data) {
    struct output *o = wl_container_of(l, o, commit);
    struct wlr_output_event_commit *e = data;
    if (e->state->committed & WLR_OUTPUT_STATE_BUFFER)
        o->buffer_commits++;
}
static void present(struct wl_listener *l, void *data) {
    struct output *o = wl_container_of(l, o, present);
    struct wlr_output_event_present *e = data;
    if (o->server->locked && e->presented && (int32_t)(e->commit_seq - o->lock_commit_seq) >= 0) {
        o->lock_presented = true;
        lock_check_presented(o->server);
    }
}
static void frame(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *o = wl_container_of(listener, o, frame);
    struct wlr_scene_output *scene = wlr_scene_get_scene_output(o->server->scene, o->wlr);
    if (!scene || (o->server->session && !o->server->session->active))
        return;
    o->frames++;
    /* wlroots owns damage, swapchains, frame scheduling and direct scanout. */
    if (wlr_scene_output_needs_frame(scene)) {
        if (!wlr_scene_output_commit(scene, NULL)) {
            log_msg(LOG_ERROR, "output frame commit failed");
            return;
        }
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(scene, &now);
}
void output_publish(struct server *s) {
    if (!s->output_manager || s->shutting_down)
        return;
    struct wlr_output_configuration_v1 *config = wlr_output_configuration_v1_create();
    if (!config)
        return;
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) {
        struct wlr_output_configuration_head_v1 *head =
            wlr_output_configuration_head_v1_create(config, o->wlr);
        if (!head)
            continue;
        struct wlr_box box;
        wlr_output_layout_get_box(s->layout, o->wlr, &box);
        head->state.x = box.x;
        head->state.y = box.y;
    }
    wlr_output_manager_v1_set_configuration(s->output_manager, config);
}
static const struct monitor_config *monitor(const struct config *c, const char *name) {
    for (size_t i = 0; i < c->monitor_count; i++)
        if (!strcmp(c->monitors[i].name, name))
            return &c->monitors[i];
    return NULL;
}
static void monitor_state(struct wlr_output *wlr, const struct monitor_config *m,
                          struct wlr_output_state *state) {
    wlr_output_state_set_enabled(state, m ? m->enabled : true);
    if (m)
        wlr_output_state_set_scale(state, m->scale);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr);
    if (m && m->width) {
        struct wlr_output_mode *candidate;
        mode = NULL;
        wl_list_for_each(candidate, &wlr->modes,
                         link) if (candidate->width == m->width && candidate->height == m->height &&
                                   (!m->refresh || candidate->refresh == m->refresh)) {
            mode = candidate;
            break;
        }
        if (!mode)
            wlr_output_state_set_custom_mode(state, m->width, m->height, m->refresh);
    }
    if (mode)
        wlr_output_state_set_mode(state, mode);
}
bool outputs_commit(struct server *s, const struct wlr_backend_output_state *states, size_t count) {
    if (!wlr_backend_test(s->backend, states, count))
        return false;
    struct wlr_output_configuration_v1 *saved = wlr_output_configuration_v1_create();
    if (!saved)
        return false;
    bool allocated = true;
    for (size_t i = 0; i < count; i++)
        if (!wlr_output_configuration_head_v1_create(saved, states[i].output))
            allocated = false;
    size_t restore_count = 0;
    struct wlr_backend_output_state *restore =
        allocated ? wlr_output_configuration_v1_build_state(saved, &restore_count) : NULL;
    bool ok = false;
    if (restore) {
        ok = wlr_backend_commit(s->backend, states, count);
        if (!ok && !wlr_backend_commit(s->backend, restore, restore_count))
            server_fail(s, "output transaction and rollback both failed");
        for (size_t i = 0; i < restore_count; i++)
            wlr_output_state_finish(&restore[i].base);
        free(restore);
    }
    wlr_output_configuration_v1_destroy(saved);
    return ok;
}
bool output_configure(struct server *s, const struct config *config, bool test) {
    size_t n = wl_list_length(&s->outputs), i = 0;
    if (!n)
        return true;
    struct wlr_backend_output_state *states = calloc(n, sizeof(*states));
    if (!states)
        return false;
    struct output *o;
    bool any = false;
    wl_list_for_each(o, &s->outputs, link) {
        states[i].output = o->wlr;
        wlr_output_state_init(&states[i].base);
        const struct monitor_config *m = monitor(config, o->wlr->name);
        if (m)
            monitor_state(o->wlr, m, &states[i].base);
        any |= m ? m->enabled : o->wlr->enabled;
        i++;
    }
    bool ok =
        any && (test ? wlr_backend_test(s->backend, states, n) : outputs_commit(s, states, n));
    for (i = 0; i < n; i++)
        wlr_output_state_finish(&states[i].base);
    free(states);
    if (ok && !test) {
        wl_list_for_each(o, &s->outputs, link) {
            const struct monitor_config *m = monitor(config, o->wlr->name);
            if (!o->wlr->enabled)
                wlr_output_layout_remove(s->layout, o->wlr);
            else {
                struct wlr_output_layout_output *lo =
                    m ? wlr_output_layout_add(s->layout, o->wlr, m->x, m->y)
                      : wlr_output_layout_get(s->layout, o->wlr);
                struct wlr_scene_output *so = wlr_scene_get_scene_output(s->scene, o->wlr);
                if (lo && so)
                    wlr_scene_output_layout_add_output(s->scene_layout, lo, so);
            }
        }
        layers_arrange(s);
        views_reflow(s);
        lock_reflow(s);
        output_publish(s);
    }
    return ok;
}
static void request_state(struct wl_listener *listener, void *data) {
    struct output *o = wl_container_of(listener, o, request_state);
    struct wlr_output_event_request_state *e = data;
    if (!wlr_output_commit_state(o->wlr, e->state))
        log_msg(LOG_WARN, "output state rejected");
    layers_arrange(o->server);
    views_reflow(o->server);
    output_publish(o->server);
}
static void destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct output *o = wl_container_of(listener, o, destroy);
    struct server *s = o->server;
    wl_list_remove(&o->link);
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) if (v->output == o) {
        v->output = NULL;
        struct output *other;
        wl_list_for_each(other, &s->outputs, link) if (other->wlr->enabled) {
            v->output = other;
            break;
        }
        if (v->foreign && v->output)
            wlr_foreign_toplevel_handle_v1_output_enter(v->foreign, v->output->wlr);
    }
    rw_unlisten(&o->commit);
    rw_unlisten(&o->present);
    rw_unlisten(&o->frame);
    rw_unlisten(&o->request_state);
    rw_unlisten(&o->destroy);
    wlr_scene_node_destroy(&o->background->node);
    if (!s->shutting_down) {
        layers_arrange(s);
        views_reflow(s);
        lock_reflow(s);
        output_publish(s);
        if (wl_list_empty(&s->outputs) && wlr_output_is_wl(o->wlr))
            wl_display_terminate(s->display);
    }
    free(o);
}
void output_new(struct wl_listener *listener, void *data) {
    struct server *s = wl_container_of(listener, s, new_output);
    struct wlr_output *wlr = data;
    if (!wlr_output_init_render(wlr, s->allocator, s->renderer)) {
        server_fail(s, "output renderer init failed");
        return;
    }
    const struct monitor_config *m = monitor(&s->config, wlr->name);
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    monitor_state(wlr, m, &state);
    bool ok = wlr_output_commit_state(wlr, &state);
    wlr_output_state_finish(&state);
    if (!ok) {
        log_msg(LOG_WARN, "configured output mode rejected, using preferred mode");
        wlr_output_state_init(&state);
        monitor_state(wlr, NULL, &state);
        ok = wlr_output_commit_state(wlr, &state);
        wlr_output_state_finish(&state);
        if (!ok) {
            server_fail(s, "output mode commit failed");
            return;
        }
        m = NULL;
    }
    struct output *o = calloc(1, sizeof(*o));
    if (!o) {
        server_fail(s, "output allocation failed");
        return;
    }
    o->server = s;
    o->wlr = wlr;
    struct wlr_scene_output *so = wlr_scene_output_create(s->scene, wlr);
    if (!so) {
        free(o);
        server_fail(s, "scene output allocation failed");
        return;
    }
    if (wlr->enabled) {
        struct wlr_output_layout_output *lo = m ? wlr_output_layout_add(s->layout, wlr, m->x, m->y)
                                                : wlr_output_layout_add_auto(s->layout, wlr);
        if (!lo) {
            free(o);
            server_fail(s, "output layout allocation failed");
            return;
        }
        wlr_scene_output_layout_add_output(s->scene_layout, lo, so);
    }
    struct wlr_box box;
    wlr_output_layout_get_box(s->layout, wlr, &box);
    o->usable = box;
    o->background =
        wlr_scene_rect_create(s->backgrounds, box.width, box.height, s->config.background);
    if (!o->background) {
        free(o);
        server_fail(s, "background allocation failed");
        return;
    }
    wlr_scene_node_set_position(&o->background->node, box.x, box.y);
    rw_listen(&wlr->events.commit, &o->commit, output_commit);
    rw_listen(&wlr->events.present, &o->present, present);
    rw_listen(&wlr->events.frame, &o->frame, frame);
    rw_listen(&wlr->events.request_state, &o->request_state, request_state);
    rw_listen(&wlr->events.destroy, &o->destroy, destroy);
    wl_list_insert(&s->outputs, &o->link);
    wlr_cursor_warp_closest(s->cursor, NULL, s->cursor->x, s->cursor->y);
    wlr_cursor_set_xcursor(s->cursor, s->cursor_mgr, "default");
    layers_arrange(s);
    views_reflow(s);
    lock_reflow(s);
    output_publish(s);
    log_msg(LOG_INFO, "output %s %dx%d at %d,%d", wlr->name, box.width, box.height, box.x, box.y);
}
