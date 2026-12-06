#!/bin/sh
# Run a bounded, application-owned I420 GPU test with the verified MAD-DSP
# MP3 feeder. This is an interim A/V validation helper: it does not decode AAC
# directly, does not claim clock-level A/V synchronisation, and never kills the
# audio process. audhw receives a finite duration and performs its own STOP and
# ExitAudioSystem cleanup.
#
# Usage: run_i420_with_mp3.sh I420 WIDTH HEIGHT MP3 [FPS=15] [SECONDS=10]
#                              [MATRIX=709] [RANGE=limited]

set -eu

if [ "$#" -lt 4 ] || [ "$#" -gt 8 ]; then
    echo "usage: $0 I420 WIDTH HEIGHT MP3 [FPS] [SECONDS] [MATRIX] [RANGE]" >&2
    exit 64
fi

raw=$1
width=$2
height=$3
audio=$4
fps=${5:-15}
seconds=${6:-10}
matrix=${7:-709}
range=${8:-limited}

case "$seconds" in
    ''|*[!0-9]*) echo "SECONDS must be a positive integer" >&2; exit 64 ;;
esac
if [ "$seconds" -eq 0 ]; then
    echo "SECONDS must be non-zero so audhw always performs bounded cleanup" >&2
    exit 64
fi

case "$0" in
    */*) base=${0%/*} ;;
    *) base=. ;;
esac
case "$base" in
    /*) ;;
    *) base=$(pwd)/$base ;;
esac
if [ ! -x "$base/pip" ] || [ ! -x "$base/audhw" ] || [ ! -x "$base/getvol" ]; then
    echo "missing pip, audhw, or getvol beside this script" >&2
    exit 66
fi
if [ ! -r "$raw" ] || [ ! -r "$audio" ]; then
    echo "raw I420 or MP3 input is not readable" >&2
    exit 66
fi

volume=$("$base/getvol" 2>/dev/null || echo 50)
case "$volume" in
    ''|*[!0-9]*) volume=50 ;;
esac

# libapiXC requires the complete Utopia dependency set on this firmware.
preload=$(ls /mslib/utopia/*.so | tr '\n' ' ')
log="$base/pip-audio.log"
echo "PIP_AUD_BRIDGE: MP3/MAD-DSP duration=${seconds}s volume=${volume}" > "$log"
(
    cd "$base"
    LD_LIBRARY_PATH=/mslib/utopia LD_PRELOAD="$preload" \
        ./audhw "$audio" uboot 0 "$volume" "$seconds"
) >> "$log" 2>&1 &
audio_pid=$!

# Start the owned GPU path immediately. The DSP's startup latency is measured
# through the log; this helper intentionally makes no A/V-sync claim. Force
# completion per frame: this bounded A/V bridge reuses one CPU I420 buffer and
# must favour intact frames over throughput while the DSP is also active.
dfb_env=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
set +e
LD_LIBRARY_PATH="$dfb_env" "$base/pip" --gpu-test --raw-i420 "$raw" --source-width "$width" \
    --source-height "$height" --matrix "$matrix" --range "$range" \
    --fps "$fps" --duration "$seconds" --gpu-finish
video_status=$?
set -e

# Do not signal audhw: it must run its own documented drain/STOP/exit path.
set +e
wait "$audio_pid"
audio_status=$?
set -e
echo "PIP_AUD_BRIDGE: video_status=${video_status} audio_status=${audio_status}" >> "$log"

if [ "$video_status" -ne 0 ]; then
    exit "$video_status"
fi
exit "$audio_status"
