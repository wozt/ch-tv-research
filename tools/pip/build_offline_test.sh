#!/bin/bash
# Build a host-only test that cannot reach DirectFB or any TV device/API.
set -euo pipefail

OUT=${1:-/tmp/pip-offline-test}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror ${CFLAGS:-} -I"$ROOT/tools/pip" \
  "$ROOT/tools/pip/offline_test.c" \
  "$ROOT/tools/pip/video_parser.c" \
  "$ROOT/tools/pip/frame_queue.c" \
  "$ROOT/tools/pip/gpu_test.c" \
  "$ROOT/tools/pip/gpu_test_stubs.c" \
  "$ROOT/tools/pip/diagnostics.c" \
  "$ROOT/tools/pip/yuv_rgb.c" \
  "$ROOT/tools/pip/vdec_output.c" \
  "$ROOT/tools/pip/vdec_init_wire.c" \
  ${LDFLAGS:-} -o "$OUT"
echo "built $OUT"
