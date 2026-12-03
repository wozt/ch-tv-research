#!/usr/bin/env python3
"""Create a tiny, structurally valid GIF with extreme logical-screen dimensions.

This is an offline edge-case corpus file, not an exploit payload.  It is not
sent to the TV automatically.
"""
from pathlib import Path

out = Path(__file__).with_name("gif_logical_32768x32768_1px.gif")
data = bytearray()
data += b"GIF89a"
data += (32768).to_bytes(2, "little")  # logical screen width
data += (32768).to_bytes(2, "little")  # logical screen height
data += bytes((0x80, 0x00, 0x00))       # two-entry global colour table
data += bytes((0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF))
data += b"\x2c"                         # image descriptor
data += (0).to_bytes(2, "little") * 2  # left/top
data += (1).to_bytes(2, "little") * 2  # one-pixel image
data += b"\x00"                         # no local colour table
data += b"\x02\x02\x44\x01\x00\x3b"       # LZW data, terminator, trailer
out.write_bytes(data)
print(f"{out} ({len(data)} bytes)")
