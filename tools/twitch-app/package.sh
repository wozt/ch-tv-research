#!/bin/bash
# Package the TV build as a .psoapp (PSO package format v1).
# Usage: package.sh [version]   (default: 0.1.0)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root/buildenv/pso"
version=${1:-0.1.0}
src=$PWD/twitch-pkg-src
out=$PWD/twitch-app-$version.psoapp

"$here/build.sh" tv

rm -rf "$src"
mkdir -p "$src/bin" "$src/assets/fonts"
cp "$PWD/tv-twitch/bin/twitch" "$src/bin/twitch"
cp "$here/../pso-menu/fonts/DejaVuSans.ttf" "$src/assets/fonts/DejaVuSans.ttf"

cat > "$src/manifest.json" <<EOF
{
  "format": 1,
  "sdk_abi": 1,
  "id": "twitch-app",
  "version": "$version",
  "arch": "armv7l",
  "name": "Twitch",
  "description": "Twitch viewer - live channels, chat panel, HW video (skeleton)",
  "entrypoint": "bin/twitch"
}
EOF

up=$PWD/upstream-e3116ec7db33f3e1cf13f167e38e99135d6a4ab4
python3 "$up/tools/pso-package" build "$src" "$out"
echo "packaged $out"
