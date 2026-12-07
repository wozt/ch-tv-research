#!/usr/bin/env python3
"""Normalize the retained MStar VDEC debug trace without loading target code."""

from __future__ import annotations

import argparse
import json
import re
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable


TIME = re.compile(r"\[\s*([0-9]+\.[0-9]+)\]")
SECURE = re.compile(r"IsTaskSecureMode\] bSecureModeEnable = ([0-9]+)")
INIT = re.compile(
    r"MApi_VDEC_EX_V2_Init u8Idx:(\d+) eSrcMode:(\d+) CodecType:(\d+) "
    r"FB\[([0-9a-f]+),([0-9a-f]+)\] ES\[([0-9a-f]+),([0-9a-f]+)\] "
    r"VPU\[([0-9a-f]+),([0-9a-f]+)\] Setting:0x([0-9a-f]+)",
    re.IGNORECASE,
)
TASK = re.compile(
    r"TaskCreate.*id 0x([0-9a-f]+), cmd 0x([0-9a-f]+), "
    r"arg 0x([0-9a-f]+), bbuID (\d+), offset (\d+)",
    re.IGNORECASE,
)
GET = re.compile(
    r"GetNextDispFrame.*pts=(\d+), u32Idx = (0x[0-9a-f]+) "
    r"u32PriData= (\d+)",
    re.IGNORECASE,
)
RELEASE = re.compile(
    r"ReleaseFrame.*u32Idx = (0x[0-9a-f]+) u32PriData= (\d+)",
    re.IGNORECASE,
)
NDEC_RANGE = re.compile(
    r"\[NDec\]\[ALLOC\]\[\d+\] In: (FW|FB|BS|PB) "
    r"addr=0x([0-9a-f]+) size=0x([0-9a-f]+)",
    re.IGNORECASE,
)


@dataclass
class Session:
    ordinal: int
    line: int
    time: float | None
    secure: int | None
    stream: int
    source_mode: int
    codec: int
    fb: tuple[str, str]
    es: tuple[str, str]
    vpu: tuple[str, str]
    setting: str
    admission_failures: list[str] = field(default_factory=list)
    ndec_ranges: dict[str, tuple[str, str]] = field(default_factory=dict)
    task: dict[str, int | str] | None = None
    first_frame_ready: bool = False
    exit_done_time: float | None = None
    gets: list[tuple[str, int, int]] = field(default_factory=list)
    releases: list[tuple[str, int, int]] = field(default_factory=list)

    def summary(self) -> dict[str, object]:
        acquired = Counter((index, token) for index, token, _ in self.gets)
        released = Counter((index, token) for index, token, _ in self.releases)
        return {
            "ordinal": self.ordinal,
            "start_line": self.line,
            "start_time": self.time,
            "exit_done_time": self.exit_done_time,
            "secure_mode": self.secure,
            "stream": self.stream,
            "source_mode": self.source_mode,
            "codec": self.codec,
            "fb": self.fb,
            "es": self.es,
            "vpu": self.vpu,
            "setting": self.setting,
            "admission_failures": self.admission_failures,
            "ndec_ranges": self.ndec_ranges,
            "task": self.task,
            "first_frame_ready": self.first_frame_ready,
            "get_count": len(self.gets),
            "release_count": len(self.releases),
            "matched_get_count": len(self.gets) - sum((acquired - released).values()),
            "unmatched_get_count": sum((acquired - released).values()),
            "unmatched_release_count": sum((released - acquired).values()),
            "get_indices": dict(sorted(Counter(index for index, _, _ in self.gets).items())),
            "release_indices": dict(sorted(Counter(index for index, _, _ in self.releases).items())),
            "tokens": sorted({token for _, token, _ in self.gets + self.releases}),
        }


def _time(line: str) -> float | None:
    match = TIME.search(line)
    return float(match.group(1)) if match else None


def parse_trace(lines: Iterable[str]) -> list[Session]:
    """Extract only explicit VDEC lifecycle messages from a retained log."""
    sessions: list[Session] = []
    current: Session | None = None
    pending_secure: int | None = None
    pending_admission_failures: list[str] = []

    for line_number, line in enumerate(lines, 1):
        secure = SECURE.search(line)
        if secure:
            pending_secure = int(secure.group(1))

        if "GetFreeStream Fail:" in line:
            pending_admission_failures.append(line.strip())

        init = INIT.search(line)
        if init:
            current = Session(
                ordinal=len(sessions) + 1,
                line=line_number,
                time=_time(line),
                secure=pending_secure,
                stream=int(init.group(1)),
                source_mode=int(init.group(2)),
                codec=int(init.group(3)),
                fb=("0x" + init.group(4), "0x" + init.group(5)),
                es=("0x" + init.group(6), "0x" + init.group(7)),
                vpu=("0x" + init.group(8), "0x" + init.group(9)),
                setting="0x" + init.group(10),
                admission_failures=pending_admission_failures,
            )
            sessions.append(current)
            pending_admission_failures = []
            continue

        if current is None:
            continue

        ndec_range = NDEC_RANGE.search(line)
        if ndec_range:
            current.ndec_ranges[ndec_range.group(1).upper()] = (
                "0x" + ndec_range.group(2),
                "0x" + ndec_range.group(3),
            )

        task = TASK.search(line)
        if task:
            current.task = {
                "id": "0x" + task.group(1),
                "command": "0x" + task.group(2),
                "argument": "0x" + task.group(3),
                "bbu_id": int(task.group(4)),
                "offset": int(task.group(5)),
            }

        if "first frame ready" in line:
            current.first_frame_ready = True

        get = GET.search(line)
        if get:
            current.gets.append((get.group(2), int(get.group(3)), line_number))

        release = RELEASE.search(line)
        if release:
            current.releases.append((release.group(1), int(release.group(2)), line_number))

        if "_MApi_VDEC_EX_V2_Exit  Exit Done" in line:
            current.exit_done_time = _time(line)

    return sessions


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="retained text trace to parse")
    parser.add_argument("--json", action="store_true", help="emit stable JSON")
    args = parser.parse_args()
    sessions = parse_trace(args.trace.read_text(encoding="utf-8", errors="replace").splitlines())
    result = [session.summary() for session in sessions]
    if args.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    else:
        for item in result:
            print(
                "session {ordinal}: secure={secure_mode} stream={stream} codec={codec} "
                "get/release={get_count}/{release_count} matched={matched_get_count} "
                "exit={exit_done_time}".format(**item)
            )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
