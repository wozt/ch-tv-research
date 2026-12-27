#!/bin/bash
# Build the three local executables, not the vendor libraries or ffremux.
set -euo pipefail
out=$(realpath "${1:?usage: build_hardware_player.sh EXISTING_OUTPUT_DIRECTORY}")
[[ -d "$out" ]]
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root/tools/dfbtest"
./build_sf.sh "$out/omx-inst" ../pip/omxprobe.c -Wl,-z,now -lpthread -ldl -lgcc
../pip/build_pipplay.sh "$out/pipplay-fast"
for exe in "$out/omx-inst" "$out/pipplay-fast"; do
    deps=$(LC_ALL=C arm-linux-gnueabihf-readelf -d "$exe" | awk '/NEEDED/ {print $NF}')
    if [[ "$deps" != *"[libc.so.6]"* || "$deps" == *"[ld-linux.so.3]"*"[libc.so.6]"* ]]; then
        echo "Unsafe allocator lookup order in $exe: $deps" >&2
        exit 1
    fi
done
arm-linux-gnueabihf-gcc -O2 -static -s -Wall ../pip/tvmp4mux.c -o "$out/mux-inst"
