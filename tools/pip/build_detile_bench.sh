#!/bin/bash
# Build a host-only synthetic detiling benchmark; it has no TV or VDEC linkage.
set -euo pipefail

OUT=${1:-/tmp/pip-detile-bench}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

"${CC:-cc}" -std=c11 -O3 -Wall -Wextra -Werror ${CFLAGS:-} -I"$ROOT/tools/pip" \
  "$ROOT/tools/pip/detile_bench.c" \
  "$ROOT/tools/pip/vdec_output.c" \
  ${LDFLAGS:-} -o "$OUT"
echo "built $OUT"
