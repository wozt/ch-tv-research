#!/bin/sh
# fhd-play.sh -- unified hardware player: any mp4, box or fullscreen,
# transparent or opaque, up to 1080p60+.
#
# Usage: fhd-play.sh FILE.mp4 [X Y WIDTH HEIGHT ALPHA] [MAX_FRAMES]
#
# - FILE may be an absolute path or a bare name looked up on the USB stick
#   (/Customer/usb/sda1/chiq-pip/).
# - Geometry is a rectangle inside the 1920x1080 overlay surface; the video
#   is stretched to it. Default: fullscreen 0,0,1920,1080.
# - ALPHA is the per-pixel opacity 0..255 (default 178 ~70%). Pixels outside
#   the box are fully transparent, so the HDMI background shows through.
# - Video: H.264 only (OMX hardware decoder). Audio: any codec ffmpeg
#   decodes, resampled to s16le 48 kHz stereo. Video-only files play muted.
#
# Requires in /home/chiq/pip: ffmpeg, omx-fhd, pcmplay, omxshim.so.

set -u

PIPDIR=/home/chiq/pip
export PATH=$PIPDIR:/usr/bin:/bin:/sbin:/usr/sbin
cd "$PIPDIR"
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:/mslib/utopia/libapiPNL.so:$PIPDIR/omxshim.so

# Minimal logging: /tmp/fp-omx.log gets exactly two lines per run
# (OMX_STATS + GE flipspan) via the stats filter below; all other
# process output is discarded.
OMXLOG=/tmp/fp-omx.log
AUDIOLOG=/dev/null; DEMUXLOG=/dev/null
: > "$OMXLOG"

decoder=0; audioplay=0; vprod=0; aprod=0; scons=0
VFIFO=; AFIFO=; GFIFO=; SFIFO=
fpstop() {
    pids=""
    for p in $decoder $audioplay $vprod $aprod; do
        [ "$p" != 0 ] && pids="$pids $p"
    done
    [ -n "$pids" ] && kill -TERM $pids 2>/dev/null
    # Grace must cover the worst-case OMX teardown: two wait_state
    # calls bounded at 1.5 s each plus buffer frees. 1 s was enough to
    # hit the documented "kill -9 wedges VDEC kernel threads" case.
    sleep 4
    [ -n "$pids" ] && kill -9 $pids 2>/dev/null
    ! pidof omx-fhd >/dev/null 2>&1
}

cleanup() {
    fpstop
    # The layer scanout keeps the last flipped frame after omx-fhd dies:
    # always clear+hide the layer or the TV shows a frozen image.
    if [ -x "$PIPDIR/lhide" ]; then
        LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS \
            "$PIPDIR/lhide" >/dev/null 2>&1
    fi
    rm -f "$VFIFO" "$AFIFO" "$GFIFO" "$SFIFO" 2>/dev/null
}
trap cleanup EXIT INT TERM

if pidof omx-fhd pcmplay pipplay-fast mux-inst omx-inst >/dev/null 2>&1; then
    echo "fhd-play: another player is running" >&2
    exit 1
fi
fpstop 2>/dev/null

fail() { echo "fhd-play: ERROR: $*" >&2; exit 1; }

[ $# -ge 1 ] || fail "usage: fhd-play.sh FILE.mp4 [X Y WIDTH HEIGHT ALPHA] [MAX_FRAMES]"
FILE=$1

# Resolve bare names against the USB stick.
if [ ! -f "$FILE" ]; then
    for u in sda1 sdb1 sdc1; do
        if [ -f "/Customer/usb/$u/chiq-pip/$FILE" ]; then
            FILE="/Customer/usb/$u/chiq-pip/$FILE"
            break
        fi
    done
fi
[ -f "$FILE" ] || fail "input file not found: $1"

X=${2:-0}; Y=${3:-0}; WW=${4:-1920}; HH=${5:-1080}; ALPHA=${6:-178}
MAXF=${7:-2147483647}

# --- Probe container -------------------------------------------------------
INFO=$(ffremux -nostdin -hide_banner -i "$FILE" 2>&1 </dev/null | head -40)
[ -n "$INFO" ] || fail "ffmpeg cannot read $FILE"
VLINE=$(echo "$INFO" | grep -m1 'Stream .*Video:')
[ -n "$VLINE" ] || fail "no video stream in $FILE"
ALINE=$(echo "$INFO" | grep -m1 'Stream .*Audio:')

WH=$(echo "$VLINE" | grep -o '[0-9]\{2,\}x[0-9]\{2,\}' | head -1)
VW=${WH%x*}; VH=${WH#*x}
case $VW in ''|*[!0-9]*) fail "cannot parse video dimensions: $VLINE";; esac
case $VH in ''|*[!0-9]*) fail "cannot parse video dimensions: $VLINE";; esac

FPSRAW=$(echo "$VLINE" | grep -o '[0-9.]* fps' | head -1 | awk '{print $1}')
[ -n "$FPSRAW" ] || FPSRAW=30
FPS=$(awk "BEGIN{printf \"%d\", ($FPSRAW)+0.5}")
[ "$FPS" -gt 0 ] 2>/dev/null || fail "cannot parse fps: $VLINE"
[ "$FPS" -gt 240 ] && FPS=240

CODEC=$(echo "$VLINE" | grep -o 'Video: [a-z0-9_]*' | head -1 | awk '{print $2}')
[ "$CODEC" = "h264" ] || fail "unsupported video codec '$CODEC' (H.264 only)"

