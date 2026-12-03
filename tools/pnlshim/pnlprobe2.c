/* pnlprobe2 - run on STOCK: call real MApi_PNL_GetDstInfo, dump 26-byte struct.
 * Also try GetStatusEx / GetOutputInterlaceTiming / Get_TCON_Capability.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

static void dump(const char *name, unsigned char *b, int n)
{
    int i;
    printf("--- %s\n", name);
    for (i = 0; i < n; i += 16) {
        int j;
        printf("%04x: ", i);
        for (j = 0; j < 16 && i + j < n; j++) printf("%02x ", b[i + j]);
        printf(" |");
        for (j = 0; j < 16 && i + j < n; j++)
            printf("%c", (b[i + j] >= 32 && b[i + j] < 127) ? b[i + j] : '.');
        printf("|\n");
    }
    /* u32 view */
    printf("u32:");
    for (i = 0; i + 4 <= n; i += 4) printf(" [%d]=%d(0x%x)", i/4, *(unsigned*)(b+i), *(unsigned*)(b+i));
    printf("\n");
    fflush(stdout);
}

typedef int (*fn2)(void *, void *);

static void try2(void *h, const char *sym, int swap)
{
    unsigned char *buf = calloc(1, 256);
    fn2 f = (fn2)dlsym(h, sym);
    int r;
    if (!f) { printf("%-40s MISSING\n", sym); return; }
    printf("%-40s swap=%d calling...\n", sym, swap); fflush(stdout);
    r = swap ? f(buf, NULL) : f(NULL, buf);
    printf("%-40s ret=%d\n", sym, r); fflush(stdout);
    dump(sym, buf, 64);
    free(buf);
}

int main(void)
{
    void *dep = dlopen("/mslib/utopia/liblinux.so", RTLD_LAZY | RTLD_GLOBAL);
    printf("liblinux: %s\n", dep ? "ok" : dlerror()); fflush(stdout);
    void *h = dlopen("/mslib/utopia/libapiPNL.so", RTLD_LAZY | RTLD_GLOBAL);
    if (!h) { printf("dlopen failed: %s\n", dlerror()); return 1; }
    printf("lib loaded\n"); fflush(stdout);
    try2(h, "MApi_PNL_GetDstInfo", 0);
    try2(h, "MApi_PNL_GetStatusEx", 0);
    try2(h, "MApi_PNL_GetOutputInterlaceTiming", 0);
    try2(h, "MApi_PNL_Get_TCON_Capability", 0);
    printf("probe done\n"); fflush(stdout);
    return 0;
}
