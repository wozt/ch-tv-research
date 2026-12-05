#!/bin/bash
set -e
OUT=${1:-mempatch}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include"
arm-linux-gnueabihf-gcc $CFLAGS "$(dirname "$0")/mempatch.c" -o /tmp/mempatch.o -c
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/mempatch_start.s
arm-linux-gnueabihf-gcc -c /tmp/mempatch_start.s -o /tmp/mempatch_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/mempatch_tvstart.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -Wl,--export-dynamic -o "$OUT" \
  /tmp/mempatch.o /tmp/mempatch_tvstart.o /tmp/mempatch_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib -Wl,-rpath,/config \
  -L$BENV/rfs/root/lib \
  -ldl -lpthread -lrt -lm \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
