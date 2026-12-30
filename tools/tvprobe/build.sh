#!/bin/bash
# Build the tvprobe helper binaries for the CHiQ TV (Cortex-A5).
# Usage: bash build.sh [tv|host]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
mode=${1:-tv}

cc=("$root/buildenv/pso/cross/ziglang/zig" cc -target arm-linux-musleabi -mcpu=cortex_a5)
flags=(-O2 -static -s)
if [[ $mode == host ]]; then
    cc=(gcc)
    flags=(-O2 -s)
fi

mkdir -p "$root/buildenv/probe/$mode"
for b in tvtemp tvfreq tvgpu; do
    "${cc[@]}" "${flags[@]}" "$here/$b.c" -o "$root/buildenv/probe/$mode/$b"
done
echo "built: $root/buildenv/probe/$mode/{tvtemp,tvfreq,tvgpu}"
