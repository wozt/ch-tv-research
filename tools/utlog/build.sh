#!/bin/sh
# Build utlog.so - Utopia call-sequence logger.
# -mfloat-abi=soft -nostdlib REQUIRED: the TV's ld.so (glibc 2.18)
# rejects hard-float-flagged shared objects ("internal error").
cd "$(dirname "$0")"
arm-linux-gnueabihf-gcc -shared -fPIC -mfloat-abi=soft -nostdlib \
    -Wl,-soname,utlog.so -o utlog.so utlog.c
