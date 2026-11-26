#include "motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
static void near(double a, double b) { CHECK(fabs(a - b) < 1e-8); }
static struct camera run(int fps, bool zoom, bool inertia) {
    struct config c;
    config_defaults(&c);
    c.pan_response_ms = c.zoom_response_ms = 1000;
    c.inertia = inertia;
    struct camera a = {0.125, -0.25, 1};
    struct camera b =
        zoom ? canvas_zoom_at(a, (struct point){300, -200}, 3) : (struct camera){100, -200, 1};
    struct camera_motion m = {.coasting = inertia, .velocity = {200, -100}};
    for (int i = 0; i < fps / 2; i++)
        camera_motion_step(&a, &b, &m, &c, 1.0 / fps);
    return a;
}
int main(void) {
    for (int zoom = 0; zoom < 2; zoom++) {
        for (int inertia = 0; inertia < 2; inertia++) {
            struct camera a = run(60, zoom, inertia);
            int rates[] = {120, 144};
            for (unsigned i = 0; i < 2; i++) {
                struct camera b = run(rates[i], zoom, inertia);
                near(a.x, b.x);
                near(a.y, b.y);
                near(a.zoom, b.zoom);
            }
        }
    }
    /* Merge independent 60 and 144 Hz callbacks on one monotonic clock. */
    {
        struct config config;
        config_defaults(&config);
        config.pan_response_ms = 1000;
        struct camera current = {0.125, -0.25, 1}, target = {100, -200, 1};
        struct camera_motion motion = {0};
        int slow = 1, fast = 1;
        double previous = 0;
        while (slow <= 30 || fast <= 72) {
            double t60 = slow <= 30 ? slow / 60.0 : 1;
            double t144 = fast <= 72 ? fast / 144.0 : 1;
            double now = fmin(t60, t144);
            camera_motion_step(&current, &target, &motion, &config, now - previous);
            previous = now;
            if (t60 <= t144)
                slow++;
            if (t144 <= t60)
                fast++;
        }
        struct camera reference = run(60, false, false);
        near(current.x, reference.x);
        near(current.y, reference.y);
    }
    struct config c;
    config_defaults(&c);
    struct camera a = {0.125, -0.25, 1}, b = {100, -200, 1};
    struct camera_motion m = {0};
    camera_motion_step(&a, &b, &m, &c, c.pan_response_ms / 1000);
    near(a.x, 100 + (0.125 - 100) * exp(-3));
    /* New direction reacts on the very next frame without restarting easing. */
    b.x = -100;
    double last = a.x;
    camera_motion_step(&a, &b, &m, &c, 1.0 / 144);
    CHECK(a.x < last);
    a = (struct camera){-200.125, 300.25, 1};
    struct point anchor = {-100.75, 500.25};
    struct point world = canvas_to_world(a, anchor);
    b = a;
    for (int i = 0; i < 120; i++) {
        /* Accumulate high resolution input on the target; retarget from current. */
        double z = camera_scroll_zoom(b.zoom, i < 70 ? 0.1 : -0.1, &c);
        b = canvas_zoom_at(a, anchor, z);
        camera_motion_step(&a, &b, &m, &c, 1.0 / 144);
        struct point p = canvas_to_screen(a, world);
        near(p.x, anchor.x);
        near(p.y, anchor.y);
        struct point hit = canvas_to_world(a, p);
        near(hit.x, world.x);
        near(hit.y, world.y);
        CHECK(canvas_contains((struct canvas_box){world.x - 1, world.y - 1, 2, 2}, hit));
    }
    near(camera_scroll_zoom(1, 1e9, &c), c.max_zoom);
    near(camera_scroll_zoom(1, -1e9, &c), c.min_zoom);
    double series = 1;
    for (int i = 0; i < 10; i++)
        series = camera_scroll_zoom(series, 0.1, &c);
    near(series, camera_scroll_zoom(1, 1, &c));
    for (int i = 0; i < 10; i++)
        series = camera_scroll_zoom(series, -0.1, &c);
    near(series, 1);
    b = canvas_zoom_at(a, anchor, 1);
    int frames = 0;
    while (camera_motion_step(&a, &b, &m, &c, 1.0 / 144))
        CHECK(++frames < 2000);
    near(a.x, b.x);
    near(a.y, b.y);
    CHECK(a.zoom == 1);
    for (int i = 0; i < 144; i++)
        CHECK(!camera_motion_step(&a, &b, &m, &c, 1.0 / 144));
    c.inertia = true;
    m = (struct camera_motion){.coasting = true, .velocity = {500, -200}};
    frames = 0;
    while (camera_motion_step(&a, &b, &m, &c, 1.0 / 60))
        CHECK(++frames < 1000);
    CHECK(!m.coasting && m.velocity.x == 0 && m.velocity.y == 0);
    /* Long suspension finishes promptly; no dt cap slows motion after VT return. */
    b.x += 100;
    CHECK(!camera_motion_step(&a, &b, &m, &c, 30));
    for (int mode = 0; mode < 3; mode++) {
        config_defaults(&c);
        if (mode == 0)
            c.animations = false;
        if (mode == 1)
            c.reduced_motion = true;
        if (mode == 2)
            c.pan_smoothing = c.zoom_smoothing = false;
        b = (struct camera){100, -200, 2};
        a = (struct camera){0, 0, 1};
        CHECK(!camera_motion_step(&a, &b, &m, &c, 1.0 / 144));
        near(a.x, b.x);
        near(a.y, b.y);
        near(a.zoom, b.zoom);
    }
    config_defaults(&c);
    a = (struct camera){0, 0, 3};
    b = canvas_zoom_at(a, anchor, nextafter(3, 4));
    CHECK(!camera_motion_step(&a, &b, &m, &c, 1.0 / 60));
    CHECK(isfinite(a.x) && isfinite(a.y) && a.zoom == b.zoom);
    puts("motion: 60/120/144 Hz, exponential response, anchor, hit transforms, reversal, scroll "
         "bursts, clamp, completion, idle, inertia and disable OK");
}
