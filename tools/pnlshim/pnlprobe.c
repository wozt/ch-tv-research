/* pnlprobe - call REAL libapiPNL.so.orig getters and dump output buffers.
 * Goal: learn the DstInfo/StatusEx struct layouts that the zero-stub shim
 * currently leaves as garbage. Run on TV custom rootfs with timeout.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

static void dump(const char *name, unsigned char *b, int n)
{
    int i, nz = 0;
    for (i = 0; i < n; i++) if (b[i]) nz = 1;
    printf("--- %s (%s)\n", name, nz ? "CHANGED" : "all-zero");
    if (!nz) return;
    for (i = 0; i < n; i += 16) {
        int j;
        printf("%04x: ", i);
        for (j = 0; j < 16 && i + j < n; j++) printf("%02x ", b[i + j]);
        printf(" |");
        for (j = 0; j < 16 && i + j < n; j++)
            printf("%c", (b[i + j] >= 32 && b[i + j] < 127) ? b[i + j] : '.');
        printf("|\n");
    }
    fflush(stdout);
}

typedef int (*fn2)(void *, void *);
typedef int (*fn1)(void *);

static void try2(void *h, const char *sym)
{
    void *bufA = calloc(1, 2048), *bufB = calloc(1, 2048);
    fn2 f = (fn2)dlsym(h, sym);
    int r;
    if (!f) { printf("%-40s MISSING\n", sym); return; }
    printf("%-40s calling f(bufA,bufB)...\n", sym); fflush(stdout);
    r = f(bufA, bufB);
    printf("%-40s ret=%d\n", sym, r); fflush(stdout);
    {
        char nm[300];
        snprintf(nm, sizeof nm, "%s[A]", sym); dump(nm, bufA, 256);
        snprintf(nm, sizeof nm, "%s[B]", sym); dump(nm, bufB, 256);
    }
    free(bufA); free(bufB);
}

int main(void)
{
    void *dep = dlopen("/mslib/utopia/libMsOS.so", RTLD_NOW | RTLD_GLOBAL);
    printf("libMsOS: %s\n", dep ? "ok" : dlerror()); fflush(stdout);
    void *h = dlopen("/mslib/utopia/libapiPNL.so.orig", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { printf("dlopen orig failed: %s\n", dlerror()); return 1; }
    printf("orig lib loaded\n"); fflush(stdout);

    /* Try Init first? No - it hung before. Call getters directly. */
    try2(h, "MApi_PNL_GetDstInfo");
    try2(h, "MApi_PNL_GetStatusEx");
    try2(h, "MApi_PNL_GetOutputInterlaceTiming");
    try2(h, "MApi_PNL_Get_TCON_Capability");
    try2(h, "MApi_PNL_GetOSDHWTraining_Status");
    printf("probe done\n");
    return 0;
}
