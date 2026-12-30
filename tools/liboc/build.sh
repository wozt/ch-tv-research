#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$here/build"

# TV target: static archive with the real implementation.
arm-linux-gnueabihf-gcc -O2 -static -fPIC -DTV_OC -Wall -Wextra \
    -c "$here/oc.c" -o "$here/build/oc_tv.o"
arm-linux-gnueabihf-gcc -O2 -static -s -DTV_OC -I"$here" \
    "$here/demo.c" "$here/build/oc_tv.o" -o "$here/build/ocdemo"
arm-linux-gnueabihf-ar rcs "$here/build/liboc.a" "$here/build/oc_tv.o"

# Host target: stub archive so apps link on dev machines.
gcc -O2 -Wall -Wextra -c "$here/oc.c" -o "$here/build/oc_host.o"
ar rcs "$here/build/liboc_host.a" "$here/build/oc_host.o"

echo "built: build/liboc.a (TV), build/liboc_host.a (host), build/ocdemo"
