#!/bin/bash
# build.sh - soft-float build for CHiQ TV, links TV's libapiAUDIO.so
set -e
OUT=${1:-volscan}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/nladump.c" -o /tmp/ah_audhw.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/ah_start.s
arm-linux-gnueabihf-gcc -c /tmp/ah_start.s -o /tmp/ah_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/ah_main.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -o "$OUT" /tmp/ah_audhw.o /tmp/ah_main.o /tmp/ah_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib/utopia -Wl,-rpath,/mslib \
  -Wl,-rpath-link,$BENV/mslib -Wl,-rpath-link,$BENV/mslib/utopia \
  -Wl,-rpath-link,$BENV/rfs/root/lib \
  -L$BENV/mslib/utopia -L$BENV/mslib -L$BENV/rfs/root/lib \
  -lapiAUDIO -lapiXC -lMsOS -lMsFS -ldrvSYS -ldrvIPAUTH -ldrvMMIO -llinux -lpthread -lrt -ldl \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
