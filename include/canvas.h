#ifndef RW_CANVAS_H
#define RW_CANVAS_H
#include <stdbool.h>
/* Camera coordinates are world units; screen units are output-layout logical pixels. */
struct point {
    double x, y;
};
struct camera {
    double x, y, zoom;
};
struct canvas_box {
    double x, y, width, height;
};
struct point canvas_to_screen(struct camera c, struct point world);
struct point canvas_to_world(struct camera c, struct point screen);
struct camera canvas_zoom_at(struct camera c, struct point screen, double zoom);
struct camera canvas_fit(struct canvas_box world, struct canvas_box screen, double padding,
                         double min_zoom, double max_zoom);
bool canvas_contains(struct canvas_box box, struct point p);
struct camera canvas_interpolate(struct camera from, struct camera to, double progress);
#endif
