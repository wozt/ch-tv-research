#!/bin/bash
set -euo pipefail

OUT=${1:-pipplay}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
if [[ "$OUT" != /* ]]; then
  OUT="$ROOT/tools/pip/$OUT"
fi

cd "$ROOT/tools/dfbtest"
"$ROOT/tools/dfbtest/build_sf.sh" "$OUT" \
  "$ROOT/tools/pip/pipplay.c" \
  "$ROOT/tools/pip/audio_alsa.c" \
  "$ROOT/tools/pip/pip_config.c" \
  "$ROOT/tools/pip/renderer_dfb.c" \
  "$ROOT/tools/pip/renderer_egl.c" \
  "$ROOT/tools/pip/diagnostics.c" \
  -Wl,-rpath,/mslib/utopia \
  -Wl,-rpath-link,"$ROOT/analysis/video_decoding/vdec" \
  -Wl,--no-as-needed -lgcc_s -Wl,--as-needed \
  -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lEGL -lGLESv2 -lz -ldl -lpthread -lrt
