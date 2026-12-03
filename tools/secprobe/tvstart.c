/* tvstart.c - entry point for soft-float (armel ABI) TV binaries.
 * The TV rootfs is soft-float: libc/libm use the soft-float calling
 * convention (floats in integer registers, VFP for computation = softfp).
 * The host gnueabihf sysroot only ships hard-float crt1.o/crti.o, so we
 * provide our own _start that sets up __environ/__progname then calls
 * main() and exit(). TLS/errno are already set up by ld-linux.so.3.
 * Compile objects with: -mfloat-abi=softfp -nostdlib and link with the
 * TV's own libc/libm (see build_sf.sh). */
#include <stdlib.h>

extern char **__environ;
extern char *__progname;
extern char *__progname_full;
extern int main(int argc, char **argv);

void tv_start(long *sp) {
    int argc = (int)sp[0];
    char **argv = (char **)(sp + 1);
    __environ = argv + argc + 1;
    __progname = argv[0];
    __progname_full = argv[0];
    exit(main(argc, argv));
}
