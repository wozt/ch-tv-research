/* ioctl logger for ALSA PCM diagnosis: LD_PRELOAD into gst-launch to
   capture every ioctl() on the PCM fd. Logs "IOCTL fd cmd arg" lines to
   /tmp/ioctl.log via raw write() (async-safe). */
#define _GNU_SOURCE
#include <stdarg.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int (*real_ioctl)(int, unsigned long, ...) = NULL;
static int logfd = -1;

static void logline(const char *buf, size_t n)
{
    if (logfd < 0)
        logfd = open("/tmp/ioctl.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (logfd >= 0)
        (void)!write(logfd, buf, n);
}

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    void *arg;
    int ret;

    if (!real_ioctl)
        real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    va_start(ap, request);
    arg = va_arg(ap, void *);
    va_end(ap);

    ret = real_ioctl(fd, request, arg);

    /* SNDRV_PCM_IOC_MAGIC is 'P' (0x50): log pcm-ish ioctls only to
       keep the log small. */
    if (((request >> 8) & 0xff) == 0x50 || ((request >> 8) & 0xff) == 'P') {
        char b[160];
        int n = snprintf(b, sizeof(b), "IOCTL fd=%d cmd=0x%lx ret=%d\n",
                         fd, request, ret);
        if (n > 0) logline(b, (size_t)n);
    }
    return ret;
}
