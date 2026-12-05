#!/bin/bash
# build_getvol.sh - soft-float build for CHiQ TV, links /mslib/libsqlite3.so
set -e
OUT=${1:-getvol}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SQLIB="$ROOT/analysis/oad_deploy/mslib"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/getvol.c" -o /tmp/gv_getvol.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/gv_start.s
arm-linux-gnueabihf-gcc -c /tmp/gv_start.s -o /tmp/gv_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/gv_main.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -o "$OUT" /tmp/gv_getvol.o /tmp/gv_main.o /tmp/gv_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib \
  -Wl,-rpath-link,$SQLIB -Wl,-rpath-link,$BENV/rfs/root/lib \
  -L$SQLIB -L$BENV/rfs/root/lib \
  -lsqlite3 -ldl -lpthread \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
