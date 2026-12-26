#!/usr/bin/env python3
import argparse
import os
import selectors
import struct
import subprocess
import sys

MAGIC = 0x31504843
VIDEO_CONFIG = 1
AUDIO_CONFIG = 2
VIDEO_PACKET = 3
AUDIO_PACKET = 4
EOS_PACKET = 5


def write_all(fd, data):
    while data:
        written = os.write(fd, data)
        data = data[written:]


def packet(packet_type, pts_ms, payload):
    return struct.pack('<IIQII', MAGIC, packet_type, pts_ms, len(payload), 0) + payload


def close_pipe(sel, item):
    fd = item['file'].fileno()
    try:
        sel.unregister(fd)
    except Exception:
        pass
    try:
        item['file'].close()
    except OSError:
        pass


def terminate(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=1)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def main():
    parser = argparse.ArgumentParser(
        description='Mux an MP4 into the CHP1 raw I420+PCM stream consumed by pipplay.')
    parser.add_argument('input', help='input media file or ffmpeg-compatible URL')
    parser.add_argument('--width', type=int, default=640)
    parser.add_argument('--height', type=int, default=360)
    parser.add_argument('--fps', type=int, default=15)
    parser.add_argument('--rate', type=int, default=48000)
    parser.add_argument('--audio-volume-db', type=float, default=-5.0,
                        help='software PCM gain before streaming; default keeps playback 5 dB below full scale')
    parser.add_argument('--matrix', choices=('601', '709'), default='601')
    parser.add_argument('--range', dest='video_range', choices=('full', 'limited'), default='limited')
    parser.add_argument('--no-realtime', action='store_true',
                        help='decode as fast as possible instead of pacing ffmpeg with -re')
    args = parser.parse_args()

    if args.width <= 0 or args.height <= 0 or args.width & 1 or args.height & 1:
        raise SystemExit('width/height must be positive even values')
    if args.fps <= 0 or args.rate <= 0:
        raise SystemExit('fps/rate must be positive')

    realtime = [] if args.no_realtime else ['-re']
    video_cmd = [
        'ffmpeg', '-hide_banner', '-loglevel', 'error'] + realtime + [
        '-i', args.input, '-map', '0:v:0', '-an',
        '-vf', f'scale={args.width}:{args.height},fps={args.fps}',
        '-pix_fmt', 'yuv420p', '-f', 'rawvideo', '-']
    audio_cmd = [
        'ffmpeg', '-hide_banner', '-loglevel', 'error'] + realtime + [
        '-i', args.input, '-map', '0:a:0?', '-vn',
        '-ac', '2', '-ar', str(args.rate), '-af', f'volume={args.audio_volume_db}dB',
        '-c:a', 'pcm_s16le',
        '-f', 's16le', '-']

    video = subprocess.Popen(video_cmd, stdout=subprocess.PIPE)
    audio = subprocess.Popen(audio_cmd, stdout=subprocess.PIPE)
    sel = selectors.DefaultSelector()
    streams = {}
    if video.stdout:
        fd = video.stdout.fileno()
        streams[fd] = {'kind': 'video', 'buffer': bytearray(), 'eof': False, 'process': video, 'file': video.stdout}
        sel.register(fd, selectors.EVENT_READ, fd)
    if audio.stdout:
        fd = audio.stdout.fileno()
        streams[fd] = {'kind': 'audio', 'buffer': bytearray(), 'eof': False, 'process': audio, 'file': audio.stdout}
        sel.register(fd, selectors.EVENT_READ, fd)

    out_fd = sys.stdout.fileno()
    frame_bytes = args.width * args.height * 3 // 2
    audio_chunk = 1024 * 2 * 2
    video_frames = 0
    audio_frames = 0
    audio_eof = not audio.stdout
    video_eof = not video.stdout

    def emit(packet_type, pts, payload):
        write_all(out_fd, packet(packet_type, pts, payload))

    try:
        video_config = struct.pack('<IIIIII', args.width, args.height, args.fps, 1,
                                   1 if args.matrix == '709' else 0,
                                   1 if args.video_range == 'limited' else 0)
        audio_config = struct.pack('<IIII', args.rate, 2, 16, 0)
        emit(VIDEO_CONFIG, 0, video_config)
        emit(AUDIO_CONFIG, 0, audio_config)

        while sel.get_map():
            events = sel.select(0.25)
            if not events:
                continue
            for key, _mask in events:
                fd = key.data
                item = streams.get(fd)
                if item is None:
                    continue
                try:
                    chunk = os.read(fd, 65536)
                except OSError:
                    chunk = b''
                if not chunk:
                    item['eof'] = True
                    close_pipe(sel, item)
                    continue
                item['buffer'].extend(chunk)

            def emit_ready():
                nonlocal video_frames, audio_frames
                video_item = next((item for item in streams.values() if item['kind'] == 'video'), None)
                audio_item = next((item for item in streams.values() if item['kind'] == 'audio'), None)
                while True:
                    video_pts = None
                    audio_pts = None
                    if video_item is not None and not video_item['eof']:
                        video_pts = video_frames * 1000 // args.fps
                    if audio_item is not None and not audio_item['eof']:
                        audio_pts = audio_frames * 1000 // args.rate
                    if video_pts is None and audio_pts is None:
                        return
                    if audio_pts is not None and (video_pts is None or audio_pts <= video_pts):
                        if len(audio_item['buffer']) < audio_chunk:
                            return
                        payload = bytes(audio_item['buffer'][:audio_chunk])
                        del audio_item['buffer'][:audio_chunk]
                        emit(AUDIO_PACKET, audio_frames * 1000 // args.rate, payload)
                        audio_frames += 1024
                    else:
                        if len(video_item['buffer']) < frame_bytes:
                            return
                        payload = bytes(video_item['buffer'][:frame_bytes])
                        del video_item['buffer'][:frame_bytes]
                        emit(VIDEO_PACKET, video_frames * 1000 // args.fps, payload)
                        video_frames += 1

            emit_ready()

        for item in streams.values():
            if item['kind'] == 'audio' and item['buffer']:
                frames = len(item['buffer']) // 4
                payload = bytes(item['buffer'][:frames * 4])
                if payload:
                    emit(AUDIO_PACKET, audio_frames * 1000 // args.rate, payload)
                    audio_frames += frames
                item['buffer'].clear()
        emit(EOS_PACKET, 0, b'')
    except (BrokenPipeError, KeyboardInterrupt):
        pass
    finally:
        terminate(video)
        terminate(audio)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
