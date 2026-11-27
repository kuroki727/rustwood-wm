#define _GNU_SOURCE
/* Production core with a headless output; no Wayland/IPC sockets and no clients.
 * This harness is explicitly not a measurement of a physical SDDM session. */
#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
static double cpu(void) {
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_utime.tv_sec + r.ru_utime.tv_usec / 1e6 + r.ru_stime.tv_sec +
           r.ru_stime.tv_usec / 1e6;
}
static double wall(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static int stop(void *data) {
    struct server *s = data;
    wl_display_terminate(s->display);
    return 0;
}
int main(int argc, char **argv) {
    int hz = argc > 1 ? atoi(argv[1]) : 60;
    if (hz != 60 && hz != 144)
        return 2;
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_HEADLESS_OUTPUTS", "1", 1);
    setenv("WLR_RENDERER", "pixman", 1);
    struct server s = {0};
    config_defaults(&s.config);
    if (!server_init(&s, false)) {
        server_finish(&s);
        return 1;
    }
    struct output *o = wl_container_of(s.outputs.next, o, link);
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_custom_mode(&state, 1920, 1080, hz * 1000);
    if (!wlr_output_commit_state(o->wlr, &state))
        return 1;
    wlr_output_state_finish(&state);
    struct wl_event_loop *loop = wl_display_get_event_loop(s.display);
    /* Warm up renderer/swapchain before measuring steady state. */
    double start = wall();
    while (wall() - start < 0.5)
        wl_event_loop_dispatch(loop, 20);
    uint64_t frames = o->frames, buffers = o->buffer_commits;
    double c = cpu(), w = wall();
    struct wl_event_source *timer = wl_event_loop_add_timer(loop, stop, &s);
    wl_event_source_timer_update(timer, 5000);
    wl_display_run(s.display);
    double elapsed = wall() - w, used = cpu() - c;
    long total = 0, resident = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (f) {
        if (fscanf(f, "%ld %ld", &total, &resident) != 2)
            resident = 0;
        fclose(f);
    }
    printf("{\"mode\":\"headless-pixman-core-harness\",\"hz\":%d,\"seconds\":%.6f,\"cpu_seconds\":%"
           ".6f,\"cpu_percent_one_core\":%.4f,\"rss_mib\":%.3f,\"frame_callbacks\":%llu,\"buffer_"
           "commits\":%llu}\n",
           hz, elapsed, used, 100 * used / elapsed, resident * sysconf(_SC_PAGESIZE) / 1048576.,
           (unsigned long long)(o->frames - frames),
           (unsigned long long)(o->buffer_commits - buffers));
    bool idle = o->buffer_commits == buffers;
    wl_event_source_remove(timer);
    server_finish(&s);
    return idle ? 0 : 1;
}
