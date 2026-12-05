#!/bin/bash
# soft-float (armel) build for CHiQ TV - links TV glibc 2.18 + GStreamer 0.10
# + DirectFB 1.4. Based on tools/mdmpplay/build.sh.
set -e
OUT=${1:-dfbplay}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
GSTLIB="$ROOT/analysis/video_decoding/mmplayer/gstlib"
DFBINC="$BENV/DirectFB-1.4.3/include"
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include -I$DFBINC -I$BENV/DirectFB-1.4.3/lib"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/dfbplay.c" -o /tmp/dfbplay_main.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/dfbplay_start.s
arm-linux-gnueabihf-gcc -c /tmp/dfbplay_start.s -o /tmp/dfbplay_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/dfbplay_tvstart.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -Wl,--export-dynamic -o "$OUT" \
  /tmp/dfbplay_main.o /tmp/dfbplay_tvstart.o /tmp/dfbplay_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib -Wl,-rpath,/mslib/utopia -Wl,-rpath,/mslib/gstreamer-0.10 -Wl,-rpath,/config \
  -Wl,-rpath-link,$GSTLIB -Wl,-rpath-link,$BENV/mslib -Wl,-rpath-link,$BENV/rfs/root/lib \
  -L$GSTLIB \
  $GSTLIB/libgstreamer-0.10.so.0 $GSTLIB/libgobject-2.0.so.0 $GSTLIB/libglib-2.0.so.0 \
  -L$BENV/mslib \
  -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 \
  -L$BENV/rfs/root/lib \
  -ldl -lpthread -lrt -lm \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
