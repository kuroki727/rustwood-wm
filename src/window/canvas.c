#include "canvas.h"
#include <math.h>
struct point canvas_to_screen(struct camera c, struct point p) {
    return (struct point){(p.x - c.x) * c.zoom, (p.y - c.y) * c.zoom};
}
struct point canvas_to_world(struct camera c, struct point p) {
    return (struct point){p.x / c.zoom + c.x, p.y / c.zoom + c.y};
}
struct camera canvas_zoom_at(struct camera c, struct point p, double zoom) {
    struct point w = canvas_to_world(c, p);
    return (struct camera){w.x - p.x / zoom, w.y - p.y / zoom, zoom};
}
bool canvas_contains(struct canvas_box b, struct point p) {
    return p.x >= b.x && p.y >= b.y && p.x < b.x + b.width && p.y < b.y + b.height;
}
struct camera canvas_fit(struct canvas_box b, struct canvas_box s, double pad, double min_zoom,
                         double max_zoom) {
    double z = fmin(fmax(1, s.width - 2 * pad) / fmax(1, b.width),
                    fmax(1, s.height - 2 * pad) / fmax(1, b.height));
    z = fmax(min_zoom, fmin(max_zoom, z));
    return (struct camera){b.x + b.width / 2 - (s.x + s.width / 2) / z,
                           b.y + b.height / 2 - (s.y + s.height / 2) / z, z};
}
struct camera canvas_interpolate(struct camera a, struct camera b, double t) {
    t = fmax(0, fmin(1, t));
    t = t * t * (3 - 2 * t);
    /* Interpolate inverse scale and its weighted origin: a zoom anchor stays fixed. */
    double inv = (1 - t) / a.zoom + t / b.zoom;
    return (struct camera){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, 1 / inv};
}
