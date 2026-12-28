#!/bin/sh
# soap-bubble.sh - play a video inside a wavy-edged circle ("soap bubble")
# that bounces slowly around the screen, DVD-logo style.
#
# The circle is the per-pixel alpha mask (GE_RIPPLE ripple on the
# inscribed circle of the render box); the box follows the circle
# center via /tmp/ge-box live-resize. The bubble may hang off-screen —
# rendering is clipped to the surface.
#
# Usage: soap-bubble.sh [video.mp4] [seconds]
#   video    mp4 file (default: bp-hylt-1080p60-aac.mp4 next to script)
#   seconds  run duration (default 90)
#
# Tunables (env):
#   SOAP_W SOAP_H    bubble box size          (default 640x360)
#   SOAP_AMP         ripple amplitude, px     (default 25)
#   SOAP_LOBES       ripple lobes             (default 8)
#   SOAP_SPIN        ripple rotation rad/fr   (default 0.05)
#   SOAP_A           bubble opacity 0-255     (default 217 = 85% opaque)
set -u
case $0 in
    */*) PIPDIR=${0%/*} ;;
    *)   PIPDIR=$(pwd) ;;
esac
VIDEO=${1:-$PIPDIR/bp-hylt-1080p60-aac.mp4}
SECS=${2:-90}
W=${SOAP_W:-640}; H=${SOAP_H:-360}
AMP=${SOAP_AMP:-25}; LOBES=${SOAP_LOBES:-8}; SPIN=${SOAP_SPIN:-0.05}
ALPHA=${SOAP_A:-217}

# Circle radius = half the small box dim; its center bounces inside
# [r,1920-r]x[r,1080-r] so the bubble edge touches the screen borders.
R=$((W < H ? W : H)); R=$((R / 2))
X0=$R; X1=$((1920 - R)); Y0=$R; Y1=$((1080 - R))
HW=$((W / 2)); HH=$((H / 2))

# Random start position + velocity (1-2 px per ~16 ms step).
x=$((X0 + RANDOM % (X1 - X0)))
y=$((Y0 + RANDOM % (Y1 - Y0)))
sx=$((1 + RANDOM % 2)); sy=$((1 + RANDOM % 2))
[ $((RANDOM % 2)) -eq 0 ] && sx=$((0 - sx))
[ $((RANDOM % 2)) -eq 0 ] && sy=$((0 - sy))
vx=$sx; vy=$sy

# Start playback directly in the bubble's first box (no teleport).
GE_RIPPLE="$AMP,$LOBES,$SPIN" "$PIPDIR/fhd-play.sh" "$VIDEO" \
    $((x - HW)) $((y - HH)) $W $H $ALPHA $((SECS * 60 + 120)) &
sleep 3

# Bounce loop: ~16 ms per step for SECS seconds. Stays in foreground so
# the remote session remains alive for the whole animation.
steps=$((SECS * 62))
i=0
while [ $i -lt $steps ]; do
    i=$((i + 1))
    x=$((x + vx)); y=$((y + vy))
    if [ $x -lt $X0 ]; then x=$X0; vx=$((0 - vx)); fi
    if [ $x -gt $X1 ]; then x=$X1; vx=$((0 - vx)); fi
    if [ $y -lt $Y0 ]; then y=$Y0; vy=$((0 - vy)); fi
    if [ $y -gt $Y1 ]; then y=$Y1; vy=$((0 - vy)); fi
    echo "$((x - HW)),$((y - HH)),$W,$H" > /tmp/ge-box
    usleep 16000
done
wait
