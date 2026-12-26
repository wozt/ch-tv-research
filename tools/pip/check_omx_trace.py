"""Compare a single OMX probe run with a local, native-size AVC reference."""

import argparse
from pathlib import Path
import re
import subprocess


def sampled_hash(frame):
    # Match the probe's seed (not the standard FNV offset basis).
    value = 1469598103934665603
    for byte in frame[::4096]:
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("mp4", type=Path)
    parser.add_argument("--frames", type=int, required=True)
    args = parser.parse_args()
    if args.frames < 1:
        parser.error("--frames must be positive")
    log = args.log.read_text(errors="replace")
    width, height = subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
        "stream=width,height", "-of", "csv=p=0:s=x", str(args.mp4)
    ], text=True).strip().split("x")
    size = int(width) * int(height) * 3 // 2
    rows = re.findall(r"output-frame #(\d+) len=(\d+)[^\n]*?checksum=([0-9a-fA-F]+) flags=0x([0-9a-fA-F]+)", log)
    pictures = [row for row in rows if int(row[1])]
    failures = []
    if len(pictures) != args.frames:
        failures.append("picture count")
    if not rows or not int(rows[-1][3], 16) & 1:
        failures.append("missing output EOS")
    if not re.search(rf"decode summary: fed={args.frames}/{args.frames} .* errors=0\b", log):
        failures.append("incomplete input or OMX errors")
    for marker in ("cleanup command idle -> 0x0 wait=0", "cleanup command loaded -> 0x0",
                   "cleanup wait loaded -> 0", "decode OMX_FreeHandle -> 0x0", "OMX_Deinit -> 0x0"):
        if marker not in log:
            failures.append("missing " + marker)
    matched = 0
    mismatches = []
    with subprocess.Popen([
        "ffmpeg", "-nostdin", "-v", "error", "-i", str(args.mp4), "-map", "0:v:0",
        "-fps_mode", "passthrough", "-frames:v", str(args.frames),
        "-pix_fmt", "yuv420p", "-f", "rawvideo", "-"
    ], stdout=subprocess.PIPE) as reference:
        for i in range(args.frames):
            frame = reference.stdout.read(size)
            if len(frame) != size:
                failures.append(f"short reference at {i}")
                break
            if i >= len(pictures):
                continue
            index, length, checksum, flags = pictures[i]
            if (int(index) == i and int(length) == size and not int(flags, 16) & 8
                    and sampled_hash(frame) == int(checksum, 16)):
                matched += 1
            else:
                mismatches.append(i)
    if reference.returncode:
        failures.append("reference decoder failed")
    if mismatches:
        failures.append(f"first mismatched indices: {mismatches[:10]}")
    print(f"expected={args.frames} observed={len(pictures)} sampled_matches={matched}")
    for failure in failures:
        print("FAIL:", failure)
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
