/* termshim - freestanding LD_PRELOAD ioctl shim for ttylink-ng v2.
 *
 * The TV runs glibc 2.18 while our toolchain targets a much newer
 * glibc, so a normal shared lib fails to preload (versioned symbols
 * like dlsym@GLIBC_2.34). This shim therefore uses NO libc at all:
 * raw ARM syscalls (svc 0), its own memcpy/memset, and `environ`
 * resolved dynamically from the host libc. The only dependency is
 * the kernel itself, so it loads on any glibc.
 *
 * It keeps a virtual struct termios + winsize and answers the
 * terminal ioctls itself (the kernel has no pty support, so they
 * would return ENOTTY on pipes), reporting every change to ttylink
 * over the control pipe whose write-end fd number is in env TL_FD.
 * Wire format: 'T','L',type,len,0,0,0,0 then len payload bytes
 * (type 1 = struct termios, type 2 = struct winsize).
 * Writes are < PIPE_BUF so records stay atomic. */
#include <stdarg.h>
#include <stddef.h>
#include <termios.h>
#include <sys/ioctl.h>

extern char **environ;
extern char **__environ;

/* ---- raw ARM EABI syscalls (write=4, ioctl=54) ---- */
static long sys_write(int fd, const void *buf, unsigned long len) {
    register long r7 __asm__("r7") = 4;
    register long r0 __asm__("r0") = fd;
    register long r1 __asm__("r1") = (long)buf;
    register long r2 __asm__("r2") = (long)len;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}
static long sys_ioctl(int fd, unsigned long req, void *arg) {
    register long r7 __asm__("r7") = 54;
    register long r0 __asm__("r0") = fd;
    register long r1 __asm__("r1") = (long)req;
    register long r2 __asm__("r2") = (long)arg;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

/* ---- minimal libc replacements (gcc may emit calls to these) ---- */
__attribute__((visibility("hidden"))) void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = d; const unsigned char *ss = s;
    for (size_t i = 0; i < n; i++) dd[i] = ss[i];
    return d;
}
__attribute__((visibility("hidden"))) void *memset(void *d, int c, size_t n) {
    unsigned char *dd = d;
    for (size_t i = 0; i < n; i++) dd[i] = (unsigned char)c;
    return d;
}
__attribute__((visibility("hidden"))) void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = d; const unsigned char *ss = s;
    if (dd < ss) for (size_t i = 0; i < n; i++) dd[i] = ss[i];
    else for (size_t i = n; i > 0; i--) dd[i-1] = ss[i-1];
    return d;
}

/* ---- virtual terminal state ---- */
static int ctl_fd = -1;
static struct termios vt;
static struct winsize vws;

static void report(int type, const void *data, int len) {
    if (ctl_fd < 0 || len <= 0 || len > 250) return;
    unsigned char hdr[8] = {'T','L',(unsigned char)type,(unsigned char)len,0,0,0,0};
    if (sys_write(ctl_fd, hdr, 8) == 8)
        (void)!sys_write(ctl_fd, data, (unsigned long)len);
}

static int getenv_fd(const char *name) {
    char **env = environ ? environ : __environ;
    if (!env) return -1;
    size_t nl = 0;
    while (name[nl]) nl++;
    for (char **e = env; *e; e++) {
        const char *s = *e;
        size_t i = 0;
        while (i < nl && s[i] == name[i]) i++;
        if (i == nl && s[i] == '=') {
            int v = 0;
            for (i = nl + 1; s[i] >= '0' && s[i] <= '9'; i++)
                v = v * 10 + (s[i] - '0');
            return v;
        }
    }
    return -1;
}

__attribute__((constructor)) static void shim_init(void) {
    ctl_fd = getenv_fd("TL_FD");
    memset(&vt, 0, sizeof vt);
    vt.c_iflag = ICRNL | IXON | IUTF8;
    vt.c_oflag = OPOST | ONLCR;
    vt.c_cflag = CS8 | CREAD | HUPCL;
    vt.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
    vt.c_cc[VINTR]    = 0x03;
    vt.c_cc[VQUIT]    = 0x1c;
    vt.c_cc[VERASE]   = 0x7f;
    vt.c_cc[VKILL]    = 0x15;
    vt.c_cc[VEOF]     = 0x04;
    vt.c_cc[VTIME]    = 0;
    vt.c_cc[VMIN]     = 1;
    vt.c_cc[VSTART]   = 0x11;
    vt.c_cc[VSTOP]    = 0x13;
    vt.c_cc[VSUSP]    = 0x1a;
    vt.c_cc[VEOL]     = 0;
    vt.c_cc[VEOL2]    = 0;
    vt.c_cc[VWERASE]  = 0x17;
    vt.c_cc[VLNEXT]   = 0x16;
    vt.c_cc[VDISCARD] = 0x0f;
    vt.c_cc[VREPRINT] = 0x12;
    /* NB: no cfsetispeed/cfsetospeed - this libc does not export them.
       Set the baud bits in c_cflag directly (Linux encodes baud there). */
    vt.c_cflag = (vt.c_cflag & ~CBAUD) | B38400;
    memset(&vws, 0, sizeof vws);
    vws.ws_row = 24; vws.ws_col = 80;
}


int ioctl(int fd, unsigned long req, ...) {
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    switch (req) {
    case TCGETS:
        if (arg) { memcpy(arg, &vt, sizeof vt); return 0; }
        break;
    case TCSETS: case TCSETSW: case TCSETSF:
        if (arg) {
            memcpy(&vt, arg, sizeof vt);
            report(1, &vt, sizeof vt);
            return 0;
        }
        break;
    case TIOCGWINSZ:
        if (arg) { memcpy(arg, &vws, sizeof vws); return 0; }
        break;
    case TIOCSWINSZ:
        if (arg) {
            memcpy(&vws, arg, sizeof vws);
            report(2, &vws, sizeof vws);
            return 0;
        }
        break;
    }
    return (int)sys_ioctl(fd, req, arg);
}
