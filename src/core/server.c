#include "server.h"
#include "log.h"
#include "xdg-shell-protocol.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_subcompositor.h>
void rw_listen(struct wl_signal *signal, struct wl_listener *listener, wl_notify_func_t callback) {
    listener->notify = callback;
    wl_signal_add(signal, listener);
}
void rw_unlisten(struct wl_listener *listener) {
    if (listener->link.next) {
        wl_list_remove(&listener->link);
        wl_list_init(&listener->link);
    }
}
void server_fail(struct server *s, const char *message) {
    s->failed = true;
    log_msg(LOG_ERROR, "%s", message);
    wl_display_terminate(s->display);
}
static int terminate_signal(int number, void *data) {
    (void)number;
    struct server *s = data;
    wl_display_terminate(s->display);
    return 0;
}
static int child_signal(int number, void *data) {
    (void)number;
    (void)data;
    while (waitpid(-1, NULL, WNOHANG) > 0) {
    }
    return 0;
}
static void backend_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, backend_destroy);
    s->backend = NULL;
    rw_unlisten(&s->new_input);
    rw_unlisten(&s->new_output);
    rw_unlisten(&s->backend_destroy);
    if (!s->shutting_down) {
        log_msg(LOG_WARN, "backend disconnected");
        wl_display_terminate(s->display);
    }
}
static void renderer_lost(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, renderer_lost);
    server_fail(s, "renderer lost; shutting down");
}
static void layout_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, layout_change);
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) {
        struct wlr_box box;
        wlr_output_layout_get_box(s->layout, o->wlr, &box);
        wlr_scene_node_set_position(&o->background->node, box.x, box.y);
        wlr_scene_rect_set_size(o->background, box.width, box.height);
    }
    if (s->shutting_down)
        return;
    struct wlr_box area;
    wlr_output_layout_get_box(s->layout, NULL, &area);
    if (area.width <= 0 || area.height <= 0)
        return;
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) {
        if (!v->focus.mapped)
            continue;
        struct wlr_box g = v->xdg->base->geometry;
        struct wlr_box window = {v->tree->node.x, v->tree->node.y, g.width, g.height};
        if (!wlr_output_layout_intersects(s->layout, NULL, &window)) {
            struct geometry p = placement_center(
                (struct geometry){area.x, area.y, area.width, area.height}, g.width, g.height);
            wlr_scene_node_set_position(&v->tree->node, p.x, p.y);
        }
    }
}
bool server_init(struct server *s, bool create_socket) {
    wl_list_init(&s->outputs);
    wl_list_init(&s->views);
    wl_list_init(&s->keyboards);
    wl_list_init(&s->pointers);
    s->display = wl_display_create();
    if (!s->display)
        return false;
    struct wl_event_loop *loop = wl_display_get_event_loop(s->display);
    s->sigint = wl_event_loop_add_signal(loop, SIGINT, terminate_signal, s);
    s->sigterm = wl_event_loop_add_signal(loop, SIGTERM, terminate_signal, s);
    s->sigchld = wl_event_loop_add_signal(loop, SIGCHLD, child_signal, s);
    if (!s->sigint || !s->sigterm || !s->sigchld)
        return false;
    s->backend = wlr_backend_autocreate(loop, NULL);
    if (!s->backend) {
        log_msg(LOG_ERROR, "backend initialization failed");
        return false;
    }
    rw_listen(&s->backend->events.destroy, &s->backend_destroy, backend_destroyed);
    s->renderer = wlr_renderer_autocreate(s->backend);
    if (!s->renderer || !wlr_renderer_init_wl_display(s->renderer, s->display))
        return false;
    rw_listen(&s->renderer->events.lost, &s->renderer_lost, renderer_lost);
    s->allocator = wlr_allocator_autocreate(s->backend, s->renderer);
    if (!s->allocator)
        return false;
    if (!wlr_compositor_create(s->display, 6, s->renderer) ||
        !wlr_subcompositor_create(s->display) || !wlr_data_device_manager_create(s->display))
        return false;
    s->layout = wlr_output_layout_create(s->display);
    s->scene = wlr_scene_create();
    if (!s->layout || !s->scene)
        return false;
    s->scene_layout = wlr_scene_attach_output_layout(s->scene, s->layout);
    s->backgrounds = wlr_scene_tree_create(&s->scene->tree);
    s->windows = wlr_scene_tree_create(&s->scene->tree);
    if (!s->scene_layout || !s->backgrounds || !s->windows)
        return false;
    rw_listen(&s->layout->events.change, &s->layout_change, layout_changed);
    s->shell = wlr_xdg_shell_create(s->display, XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION);
    if (!s->shell)
        return false;
    rw_listen(&s->shell->events.new_toplevel, &s->new_toplevel, toplevel_new);
    rw_listen(&s->shell->events.new_popup, &s->new_popup, popup_new);
    if (!input_init(s))
        return false;
    rw_listen(&s->backend->events.new_output, &s->new_output, output_new);
    rw_listen(&s->backend->events.new_input, &s->new_input, input_new);
    if (create_socket) {
        /* Explicit unique socket, never inherited from the parent compositor. */
        const char *runtime = getenv("XDG_RUNTIME_DIR");
        struct stat st;
        if (!runtime || stat(runtime, &st) != 0 || !S_ISDIR(st.st_mode) ||
            access(runtime, W_OK | X_OK) != 0) {
            log_msg(LOG_ERROR, "XDG_RUNTIME_DIR must name an accessible runtime directory");
            return false;
        }
        bool bound = false;
        for (unsigned i = 0; i < 100; i++) {
            snprintf(s->socket, sizeof(s->socket), "rustwood-%ld-%u", (long)getpid(), i);
            if (wl_display_add_socket(s->display, s->socket) == 0) {
                bound = true;
                break;
            }
            if (errno != EADDRINUSE && errno != EAGAIN)
                break;
        }
        if (!bound) {
            log_msg(LOG_ERROR, "cannot create Wayland socket (check XDG_RUNTIME_DIR)");
            return false;
        }
    }
    if (!wlr_backend_start(s->backend) || s->failed) {
        log_msg(LOG_ERROR, "backend start failed");
        return false;
    }
    if (create_socket)
        log_msg(LOG_INFO, "WAYLAND_DISPLAY=%s", s->socket);
    return true;
}
void server_finish(struct server *s) {
    s->shutting_down = true;
    if (s->display)
        wl_display_destroy_clients(s->display);
    rw_unlisten(&s->new_input);
    rw_unlisten(&s->new_output);
    rw_unlisten(&s->new_toplevel);
    rw_unlisten(&s->new_popup);
    rw_unlisten(&s->motion);
    rw_unlisten(&s->motion_absolute);
    rw_unlisten(&s->button);
    rw_unlisten(&s->axis);
    rw_unlisten(&s->frame);
    rw_unlisten(&s->request_cursor);
    rw_unlisten(&s->request_selection);
    rw_unlisten(&s->layout_change);
    rw_unlisten(&s->renderer_lost);
    if (s->backend) {
        wlr_backend_destroy(s->backend);
        s->backend = NULL;
    }
    if (s->cursor_mgr)
        wlr_xcursor_manager_destroy(s->cursor_mgr);
    if (s->cursor)
        wlr_cursor_destroy(s->cursor);
    if (s->scene)
        wlr_scene_node_destroy(&s->scene->tree.node);
    if (s->layout)
        wlr_output_layout_destroy(s->layout);
    if (s->allocator)
        wlr_allocator_destroy(s->allocator);
    if (s->renderer)
        wlr_renderer_destroy(s->renderer);
    if (s->sigint)
        wl_event_source_remove(s->sigint);
    if (s->sigterm)
        wl_event_source_remove(s->sigterm);
    if (s->sigchld)
        wl_event_source_remove(s->sigchld);
    if (s->display)
        wl_display_destroy(s->display);
}
