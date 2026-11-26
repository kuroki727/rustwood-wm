#ifndef RW_SERVER_H
#define RW_SERVER_H
#include "canvas.h"
#include "config.h"
#include "motion.h"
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
    struct wlr_scene_tree *tree, *projection;
    struct point world;
    bool is_fullscreen;
    struct wlr_box fullscreen_box;
    int restore_width, restore_height;
    struct wlr_scene_rect *border[4];
    struct wl_listener map, unmap, commit, destroy, move, resize, maximize, fullscreen;
};
struct output {
    struct server *server;
    struct wl_list link;
    struct wlr_output *wlr;
    struct wlr_scene_rect *background;
    struct wlr_scene_buffer *grid, *hud;
    struct camera diag_camera;
    struct point diag_velocity;
    struct wlr_box diag_box;
    char diag_label[192], diag_metrics[192];
    bool diag_active;
    unsigned grid_generation;
    double frame_updated, frame_ms;
    struct wl_event_source *motion_frame_timer;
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
    struct wlr_session *session;
    struct wl_listener session_active, session_destroy;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene, *world_scene;
    struct camera camera, camera_target, camera_saved;
    struct camera_motion camera_motion;
    bool overview, camera_animating;
    double camera_updated, camera_input_time;
    struct point camera_velocity, camera_pan_delta;
    uint32_t camera_pan_time;
    int camera_zoom_direction;
    struct wl_list projections;
    struct wlr_scene_tree *diagnostic_grid, *diagnostic_hud;
    struct wlr_scene_tree *backgrounds, *windows, *projected_windows, *layers[4];
    struct wl_list layer_views;
    struct wlr_surface *layer_focus;
    struct wl_listener new_layer;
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
    struct point grab_world;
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
void diagnostics_refresh(struct server *s);
void camera_refresh(struct server *s);
void camera_frame(struct server *s);
void camera_pan(struct server *s, double dx, double dy, uint32_t time);
void camera_pan_end(struct server *s);
void camera_zoom(struct server *s, double steps);
void camera_reflow(struct server *s);
void camera_set(struct server *s, struct camera camera, bool animate);
void camera_action(struct server *s, enum action action);
void camera_select(struct server *s, struct view *v);
bool camera_init(struct server *s);
void view_fullscreen_reflow(struct server *s);
void view_set_fullscreen(struct view *v, bool enabled);
void view_set_world(struct view *v, double x, double y);
void action_run(struct server *s, enum action action);
#endif
