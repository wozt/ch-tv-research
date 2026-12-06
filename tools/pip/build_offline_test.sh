#!/bin/bash
# Build a host-only test that cannot reach DirectFB or any TV device/API.
set -euo pipefail

OUT=${1:-/tmp/pip-offline-test}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I"$ROOT/tools/pip" \
  "$ROOT/tools/pip/offline_test.c" \
  "$ROOT/tools/pip/video_parser.c" \
  "$ROOT/tools/pip/frame_queue.c" \
  "$ROOT/tools/pip/yuv_rgb.c" \
  -o "$OUT"
echo "built $OUT"
