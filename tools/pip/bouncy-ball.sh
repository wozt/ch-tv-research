#!/bin/sh
# bouncy-ball.sh - rubber ball bouncing on the screen floor and walls.
# A circle mask (GE_CIRCLE implied by GE_BOUNCE) drops from the top edge
# at a random x, bounces with restitution <1 (never rebounds above its
# drop), squashes on impact, settles, disappears and respawns on top.
#
# Usage: bouncy-ball.sh [video.mp4] [seconds]
#   video    mp4 file (default: bp-hylt-1080p60-aac.mp4 next to script)
#   seconds  run duration (default 60)
set -u
case $0 in
    */*) PIPDIR=${0%/*} ;;
    *)   PIPDIR=$(pwd) ;;
esac
VIDEO=${1:-$PIPDIR/bp-hylt-1080p60-aac.mp4}
SECS=${2:-60}
GE_BOUNCE=1 "$PIPDIR/fhd-play.sh" "$VIDEO" 0 0 640 360 255 $((SECS * 60 + 60))