# Coded geometry: macroblock-aligned like the old pipeline.
CW=$(( (VW + 15) / 16 * 16 ))
CH=$(( (VH + 15) / 16 * 16 ))

# Clamp box into the 1920x1080 surface, keep even dims.
[ "$WW" -gt 1920 ] && WW=1920
[ "$HH" -gt 1080 ] && HH=1080
[ $((X + WW)) -gt 1920 ] && WW=$((1920 - X))
[ $((Y + HH)) -gt 1080 ] && HH=$((1080 - Y))
WW=$((WW / 2 * 2)); HH=$((HH / 2 * 2))
[ "$WW" -ge 2 ] && [ "$HH" -ge 2 ] || fail "box too small"

AUDIO_TAG=""
[ -n "$ALINE" ] || AUDIO_TAG=" [no audio]"
echo "play $FILE : ${VW}x${VH} (coded ${CW}x${CH}) @ ${FPSRAW} fps -> box ${WW}x${HH}+${X}+${Y} alpha ${ALPHA}${AUDIO_TAG}"

VFIFO=$PIPDIR/fp-v-$$.fifo
AFIFO=$PIPDIR/fp-a-$$.fifo
GFIFO=$PIPDIR/fp-g-$$.fifo
SFIFO=/tmp/fp-s-$$.fifo
rm -f "$VFIFO" "$AFIFO" "$GFIFO" "$SFIFO"
mknod "$VFIFO" p
mknod "$AFIFO" p
mknod "$GFIFO" p
mknod "$SFIFO" p

# Video: annexb stream copy via ffremux (this ffmpeg build lacks the h264
# muxer). Audio: s16le 48k stereo via ffmpeg when present.
ffremux -nostdin -y -v error -i "$FILE" -frames:v "$MAXF" \
    -map 0:v:0 -c:v copy -bsf:v h264_mp4toannexb -f h264 "$VFIFO" \
    2>>"$DEMUXLOG" &
vprod=$!
if [ -n "$ALINE" ]; then
    ffmpeg -nostdin -y -v error -i "$FILE" \
        -map 0:a:0 -ac 2 -ar 48000 -f s16le "$AFIFO" \
        2>>"$DEMUXLOG" &
    aprod=$!
fi

# Audio player: opens ALSA now, blocks on the gate fifo until the decoder
# reports its first frame (OMX_FIRST), then plays in sync.
audioplay=0
if [ -n "$ALINE" ]; then
    exec 3<>"$GFIFO"
    (
        export PCM_GATE="$GFIFO"
        export PCM_START_DELAY_US="${PCM_START_DELAY_US:-0}"
        exec ./pcmplay /dev/snd/pcmC0D1p 48000 2 <"$AFIFO" >"$AUDIOLOG" 2>&1
    ) &
    audioplay=$!
else
    exec 3<>"$GFIFO"
fi

export OMX_QUIET=1
export GE_BOX="$X,$Y,$WW,$HH"
export GE_SRCW=$VW
export GE_SRCH=$VH
export GEPIX_A=$ALPHA
export GE_RT="${GE_RT:-1}"
# Optional toggles: export ONLY when actually set — an empty-but-present
# env var still counts as "set" for getenv() and would disable pacing/RT.
[ -n "${GE_NORT:-}" ] && export GE_NORT
[ -n "${OMX_NOPACE:-}" ] && export OMX_NOPACE
[ -n "${PCM_START_DELAY_US:-}" ] && export PCM_START_DELAY_US

# Stats/gate consumer: reads omx-fhd stderr live through SFIFO. Releases
# the audio gate on OMX_FIRST (no polling), prints the one-line summary
# at decoder EOF, and passes through any unexpected line (real errors).
(
    first=0; flip=""; stats=""
    while IFS= read -r line; do
        case "$line" in
            OMX_FIRST*) [ "$first" = 0 ] && { first=1; echo x >&3; } ;;
            "GE flipspan"*) flip="$line"; echo "$line" >>"$OMXLOG" ;;
            OMX_STATS*) stats="$line"; echo "$line" >>"$OMXLOG" ;;
            GE\ general*|GE\ caps*|GE\ pack*|GE\ frames*) ;;
            \[*|iniparser:*|\(\*\)*|STALL*) ;;
            *) echo "$line" >&2 ;;
        esac
    done <"$SFIFO"
    SU=$(echo "$flip" | sed -n 's/.*flipspan=\([0-9]*\).*/\1/p')
    SF=$(echo "$flip" | sed -n 's/.*frames=\([0-9]*\).*/\1/p')
    EOS=$(echo "$stats" | sed -n 's/.*eos=\([0-9]*\).*/\1/p')
    if [ -n "$SF" ] && [ -n "$SU" ] && [ "$SU" -gt 0 ] 2>/dev/null; then
        awk -v n="$SF" -v us="$SU" -v eos="${EOS:-0}" \
            'BEGIN{printf "done: %d frames in %.2fs = %.2f fps (%s)\n", n, us/1e6, n*1e6/us, (eos?"eos":"partial")}'
    else
        echo "done: decoder exited without frame stats"
    fi
) &
scons=$!

LD_PRELOAD=$PRELOAD ./omx-fhd 2 "$VFIFO" 2 "$CW" "$CH" 0 0 "$VH" "$FPS" "$FPS" \
    >/dev/null 2>"$SFIFO" &
decoder=$!

rc=0
wait "$decoder" || rc=$?
fpstop
wait "$vprod" 2>/dev/null
[ "$audioplay" != 0 ] && wait "$audioplay" 2>/dev/null
[ "$scons" != 0 ] && wait "$scons" 2>/dev/null

exit "$rc"
