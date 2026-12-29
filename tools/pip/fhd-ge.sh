#!/bin/sh
# Dedicated 1920x1080 AVC test path. Do not share VDEC with another player.
set -eu
cd /home/chiq/pip
file=${1:?usage: fhd-ge.sh FILE.mp4 [FRAME_LIMIT]}
test -r "$file" || exit 1
if pidof omx-inst omx-fhd pipplay-fast mux-inst >/dev/null; then
    echo "Another player is running" >&2
    exit 1
fi
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
fifo=fhd-$$.fifo
mknod "$fifo" p
decoder=0; producer=0
cleanup() {
    [ "$decoder" != 0 ] && kill -TERM "$decoder" 2>/dev/null || :
    [ "$producer" != 0 ] && kill -TERM "$producer" 2>/dev/null || :
    sleep 4
    [ "$decoder" != 0 ] && kill -9 "$decoder" 2>/dev/null || :
    [ "$producer" != 0 ] && kill -9 "$producer" 2>/dev/null || :
    # The layer scanout keeps the last flipped frame after omx-fhd
    # dies: always clear+hide or the TV shows a frozen image.
    if [ -x "$PWD/lhide" ]; then
        "$PWD/lhide" >/dev/null 2>&1
    fi
    rm -f "$fifo"
}
trap cleanup EXIT INT TERM
set -- -nostdin -y -v error -i "$file" -frames:v "${2:-2147483647}" -map 0:v:0 -c:v copy
./ffremux "$@" -bsf:v h264_mp4toannexb -f h264 "$fifo" 2>fhd-demux.log &
producer=$!
LD_PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:/mslib/utopia/libapiPNL.so:/home/chiq/pip/omxshim.so \
    ./omx-fhd 2 "$fifo" 2 1920 1088 0 0 1080 60 60 >fhd-show.log 2>&1 &
decoder=$!
rc=0
wait "$decoder" || rc=$?
kill -TERM "$producer" 2>/dev/null || :
wait "$producer" || :
grep -E 'OMX_STATS|cleanup wait|FreeHandle|OMX_Deinit|decode summary|GE (pack|frames|frame failed)' fhd-show.log
exit "$rc"
