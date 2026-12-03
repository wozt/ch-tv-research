/*
 * utlog.so - Utopia/kernel call-sequence logger (LD_PRELOAD)
 *
 * Interposes:
 *   - libc boundary: open/open64/openat/openat64/ioctl/mmap
 *     (logs /dev//OAD//config//mslib paths + every ioctl on those fds,
 *      with full detail for the UtopiaIoctl request 0xc0085503)
 *   - Utopia API: Utopia and MsOS entry points + module Register/Open
 *     + hand-picked MApi and MDrv init-path functions
 *
 * Output: /tmp/utlog.txt (append), flushed per record.
 *
 * Build: build.sh - soft-float + -nostdlib REQUIRED (TV ld.so 2.18
 * rejects hard-float-flagged shared objects).
 *
 * Wrappers use fixed 4-arg signatures; under AAPCS extra register args
 * are ignored by callees that take fewer, and the hidden sret pointer
 * arrives as a0 so struct returns still work. Stack args (>4 params)
 * are NOT forwarded - such functions are excluded from the wrap list.
 */

typedef unsigned int u32;
typedef unsigned long ulong;

/* ---- minimal runtime helpers (resolved from host libc at runtime) ---- */

static int slog_fd = -1;
static char sbuf[2048];
static int spos;

extern int write(int, const void *, ulong);
extern void *dlsym(void *, const char *);
#define RTLD_NEXT ((void *)-1)

static void sflush(void) {
    if (spos <= 0) return;
    write(slog_fd, sbuf, spos);
    spos = 0;
}

static void sputc(char c) {
    if (spos >= (int)sizeof(sbuf) - 1) sflush();
    sbuf[spos++] = c;
}

static void sputs(const char *s) {
    while (*s) sputc(*s++);
}

static void sphex(ulong v, int digits) {
    char tmp[16];
    int i = 0, j;
    if (!v) { sputc('0'); return; }
    while (v && i < 16) { tmp[i++] = "0123456789abcdef"[v & 15]; v >>= 4; }
    for (j = i; j < digits && j < 16; j++) sputc('0');
    while (i > 0) sputc(tmp[--i]);
}

static void spdec(long v) {
    char tmp[16]; int i = 0;
    unsigned long u;
    if (v < 0) { sputc('-'); u = (unsigned long)(-(v + 1)) + 1; }
    else u = (unsigned long)v;
    if (!u) { sputc('0'); return; }
    while (u && i < 16) { tmp[i++] = '0' + (u % 10); u /= 10; }
    while (i > 0) sputc(tmp[--i]);
}

static void shexdump(const char *tag, const void *p, int len) {
    const unsigned char *b = (const unsigned char *)p;
    int i;
    sputc(' '); sputc('<'); sputs(tag); sputs("> ");
    for (i = 0; i < len; i++) {
        sphex(b[i], 2); sputc(' ');
        if ((i & 15) == 15) { sputc('\n'); sputc(' '); }
    }
    sputc('>'); sputc('\n');
    sflush();
}

static int ptr_ok(const void *p) {
    ulong v = (ulong)p;
    return v > 0x10000 && v < 0xc0000000;
}

static void slog_open(void) {
    extern int open(const char *, int, ...);
    int fd = open("/tmp/utlog.txt", 0101 /*WRONLY|CREAT*/, 0666);
    if (fd >= 0) slog_fd = fd;   /* stays open for process lifetime */
}

/* fd -> path tracking for interesting devices (first 24 chars) */
#define FDMAP_SZ 128
static struct { int fd; char path[24]; } fdmap[FDMAP_SZ];

static void fdmap_add(int fd, const char *path) {
    int i, slot = -1;
    for (i = 0; i < FDMAP_SZ; i++) {
        if (fdmap[i].fd == fd) { slot = i; break; }
        if (fdmap[i].fd == 0 && slot < 0) slot = i;
    }
    if (slot < 0) return;
    fdmap[slot].fd = fd;
    {
        int j;
        for (j = 0; j < 23 && path[j]; j++) fdmap[slot].path[j] = path[j];
        fdmap[slot].path[j] = 0;
    }
}

static const char *fdmap_get(int fd) {
    int i;
    for (i = 0; i < FDMAP_SZ; i++)
        if (fdmap[i].fd == fd) return fdmap[i].path;
    return 0;
}

