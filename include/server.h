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
struct child_process {
    struct wl_list link;
    pid_t pid;
};
struct view {
    struct server *server;
    struct focus_node focus;
    struct wlr_xdg_toplevel *xdg;
    struct wlr_scene_tree *tree;
    struct output *output;
    unsigned workspace;
    int x, y;
    struct geometry restore, fullscreen_restore;
    bool maximized, minimized, snapped;
    struct wlr_foreign_toplevel_handle_v1 *foreign;
    struct wl_listener minimize, title, app_id;
    struct wl_listener foreign_activate, foreign_close, foreign_minimize, foreign_maximize,
        foreign_fullscreen;
    bool is_fullscreen;
    struct wlr_box fullscreen_box;
    struct wlr_scene_rect *border[4];
    struct wl_listener map, unmap, commit, destroy, move, resize, maximize, fullscreen;
};
struct output {
    struct server *server;
    struct wl_list link;
    struct wlr_output *wlr;
    struct wlr_scene_rect *background;
    struct wlr_box usable;
    uint64_t frames, buffer_commits;
    bool lock_presented;
    uint32_t lock_commit_seq;
    struct wl_listener frame, request_state, destroy, present, commit;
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
    struct wlr_session *session;
    struct wl_listener session_active, session_destroy;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene;
    struct wlr_scene_tree *backgrounds, *windows, *fullscreen_windows, *layers[4];
    unsigned workspace;
    struct wlr_idle_notifier_v1 *idle;
    struct wlr_idle_inhibit_manager_v1 *idle_inhibit;
    struct wl_listener new_inhibitor;
    struct wlr_foreign_toplevel_manager_v1 *foreign_manager;
    struct wlr_output_manager_v1 *output_manager;
    struct wl_listener output_apply, output_test;
    struct wlr_session_lock_v1 *lock;
    bool locked, lock_acknowledged;
    struct wl_listener cursor_shape, primary_selection;
    struct wlr_scene_tree *lock_tree;
    struct wlr_scene_rect *lock_background;
    struct wl_listener new_lock, lock_surface, lock_unlock, lock_destroy;
    struct wl_list lock_surfaces;
    struct wlr_xwayland *xwayland;
    struct wl_listener new_xsurface;
    struct wl_list xviews;
    struct xview *xfocused, *xgrabbed;
    struct runtime *runtime;
    char config_path[4096];
    struct wl_list layer_views;
    struct wlr_surface *layer_focus;
    struct wl_listener new_layer;
    struct wlr_output_layout *layout;
    struct wlr_scene_output_layout *scene_layout;
    struct wlr_cursor *cursor;
    struct wlr_xcursor_manager *cursor_mgr;
    struct wlr_seat *seat;
    struct wlr_xdg_shell *shell;
    struct wl_list outputs, views, keyboards, pointers, children;
    struct view *focused, *grabbed;
    enum action grab_mode;
    uint32_t grab_button, resize_edges;
    double grab_x, grab_y;
    int grab_view_x, grab_view_y;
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
void layer_new(struct wl_listener *listener, void *data);
void layers_arrange(struct server *s);
void layer_restore_focus(struct server *s);
void view_cycle(struct server *s);
void view_begin_interactive(struct view *v, enum action mode, uint32_t edges, uint32_t button);
struct view *view_at(struct server *s, double x, double y, struct wlr_surface **surface, double *sx,
                     double *sy);
void pointer_update(struct server *s, uint32_t time);
bool view_visible(struct view *v);
void view_refresh(struct view *v);
void view_redecorate(struct server *s);
bool xwayland_cycle(struct server *s);
unsigned xwayland_visible_count(struct server *s);
void xwayland_inspect(struct server *s, char *text, size_t size);
void xwayland_pointer_focus(struct server *s, struct wlr_surface *surface);
void views_reflow(struct server *s);
void view_set_position(struct view *v, int x, int y);
void view_set_fullscreen(struct view *v, bool enabled);
void view_set_maximized(struct view *v, bool enabled);
void view_set_minimized(struct view *v, bool enabled);
void view_snap(struct view *v, enum action action);
void workspace_switch(struct server *s, unsigned workspace);
void workspace_send(struct view *v, unsigned workspace);
struct output *output_at(struct server *s, double x, double y);
void output_publish(struct server *s);
bool outputs_commit(struct server *s, const struct wlr_backend_output_state *states, size_t count);
bool output_configure(struct server *s, const struct config *config, bool test);
bool protocols_init(struct server *s);
void idle_refresh(struct server *s);
void input_activity(struct server *s);
void protocols_finish(struct server *s);
void lock_check_presented(struct server *s);
void lock_reflow(struct server *s);
bool runtime_init(struct server *s);
void runtime_finish(struct server *s);
void runtime_reload(struct server *s);
void spawn_program(struct server *s, const char *program, bool shell);
void xwayland_unfocus(struct server *s);
void xwayland_reflow(struct server *s);
bool xwayland_pointer(struct server *s, uint32_t time);
bool xwayland_button(struct server *s, struct wlr_surface *surface, uint32_t button, bool pressed,
                     uint32_t mods);
void xwayland_new(struct wl_listener *listener, void *data);
void xwayland_action(struct server *s, enum action action);
struct wlr_surface *xwayland_focus(struct server *s);
void action_run(struct server *s, enum action action);
#endif
