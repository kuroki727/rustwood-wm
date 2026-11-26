#ifndef RW_MOTION_H
#define RW_MOTION_H
#include "canvas.h"
#include "config.h"
/* World units/second; all authoritative camera values remain doubles. */
struct camera_motion {
    struct point velocity;
    bool coasting;
};
bool camera_motion_step(struct camera *current, struct camera *target, struct camera_motion *motion,
                        const struct config *config, double dt);
double camera_scroll_zoom(double zoom, double steps, const struct config *config);
#endif
