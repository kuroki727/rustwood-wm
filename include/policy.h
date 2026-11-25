#ifndef RW_POLICY_H
#define RW_POLICY_H
#include <stdbool.h>
#include <stddef.h>
#include <wayland-util.h>
struct geometry {
    int x, y, width, height;
};
int coordinate_add(int origin, int delta);
struct geometry placement_center(struct geometry area, int width, int height);
struct geometry resize_geometry(struct geometry start, int dx, int dy, unsigned edges, int minw,
                                int minh, int maxw, int maxh);
struct focus_node {
    struct wl_list link;
    bool mapped;
};
struct focus_node *focus_next(struct wl_list *windows, struct focus_node *current);
#endif
