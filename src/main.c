#include "log.h"
#include "server.h"
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
    const char *path = NULL;
    bool check = false, debug = false;
    static const struct option opts[] = {{"help", 0, NULL, 'h'},   {"version", 0, NULL, 'v'},
                                         {"config", 1, NULL, 'c'}, {"check-config", 0, NULL, 't'},
                                         {"debug", 0, NULL, 'd'},  {NULL, 0, NULL, 0}};
    int opt;
    while ((opt = getopt_long(argc, argv, "", opts, NULL)) != -1)
        switch (opt) {
        case 'h':
            puts("Usage: rustwood-wm [--help] [--version] [--config PATH] "
                 "[--check-config] [--debug]");
            return 0;
        case 'v':
            puts("rustwood-wm 0.0.1 camera-motion-1");
            return 0;
        case 'c':
            path = optarg;
            break;
        case 't':
            check = true;
            break;
        case 'd':
            debug = true;
            break;
        default:
            return 2;
        }
    if (optind != argc) {
        fprintf(stderr, "unexpected argument: %s\n", argv[optind]);
        return 2;
    }
    log_init(debug);
    char standard[4096];
    bool optional = !path;
    if (!path) {
        const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
        int n;
        if (xdg && *xdg)
            n = snprintf(standard, sizeof(standard), "%s/rustwood-wm/config.toml", xdg);
        else if (home)
            n = snprintf(standard, sizeof(standard), "%s/.config/rustwood-wm/config.toml", home);
        else {
            log_msg(LOG_ERROR, "HOME and XDG_CONFIG_HOME are unset; use --config");
            return 1;
        }
        if (n < 0 || n >= (int)sizeof(standard))
            return 1;
        path = standard;
    }
    struct server s = {0};
    char error[512];
    if (!config_load(&s.config, path, optional, error, sizeof(error))) {
        log_msg(LOG_ERROR, "%s", error);
        return 1;
    }
    char executable[4096];
    ssize_t length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (length >= 0) {
        executable[length] = 0;
        log_msg(LOG_INFO, "binary=%s version=0.0.1 camera-motion-1", executable);
    }
    log_msg(LOG_INFO, "config=%s source=%s bindings=%zu diagnostics=%d",
            path, optional && access(path, F_OK) != 0 ? "built-in defaults" : "TOML",
            s.config.binding_count, s.config.diagnostics);
    bool pan = false, zoom = false;
    for (size_t i = 0; i < s.config.binding_count; i++) {
        pan |= s.config.bindings[i].action == ACT_PAN;
        zoom |= s.config.bindings[i].action == ACT_ZOOM_IN;
    }
    if (!pan || !zoom)
        log_msg(LOG_WARN, "camera bindings missing: TOML [keybindings] replaces all defaults");
    if (check) {
        puts("Configuration OK");
        return 0;
    }
    if (!server_init(&s, true)) {
        log_msg(LOG_ERROR, "compositor initialization failed");
        server_finish(&s);
        return 1;
    }
    wl_display_run(s.display);
    server_finish(&s);
    return s.failed ? 1 : 0;
}
