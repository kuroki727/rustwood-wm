#include "log.h"
#include "server.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <time.h>
#include <wlr/types/wlr_output.h>

/* Keep native surface trees untouched. Mirrors inherit buffer crop, transform,
 * synchronization and output feedback from scene-surface helpers, but have
 * camera-scaled destination boxes. Source trees serve client-local input. */
struct projection {
    struct wl_list link;
    struct server *server;
    struct wlr_scene_node *source, *screen;
    struct wl_listener destroy;
};
static int pixel(double v) { return (int)round(fmax(-INT_MAX / 4.0, fmin(INT_MAX / 4.0, v))); }
void view_set_world(struct view *v, double x, double y) {
    if (!isfinite(x) || !isfinite(y))
        return;
    v->world = (struct point){x, y};
    /* Native scene integers are only a local input index, never authoritative. */
    wlr_scene_node_set_position(&v->tree->node, pixel(x), pixel(y));
}
static void projection_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct projection *p = wl_container_of(listener, p, destroy);
    rw_unlisten(&p->destroy);
    wl_list_remove(&p->link);
    wlr_scene_node_destroy(p->screen);
    free(p);
}
static struct projection *projection_get(struct view *v, struct wlr_scene_node *node) {
    struct server *s = v->server;
    struct projection *p;
    wl_list_for_each(p, &s->projections, link) if (p->source == node) return p;
    p = calloc(1, sizeof(*p));
    if (!p) {
        server_fail(s, "canvas projection allocation failed");
        return NULL;
    }
    if (node->type == WLR_SCENE_NODE_RECT) {
        struct wlr_scene_rect *r = wlr_scene_rect_from_node(node);
        struct wlr_scene_rect *mirror = wlr_scene_rect_create(v->projection, 1, 1, r->color);
        if (mirror)
            p->screen = &mirror->node;
    } else {
        struct wlr_scene_surface *surface =
            wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
        if (surface) {
            struct wlr_scene_surface *mirror =
                wlr_scene_surface_create(v->projection, surface->surface);
            if (mirror)
                p->screen = &mirror->buffer->node;
        }
    }
    if (!p->screen) {
        free(p);
        server_fail(s, "canvas mirror creation failed");
        return NULL;
    }
    p->server = s;
    p->source = node;
    wl_list_insert(&s->projections, &p->link);
    rw_listen(&node->events.destroy, &p->destroy, projection_destroy);
    return p;
}
static void project_node(struct view *v, struct wlr_scene_node *node, int x, int y, bool enabled,
                         struct wlr_scene_node **previous) {
    enabled = enabled && node->enabled;
    x = coordinate_add(x, node->x);
    y = coordinate_add(y, node->y);
    if (node->type == WLR_SCENE_NODE_TREE) {
        struct wlr_scene_tree *tree = wlr_scene_tree_from_node(node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link)
            project_node(v, child, x, y, enabled, previous);
        return;
    }
    struct projection *p = projection_get(v, node);
    if (!p)
        return;
    double z = v->is_fullscreen ? 1 : v->server->camera.zoom;
    int px = pixel(x * z), py = pixel(y * z);
    wlr_scene_node_set_position(p->screen, px, py);
    wlr_scene_node_set_enabled(p->screen, enabled);
    if (*previous) {
        if (p->screen->link.prev != &(*previous)->link)
            wlr_scene_node_place_above(p->screen, *previous);
    } else if (p->screen->link.prev != &v->projection->children) {
        wlr_scene_node_lower_to_bottom(p->screen);
    }
    *previous = p->screen;
    if (node->type == WLR_SCENE_NODE_RECT) {
        struct wlr_scene_rect *src = wlr_scene_rect_from_node(node);
        struct wlr_scene_rect *dst = wlr_scene_rect_from_node(p->screen);
        wlr_scene_rect_set_size(dst, pixel((x + (double)src->width) * z) - px,
                                pixel((y + (double)src->height) * z) - py);
        wlr_scene_rect_set_color(dst, src->color);
    } else {
        struct wlr_scene_buffer *src = wlr_scene_buffer_from_node(node);
        struct wlr_scene_buffer *dst = wlr_scene_buffer_from_node(p->screen);
        struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(src);
        int width = src->dst_width ? src->dst_width : ss->surface->current.width;
        int height = src->dst_height ? src->dst_height : ss->surface->current.height;
        wlr_scene_buffer_set_source_box(dst, &src->src_box);
        wlr_scene_buffer_set_transform(dst, src->transform);
        wlr_scene_buffer_set_dest_size(dst, (int)fmax(1, pixel((x + (double)width) * z) - px),
                                       (int)fmax(1, pixel((y + (double)height) * z) - py));
    }
}
void camera_refresh(struct server *s) {
    diagnostics_refresh(s);
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) {
        if (!v->projection)
            continue;
        struct point p = v->is_fullscreen ? (struct point){v->fullscreen_box.x, v->fullscreen_box.y}
                                          : canvas_to_screen(s->camera, v->world);
        bool visible = v->focus.mapped && fabs(p.x) < INT_MAX / 8.0 && fabs(p.y) < INT_MAX / 8.0;
        wlr_scene_node_set_enabled(&v->projection->node, visible);
        wlr_scene_node_set_position(&v->projection->node, pixel(p.x), pixel(p.y));
        struct wlr_scene_node *child, *previous = NULL;
        wl_list_for_each(child, &v->tree->children, link)
            project_node(v, child, 0, 0, true, &previous);
    }
}
static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}
static void schedule(struct server *s) {
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) wlr_output_schedule_frame(o->wlr);
}
static void wake(struct server *s) {
    if (s->camera_animating)
        return; /* A pending output frame already follows the latest target. */
    s->camera_updated = now_ms();
    s->camera_animating = true;
    schedule(s);
}
void camera_frame(struct server *s) {
    if (!s->camera_animating)
        return;
    double now = now_ms(), dt = (now - s->camera_updated) / 1000;
    struct camera before = s->camera;
    s->camera_updated = now;
    s->camera_animating =
        camera_motion_step(&s->camera, &s->camera_target, &s->camera_motion, &s->config, dt);
    if (dt > 0)
        s->camera_velocity =
            (struct point){(s->camera.x - before.x) / dt, (s->camera.y - before.y) / dt};
    if (!s->camera_animating)
        s->camera_velocity = (struct point){0};
    if (!s->grabbed && s->grab_mode != ACT_PAN)
        pointer_update(s, (uint32_t)now);
}
bool camera_init(struct server *s) {
    s->camera_updated = now_ms();
    return true;
}
void camera_set(struct server *s, struct camera c, bool animate) {
    if (!isfinite(c.x) || !isfinite(c.y) || !isfinite(c.zoom) || c.zoom <= 0)
        return;
    s->camera_motion = (struct camera_motion){0};
    s->camera_zoom_direction = 0;
    s->camera_pan_delta = (struct point){0};
    s->camera_pan_time = 0;
    s->camera_target = c;
    bool zooming = c.zoom != s->camera.zoom;
    bool smooth = zooming ? s->config.zoom_smoothing && s->config.zoom_response_ms > 0
                          : s->config.pan_smoothing && s->config.pan_response_ms > 0;
    if (animate && smooth && s->config.animations && !s->config.reduced_motion &&
        (c.x != s->camera.x || c.y != s->camera.y || zooming)) {
        wake(s);
    } else {
        s->camera_animating = false;
        s->camera_velocity = (struct point){0};
        s->camera = c;
        camera_refresh(s);
        if (!s->grabbed && s->grab_mode != ACT_PAN)
            pointer_update(s, (uint32_t)now_ms());
    }
}
void camera_pan(struct server *s, double dx, double dy, uint32_t time) {
    double now = now_ms();
    /* Use device timestamps: batched libinput events can be dispatched in the
     * same event-loop turn. Unsigned subtraction also handles msec rollover. */
    double dt = s->camera_pan_time ? (uint32_t)(time - s->camera_pan_time) / 1000.0 : 0;
    dx *= -s->config.pan_sensitivity / s->camera.zoom;
    dy *= -s->config.pan_sensitivity / s->camera.zoom;
    struct point old = s->camera_pan_delta;
    struct point velocity = s->camera_motion.velocity;
    struct camera c = s->camera_target;
    /* Drop trailing distance immediately on reversal instead of travelling in
     * the old direction until the pointer has caught up with the target. */
    c.x = (old.x * dx < 0 ? s->camera.x : c.x) + dx;
    c.y = (old.y * dy < 0 ? s->camera.y : c.y) + dy;
    camera_set(s, c, true);
    if (dt > 0 && dt < 0.1)
        velocity = (struct point){dx / dt, dy / dt};
    else {
        if (old.x * dx < 0 || dt >= 0.1)
            velocity.x = 0;
        if (old.y * dy < 0 || dt >= 0.1)
            velocity.y = 0;
    }
    s->camera_motion.velocity = velocity;
    if (!s->camera_animating)
        s->camera_velocity = velocity;
    s->camera_pan_delta = (struct point){dx, dy};
    s->camera_pan_time = time;
    s->camera_input_time = now;
}
void camera_pan_end(struct server *s) {
    if (s->config.inertia && s->config.animations && !s->config.reduced_motion &&
        now_ms() - s->camera_input_time < 80 &&
        hypot(s->camera_motion.velocity.x, s->camera_motion.velocity.y) * s->camera.zoom >= 1) {
        s->camera_motion.coasting = true;
        wake(s);
    } else {
        s->camera_motion = (struct camera_motion){0};
        if (!s->camera_animating) {
            s->camera_velocity = (struct point){0};
            diagnostics_refresh(s);
        }
    }
}
static struct canvas_box screen_box(struct server *s, bool all);
static struct point zoom_anchor(struct server *s) {
    if (s->config.zoom_to_cursor)
        return (struct point){s->cursor->x, s->cursor->y};
    struct canvas_box b = screen_box(s, false);
    return (struct point){b.x + b.width / 2, b.y + b.height / 2};
}
void camera_zoom(struct server *s, double steps) {
    if (s->grabbed || s->grab_mode == ACT_PAN || s->seat->pointer_state.button_count > 0)
        return;
    if (!isfinite(steps) || steps == 0)
        return;
    int direction = steps > 0 ? 1 : -1;
    double base = s->camera_zoom_direction && direction != s->camera_zoom_direction
                      ? s->camera.zoom
                      : s->camera_target.zoom;
    double z = camera_scroll_zoom(base, steps, &s->config);
    struct point anchor = zoom_anchor(s);
    /* Rebase on the displayed transform, but accumulate scale on the target.
     * This also handles a cursor moved between high resolution wheel events. */
    struct camera c = canvas_zoom_at(s->camera, anchor, z);
    s->overview = false;
    camera_set(s, c, true);
    s->camera_zoom_direction = direction;
}
static struct canvas_box screen_box(struct server *s, bool all) {
    struct wlr_box b;
    struct wlr_output *out =
        all ? NULL : wlr_output_layout_output_at(s->layout, s->cursor->x, s->cursor->y);
    wlr_output_layout_get_box(s->layout, out, &b);
    return (struct canvas_box){b.x, b.y, b.width, b.height};
}
void camera_select(struct server *s, struct view *v) {
    struct canvas_box b = screen_box(s, false);
    double z = s->overview ? s->camera_saved.zoom : s->camera_target.zoom;
    s->overview = false;
    struct wlr_box g = v->xdg->base->geometry;
    camera_set(s,
               (struct camera){v->world.x + g.width / 2.0 - (b.x + b.width / 2) / z,
                               v->world.y + g.height / 2.0 - (b.y + b.height / 2) / z, z},
               true);
    view_focus(v);
}
static struct camera overview_camera(struct server *s) {
    struct canvas_box bounds = {0};
    bool any = false;
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) {
        if (!v->focus.mapped)
            continue;
        struct wlr_box g = v->xdg->base->geometry;
        double right = v->world.x + g.width + 2, bottom = v->world.y + g.height + 2;
        if (!any)
            bounds = (struct canvas_box){v->world.x - 2, v->world.y - 2, g.width + 4, g.height + 4};
        else {
            right = fmax(right, bounds.x + bounds.width);
            bottom = fmax(bottom, bounds.y + bounds.height);
            bounds.x = fmin(bounds.x, v->world.x - 2);
            bounds.y = fmin(bounds.y, v->world.y - 2);
            bounds.width = right - bounds.x;
            bounds.height = bottom - bounds.y;
        }
        any = true;
    }
    if (!any)
        return s->camera_target;
    return canvas_fit(bounds, screen_box(s, false), s->config.overview_padding, 1e-12, 1);
}
void camera_reflow(struct server *s) {
    if (!s->overview)
        return;
    struct camera c = overview_camera(s);
    if (c.x != s->camera_target.x || c.y != s->camera_target.y || c.zoom != s->camera_target.zoom)
        camera_set(s, c, true);
}
void camera_action(struct server *s, enum action action) {
    bool blocked = s->grabbed || s->grab_mode == ACT_PAN || s->seat->pointer_state.button_count > 0;
    static const char *names[] = {"pan_camera",  "zoom_in",      "zoom_out",  "overview",
                                  "camera_left", "camera_right", "camera_up", "camera_down",
                                  "camera_home", "zoom_reset"};
    if (s->config.diagnostics)
        log_msg(LOG_INFO, "camera command=%s(%d) %s",
                action >= ACT_PAN && action <= ACT_ZOOM_RESET ? names[action - ACT_PAN] : "other",
                action, blocked ? "blocked by pointer grab" : "dispatch");
    if (blocked)
        return;
    if (action == ACT_ZOOM_IN || action == ACT_ZOOM_OUT) {
        camera_zoom(s, action == ACT_ZOOM_IN ? 1 : -1);
        return;
    }
    struct camera c = s->camera_target;
    double step = s->config.pan_step / c.zoom;
    switch (action) {
    case ACT_LEFT:
        c.x -= step;
        break;
    case ACT_RIGHT:
        c.x += step;
        break;
    case ACT_UP:
        c.y -= step;
        break;
    case ACT_DOWN:
        c.y += step;
        break;
    case ACT_HOME:
        c.x = c.y = 0;
        break;
    case ACT_ZOOM_IN:
    case ACT_ZOOM_OUT:
    case ACT_ZOOM_RESET: {
        double z =
            action == ACT_ZOOM_RESET
                ? s->config.default_zoom
                : c.zoom * (action == ACT_ZOOM_IN ? s->config.zoom_step : 1 / s->config.zoom_step);
        z = fmax(s->config.min_zoom, fmin(s->config.max_zoom, z));
        c = canvas_zoom_at(s->camera, zoom_anchor(s), z);
        break;
    }
    case ACT_OVERVIEW: {
        if (s->overview) {
            s->overview = false;
            camera_set(s, s->camera_saved, true);
            return;
        }
        if (wl_list_empty(&s->views))
            return;
        s->camera_saved = c;
        s->overview = true;
        /* Fit on one real output, avoiding holes in non-rectangular layouts.
         * Overview may go below the normal minimum to include distant windows. */
        c = overview_camera(s);
        break;
    }
    default:
        return;
    }
    if (action != ACT_OVERVIEW)
        s->overview = false;
    camera_set(s, c, true);
}