static int interesting_path(const char *p) {
    /* /dev/... /OAD/... /config/... /mslib/... only */
    return p && p[0] == '/' &&
        (p[1] == 'd' || p[1] == 'O' || p[1] == 'c' || p[1] == 'm');
}

/* ================= libc boundary interposers ================= */

static int (*real_open)(const char *, int, int);
static int (*real_open64)(const char *, int, int);
static int (*real_openat)(int, const char *, int, int);
static int (*real_openat64)(int, const char *, int, int);
static int (*real_ioctl)(int, ulong, void *);
static void *(*real_mmap)(void *, ulong, int, int, int, long);
static int (*real_close)(int);

static void resolve_libc(void) {
    static int done;
    if (done) return;
    done = 1;
    real_open     = (int(*)(const char*,int,int))       dlsym(RTLD_NEXT, "open");
    real_open64   = (int(*)(const char*,int,int))       dlsym(RTLD_NEXT, "open64");
    real_openat   = (int(*)(int,const char*,int,int))   dlsym(RTLD_NEXT, "openat");
    real_openat64 = (int(*)(int,const char*,int,int))   dlsym(RTLD_NEXT, "openat64");
    real_ioctl    = (int(*)(int,ulong,void*))           dlsym(RTLD_NEXT, "ioctl");
    real_mmap     = (void*(*)(void*,ulong,int,int,int,long)) dlsym(RTLD_NEXT, "mmap");
    real_close    = (int(*)(int))                       dlsym(RTLD_NEXT, "close");
}

/* open/openat with proper varargs forwarding */
int open(const char *path, int flags, ...) {
    __builtin_va_list ap;
    int mode = 0, fd;
    __builtin_va_start(ap, flags);
    if (flags & 0100) mode = __builtin_va_arg(ap, int);
    __builtin_va_end(ap);
    resolve_libc();
    fd = real_open(path, flags, mode);
    if (slog_fd >= 0 && fd >= 0 && interesting_path(path)) {
        sputc('T'); sputs("open "); sputs(path); sputs(" -> ");
        sphex((ulong)fd, 8); sputc('\n'); sflush();
        fdmap_add(fd, path);
    }
    return fd;
}

int open64(const char *path, int flags, ...) {
    __builtin_va_list ap;
    int mode = 0, fd;
    __builtin_va_start(ap, flags);
    if (flags & 0100) mode = __builtin_va_arg(ap, int);
    __builtin_va_end(ap);
    resolve_libc();
    fd = real_open64 ? real_open64(path, flags, mode) : real_open(path, flags, mode);
    if (slog_fd >= 0 && fd >= 0 && interesting_path(path)) {
        sputs("Topen64 "); sputs(path); sputs(" -> "); sphex((ulong)fd, 8); sputc('\n'); sflush();
        fdmap_add(fd, path);
    }
    return fd;
}

int openat(int dfd, const char *path, int flags, ...) {
    __builtin_va_list ap;
    int mode = 0, fd;
    __builtin_va_start(ap, flags);
    if (flags & 0100) mode = __builtin_va_arg(ap, int);
    __builtin_va_end(ap);
    resolve_libc();
    fd = real_openat(dfd, path, flags, mode);
    if (slog_fd >= 0 && fd >= 0 && interesting_path(path)) {
        sputs("Topenat "); sputs(path); sputs(" -> "); sphex((ulong)fd, 8); sputc('\n'); sflush();
        fdmap_add(fd, path);
    }
    return fd;
}

int openat64(int dfd, const char *path, int flags, ...) {
    __builtin_va_list ap;
    int mode = 0, fd;
    __builtin_va_start(ap, flags);
    if (flags & 0100) mode = __builtin_va_arg(ap, int);
    __builtin_va_end(ap);
    resolve_libc();
    fd = real_openat64 ? real_openat64(dfd, path, flags, mode)
                       : real_openat(dfd, path, flags, mode);
    if (slog_fd >= 0 && fd >= 0 && interesting_path(path)) {
        sputs("Topenat64 "); sputs(path); sputs(" -> "); sphex((ulong)fd, 8); sputc('\n'); sflush();
        fdmap_add(fd, path);
    }
    return fd;
}

