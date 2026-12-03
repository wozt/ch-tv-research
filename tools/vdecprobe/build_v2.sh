#!/bin/bash
# build_v2.sh - soft-float build for CHiQ TV, links TV's glibc 2.18 + utopia libs
set -e
OUT=${1:-v2probe}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
VDIR=$ROOT/analysis/video_decoding/vdec
NAPOLI=$ROOT/analysis/sdk/mstar-mboot/MstarCore/bsp/napoli/include
SOFTINC=$BENV/armel-cross/usr/arm-linux-gnueabi/include
CFLAGS="-O2 -mfloat-abi=softfp -D_TIME_BITS=32 -fno-stack-protector \
  -nostdinc -I$SOFTINC -I/usr/arm-linux-gnueabihf/include \
  -I/usr/lib/gcc-cross/arm-linux-gnueabihf/14/include \
  -I/usr/include -I$NAPOLI -I$ROOT/analysis/sdk/mstar-mboot/MstarCore/bsp/muji/include"
arm-linux-gnueabihf-gcc $CFLAGS -c "$(dirname "$0")/v2probe.c" -o /tmp/v2p_main.o
printf '.global _start\n_start:\n mov r0, sp\n bl tv_start\n' > /tmp/v2p_start.s
arm-linux-gnueabihf-gcc -c /tmp/v2p_start.s -o /tmp/v2p_start.o
arm-linux-gnueabihf-gcc $CFLAGS -c "$ROOT/tools/dfbtest/tvstart.c" -o /tmp/v2p_tvstart.o
arm-linux-gnueabihf-gcc -nostdlib -Wl,--allow-shlib-undefined -o "$OUT" /tmp/v2p_main.o /tmp/v2p_tvstart.o /tmp/v2p_start.o \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3 \
  -Wl,-rpath,/mslib/utopia -Wl,-rpath,/mslib \
  -Wl,-rpath-link,$BENV/mslib -Wl,-rpath-link,$BENV/mslib/utopia \
  -Wl,-rpath-link,$BENV/rfs/root/lib -Wl,-rpath-link,$VDIR \
  -L$VDIR -L$BENV/mslib/utopia -L$BENV/mslib -L$BENV/rfs/root/lib \
  -lapiVDEC -lapiDMX -lapiJPEG -lapiMBX -ldrvIPAUTH -ldrvSYS -lMsOS -llinux -lpthread -lrt -ldl \
  -lgcc \
  $BENV/rfs/root/lib/ld-2.18.so \
  $BENV/rfs/root/lib/libm-2.18.so \
  $BENV/rfs/root/lib/libc-2.18.so
echo "built $OUT"
