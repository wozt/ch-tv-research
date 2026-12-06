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
#include <errno.h>
#include <limits.h>

extern void *dlopen(const char *filename, int flags);
extern char *dlerror(void);
extern void *dlsym(void *handle, const char *symbol);

typedef int (*setsrc_t)(int);
typedef int (*setsrc4_t)(int, int, int, int);
typedef int (*getsrc_t)(void);

static int parse_int(const char *text, int minimum, int maximum, int *value)
{
    char *end;
    long parsed;

    if (!text || !*text || !value)
        return -1;
    errno = 0;
    parsed = strtol(text, &end, 10);
    if (errno == ERANGE || end == text || *end || parsed < minimum || parsed > maximum ||
        parsed < INT_MIN || parsed > INT_MAX)
        return -1;
    *value = (int)parsed;
    return 0;
}

static int valid_source(int source)
{
    /* Only source IDs whose use is documented in this project are permitted. */
    return source == 25 || source == 34;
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
    int src;
    int b1 = 1;
    int b2 = 0;
    int b3 = 0;

    if (!query_only && !strcmp(argv[1], "--get")) {
        fprintf(stderr, "usage: %s --get | <source> [b1 b2 b3]\n", argv[0]);
        return 2;
    }
    if (!query_only && (parse_int(argv[1], 0, INT_MAX, &src) || !valid_source(src) ||
        (argc > 2 && parse_int(argv[2], 0, 1, &b1)) ||
        (argc > 3 && parse_int(argv[3], 0, 1, &b2)) ||
        (argc > 4 && parse_int(argv[4], 0, 1, &b3)))) {
        fprintf(stderr, "[setsrc] invalid source or boolean flag; no source change was attempted\n");
        return 2;
    }
    if (query_only)
        src = 0;
    fprintf(stderr, "[setsrc] start %s src=%d flags=%d,%d,%d\n",
            query_only ? "query" : "set", src, b1, b2, b3);

    void *hmd = dlopen("libmdroid.so", 2 | 0x100);
    fprintf(stderr, "[setsrc] libmdroid: %s\n", hmd ? "ok" : dlerror());

    if (!dlopen("libtvoscommon.so", 2 | 0x100))
        fprintf(stderr, "[setsrc] warn libtvoscommon: %s\n", dlerror());
    void *h = dlopen("libtvmanager.so", 2 | 0x100);
    fprintf(stderr, "[setsrc] libtvmanager: %s\n", h ? "ok" : dlerror());
    if (!h)
        return 1;

    getsrc_t getsrc = (getsrc_t)dlsym(h, "_ZN9TvManager21getCurrentInputSourceEv");
    setsrc4_t setsrc4 = (setsrc4_t)dlsym(h, "_ZN9TvManager14setInputSourceEibbb");
    setsrc_t setsrc1 = (setsrc_t)dlsym(h, "_ZN9TvManager14setInputSourceEi");
    fprintf(stderr, "[setsrc] setInputSource(4arg): %s  setInputSource(1arg): %s\n",
            setsrc4 ? "ok" : "MISSING", setsrc1 ? "ok" : "MISSING");

    if (getsrc) {
        int cur = getsrc();
        fprintf(stderr, "[setsrc] current input source: %d\n", cur);
    }

    if (query_only) {
        if (!getsrc) {
            fprintf(stderr, "[setsrc] current-source getter is unavailable\n");
            return 1;
        }
        return 0;
    }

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
