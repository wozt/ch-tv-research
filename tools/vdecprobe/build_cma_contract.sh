#!/bin/bash
# Build the offline-only CMA ABI contract checker.  It does not link TV libraries.
set -euo pipefail

OUT=${1:-cma_contract}
CC=${CC:-cc}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)

"$CC" -std=c11 -O2 -Wall -Wextra -Werror \
  "$ROOT/tools/vdecprobe/cma_contract.c" -o "$OUT"
echo "built $OUT"
