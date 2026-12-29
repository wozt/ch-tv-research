#!/bin/bash
# build.sh - build dlidhold (DLID1 broker) for the CHiQ TV (soft-float armel).
# Usage: ./build.sh [outdir]   (default: ./build)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-$HERE/build}
mkdir -p "$OUT"
cd "$HERE/../dfbtest"
case "$OUT" in /*) ;; *) OUT=$HERE/$OUT;; esac
./build_sf.sh "$OUT/dlidhold" ../dlidhold/dlidhold.c \
    -Wl,-z,now -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 \
    -lpthread -ldl -lrt -lgcc
