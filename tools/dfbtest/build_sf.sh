#!/bin/bash
# build_sf.sh - build a soft-float (armel/softfp ABI) binary for the CHiQ TV.
# Usage: ./build_sf.sh <out> <src.c> [extra .c ...] [extra -l libs]
# Requires: arm-linux-gnueabihf-gcc and the persistent build env created by
#           setup_build_env.sh under .buildenv/ in the repo root
#           (override with CHIQ_BUILD_ENV).
set -e
OUT=$1; shift
SRCS=()
LIBS=()
for a in "$@"; do
  case "$a" in
    -l*|-Wl*) LIBS+=("$a");;
    *) SRCS+=("$a");;
  esac
done
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O3 -mcpu=cortex-a5 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -flto -ffunction-sections -fdata-sections -funroll-loops \
  ${EXTRA_CFLAGS:-} \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I$BENV/DirectFB-1.4.3/include -I$BENV/DirectFB-1.4.3/lib -I. \
  -I/usr/include/EGL -I/usr/include/GLES2 -I/usr/include/GLES3 -I/usr/include"
OBJS=()
for s in "${SRCS[@]}" tvstart.c; do
  o=/tmp/sf_$(basename "$s" .c).o
  arm-linux-gnueabihf-gcc $CFLAGS -c "$s" -o "$o"
  OBJS+=("$o")
done
# custom _start (see tvstart.c); bypasses missing soft-float crt1.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/sf_start.s
arm-linux-gnueabihf-gcc -c /tmp/sf_start.s -o /tmp/sf_start.o
# Keep libc ahead of ld.so: glibc 2.18's loader exports weak bootstrap
# allocators with the same symbol versions as the application allocator.
arm-linux-gnueabihf-gcc -nostdlib -o "$OUT" "${OBJS[@]}" /tmp/sf_start.o \
  -flto -Wl,--gc-sections -Wl,-O1 ${EXTRA_LDFLAGS:-} \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib \
  -Wl,-rpath-link,$BENV/mslib -Wl,-rpath-link,$BENV/rfs/root/lib \
  -L$BENV/mslib -L$BENV/rfs/root/lib \
  "${LIBS[@]}" \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so \
  $BENV/rfs/root/lib/ld-2.18.so
echo "built $OUT"
