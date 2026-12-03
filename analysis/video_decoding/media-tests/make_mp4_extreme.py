#!/usr/bin/env python3
"""Create a tiny MP4 with an extreme tkhd display size for offline testing.

The encoded sample remains a normal 16x16 MPEG-4 frame; only the container's
track-display dimensions are changed. The result is not sent to the TV.
"""
from pathlib import Path
import subprocess

out = Path(__file__).with_name("mp4_tkhd_32768x32768_16px.mp4")
tmp = out.with_suffix(".base.mp4")
subprocess.run([
    "ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
    "-i", "color=c=black:s=16x16:d=0.2", "-an", "-c:v", "mpeg4",
    "-q:v", "5", "-movflags", "+faststart", str(tmp)
], check=True)

data = bytearray(tmp.read_bytes())
patched = 0
pos = 0
while True:
    pos = data.find(b"tkhd", pos)
    if pos < 0:
        break
    atom_start = pos - 4
    if atom_start < 0 or atom_start + 12 > len(data):
        pos += 4
        continue
    size = int.from_bytes(data[atom_start:atom_start + 4], "big")
    version = data[pos + 4]
    width_off = pos + 80
    height_off = pos + 84
    if version == 0 and size >= 92 and height_off + 4 <= len(data):
        data[width_off:width_off + 4] = (32768 << 16).to_bytes(4, "big")
        data[height_off:height_off + 4] = (32768 << 16).to_bytes(4, "big")
        patched += 1
        break
    pos += 4

if patched != 1:
    raise SystemExit("no version-0 tkhd atom found")
out.write_bytes(data)
tmp.unlink()
print(f"{out} ({len(data)} bytes), patched tkhd dimensions")
