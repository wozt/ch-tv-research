#!/bin/bash
# Build the independent PIP safety-gated prototype for the TV's soft-float ABI.
# No source in this directory links CMA, VDEC, Utopia, XC, or MMPlayerService.
set -euo pipefail

OUT=${1:-pip}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
if [[ "$OUT" != /* ]]; then
  OUT="$ROOT/tools/pip/$OUT"
fi

cd "$ROOT/tools/dfbtest"
"$ROOT/tools/dfbtest/build_sf.sh" "$OUT" \
  "$ROOT/tools/pip/pip.c" \
  "$ROOT/tools/pip/pip_config.c" \
  "$ROOT/tools/pip/video_parser.c" \
  "$ROOT/tools/pip/frame_queue.c" \
  "$ROOT/tools/pip/vdec_backend.c" \
  "$ROOT/tools/pip/vdec_output.c" \
  "$ROOT/tools/pip/vdec_init_wire.c" \
  "$ROOT/tools/pip/renderer_dfb.c" \
  "$ROOT/tools/pip/renderer_egl.c" \
  "$ROOT/tools/pip/gpu_test.c" \
  "$ROOT/tools/pip/yuv_rgb.c" \
  "$ROOT/tools/pip/diagnostics.c" \
  -Wl,-rpath,/mslib/utopia \
  -Wl,-rpath-link,"$ROOT/analysis/video_decoding/vdec" \
  -Wl,--no-as-needed -lgcc_s -Wl,--as-needed \
  -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lEGL -lGLESv2 -lz -ldl -lpthread -lrt
