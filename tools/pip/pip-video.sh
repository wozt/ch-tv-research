#!/bin/sh
# pip-video.sh -- one-command hardware-decoded PiP video player for the CHiQ TV.
#
# Usage: pip-video.sh FILE.mp4 [X Y WIDTH HEIGHT OPACITY]
#
# - FILE may be an absolute path or a bare file name looked up on the USB stick
#   (whichever letter it mounted as: sda1 or sdb1).
# - Default geometry is fullscreen 1920x1080 at opacity 179 (70%).
# - The script streams Annex-B, detects resolution/fps, aligns the
#   coded height to macroblocks, caps fullscreen presentation at 30 fps, and fails loudly
#   if the file has no audio or if audio does not actually flow.
#
# Requires in /home/chiq/pip: ffremux, omx-inst, mux-inst, pipplay-fast,
# omxshim.so. Read-only outside /home/chiq/pip.

set -u

PIPDIR=/home/chiq/pip
OMXLOG=$PIPDIR/pv-omx.log
MUXLOG=$PIPDIR/pv-mux.log
GPULOG=$PIPDIR/pv-gpu.log

export PATH=$PIPDIR:/usr/bin:/bin:/sbin:/usr/sbin
# export LD_BIND_NOW=1  # cascade too deep: every preload lib has its own undefined symbols
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:/mslib/utopia/libapiPNL.so:$PIPDIR/omxshim.so


# Graceful pipeline stop: SIGTERM first — the probe then runs its OMX teardown
# (Idle/Loaded/FreeHandle) instead of wedging the VDEC kernel threads. -9 only
# as a last resort after 3 s.
pipstop() {
    killall -TERM omx-inst 2>/dev/null
    sleep 1
    killall -TERM mux-inst pipplay-fast ffremux 2>/dev/null
    sleep 2
    killall -9 mux-inst pipplay-fast ffremux 2>/dev/null
    ! pidof omx-inst >/dev/null
}

cleanup() {
    rm -f "$PIPDIR"/pv-stream.$$.fifo 2>/dev/null
    pipstop
}
trap cleanup EXIT INT TERM

# Kill leftover pipeline processes from a previous crashed run: they hold the
# GPU, the ALSA device and the decoder, and would wedge this run at startup.
pipstop || { echo "pip-video: decoder still active; refusing restart" >&2; exit 1; }

fail() { echo "pip-video: ERROR: $*" >&2; exit 1; }

[ $# -ge 1 ] || fail "usage: pip-video.sh FILE.mp4 [X Y WIDTH HEIGHT OPACITY]"
FILE=$1

# Resolve bare names against the USB stick, whichever letter it has.
if [ ! -f "$FILE" ]; then
    for u in sda1 sdb1 sdc1; do
        if [ -f "/Customer/usb/$u/chiq-pip/$FILE" ]; then
            FILE="/Customer/usb/$u/chiq-pip/$FILE"
            break
        fi
    done
fi
[ -f "$FILE" ] || fail "input file not found: $1"

X=${2:-0}; Y=${3:-0}; WW=${4:-1920}; HH=${5:-1080}; OPACITY=${6:-179}

# --- Probe the container with ffmpeg itself --------------------------------
INFO=$(ffremux -nostdin -hide_banner -i "$FILE" 2>&1 </dev/null | head -40)
[ -n "$INFO" ] || fail "ffmpeg cannot read $FILE"

VLINE=$(echo "$INFO" | grep -m1 'Stream .*Video:')
[ -n "$VLINE" ] || fail "no video stream in $FILE"
ALINE=$(echo "$INFO" | grep -m1 'Stream .*Audio:')
[ -n "$ALINE" ] || fail "no audio stream in $FILE -- refusing to play silently"

# Parse "1920x1080" and "29.97 fps" / "30 fps" / "60 fps" from the stream line.
WH=$(echo "$VLINE" | grep -o '[0-9]\{2,\}x[0-9]\{2,\}' | head -1)
W=${WH%x*}; H=${WH#*x}
case $W in ''|*[!0-9]*) fail "cannot parse video dimensions: $VLINE";; esac
case $H in ''|*[!0-9]*) fail "cannot parse video dimensions: $VLINE";; esac

