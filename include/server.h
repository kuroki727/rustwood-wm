#ifndef RW_SERVER_H
#define RW_SERVER_H
#include "config.h"
#include "policy.h"
#include <linux/input-event-codes.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_shell.h>
struct server;
struct view {
    struct server *server;
    struct focus_node focus;
    struct wlr_xdg_toplevel *xdg;
    struct wlr_scene_tree *tree;
    struct wl_listener map, unmap, commit, destroy, move, resize, maximize, fullscreen;
};
struct output {
    struct server *server;
    struct wl_list link;
    struct wlr_output *wlr;
    struct wlr_scene_rect *background;
    struct wl_listener frame, request_state, destroy;
};
struct keyboard {
    struct server *server;
    struct wl_list link;
    struct wlr_keyboard *wlr;
    bool consumed[KEY_CNT];
    struct wl_listener modifiers, key, destroy;
};
struct pointer_device {
    struct server *server;
    struct wl_list link;
    struct wl_listener destroy;
};
struct server {
    struct config config;
    struct wl_display *display;
    struct wlr_backend *backend;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene;
    struct wlr_scene_tree *backgrounds, *windows;
    struct wlr_output_layout *layout;
    struct wlr_scene_output_layout *scene_layout;
    struct wlr_cursor *cursor;
    struct wlr_xcursor_manager *cursor_mgr;
    struct wlr_seat *seat;
    struct wlr_xdg_shell *shell;
    struct wl_list outputs, views, keyboards, pointers;
    struct view *focused, *grabbed;
    enum action grab_mode;
    uint32_t grab_button, resize_edges;
    double grab_x, grab_y;
    struct geometry grab_geometry;
    bool shutting_down, failed;
    bool pointer_consumed[KEY_CNT];
    struct wl_listener layout_change, renderer_lost, backend_destroy;
    struct wl_event_source *sigint, *sigterm, *sigchld;
    char socket[128];
    struct wl_listener new_output, new_input, new_toplevel, new_popup;
    struct wl_listener motion, motion_absolute, button, axis, frame;
    struct wl_listener request_cursor, request_selection;
};
void rw_listen(struct wl_signal *signal, struct wl_listener *listener, wl_notify_func_t callback);
void rw_unlisten(struct wl_listener *listener);
void server_fail(struct server *s, const char *message);
/* Tests may attach preconnected wl_client FDs instead of binding a socket. */
bool server_init(struct server *s, bool create_socket);
void server_finish(struct server *s);
void output_new(struct wl_listener *listener, void *data);
void keyboard_focus(struct server *s, struct wlr_surface *surface);
void input_update_capabilities(struct server *s);
void pointer_add(struct server *s, struct wlr_input_device *device);
void input_new(struct wl_listener *listener, void *data);
bool input_init(struct server *s);
void toplevel_new(struct wl_listener *listener, void *data);
void popup_new(struct wl_listener *listener, void *data);
void view_focus(struct view *view);
void view_cycle(struct server *s);
void view_begin_interactive(struct view *v, enum action mode, uint32_t edges, uint32_t button);
struct view *view_at(struct server *s, double x, double y, struct wlr_surface **surface, double *sx,
                     double *sy);
void pointer_update(struct server *s, uint32_t time);
void action_run(struct server *s, enum action action);
#endif
