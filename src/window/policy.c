#include "policy.h"
#include <limits.h>
#include <stdint.h>
static int clamp(int64_t n, int min, int max) {
    if (min < 1)
        min = 1;
    if (max < min)
        max = min;
    return n < min ? min : n > max ? max : n;
}
static int coordinate(int64_t n) { return n < INT_MIN ? INT_MIN : n > INT_MAX ? INT_MAX : (int)n; }
int coordinate_add(int origin, int delta) { return coordinate((int64_t)origin + delta); }
struct geometry placement_center(struct geometry a, int w, int h) {
    return (struct geometry){coordinate((int64_t)a.x + ((int64_t)a.width - w) / 2),
                             coordinate((int64_t)a.y + ((int64_t)a.height - h) / 2), w, h};
}
struct geometry resize_geometry(struct geometry s, int dx, int dy, unsigned e, int minw, int minh,
                                int maxw, int maxh) {
    /* wlroots edge bits: top=1, bottom=2, left=4, right=8. */
    int64_t dw = (e & 4) ? -(int64_t)dx : (e & 8) ? dx : 0;
    int64_t dh = (e & 1) ? -(int64_t)dy : (e & 2) ? dy : 0;
    int w = clamp((int64_t)s.width + dw, minw, maxw ? maxw : INT_MAX);
    int h = clamp((int64_t)s.height + dh, minh, maxh ? maxh : INT_MAX);
    return (struct geometry){coordinate((int64_t)s.x + ((e & 4) ? (int64_t)s.width - w : 0)),
                             coordinate((int64_t)s.y + ((e & 1) ? (int64_t)s.height - h : 0)), w,
                             h};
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
