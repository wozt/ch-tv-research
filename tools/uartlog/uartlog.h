/*
 * uartlog.h - UART logging library for CHiQ TV tools.
 *
 * Writes colorized, timestamped log lines to /dev/ttyS0 (115200 console)
 * so services can be debugged live on the UART cable.
 *
 * Format per line:  ESC[<bg>m ESC[K <fg>m [HH:MM:SS] [tag] message ESC[0m
 *   ESC[K fills the whole line with the background color -> "full bar".
 *
 * Usage (C, static binaries):
 *   #include "uartlog.h"
 *   ulog_init();
 *   ulog("myapp", "started pid=%d", getpid());
 *   ulogc(UL_BG_CYAN, "myapp", "custom color");
 *
 * Never fails hard: if /dev/ttyS0 is unavailable every call is a no-op.
 */
#ifndef UARTLOG_H
#define UARTLOG_H

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

/* 256-color backgrounds, one per service for UART readability */
#define UL_BG_ROSE    "48;5;205"   /* default - pink */
#define UL_BG_CYAN    "48;5;31"
#define UL_BG_YELLOW  "48;5;220"
#define UL_BG_GREEN   "48;5;28"
#define UL_BG_PURPLE  "48;5;93"
#define UL_BG_ORANGE  "48;5;208"
#define UL_BG_BLUE    "48;5;26"
#define UL_BG_RED     "48;5;124"
#define UL_FG_BLACK   "38;5;16"

static int ul_fd = -2;   /* -2 = not tried yet */

static int ulog_init(void)
{
    if (ul_fd == -2)
        ul_fd = open("/dev/ttyS0", O_WRONLY | O_NOCTTY | O_NONBLOCK);
    return ul_fd >= 0;
}

static void ulogc(const char *bg, const char *tag, const char *fmt, ...)
{
    if (ul_fd == -2 && !ulog_init()) return;
    if (ul_fd < 0) return;

    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    char line[640];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    int n = snprintf(line, sizeof line,
        "\033[%sm\033[K\033[%s[%02d:%02d:%02d] [%s] %s\033[0m\n",
        bg, UL_FG_BLACK,
        tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0, tm ? tm->tm_sec : 0,
        tag, msg);
    if (n > 0)
        (void)!write(ul_fd, line, (size_t)n < sizeof line ? (size_t)n : sizeof line - 1);
}

static void ulog(const char *tag, const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    ulogc(UL_BG_ROSE, tag, "%s", msg);
}

#endif /* UARTLOG_H */
