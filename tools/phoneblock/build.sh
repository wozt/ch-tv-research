#!/bin/sh
set -e
cd "$(dirname "$0")"
arm-linux-gnueabihf-gcc -O2 -static -s -o phoneblock phoneblock.c
