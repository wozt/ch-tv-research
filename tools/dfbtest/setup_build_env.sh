#!/bin/bash
# setup_build_env.sh - restore the ARM cross-build environment for the
# CHiQ U43H7L test binaries. Everything lives in the persistent
# .buildenv/ directory inside the repo (NOT /tmp, which gets wiped).
#
# Creates under $ROOT/.buildenv:
#   rfs/root               -> symlink to analysis/rootfs (TV rootfs libs)
#   mslib/                 -> minimal set of TV /mslib shared libs pulled
#                             over SSH (only what the linker needs)
#   DirectFB-1.4.3/        -> REAL DirectFB 1.4.3 sources/headers from
#                             snapshot.debian.org (directfb 1.4.3-1 orig
#                             tarball). DO NOT use the GitHub 1.7 mirror —
#                             those headers compile but the binaries
#                             SEGFAULT on the TV (ABI mismatch).
#   armel-cross/.../include-> soft-float stubs header for build_sf.sh
#
# Requires: analysis/rootfs populated, ssh key ~/.ssh/tv_chiq_key,
#           TV reachable at $TV_HOST (default <DEVICE_IP>).
set -e
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
BENV="${CHIQ_BUILD_ENV:-$ROOT/.buildenv}"
TV_HOST="${TV_HOST:-<DEVICE_IP>}"
KEY="$HOME/.ssh/tv_chiq_key"

echo "[*] build env -> $BENV"
mkdir -p "$BENV"

echo "[*] rfs/root -> analysis/rootfs"
mkdir -p "$BENV/rfs"
ln -sfn "$ROOT/analysis/rootfs" "$BENV/rfs/root"
[ -f "$BENV/rfs/root/lib/libc-2.18.so" ] || { echo "rootfs incomplete"; exit 1; }

echo "[*] mslib (pulling libs from TV)"
mkdir -p "$BENV/mslib" && cd "$BENV/mslib"
for f in libdirectfb-1.4.so.0.2.0 libfusion-1.4.so.0.2.0 \
         libdirect-1.4.so.0.2.0 libMali.so libz.so.1; do
  [ -s "$f" ] || ssh -i "$KEY" -o StrictHostKeyChecking=no \
    "root@$TV_HOST" "cat /mslib/$f" > "$f" 2>/dev/null || rm -f "$f"
done
# dev symlinks expected by -l flags
# NOTE: on the TV /mslib/libEGL.so, libGLESv2.so, libGLESv1_CM.so are all
# symlinks to libMali.so — pull libMali.so and alias every name to it,
# otherwise `ssh cat /mslib/libEGL.so` saves Mali bytes under a misleading
# name and the dev-symlink step produces a broken circular link.
ln -sf libMali.so libEGL.so; ln -sf libMali.so libEGL.so.1
ln -sf libMali.so libGLESv2.so; ln -sf libMali.so libGLESv2.so.2
ln -sf libMali.so libGLESv1_CM.so; ln -sf libMali.so libGLESv1_CM.so.1
ln -sf libdirectfb-1.4.so.0.2.0 libdirectfb-1.4.so.0
ln -sf libdirectfb-1.4.so.0 libdirectfb-1.4.so
ln -sf libdirectfb-1.4.so.0.2.0 libdirectfb.so
ln -sf libfusion-1.4.so.0.2.0 libfusion-1.4.so.0
ln -sf libfusion-1.4.so.0 libfusion-1.4.so
ln -sf libdirect-1.4.so.0.2.0 libdirect-1.4.so.0
ln -sf libdirect-1.4.so.0 libdirect-1.4.so
ln -sf libz.so.1 libz.so
cd "$ROOT"

echo "[*] DirectFB-1.4.3 (real 1.4.3 sources)"
if [ ! -f "$BENV/DirectFB-1.4.3/include/directfb.h" ] || \
   ! grep -q "DIRECTFB_MICRO_VERSION=3" "$BENV/DirectFB-1.4.3/configure.in" 2>/dev/null; then
  TARBALL="$BENV/DirectFB-1.4.3.orig.tar.gz"
  [ -f "$TARBALL" ] || curl -sL --max-time 180 -o "$TARBALL" \
    "https://snapshot.debian.org/archive/debian/20100215T035129Z/pool/main/d/directfb/directfb_1.4.3.orig.tar.gz"
  tar xzf "$TARBALL" -C "$BENV"   # yields $BENV/DirectFB-1.4.3/
fi

# soft-float stub needed by build_sf.sh (features.h pulls gnu/stubs-soft.h)
mkdir -p "$BENV/armel-cross/usr/arm-linux-gnueabi/include/gnu"
[ -f "$BENV/armel-cross/usr/arm-linux-gnueabi/include/gnu/stubs-soft.h" ] || \
  printf '/* minimal soft-float stubs for build_sf.sh */\n#ifndef _STUBS_SOFT_H\n#define _STUBS_SOFT_H\n#endif\n' \
  > "$BENV/armel-cross/usr/arm-linux-gnueabi/include/gnu/stubs-soft.h"

echo "[*] done. Build example (dfbegl2) — MUST use build_sf.sh:"
echo "    cd tools/dfbtest && ./build_sf.sh dfb2_60 dfbegl2.c \\"
echo "      -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lEGL -lGLESv2 -lz \\"
echo "      -ldl -lpthread -lrt"
echo "    WARNING: plain arm-linux-gnueabihf-gcc produces a binary that"
echo "    swaps frames but NEVER updates the scanout (frozen image)."
echo "    Only the soft-float build_sf.sh recipe yields a working mire."
