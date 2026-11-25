#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <wlr/util/log.h>
static bool verbose;
void log_init(bool debug) {
    verbose = debug;
    wlr_log_init(debug ? WLR_DEBUG : WLR_INFO, NULL);
}
void log_msg(enum log_level l, const char *fmt, ...) {
    if (l == LOG_DEBUG && !verbose)
        return;
    static const char *names[] = {"ERROR", "WARN", "INFO", "DEBUG"};
    fprintf(stderr, "rustwood [%s] ", names[l]);
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}
