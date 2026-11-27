#define _GNU_SOURCE
#include "log.h"
#include "server.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <wlr/xwayland/xwayland.h>
extern char **environ;
struct runtime {
    struct server *server;
    int ipc, notify, watch;
    char socket[108], basename[256];
    struct wl_event_source *ipc_event, *notify_event, *watch_event, *hup;
    pthread_t worker;
    bool running, again, ok, bound;
    atomic_bool done;
    struct config candidate;
    struct xkb_keymap *keymap;
    char error[512], last_result[512];
    unsigned generation;
};
void spawn_program(struct server *s, const char *program, bool shell) {
    size_t count = 0;
    while (environ[count])
        count++;
    char **env = calloc(count + 10, sizeof(*env));
    if (!env)
        return;
    size_t used = 0;
    const char *drop[] = {
        "WAYLAND_DISPLAY=",     "WAYLAND_SOCKET=",   "DISPLAY=",
        "NIRI_SOCKET=",         "SWAYSOCK=",         "HYPRLAND_INSTANCE_SIGNATURE=",
        "XDG_CURRENT_DESKTOP=", "XDG_SESSION_TYPE=", "XDG_SESSION_DESKTOP=",
        "DESKTOP_SESSION="};
    for (size_t i = 0; i < count; i++) {
        bool keep = true;
        for (size_t j = 0; j < sizeof(drop) / sizeof(*drop); j++)
            if (!strncmp(environ[i], drop[j], strlen(drop[j])))
                keep = false;
        if (keep)
            env[used++] = environ[i];
    }
    char wayland[160], display[160];
    snprintf(wayland, sizeof(wayland), "WAYLAND_DISPLAY=%s", s->socket);
    env[used++] = wayland;
    if (s->xwayland) {
        snprintf(display, sizeof(display), "DISPLAY=%s", s->xwayland->display_name);
        env[used++] = display;
    }
    env[used++] = "XDG_CURRENT_DESKTOP=Rustwood";
    env[used++] = "XDG_SESSION_TYPE=wayland";
    env[used++] = "XDG_SESSION_DESKTOP=Rustwood";
    env[used++] = "DESKTOP_SESSION=rustwood";
    posix_spawnattr_t attr;
    if (posix_spawnattr_init(&attr)) {
        free(env);
        return;
    }
    sigset_t empty, defaults;
    sigemptyset(&empty);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGINT);
    sigaddset(&defaults, SIGTERM);
    sigaddset(&defaults, SIGCHLD);
    sigaddset(&defaults, SIGHUP);
    posix_spawnattr_setsigmask(&attr, &empty);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setflags(&attr,
                             POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSID);
    char *direct[] = {(char *)program, NULL};
    char *command[] = {"sh", "-c", (char *)program, NULL};
    struct child_process *child = calloc(1, sizeof(*child));
    if (!child) {
        posix_spawnattr_destroy(&attr);
        free(env);
        return;
    }
    pid_t pid;
    int err =
        posix_spawnp(&pid, shell ? "sh" : program, NULL, &attr, shell ? command : direct, env);
    posix_spawnattr_destroy(&attr);
    free(env);
    if (err) {
        free(child);
        log_msg(LOG_WARN, "spawn %s: %s", program, strerror(err));
    } else {
        child->pid = pid;
        wl_list_insert(&s->children, &child->link);
    }
}
static void *reload_worker(void *data) {
    struct runtime *r = data;
    r->ok = config_load(&r->candidate, r->server->config_path, false, r->error, sizeof(r->error));
    if (r->ok) {
        struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_rule_names names = {.layout = r->candidate.layout,
                                       .options = r->candidate.options};
        r->keymap =
            ctx ? xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
        xkb_context_unref(ctx);
        if (!r->keymap) {
            r->ok = false;
            snprintf(r->error, sizeof(r->error), "cannot prepare keymap");
        }
    }
    atomic_store_explicit(&r->done, true, memory_order_release);
    uint64_t value = 1;
    ssize_t n;
    do
        n = write(r->notify, &value, sizeof(value));
    while (n < 0 && errno == EINTR);
    return NULL;
}
void runtime_reload(struct server *s) {
    struct runtime *r = s->runtime;
    if (!r || !*s->config_path || s->locked)
        return;
    if (r->running) {
        r->again = true;
        return;
    }
    r->running = true;
    atomic_store(&r->done, false);
    int err = pthread_create(&r->worker, NULL, reload_worker, r);
    if (err) {
        r->running = false;
        log_msg(LOG_WARN, "reload worker: %s", strerror(err));
    }
}
static int reload_ready(int fd, uint32_t mask, void *data) {
    (void)mask;
    struct runtime *r = data;
    struct server *s = r->server;
    uint64_t value;
    if (read(fd, &value, sizeof(value)) != (ssize_t)sizeof(value))
        return 0;
    if (!atomic_load_explicit(&r->done, memory_order_acquire))
        return 0;
    pthread_join(r->worker, NULL);
    r->running = false;
    if (r->ok && !s->locked) {
        size_t count = wl_list_length(&s->keyboards), index = 0;
        struct xkb_keymap **previous = count ? calloc(count, sizeof(*previous)) : NULL;
        bool keyboard_ok = !count || previous;
        struct keyboard *kb;
        if (keyboard_ok && previous) {
            wl_list_for_each(kb, &s->keyboards, link) previous[index++] =
                xkb_keymap_ref(kb->wlr->keymap);
            wl_list_for_each(kb, &s->keyboards, link) {
                if (!wlr_keyboard_set_keymap(kb->wlr, r->keymap)) {
                    keyboard_ok = false;
                    break;
                }
            }
        }
        if (keyboard_ok && output_configure(s, &r->candidate, false)) {
            s->config = r->candidate;
            if (s->workspace >= (unsigned)s->config.workspace_count)
                s->workspace = s->config.workspace_count - 1;
            struct output *o;
            wl_list_for_each(o, &s->outputs, link)
                wlr_scene_rect_set_color(o->background, s->config.background);
            views_reflow(s);
            view_redecorate(s);
            r->generation++;
            snprintf(r->last_result, sizeof(r->last_result), "ok");
            log_msg(LOG_INFO, "configuration reloaded (generation %u)", r->generation);
        } else {
            index = 0;
            if (previous)
                wl_list_for_each(kb, &s->keyboards, link)
                    wlr_keyboard_set_keymap(kb->wlr, previous[index++]);
            snprintf(r->last_result, sizeof(r->last_result),
                     "output or keyboard transaction rejected");
            log_msg(LOG_WARN, "reload rejected; previous configuration retained");
        }
        if (previous) {
            for (size_t i = 0; i < count; i++)
                xkb_keymap_unref(previous[i]);
            free(previous);
        }
    } else {
        snprintf(r->last_result, sizeof(r->last_result), "%s", s->locked ? "locked" : r->error);
        log_msg(LOG_WARN, "reload rejected: %s", r->last_result);
    }
    xkb_keymap_unref(r->keymap);
    r->keymap = NULL;
    if (r->again) {
        r->again = false;
        runtime_reload(s);
    }
    return 0;
}
static int hup(int signal, void *data) {
    (void)signal;
    runtime_reload(data);
    return 0;
}
static int watch_ready(int fd, uint32_t mask, void *data) {
    (void)mask;
    struct runtime *r = data;
    union {
        struct inotify_event align;
        char data[8192];
    } buffer;
    ssize_t n;
    bool changed = false;
    while ((n = read(fd, buffer.data, sizeof(buffer.data))) > 0) {
        for (char *p = buffer.data; p < buffer.data + n;) {
            struct inotify_event *e = (struct inotify_event *)p;
            if (e->len && !strcmp(e->name, r->basename))
                changed = true;
            p += sizeof(*e) + e->len;
        }
    }
    if (changed)
        runtime_reload(r->server);
    return 0;
}
static int ipc_ready(int fd, uint32_t mask, void *data) {
    (void)mask;
    struct runtime *r = data;
    struct server *s = r->server;
    /* A bounded batch prevents a noisy client from starving input/rendering. */
    for (int i = 0; i < 16; i++) {
        struct sockaddr_un peer = {0};
        char command[256], reply[1024];
        ssize_t n;
        socklen_t len = sizeof(peer);
        n = recvfrom(fd, command, sizeof(command) - 1, MSG_DONTWAIT | MSG_TRUNC,
                     (struct sockaddr *)&peer, &len);
        if (n < 0)
            break;
        if (n >= (ssize_t)sizeof(command))
            continue;
        command[n] = 0;
        command[strcspn(command, "\r\n")] = 0;
        if (!strcmp(command, "status")) {
            uint64_t frames = 0, buffers = 0;
            struct output *o;
            unsigned visible = 0;
            wl_list_for_each(o, &s->outputs, link) {
                frames += o->frames;
                buffers += o->buffer_commits;
            }
            struct view *v;
            wl_list_for_each(v, &s->views, focus.link) visible += view_visible(v);
            snprintf(reply, sizeof(reply),
                     "{\"workspace\":%u,\"workspaces\":%d,\"windows\":%d,\"visible\":%u,"
                     "\"xwindows\":%d,\"xvisible\":%u,"
                     "\"xwayland_display\":\"%s\",\"outputs\":%d,\"frames\":%llu,\"buffer_"
                     "commits\":%llu,"
                     "\"generation\":%u,\"reload_pending\":%s,\"locked\":%s,\"reload_ok\":%s}",
                     s->workspace + 1, s->config.workspace_count, wl_list_length(&s->views),
                     visible, wl_list_length(&s->xviews), xwayland_visible_count(s),
                     s->xwayland ? s->xwayland->display_name : "", wl_list_length(&s->outputs),
                     (unsigned long long)frames, (unsigned long long)buffers, r->generation,
                     r->running ? "true" : "false", s->locked ? "true" : "false",
                     !strcmp(r->last_result, "ok") ? "true" : "false");
        } else if (!strcmp(command, "xinspect")) {
            xwayland_inspect(s, reply, sizeof(reply));
        } else {
            enum action action;
            if (s->locked)
                snprintf(reply, sizeof(reply), "error: session locked");
            else if (action_parse(command, &action) && action != ACT_MOVE && action != ACT_RESIZE) {
                action_run(s, action);
                snprintf(reply, sizeof(reply), "ok");
            } else
                snprintf(reply, sizeof(reply), "error: unknown action");
        }
        if (len > sizeof(sa_family_t))
            sendto(fd, reply, strlen(reply), MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&peer,
                   len);
    }
    return 0;
}
bool runtime_init(struct server *s) {
    struct runtime *r = calloc(1, sizeof(*r));
    if (!r)
        return false;
    s->runtime = r;
    r->server = s;
    r->ipc = r->notify = r->watch = -1;
    snprintf(r->last_result, sizeof(r->last_result), "ok");
    const char *dir = getenv("XDG_RUNTIME_DIR");
    struct stat st;
    if (!dir || stat(dir, &st) || st.st_uid != getuid() || (st.st_mode & 077) != 0)
        return false;
    int n = snprintf(r->socket, sizeof(r->socket), "%s/%s.ipc", dir, s->socket);
    if (n < 0 || n >= (int)sizeof(r->socket))
        return false;
    r->ipc = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strcpy(addr.sun_path, r->socket);
    if (r->ipc < 0 || bind(r->ipc, (struct sockaddr *)&addr, sizeof(addr)))
        return false;
    r->bound = true;
    if (chmod(r->socket, 0600))
        return false;
    setenv("RUSTWOOD_SOCKET", r->socket, 1);
    r->notify = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    r->watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    struct wl_event_loop *loop = wl_display_get_event_loop(s->display);
    r->ipc_event = wl_event_loop_add_fd(loop, r->ipc, WL_EVENT_READABLE, ipc_ready, r);
    if (r->notify < 0)
        return false;
    r->notify_event = wl_event_loop_add_fd(loop, r->notify, WL_EVENT_READABLE, reload_ready, r);
    r->hup = wl_event_loop_add_signal(loop, SIGHUP, hup, s);
    char path[4096];
    snprintf(path, sizeof(path), "%s", s->config_path);
    char *slash = strrchr(path, '/');
    if (slash) {
        snprintf(r->basename, sizeof(r->basename), "%s", slash + 1);
        *slash = 0;
        if (r->watch >= 0 &&
            inotify_add_watch(r->watch, *path ? path : "/",
                              IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE | IN_CREATE) >= 0)
            r->watch_event =
                wl_event_loop_add_fd(loop, r->watch, WL_EVENT_READABLE, watch_ready, r);
    }
    return r->ipc_event && r->notify_event && r->hup;
}
void runtime_finish(struct server *s) {
    struct runtime *r = s->runtime;
    if (!r)
        return;
    if (r->running)
        pthread_join(r->worker, NULL);
    xkb_keymap_unref(r->keymap);
    if (r->ipc_event)
        wl_event_source_remove(r->ipc_event);
    if (r->notify_event)
        wl_event_source_remove(r->notify_event);
    if (r->watch_event)
        wl_event_source_remove(r->watch_event);
    if (r->hup)
        wl_event_source_remove(r->hup);
    if (r->ipc >= 0)
        close(r->ipc);
    if (r->notify >= 0)
        close(r->notify);
    if (r->watch >= 0)
        close(r->watch);
    if (r->bound)
        unlink(r->socket);
    free(r);
    s->runtime = NULL;
}