int close(int fd) {
    resolve_libc();
    if (slog_fd >= 0 && fd >= 0 && fd != slog_fd) {
        const char *p = fdmap_get(fd);
        if (p) {
            sputs("Tclose "); sputs(p); sputc('\n');
            /* clear slot */
            int i;
            for (i = 0; i < FDMAP_SZ; i++) if (fdmap[i].fd == fd) { fdmap[i].fd = 0; break; }
            sflush();
        }
    }
    return real_close(fd);
}

void *mmap(void *addr, ulong len, int prot, int flags, int fd, long off) {
    resolve_libc();
    void *r = real_mmap(addr, len, prot, flags, fd, off);
    if (slog_fd >= 0 && fd >= 0 && fdmap_get(fd)) {
        sputc('M'); sputs(" mmap "); sputs(fdmap_get(fd));
        sputs(" len="); sphex(len, 8); sputs(" -> "); sphex((ulong)r, 8); sputc('\n');
        sflush();
    }
    return r;
}

/* ioctl: full detail on UtopiaIoctl req, summary on tracked fds */
int ioctl(int fd, ulong req, void *arg) {
    resolve_libc();
    int ret;
    const char *path = (slog_fd >= 0) ? fdmap_get(fd) : 0;

    if (path && req == 0xc0085503UL && ptr_ok(arg)) {
        /* UtopiaIoctl packs {u32 cmd; u32 param_ptr} on stack */
        u32 *hdr = (u32 *)arg;
        u32 cmd = hdr[0];
        u32 pptr = hdr[1];
        sputc('K'); sputs(" "); sputs(path);
        sputs(" cmd="); sphex(cmd, 8); sputs(" parg="); sphex(pptr, 8); sputc('\n');
        sflush();
        if (ptr_ok((void *)pptr)) shexdump("in ", (void *)pptr, 48);
        ret = real_ioctl(fd, req, arg);
        if (ptr_ok((void *)pptr)) shexdump("out", (void *)pptr, 48);
        sputc('K'); sputs(" ret="); spdec(ret); sputc('\n'); sflush();
        return ret;
    }

    if (path) {
        sputc('i'); sputs(" "); sputs(path); sputs(" req="); sphex(req, 8);
        if (ptr_ok(arg)) shexdump("arg", arg, 24); else { sputc('\n'); sflush(); }
    }

    ret = real_ioctl(fd, req, arg);

    if (path) { sputs("  ret="); spdec(ret); sputc('\n'); sflush(); }
    return ret;
}

/* ================= Utopia API interposers ================= */

