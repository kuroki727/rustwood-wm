#include "policy.h"
static int clamp(int n, int min, int max) {
    if (min < 1)
        min = 1;
    if (max < min)
        max = min;
    return n < min ? min : n > max ? max : n;
}
struct geometry placement_center(struct geometry a, int w, int h) {
    return (struct geometry){a.x + (a.width - w) / 2, a.y + (a.height - h) / 2, w, h};
}
struct geometry resize_geometry(struct geometry s, int dx, int dy, unsigned e, int minw, int minh,
                                int maxw, int maxh) {
    /* wlroots edge bits: top=1, bottom=2, left=4, right=8. */
    int w = s.width + ((e & 4)   ? -dx
                       : (e & 8) ? dx
                                 : 0),
        h = s.height + ((e & 1)   ? -dy
                        : (e & 2) ? dy
                                  : 0);
    w = clamp(w, minw, maxw ? maxw : 2147483647);
    h = clamp(h, minh, maxh ? maxh : 2147483647);
    return (struct geometry){s.x + ((e & 4) ? s.width - w : 0), s.y + ((e & 1) ? s.height - h : 0),
                             w, h};
}
struct focus_node *focus_next(struct wl_list *windows, struct focus_node *current) {
    size_t count = wl_list_length(windows);
    struct wl_list *p = current ? &current->link : windows;
    for (size_t i = 0; i < count; i++) {
        p = p->next;
        if (p == windows)
            p = p->next;
        struct focus_node *node = wl_container_of(p, node, link);
        if (node->mapped)
            return node;
    }
    return NULL;
}
