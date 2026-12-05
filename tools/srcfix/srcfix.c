/* Minimal LD_PRELOAD shim, no libc dependency (uClibc has no GLIBC_* versions).
 * Forces our process's MSrv_Control current-input-source field (+0x1f8) to
 * MAPI_INPUT_SOURCE_STORAGE(34) so _PT_Display_InitializeDisplayPath passes. */
typedef unsigned int u32;
typedef unsigned long size_t_;
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern long write(int, const void *, size_t_);

static void puts_(const char *s) {
    size_t_ n = 0; while (s[n]) n++;
    write(2, s, n);
}

__attribute__((constructor)) static void srcfix_init(void) {
    void *h = dlopen("/mslib/libmsrv_control.so", 2 /*RTLD_NOW*/ | 0x100 /*GLOBAL*/);
    if (!h) { puts_("srcfix: dlopen failed\n"); return; }
    void *(*gi)(void) = (void *(*)(void))dlsym(h, "_ZN12MSrv_Control11GetInstanceEv");
    if (!gi) { puts_("srcfix: no GetInstance\n"); return; }
    void *o = gi();
    if (o) {
        *(u32 *)((char *)o + 0x1f8) = 34;
        puts_("srcfix: input source <- 34\n");
    } else {
        puts_("srcfix: null instance\n");
    }
}
