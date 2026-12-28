#!/bin/bash
set -euo pipefail
out=$(realpath "${1:?usage: build_fhd_ge.sh EXISTING_OUTPUT_DIRECTORY}")
[[ -d "$out" ]]
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root/tools/dfbtest"
libs=(-Wl,-rpath,/mslib/utopia -Wl,-rpath-link,"$root/analysis/video_decoding/vdec"
      -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lpthread -ldl -lrt -lgcc)
./build_sf.sh "$out/ge-bench" ../pip/ge_bench.c "${libs[@]}"
./build_sf.sh "$out/omx-fhd" ../pip/fhd_probe.c ../pip/fhd_ge.c ../pip/fhd_csc.c \
    ../pip/renderer_dfb.c ../pip/renderer_egl.c ../pip/diagnostics.c \
    -Wl,--export-dynamic-symbol=MsVdec_DetileYUV_Neon -Wl,-z,now \
    -Wl,--no-as-needed -lgcc_s -Wl,--as-needed -lEGL -lGLESv2 "${libs[@]}"
# pcmplay: raw s16le stdin -> ALSA via audio_alsa.c (deployed next to omx-fhd).
./build_sf.sh "$out/pcmplay" ../pip/pcmplay.c ../pip/audio_alsa.c \
    ../pip/diagnostics.c -Wl,--no-as-needed -lgcc_s -Wl,--as-needed \
    -lpthread -lm
