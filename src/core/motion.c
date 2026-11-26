#include "motion.h"
#include <math.h>

/* Response is the time to reach 95% of a stationary target, not a delay. */
static double response(double ms, double dt) { return ms > 0 ? -expm1(-3 * dt * 1000 / ms) : 1; }
double camera_scroll_zoom(double zoom, double steps, const struct config *c) {
    if (!isfinite(steps) || !isfinite(zoom) || zoom <= 0)
        return zoom;
    return exp(
        fmax(log(c->min_zoom), fmin(log(c->max_zoom), log(zoom) + steps * c->zoom_sensitivity)));
}
bool camera_motion_step(struct camera *a, struct camera *b, struct camera_motion *m,
                        const struct config *c, double dt) {
    if (!c->animations || c->reduced_motion) {
        *a = *b;
        *m = (struct camera_motion){0};
        return false;
    }
    if (!isfinite(dt) || dt <= 0)
        return m->coasting || a->x != b->x || a->y != b->y || a->zoom != b->zoom;
    if (!c->inertia) {
        m->coasting = false;
        m->velocity = (struct point){0};
    }
    if (m->coasting) {
        double decay = exp(-c->inertia_friction * dt);
        double integral = -expm1(-c->inertia_friction * dt) / c->inertia_friction;
        double dx = m->velocity.x * integral, dy = m->velocity.y * integral;
        /* Translate both endpoints: decay and residual following compose exactly. */
        a->x += dx;
        a->y += dy;
        b->x += dx;
        b->y += dy;
        m->velocity.x *= decay;
        m->velocity.y *= decay;
        if (hypot(m->velocity.x, m->velocity.y) * a->zoom < 1) {
            m->coasting = false;
            m->velocity = (struct point){0};
        }
    }
    double az = a->zoom;
    double alpha = c->pan_smoothing ? response(c->pan_response_ms, dt) : 1;
    if (a->zoom != b->zoom) {
        double zt = c->zoom_smoothing ? response(c->zoom_response_ms, dt) : 1;
        a->zoom = exp(log(az) + (log(b->zoom) - log(az)) * zt);
        if (fabs(log(a->zoom / b->zoom)) < 1e-6)
            a->zoom = b->zoom;
        /* Interpolate origins by inverse scale, preserving the zoom anchor on
         * every frame, including retargeting and reversed wheel input. */
        alpha = a->zoom == b->zoom ? 1 : expm1(-log(a->zoom / az)) / expm1(-log(b->zoom / az));
        alpha = fmax(0, fmin(1, alpha));
    }
    a->x += (b->x - a->x) * alpha;
    a->y += (b->y - a->y) * alpha;
    if (a->zoom == b->zoom && hypot(b->x - a->x, b->y - a->y) * a->zoom < 0.01) {
        a->x = b->x;
        a->y = b->y;
    }
    return m->coasting || a->x != b->x || a->y != b->y || a->zoom != b->zoom;
}
