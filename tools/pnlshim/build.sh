#!/bin/sh
# Build the PNL shim. -mfloat-abi=soft -nostdlib REQUIRED:
# the TV's ld.so (glibc 2.18) rejects hard-float-flagged shared libs
# with "internal error".
cd "$(dirname "$0")"
arm-linux-gnueabihf-gcc -shared -fPIC -mfloat-abi=soft -nostdlib \
    -Wl,-soname,libapiPNL.so -o libapiPNL.so pnlshim.c
