#include "server.h"
#include <stdlib.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>

struct output *output_at(struct server *s, double x, double y) {
    struct wlr_output *out = wlr_output_layout_output_at(s->layout, x, y);
    struct output *o;
    wl_list_for_each(o, &s->outputs, link) if (o->wlr == out && out->enabled) return o;
    wl_list_for_each(o, &s->outputs, link) if (o->wlr->enabled) return o;
    return NULL;
}
bool view_visible(struct view *v) {
    return v->focus.mapped && !v->minimized && v->workspace == v->server->workspace && v->output &&
           v->output->wlr->enabled;
}
void view_refresh(struct view *v) {
    struct server *s = v->server;
    struct wlr_box box = {0};
    if (v->output)
        wlr_output_layout_get_box(s->layout, v->output->wlr, &box);
    wlr_scene_node_reparent(&v->tree->node, v->is_fullscreen ? s->fullscreen_windows : s->windows);
    wlr_scene_node_set_position(&v->tree->node, coordinate_add(box.x, v->x),
                                coordinate_add(box.y, v->y));
    wlr_scene_node_set_enabled(&v->tree->node, view_visible(v));
    idle_refresh(s);
    for (int i = 0; i < 4; i++)
        wlr_scene_node_set_enabled(&v->border[i]->node,
                                   !v->is_fullscreen && s->config.border_width > 0);
}
void view_set_position(struct view *v, int x, int y) {
    v->x = x;
    v->y = y;
    view_refresh(v);
}
static void save_geometry(struct view *v) {
    if (v->maximized || v->is_fullscreen || v->snapped)
        return;
    struct wlr_box g = v->xdg->base->geometry;
    v->restore = (struct geometry){v->x, v->y, g.width, g.height};
}
static void arrange(struct view *v) {
    if (!v->output)
        return;
    struct wlr_box full;
    wlr_output_layout_get_box(v->server->layout, v->output->wlr, &full);
    struct wlr_box box = v->is_fullscreen ? full : v->output->usable;
    int t = v->is_fullscreen ? 0 : v->server->config.border_width;
    v->fullscreen_box = full;
    v->x = box.x - full.x + t;
    v->y = box.y - full.y + t;
    wlr_xdg_toplevel_set_size(v->xdg, box.width > 2 * t ? box.width - 2 * t : 1,
                              box.height > 2 * t ? box.height - 2 * t : 1);
    view_refresh(v);
}
static void restore_geometry(struct view *v) {
    view_set_position(v, v->restore.x, v->restore.y);
    wlr_xdg_toplevel_set_size(v->xdg, v->restore.width > 0 ? v->restore.width : 0,
                              v->restore.height > 0 ? v->restore.height : 0);
}
void view_set_fullscreen(struct view *v, bool enabled) {
    if (!v->focus.mapped || v->server->grabbed || v->is_fullscreen == enabled)
        return;
    if (enabled) {
        save_geometry(v);
        struct wlr_box g = v->xdg->base->geometry;
        v->fullscreen_restore = (struct geometry){v->x, v->y, g.width, g.height};
    }
    v->is_fullscreen = enabled;
    wlr_xdg_toplevel_set_fullscreen(v->xdg, enabled);
    if (enabled || v->maximized)
        arrange(v);
    else {
        view_set_position(v, v->fullscreen_restore.x, v->fullscreen_restore.y);
        wlr_xdg_toplevel_set_size(v->xdg, v->fullscreen_restore.width,
                                  v->fullscreen_restore.height);
    }
    if (v->foreign)
        wlr_foreign_toplevel_handle_v1_set_fullscreen(v->foreign, enabled);
}
void view_set_maximized(struct view *v, bool enabled) {
    if (!v->focus.mapped || v->maximized == enabled)
        return;
    if (enabled)
        save_geometry(v);
    v->maximized = enabled;
    if (!enabled)
        v->snapped = false;
    wlr_xdg_toplevel_set_maximized(v->xdg, enabled);
    if (!v->is_fullscreen) {
        if (enabled)
            arrange(v);
        else
            restore_geometry(v);
    }
    if (v->foreign)
        wlr_foreign_toplevel_handle_v1_set_maximized(v->foreign, enabled);
}
void view_set_minimized(struct view *v, bool enabled) {
    v->minimized = enabled;
    view_refresh(v);
    if (v->foreign)
        wlr_foreign_toplevel_handle_v1_set_minimized(v->foreign, enabled);
    struct server *s = v->server;
    if (enabled && s->focused == v) {
        s->focused = NULL;
        wlr_xdg_toplevel_set_activated(v->xdg, false);
        if (v->foreign)
            wlr_foreign_toplevel_handle_v1_set_activated(v->foreign, false);
        if (!s->layer_focus)
            wlr_seat_keyboard_clear_focus(s->seat);
        struct view *other;
        wl_list_for_each_reverse(other, &s->views, focus.link) if (view_visible(other)) {
            view_focus(other);
            break;
        }
    }
}
void workspace_switch(struct server *s, unsigned workspace) {
    if (s->locked || workspace >= (unsigned)s->config.workspace_count || workspace == s->workspace)
        return;
    if (s->grabbed) {
        wlr_xdg_toplevel_set_resizing(s->grabbed->xdg, false);
        s->grabbed = NULL;
        s->grab_mode = ACT_NONE;
    }
    if (s->focused) {
        wlr_xdg_toplevel_set_activated(s->focused->xdg, false);
        if (s->focused->foreign)
            wlr_foreign_toplevel_handle_v1_set_activated(s->focused->foreign, false);
    }
    s->focused = NULL;
    s->workspace = workspace;
    if (!s->layer_focus)
        wlr_seat_keyboard_clear_focus(s->seat);
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) view_refresh(v);
    wl_list_for_each_reverse(v, &s->views, focus.link) if (view_visible(v)) {
        view_focus(v);
        break;
    }
    view_redecorate(s);
    xwayland_action(s, ACT_NONE);
    pointer_update(s, 0);
}
void workspace_send(struct view *v, unsigned workspace) {
    if (v->server->locked || workspace >= (unsigned)v->server->config.workspace_count)
        return;
    v->workspace = workspace;
    struct server *s = v->server;
    if (!view_visible(v) && s->focused == v) {
        s->focused = NULL;
        wlr_xdg_toplevel_set_activated(v->xdg, false);
        if (v->foreign)
            wlr_foreign_toplevel_handle_v1_set_activated(v->foreign, false);
        if (!s->layer_focus)
            wlr_seat_keyboard_clear_focus(s->seat);
        struct view *other;
        wl_list_for_each_reverse(other, &s->views, focus.link) if (view_visible(other)) {
            view_focus(other);
            break;
        }
    }
    view_refresh(v);
    pointer_update(v->server, 0);
}
void view_snap(struct view *v, enum action action) {
    if (!v->output || v->is_fullscreen)
        return;
    save_geometry(v);
    v->snapped = true;
    v->maximized = false;
    wlr_xdg_toplevel_set_maximized(v->xdg, false);
    struct wlr_box full, box = v->output->usable;
    wlr_output_layout_get_box(v->server->layout, v->output->wlr, &full);
    int t = v->server->config.border_width;
    if (action == ACT_LEFT || action == ACT_RIGHT) {
        int half = box.width / 2;
        if (action == ACT_RIGHT) {
            box.x += half;
            box.width -= half;
        } else
            box.width = half;
    } else {
        int half = box.height / 2;
        if (action == ACT_DOWN) {
            box.y += half;
            box.height -= half;
        } else
            box.height = half;
    }
    view_set_position(v, box.x - full.x + t, box.y - full.y + t);
    wlr_xdg_toplevel_set_size(v->xdg, box.width > 2 * t ? box.width - 2 * t : 1,
                              box.height > 2 * t ? box.height - 2 * t : 1);
    if (v->foreign)
        wlr_foreign_toplevel_handle_v1_set_maximized(v->foreign, false);
}
void views_reflow(struct server *s) {
    xwayland_reflow(s);
    struct view *v;
    wl_list_for_each(v, &s->views, focus.link) {
        if (!v->output || !v->output->wlr->enabled)
            v->output = output_at(s, 0, 0);
        if (v->workspace >= (unsigned)s->config.workspace_count)
            v->workspace = s->config.workspace_count - 1;
        if (v->is_fullscreen || v->maximized)
            arrange(v);
        else if (v->output) {
            struct wlr_box box;
            wlr_output_layout_get_box(s->layout, v->output->wlr, &box);
            int t = s->config.border_width;
            int width = v->xdg->base->geometry.width, height = v->xdg->base->geometry.height;
            if ((int64_t)v->x + width < 32)
                v->x = t;
            if (v->y < t)
                v->y = t;
            if (v->x > box.width - 32)
                v->x = box.width > width ? box.width - width - t : t;
            if (v->y > box.height - 32)
                v->y = box.height > height ? box.height - height - t : t;
        }
        view_refresh(v);
    }
    if (s->focused && !view_visible(s->focused)) {
        s->focused = NULL;
        if (!s->locked)
            layer_restore_focus(s);
    }
}