FPSRAW=$(echo "$VLINE" | grep -o '[0-9.]* fps' | head -1 | awk '{print $1}')
[ -n "$FPSRAW" ] || FPSRAW=30
# Round to nearest integer fps (the muxer takes an integer rate).
FPS=$(awk "BEGIN{printf \"%d\", ($FPSRAW)+0.5}")
[ "$FPS" -gt 0 ] 2>/dev/null || fail "cannot parse fps: $VLINE"

# Macroblock-align the coded height; the decoder pads to a multiple of 16.
AH=$(( (H + 15) / 16 * 16 ))

# Only the opaque native-size window sustained 720p60 in the playback test.
CAP=30
if [ "${W}x${H}:${WW}x${HH}:$OPACITY" = "1280x720:1280x720:255" ]; then
    CAP=60
fi
CAP=${PIP_MAX_FPS:-$CAP}
case $CAP in 30|60) ;; *) fail "PIP_MAX_FPS must be 30 or 60";; esac
PFLAGS=4
MFPS=$FPS
if [ "$FPS" -gt "$CAP" ]; then
    MFPS=$CAP
    echo "pip-video: ${FPS} fps content: presenting at $MFPS fps (rational decimation)"
fi

echo "pip-video: $FILE"
echo "pip-video: ${W}x${H} (coded ${W}x${AH}) @ $FPSRAW fps, geometry ${WW}x${HH}+${X}+${Y} opacity $OPACITY"

# --- Stream Annex-B directly ------------------------------------------------
# No extraction file: ffremux demuxes the mp4 progressively and streams raw
# Annex-B into the probe over a pipe. Zero disk usage, constant memory for any
# duration (3-minute clip or 3-hour movie), near-instant startup, and network
# URLs become playable as-is.
rm -f "$OMXLOG" "$MUXLOG" "$GPULOG"
echo "pip-video: playing (Ctrl-C or end of stream stops it)"
FIFO=$PIPDIR/pv-stream.$$.fifo
rm -f "$FIFO"
mknod "$FIFO" p 2>/dev/null || mkfifo "$FIFO" 2>/dev/null || fail "fifo creation failed"
(
    ffremux -nostdin -y -v error -i "$FILE" -map 0:v:0 -c:v copy \
        -bsf:v h264_mp4toannexb -f h264 "$FIFO" 2>>"$OMXLOG" &
    LD_PRELOAD=$PRELOAD "$PIPDIR/omx-inst" 2 "$FIFO" 2 "$W" "$AH" 0 "$PFLAGS" "$H" "$FPS" "$MFPS" \
        3>&1 >"$OMXLOG" 2>&1 |
    "$PIPDIR/mux-inst" "$FILE" "$W" "$H" "$MFPS" --video-stdin 2>"$MUXLOG" |
    "$PIPDIR/pipplay-fast" --x "$X" --y "$Y" --width "$WW" --height "$HH" --opacity "$OPACITY" \
        >"$GPULOG" 2>&1
)

# --- Report -----------------------------------------------------------------
SHOWN=$(sed -n 's/.*PIPLAY exit shown=\([0-9]*\).*/\1/p' "$GPULOG" | tail -1)
SAMPLES=$(sed -n 's/^MUX_STATS .*audio_samples=\([0-9]*\).*/\1/p' "$MUXLOG" | tail -1)
OMXERR=$(grep -ac 'OMX_Error' "$OMXLOG" 2>/dev/null)
echo "pip-video: frames shown: ${SHOWN:-unknown}, OMX errors: ${OMXERR:-0}"
grep -q 'OMX_STATS frames=[1-9][0-9]* eos=1 ' "$OMXLOG" &&
    grep -q 'decode summary: .* errors=0 ' "$OMXLOG" &&
    grep -q 'cleanup wait loaded -> 0$' "$OMXLOG" &&
    grep -q 'decode OMX_FreeHandle -> 0x0$' "$OMXLOG" &&
    grep -q 'OMX_Deinit -> 0x0$' "$OMXLOG" ||
    fail "incomplete decode or OMX teardown; see $OMXLOG"
if [ "${SAMPLES:-0}" = "0" ]; then
    echo "pip-video: ERROR: no audio flowed through the pipeline!" >&2
    echo "pip-video: see $MUXLOG" >&2
    exit 1
fi
grep -q 'MUX_STATS .* status=0$' "$MUXLOG" || fail "mux failed; see $MUXLOG"
grep -q 'PIPLAY exit shown=[1-9][0-9]* .* status=0$' "$GPULOG" || fail "display failed; see $GPULOG"
echo "pip-video: audio samples streamed: $SAMPLES"
