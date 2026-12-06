#!/bin/bash
# Build a host-only EGL pbuffer test for the real I420 GLES2 shader path.
set -euo pipefail

OUT=${1:-/tmp/pip-egl-offline-test}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror ${CFLAGS:-} -I"$ROOT/tools/pip" \
  "$ROOT/tools/pip/egl_offline_test.c" \
  "$ROOT/tools/pip/renderer_egl.c" \
  "$ROOT/tools/pip/diagnostics.c" \
  "$ROOT/tools/pip/yuv_rgb.c" \
  ${LDFLAGS:-} -lEGL -lGLESv2 -o "$OUT"
echo "built $OUT"
