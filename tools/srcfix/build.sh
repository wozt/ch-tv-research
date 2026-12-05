#!/bin/sh
set -e
cd "$(dirname "$0")"
arm-linux-gnueabihf-gcc -shared -fPIC -O2 -nostdlib -o srcfix.so srcfix.c
