#!/usr/bin/env python3
"""Create a WebM with an intentionally truncated OpusHead CodecPrivate.

The source sample is generated normally, then the Matroska CodecPrivate
element is shortened from 19 bytes to 8 bytes ("OpusHead" only). Parent EBML
sizes are adjusted. This is an offline parser test artifact and is not sent
to the TV automatically.
"""
from pathlib import Path
import subprocess

out = Path(__file__).with_name("webm_opushead_truncated_8bytes.webm")
tmp = out.with_suffix(".base.webm")
subprocess.run([
    "ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
    "-i", "sine=frequency=440:duration=0.2", "-c:a", "libopus",
    "-b:a", "32k", "-vn", str(tmp)
], check=True)

data = bytearray(tmp.read_bytes())
head = data.find(b"OpusHead")
if head < 0:
    raise SystemExit("OpusHead not found")
codec_private = data.rfind(b"\x63\xa2", 0, head)
if codec_private < 0 or data[codec_private + 2] != 0x93:
    raise SystemExit("unexpected CodecPrivate layout")

# Keep only the eight-byte magic; remove the remaining 11 header bytes.
remove_start = head + 8
del data[remove_start:remove_start + 11]
data[codec_private + 2] = 0x88  # EBML one-byte VINT: size 8

# Decrease the containing TrackEntry, Tracks and Segment sizes by 11.
track_entry = data.find(b"\xae\x01\x00\x00\x00\x00\x00\x00\x5c")
if track_entry < 0:
    raise SystemExit("TrackEntry not found")
data[track_entry + 1:track_entry + 9] = bytes.fromhex("0100000000000051")

tracks = data.find(b"\x16\x54\xae\x6b", 0x100)
if tracks < 0 or data[tracks + 4] != 0xe5:
    raise SystemExit("Tracks not found")
data[tracks + 4] = 0xda  # 101 - 11 = 90

segment = data.find(b"\x18\x53\x80\x67")
if segment < 0:
    raise SystemExit("Segment not found")
data[segment + 4:segment + 12] = bytes.fromhex("0100000000000572")

out.write_bytes(data)
tmp.unlink()
print(f"{out} ({len(data)} bytes), CodecPrivate=8 bytes")
