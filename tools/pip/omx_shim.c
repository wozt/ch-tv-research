/* Small compatibility shims for the self-spawned OMX probe.
 * Keep this library dependency-free: it is preloaded only in our process. */

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int IsSupportDIPMFDec(void)
{
    /* The probe decodes through the ordinary VDEC path and deliberately does
       not initialise XC/display state. Absence of DIPMF decoding support is
       the conservative answer and matches the stock behavior when no XC
       instance exists. */
    return 0;
}

/* Undefined in the vendor libs but never called at runtime: lazy binding used
   to hide it. LD_BIND_NOW needs a definition, so provide a harmless stub. */
int ServiceGetEnv_stub(void) __asm__("_Z13ServiceGetEnvN7android7String8ERS0_");
int ServiceGetEnv_stub(void) { return 0; }
int ServiceSetEnv_stub(void) __asm__("_Z13ServiceSetEnvN7android7String8ES0_");
int ServiceSetEnv_stub(void) { return 0; }
int ServiceGetEnv2_stub(void) __asm__("_Z13ServiceGetEnvN7android7String8E");
int ServiceGetEnv2_stub(void) { return 0; }
int ServiceSaveEnv_stub(void) __asm__("_Z14ServiceSaveEnvv");
int ServiceSaveEnv_stub(void) { return 0; }
int ServiceAddBootArgs_stub(void) __asm__("_Z18ServiceAddBootArgsN7android7String8ES0_");
int ServiceAddBootArgs_stub(void) { return 0; }
int ServiceDelBootArgs_stub(void) __asm__("_Z18ServiceDelBootArgsN7android7String8E");
int ServiceDelBootArgs_stub(void) { return 0; }
int ServiceInitializeEnv_stub(void) __asm__("_Z20ServiceInitializeEnvi");
int ServiceInitializeEnv_stub(void) { return 0; }
int String8_ctor1_stub(void) __asm__("_ZN7android7String8C1EPKc");
int String8_ctor1_stub(void) { return 0; }
int String8_ctor0_stub(void) __asm__("_ZN7android7String8C1Ev");
int String8_ctor0_stub(void) { return 0; }
int String8_dtor_stub(void) __asm__("_ZN7android7String8D1Ev");
int String8_dtor_stub(void) { return 0; }
int APM_RequestToRegisterEnv_stub(void) __asm__("APM_RequestToRegisterEnv");
int APM_RequestToRegisterEnv_stub(void) { return 0; }

/* ------------------------------------------------------------------ */
/* Division-by-zero handler interposition.                             */
/*                                                                     */
/* libgcc's __divsi3/__udivsi3/__aeabi_*divmod/__aeabi_ldivmod all     */
/* handle a zero divisor by preloading a saturation value into r0      */
/* (r0:r1 for 64-bit) and TAIL-BRANCHING to __aeabi_idiv0 /            */
/* __aeabi_ldiv0 (weak aliases of one routine), which raises SIGFPE.   */
/* Because the branch is a tail call, lr at handler entry still        */
/* points at the original division call site - logging it identifies   */
/* exactly who divided by zero.                                        */
/*                                                                     */
/* Returning rv reproduces libgcc's saturation semantics (what the     */
/* previous shim did). GE_IDIV0_RET / GE_LDIV0_RET override the        */
/* fallback value for A/B tests. GE_DIV0_LOG=0 disables logging.       */
/* ------------------------------------------------------------------ */

static int g_idiv0_ret_set;
static int g_idiv0_ret;
static int g_ldiv0_ret_set;
static long long g_ldiv0_ret;
static unsigned g_div0_count;
static int g_div0_log = 1;

__attribute__((constructor)) static void div0_init(void)
{
    const char *e = getenv("GE_IDIV0_RET");
    if (e) { g_idiv0_ret = atoi(e); g_idiv0_ret_set = 1; }
    e = getenv("GE_LDIV0_RET");
    if (e) { g_ldiv0_ret = atoll(e); g_ldiv0_ret_set = 1; }
    e = getenv("GE_DIV0_LOG");
    if (e && e[0] == '0') g_div0_log = 0;
}

static void div0_log(const char *tag, unsigned long long v, void *lr)
{
    char buf[160];
    int len = snprintf(buf, sizeof buf, "DIV0 %s v=%llu(0x%llx) lr=%p cnt=%u\n",
                       tag, v, v, lr, g_div0_count);
    if (len > 0)
        (void)!write(2, buf, (size_t)len);
}

int __aeabi_idiv0(int rv)
{
    g_div0_count++;
    if (g_div0_log && g_div0_count <= 64)
        div0_log("idiv0", (unsigned)rv, __builtin_return_address(0));
    return g_idiv0_ret_set ? g_idiv0_ret : rv;
}

long long __aeabi_ldiv0(long long rv)
{
    g_div0_count++;
    if (g_div0_log && g_div0_count <= 64)
        div0_log("ldiv0", (unsigned long long)rv, __builtin_return_address(0));
    return g_ldiv0_ret_set ? g_ldiv0_ret : rv;
}
