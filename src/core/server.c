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
#include <wlr/backend/session.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_layer_shell_v1.h>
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
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        if (WIFEXITED(status) && WEXITSTATUS(status) != 0)
            log_msg(LOG_WARN, "child %ld exited with status %d", (long)pid, WEXITSTATUS(status));
        else if (WIFSIGNALED(status))
            log_msg(LOG_WARN, "child %ld stopped by signal %d", (long)pid, WTERMSIG(status));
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
        server_fail(s, "backend disconnected");
    }
}
static void renderer_lost(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, renderer_lost);
    server_fail(s, "renderer lost; shutting down");
}
static void session_active(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, session_active);
    log_msg(LOG_INFO, "seat %s: %s", s->session->seat,
            s->session->active ? "active" : "inactive (VT released)");
    if (s->session->active) {
        struct output *o;
        wl_list_for_each(o, &s->outputs, link) wlr_output_schedule_frame(o->wlr);
    }
}
static void session_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct server *s = wl_container_of(listener, s, session_destroy);
    rw_unlisten(&s->session_active);
    rw_unlisten(&s->session_destroy);
    s->session = NULL;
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
    layers_arrange(s);
    view_fullscreen_reflow(s);
    camera_reflow(s);
    camera_refresh(s);
}
bool server_init(struct server *s, bool create_socket) {
    wl_list_init(&s->outputs);
    wl_list_init(&s->projections);
    s->camera = s->camera_target = (struct camera){0, 0, s->config.default_zoom};
    wl_list_init(&s->layer_views);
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
    s->backend = wlr_backend_autocreate(loop, &s->session);
    if (!s->backend) {
        log_msg(LOG_ERROR, "backend initialization failed");
        return false;
    }
    if (s->session) {
        rw_listen(&s->session->events.active, &s->session_active, session_active);
        rw_listen(&s->session->events.destroy, &s->session_destroy, session_destroyed);
        log_msg(LOG_INFO, "physical session via libseat, seat=%s", s->session->seat);
    } else {
        log_msg(LOG_INFO, "backend without physical seat (nested/headless)");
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
    for (int i = 0; i < 2; i++)
        s->layers[i] = wlr_scene_tree_create(&s->scene->tree);
    s->diagnostic_grid = wlr_scene_tree_create(&s->scene->tree);
    s->world_scene = wlr_scene_create();
    if (!s->world_scene)
        return false;
    s->windows = wlr_scene_tree_create(&s->world_scene->tree);
    /* Projected windows live between bottom and top layer-shell trees. */
    s->projected_windows = wlr_scene_tree_create(&s->scene->tree);
    for (int i = 2; i < 4; i++)
        s->layers[i] = wlr_scene_tree_create(&s->scene->tree);
    for (int i = 0; i < 4; i++)
        if (!s->layers[i])
            return false;
    s->diagnostic_hud = wlr_scene_tree_create(&s->scene->tree);
    if (!s->diagnostic_grid || !s->diagnostic_hud || !s->projected_windows)
        return false;
    struct wlr_layer_shell_v1 *layer_shell = wlr_layer_shell_v1_create(s->display, 4);
    if (!layer_shell)
        return false;
    rw_listen(&layer_shell->events.new_surface, &s->new_layer, layer_new);
    if (!s->scene_layout || !s->backgrounds || !s->windows)
        return false;
    rw_listen(&s->layout->events.change, &s->layout_change, layout_changed);
    s->shell = wlr_xdg_shell_create(s->display, XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION);
    if (!s->shell)
        return false;
    rw_listen(&s->shell->events.new_toplevel, &s->new_toplevel, toplevel_new);
    rw_listen(&s->shell->events.new_popup, &s->new_popup, popup_new);
    if (!input_init(s) || !camera_init(s))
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
    if (s->session && wl_list_empty(&s->outputs)) {
        server_fail(s, "physical backend started without an enabled monitor");
        return false;
    }
    if (s->session && create_socket) {
        setenv("WAYLAND_DISPLAY", s->socket, 1);
        if (getenv("RUSTWOOD_SESSION_PRIVATE_BUS")) {
            pid_t pid = fork();
            if (pid == 0) {
                execlp("dbus-update-activation-environment", "dbus-update-activation-environment",
                       "WAYLAND_DISPLAY", "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE",
                       "XDG_SESSION_DESKTOP", (char *)NULL);
                _exit(127);
            }
            if (pid < 0)
                log_msg(LOG_WARN, "cannot publish private D-Bus activation environment");
        }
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
    rw_unlisten(&s->new_layer);
    rw_unlisten(&s->session_active);
    rw_unlisten(&s->session_destroy);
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
    if (s->world_scene)
        wlr_scene_node_destroy(&s->world_scene->tree.node);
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
