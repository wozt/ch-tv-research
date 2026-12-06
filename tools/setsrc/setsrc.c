/* setsrc - switch the TV system input source via TvManager binder.
 * Usage: setsrc --get | <source> [b1 b2 b3]   (34 = STORAGE, 25 = HDMI3, ...)
 *
 * TvManager::setInputSource* are STATIC methods: first arg is the source
 * itself, NOT a this pointer. Passing an object pointer was the old bug
 * ("value too high" OSD error).
 *
 * Binder notes: TvManager::connect() registers our ITvManagerClient and
 * the service may call back into it, so we must run a binder threadpool
 * (ProcessState::self()->startThreadPool()) like chicken does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *dlopen(const char *filename, int flags);
extern char *dlerror(void);
extern void *dlsym(void *handle, const char *symbol);

typedef int (*setsrc_t)(int);
typedef int (*setsrc4_t)(int, int, int, int);
typedef int (*getsrc_t)(void);
typedef void *(*ps_self_t)(void);
typedef void (*ps_pool_t)(void *);

static void *sym(void *h, const char *n, const char *what)
{
    void *p = dlsym(h, n);
    fprintf(stderr, "[setsrc] %s: %s\n", what, p ? "ok" : "MISSING");
    return p;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (argc < 2 || argc > 5) {
        fprintf(stderr, "usage: %s --get | <source> [b1 b2 b3]\n", argv[0]);
        return 2;
    }
    int query_only = argc == 2 && !strcmp(argv[1], "--get");
    if (!query_only && !strcmp(argv[1], "--get")) {
        fprintf(stderr, "usage: %s --get | <source> [b1 b2 b3]\n", argv[0]);
        return 2;
    }
    int src = argc > 1 && !query_only ? atoi(argv[1]) : 34;
    int b1 = argc > 2 ? atoi(argv[2]) : 1;
    int b2 = argc > 3 ? atoi(argv[3]) : 0;
    int b3 = argc > 4 ? atoi(argv[4]) : 0;
    fprintf(stderr, "[setsrc] start %s src=%d flags=%d,%d,%d\n",
            query_only ? "query" : "set", src, b1, b2, b3);

    void *hmd = dlopen("libmdroid.so", 2 | 0x100);
    fprintf(stderr, "[setsrc] libmdroid: %s\n", hmd ? "ok" : dlerror());

    /* binder runtime: ProcessState::self() then startThreadPool() */
    ps_self_t ps_self = (ps_self_t)sym(hmd, "_ZN7android12ProcessState4selfEv", "ProcessState::self");
    ps_pool_t ps_pool = (ps_pool_t)sym(hmd, "_ZN7android12ProcessState15startThreadPoolEv", "startThreadPool");
    /* binder threadpool OFF by default: ProcessState::self() crashes in a
     * bare process and the binder calls complete fine without it.
     * Pass "pool" as last arg to attempt it anyway. */
    int want_pool = 0;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "pool")) want_pool = 1;
    if (want_pool && ps_self && ps_pool) {
        void *sp = ps_self();          /* const sp<ProcessState>& -> &sp */
        fprintf(stderr, "[setsrc] ps_self raw=%p\n", sp);
        /* self() may return &sp (sp = ptr-to-ptr) or the ProcessState* directly */
        void *ps = NULL;
        if (sp) {
            void *inner = *(void **)sp;
            fprintf(stderr, "[setsrc] *sp=%p\n", inner);
            /* heuristics: ProcessState objects are heap ptrs; if *sp looks
             * like a pointer use it, else sp itself is the object */
            ps = inner ? inner : sp;
        }
        fprintf(stderr, "[setsrc] ProcessState=%p\n", ps);
        if (ps)
            ps_pool(ps);
        fprintf(stderr, "[setsrc] threadpool started\n");
    }

    if (!dlopen("libtvoscommon.so", 2 | 0x100))
        fprintf(stderr, "[setsrc] warn libtvoscommon: %s\n", dlerror());
    void *h = dlopen("libtvmanager.so", 2 | 0x100);
    fprintf(stderr, "[setsrc] libtvmanager: %s\n", h ? "ok" : dlerror());
    if (!h)
        return 1;

    getsrc_t getsrc = (getsrc_t)dlsym(h, "_ZN9TvManager21getCurrentInputSourceEv");
    setsrc4_t setsrc4 = (setsrc4_t)dlsym(h, "_ZN9TvManager14setInputSourceEibbb");
    setsrc_t setsrc1 = (setsrc_t)dlsym(h, "_ZN9TvManager14setInputSourceEi");
    typedef int (*lock_t)(int, unsigned int);
    lock_t lockfn = (lock_t)dlsym(h, "_ZN9TvManager18setInputSourceLockEbj");
    typedef int (*getlock_t)(unsigned int);
    getlock_t getlock = (getlock_t)dlsym(h, "_ZN9TvManager18getInputSourceLockEj");
    fprintf(stderr, "[setsrc] setInputSource(4arg): %s  setInputSource(1arg): %s lock: %s getlock: %s\n",
            setsrc4 ? "ok" : "MISSING", setsrc1 ? "ok" : "MISSING",
            lockfn ? "ok" : "MISSING", getlock ? "ok" : "MISSING");

    /* "setsrc unlock" - reset the input source lock (may wedge media items) */
    if (argc > 1 && !strcmp(argv[1], "unlock")) {
        typedef int (*reset_t)(void);
        reset_t rst = (reset_t)dlsym(h, "_ZN9TvManager20resetInputSourceLockEv");
        fprintf(stderr, "[setsrc] resetInputSourceLock: %s\n", rst ? "ok" : "MISSING");
        if (rst)
            fprintf(stderr, "[setsrc] reset -> %d\n", rst());
        if (getlock)
            fprintf(stderr, "[setsrc] getInputSourceLock(34) -> %d\n", getlock(34));
        return 0;
    }

    /* "setsrc lock <src> <0|1>" - input source lock so chicken cannot
     * revert the source back to its UI source */
    if (argc > 1 && !strcmp(argv[1], "lock")) {
            int lsrc = argc > 2 ? atoi(argv[2]) : 34;
            int lval = argc > 3 ? atoi(argv[3]) : 1;
            if (lockfn) {
                int lr = lockfn(lval, (unsigned int)lsrc);
                fprintf(stderr, "[setsrc] setInputSourceLock(%d,%d) -> %d\n", lval, lsrc, lr);
            }
            if (getlock)
                fprintf(stderr, "[setsrc] getInputSourceLock(%d) -> %d\n", lsrc, getlock((unsigned int)lsrc));
            return 0;
    }

    if (getsrc) {
        int cur = getsrc();
        fprintf(stderr, "[setsrc] current input source: %d\n", cur);
    }

    if (query_only)
        return 0;

    int ret;
    if (setsrc4) {
        ret = setsrc4(src, b1, b2, b3);
        fprintf(stderr, "[setsrc] setInputSource4(%d,%d,%d,%d) -> %d\n", src, b1, b2, b3, ret);
    } else if (setsrc1) {
        ret = setsrc1(src);
        fprintf(stderr, "[setsrc] setInputSource(%d) -> %d\n", src, ret);
    } else {
        fprintf(stderr, "[setsrc] no setInputSource symbol\n");
        return 1;
    }

    if (getsrc) {
        int cur = getsrc();
        fprintf(stderr, "[setsrc] input source now: %d\n", cur);
    }
    return ret ? 1 : 0;
}