#define WRAP1(name) \
    static void *real_##name; \
    long name(u32 a0, u32 a1, u32 a2, u32 a3) { \
        long (*fn)(u32,u32,u32,u32); long ret; \
        if (!real_##name) real_##name = dlsym(RTLD_NEXT, #name); \
        if (slog_fd >= 0) { \
            sputs("U "); sputs(#name); sputc(' '); \
            sphex(a0,8); sputc(' '); sphex(a1,8); sputc(' '); \
            sphex(a2,8); sputc(' '); sphex(a3,8); sputc('\n'); \
            sflush(); \
        } \
        if (!real_##name) return -1; \
        fn = (long(*)(u32,u32,u32,u32))real_##name; \
        ret = fn(a0,a1,a2,a3); \
        if (slog_fd >= 0) { sputs("  ret="); sphex((ulong)ret,8); sputc('\n'); sflush(); } \
        return ret; \
    }

/* Utopia core */
WRAP1(UtopiaInit)
WRAP1(UtopiaOpen)
WRAP1(UtopiaClose)
WRAP1(UtopiaInstanceCreate)
WRAP1(UtopiaInstanceDelete)
WRAP1(UtopiaInstanceGetModule)
WRAP1(UtopiaInstanceGetPrivate)
WRAP1(UtopiaModuleCreate)
WRAP1(UtopiaModuleRegister)
WRAP1(UtopiaModuleGetPtr)
WRAP1(UtopiaModuleAddResourceStart)
WRAP1(UtopiaModuleAddResourceEnd)
WRAP1(UtopiaModuleSetupFunctionPtr)
WRAP1(UtopiaResourceCreate)
WRAP1(UtopiaResourceRegister)
WRAP1(UtopiaResourceGetPrivate)
WRAP1(UtopiaResourceObtain)
WRAP1(UtopiaResourceTryObtain)
WRAP1(UtopiaResourceRelease)
WRAP1(UtopiaIoctl)
WRAP1(UtopiaSHMInit)
WRAP1(UtopiaSHMExit)

/* module registration / open */
WRAP1(PNLRegisterToUtopia)
WRAP1(XCRegisterToUtopia)
WRAP1(GOPRegisterToUtopia)
WRAP1(GFXRegisterToUtopia)
WRAP1(PNLOpen)
WRAP1(XCOpen)
WRAP1(GOPOpen)
WRAP1(GFXOpen)

/* MsOS init/shm + sync primitives */
WRAP1(MsOS_Init)
WRAP1(MsOS_SHM_Init)
WRAP1(MsOS_SHM_Exit)
WRAP1(MsOS_ObtainMutex)
WRAP1(MsOS_ReleaseMutex)
WRAP1(MsOS_CreateMutex)
WRAP1(MsOS_DeleteMutex)
WRAP1(MsOS_GetSystemTime)

/* PNL/XC/GOP/GFX API - init-path functions (verify <=4 params before adding more) */
WRAP1(MApi_PNL_Init)
WRAP1(MApi_PNL_Init_U2)
WRAP1(MApi_PNL_GetDstInfo)
WRAP1(MApi_PNL_GetStatusEx)
WRAP1(MApi_PNL_GetOutputInterlaceTiming)
WRAP1(MApi_PNL_SetOutputInterlaceTiming)
WRAP1(MApi_PNL_Get_TCON_Capability)
WRAP1(MApi_PNL_GetOSDHWTraining_Status)
WRAP1(MApi_PNL_CalExtLPLLSETbyDClk)
WRAP1(MApi_PNL_SetExt_LPLL_Type)
WRAP1(MApi_Pnl_Get_LPLL_Type)
WRAP1(MApi_XC_Init)
WRAP1(MApi_XC_Init_U2)
WRAP1(MApi_XC_GetStatus)
WRAP1(MApi_XC_GetMirrorModeTypeEx)
WRAP1(MApi_XC_IsInputSourceDisabled)
WRAP1(MApi_XC_GetCaptureWindow)
WRAP1(MApi_XC_WriteAndFireReginVsyncBlank)
WRAP1(MApi_GOP_Init)
WRAP1(MApi_GOP_GetDstInfo)
WRAP1(MApi_GOP_SetGOPDst)
WRAP1(MApi_GFX_Init)
WRAP1(MDrv_PNL_Init)
WRAP1(MDrv_PNL_GetDstInfo_U2)
WRAP1(MDrv_XC_Init)
WRAP1(MDrv_GOP_Init)

/* ================= constructor ================= */

__attribute__((constructor))
static void utlog_init(void) {
    extern int getpid(void);
    extern int open(const char *, int, ...);
    extern long read(int, void *, ulong);
    char cmdbuf[128];
    int fd, n, i;

    slog_open();
    if (slog_fd < 0) return;

    /* identify the process: /proc/self/cmdline */
    fd = open("/proc/self/cmdline", 0, 0);
    if (fd >= 0) {
        n = read(fd, cmdbuf, sizeof(cmdbuf) - 1);
        if (n > 0) {
            cmdbuf[n] = 0;
            sputs("=== utlog pid="); spdec(getpid()); sputs(" cmd=");
            /* basename of argv[0], args after NUL */
            {
                char *p = cmdbuf, *base = cmdbuf;
                int k;
                for (k = 0; k < n && cmdbuf[k]; k++)
                    if (cmdbuf[k] == '/') base = cmdbuf + k + 1;
                for (k = 0; base[k] && k < 40; k++) sputc(base[k]);
                /* skip to last NUL-separated arg tail */
                p = cmdbuf;
                for (k = 0; k < n; k++) if (cmdbuf[k] == 0) p = cmdbuf + k + 1;
                if (p < cmdbuf + n) { sputc(' '); for (k = 0; p[k] && k < 60; k++) sputc(p[k]); }
            }
            sputc('\n');
        }
        extern int close(int);
        close(fd);
    }
    sputs("=== utlog ready\n");
    sflush();
}
