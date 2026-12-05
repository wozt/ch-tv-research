#!/bin/bash
# soft-float (armel) build for CHiQ TV — dlopen-based, links TV glibc 2.18.
set -e
OUT=${1:-pipprobe}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/pipprobe.c" -o /tmp/pipprobe_main.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/pipprobe_start.s
arm-linux-gnueabihf-gcc -c /tmp/pipprobe_start.s -o /tmp/pipprobe_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/pipprobe_tvstart.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -Wl,--export-dynamic -o "$OUT" \
  /tmp/pipprobe_main.o /tmp/pipprobe_tvstart.o /tmp/pipprobe_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib -Wl,-rpath,/mslib/utopia -Wl,-rpath,/config \
  -L$BENV/rfs/root/lib \
  -Wl,--no-as-needed -ldl -lpthread -lrt -lm -Wl,--as-needed \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
