#!/bin/sh
# Full 1080p60 A/V test: OMX video through the DL1/GE pipeline, audio
# decoded by ffremux and fed to ALSA in parallel. 70% opacity overlay.
set -eu
cd /home/chiq/pip
# The mad_pcm device consumes at the correct ~48 kHz rate (verified via
# hw_ptr slope, identical to gst/alsasink). No resampling needed — the
# earlier "slow audio" was a measurement artifact of the large software
# queue drain, not a slow device. PCM_ASRC stays available for A/B.
export PCM_ASRC="${PCM_ASRC:-0}"
file=${1:?usage: fhd-av.sh FILE.mp4 [FRAME_LIMIT]}
test -r "$file" || exit 1
# Truncate the decoder log BEFORE anything polls it: a stale OMX_FIRST
# from a previous run would release the audio gate instantly and start
# the sound seconds before the picture.
: > fhd-show.log
if pidof omx-inst omx-fhd pipplay-fast mux-inst pcmplay >/dev/null 2>&1; then
    echo "Another player is running" >&2
    exit 1
fi
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
vfifo=fhd-v-$$.fifo
afifo=fhd-a-$$.fifo
gfifo=fhd-g-$$.fifo
mknod "$vfifo" p
mknod "$afifo" p
mknod "$gfifo" p
cleanup() {
    kill -TERM $decoder $audioplay $vprod $aprod 2>/dev/null || :
    sleep 4
    kill -9 $decoder $audioplay $vprod $aprod 2>/dev/null || :
    # The layer scanout keeps the last flipped frame after omx-fhd
    # dies: always clear+hide or the TV shows a frozen image.
    if [ -x "$PWD/lhide" ]; then
        LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS \
            "$PWD/lhide" >/dev/null 2>&1
    fi
    rm -f "$vfifo" "$afifo" "$gfifo"
}
trap cleanup EXIT INT TERM
./ffremux -nostdin -y -v error -i "$file" -frames:v "${2:-2147483647}" -map 0:v:0 -c:v copy \
    -bsf:v h264_mp4toannexb -f h264 "$vfifo" 2>fhd-vdemux.log &
vprod=$!
./ffmpeg -nostdin -y -v error -i "$file" -map 0:a:0 -ac 2 -ar 48000 -f s16le "$afifo" 2>fhd-ademux.log &
aprod=$!
# Start-sync: pcmplay opens ALSA immediately (overlapping decoder init)
# but blocks on the gate fifo until the decoder reports its first frame
# (OMX_FIRST in fhd-show.log). Sound then starts with the first picture
# instead of ~0.3 s late or ~1 s early. The gate is held read-write so
# neither side blocks on open; the byte is sent on OMX_FIRST.
exec 3<>"$gfifo"
(
    export PCM_GATE="$gfifo"
    export PCM_START_DELAY_US="${PCM_START_DELAY_US:-0}"
    exec ./pcmplay /dev/snd/pcmC0D1p 48000 2 <"$afifo" >fhd-audio.log 2>&1
) &
audioplay=$!
LD_PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:/mslib/utopia/libapiPNL.so:/home/chiq/pip/omxshim.so \
    ./omx-fhd 2 "$vfifo" 2 1920 1088 0 0 1080 60 60 >fhd-show.log 2>&1 &
decoder=$!
i=0
while [ $i -lt 150 ]; do
    grep -aq OMX_FIRST fhd-show.log 2>/dev/null && break
    sleep 0.1
    i=$((i + 1))
done
echo x >&3 2>/dev/null || :
rc=0
wait "$decoder" || rc=$?
kill -TERM "$vprod" "$aprod" "$audioplay" 2>/dev/null || :
wait "$vprod" 2>/dev/null || :
wait "$aprod" 2>/dev/null || :
wait "$audioplay" 2>/dev/null || :
grep -aE 'OMX_STATS|OMX_FIRST|decode summary|cleanup wait|FreeHandle|OMX_Deinit|GE (pack|frames|frame failed)' fhd-show.log || :
echo "--- audio ---"
tail -3 fhd-audio.log || :
exit "$rc"
