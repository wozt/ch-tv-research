#!/usr/bin/env python3
"""Create a Matroska file with an eight-byte OpusHead CodecPrivate."""
from pathlib import Path
import subprocess

out = Path(__file__).with_name("mkv_opushead_truncated_8bytes.mkv")
tmp = out.with_suffix(".base.mkv")
subprocess.run([
    "ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
    "-i", "sine=frequency=440:duration=0.2", "-c:a", "libopus",
    "-b:a", "32k", "-vn", "-f", "matroska", str(tmp)
], check=True)

data = bytearray(tmp.read_bytes())
head = data.find(b"OpusHead")
codec_private = data.rfind(b"\x63\xa2", 0, head)
if head < 0 or codec_private < 0 or data[codec_private + 2] != 0x93:
    raise SystemExit("unexpected Matroska CodecPrivate layout")

del data[head + 8:head + 19]
data[codec_private + 2] = 0x88

# ffmpeg's small Matroska layout uses fixed-width parent sizes here.
track_entry = data.find(b"\xae\x01\x00\x00\x00\x00\x00\x00\x60")
tracks = data.find(b"\x16\x54\xae\x6b", 0x100)
segment = data.find(b"\x18\x53\x80\x67")
if track_entry < 0 or tracks < 0 or segment < 0:
    raise SystemExit("parent element not found")

data[track_entry + 1:track_entry + 9] = bytes.fromhex("0100000000000055")
if data[tracks + 4] != 0xef:
    raise SystemExit("unexpected Tracks size")
data[tracks + 4] = 0xe4
data[segment + 4:segment + 12] = bytes.fromhex("01000000000005a8")

out.write_bytes(data)
tmp.unlink()
print(f"{out} ({len(data)} bytes), CodecPrivate=8 bytes")
