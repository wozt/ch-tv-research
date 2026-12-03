#!/bin/bash
# build.sh - soft-float build for CHiQ TV (same recipe as dfbtest/build_sf.sh
# but without DirectFB). Links against the TV's own libasound in .buildenv/mslib.
set -e
OUT=${1:-audiotest}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include -I/usr/include/alsa"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/audiotest.c" -o /tmp/at_audiotest.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/at_start.s
arm-linux-gnueabihf-gcc -c /tmp/at_start.s -o /tmp/at_start.o
# entry point shim: same as dfbtest/tvstart.c (parses the initial stack)
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/at_main.o
arm-linux-gnueabihf-gcc -nostdlib -o "$OUT" /tmp/at_audiotest.o /tmp/at_main.o /tmp/at_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib \
  -Wl,-rpath-link,$BENV/mslib -Wl,-rpath-link,$BENV/rfs/root/lib \
  -L$BENV/mslib -L$BENV/rfs/root/lib \
  -lasound -lm -ldl -lpthread -lrt \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
