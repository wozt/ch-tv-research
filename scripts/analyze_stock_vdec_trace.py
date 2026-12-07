#!/usr/bin/env python3
"""Normalize retained MStar VDEC debug text without loading target code."""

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
STREAM_NUMBER = re.compile(r"u8StreamNum\s*=\s*(\d+)", re.IGNORECASE)
EXIT_BEGIN = re.compile(r"_MApi_VDEC_EX_V2_Exit\s+u8Idx:(\d+)\s+exit", re.IGNORECASE)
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
ADMISSION_FAILURE = re.compile(r"GetFreeStream Fail:.*?(?:i:(\d+))?", re.IGNORECASE)


@dataclass(frozen=True)
class Frame:
    index: str
    token: int
    line: int
    time: float | None

    @property
    def key(self) -> tuple[str, int]:
        return (self.index, self.token)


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
    exit_begin_line: int | None = None
    exit_done_line: int | None = None
    exit_done_time: float | None = None
    acquisitions: list[Frame] = field(default_factory=list)
    releases: list[Frame] = field(default_factory=list)
    active_frames: dict[tuple[str, int], Frame] = field(default_factory=dict)
    released_frames: list[tuple[Frame, Frame]] = field(default_factory=list)
    orphan_releases: list[Frame] = field(default_factory=list)
    duplicate_releases: list[Frame] = field(default_factory=list)
    duplicate_acquisitions: list[Frame] = field(default_factory=list)
    overlaps: set[int] = field(default_factory=set)
    ambiguous_events: list[int] = field(default_factory=list)

    def acquire(self, frame: Frame) -> None:
        self.acquisitions.append(frame)
        if frame.key in self.active_frames:
            self.duplicate_acquisitions.append(frame)
            return
        self.active_frames[frame.key] = frame

    def release(self, frame: Frame) -> None:
        self.releases.append(frame)
        acquired = self.active_frames.pop(frame.key, None)
        if acquired is not None:
            self.released_frames.append((acquired, frame))
            return
        if any(previous.key == frame.key for previous, _ in self.released_frames):
            self.duplicate_releases.append(frame)
            return
        self.orphan_releases.append(frame)

    def summary(self) -> dict[str, object]:
        return {
            "ordinal": self.ordinal,
            "start_line": self.line,
            "start_time": self.time,
            "exit_begin_line": self.exit_begin_line,
            "exit_done_line": self.exit_done_line,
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
            "get_count": len(self.acquisitions),
            "release_count": len(self.releases),
            "matched_get_count": len(self.released_frames),
            "unmatched_get_count": len(self.active_frames),
            "orphan_release_count": len(self.orphan_releases),
            "duplicate_release_count": len(self.duplicate_releases),
            "duplicate_acquisition_count": len(self.duplicate_acquisitions),
            "get_indices": dict(sorted(Counter(frame.index for frame in self.acquisitions).items())),
            "release_indices": dict(sorted(Counter(frame.index for frame in self.releases).items())),
            "tokens": sorted({frame.token for frame in self.acquisitions + self.releases}),
            "active_frames_at_end": [
                {"index": frame.index, "token": frame.token, "line": frame.line, "time": frame.time}
                for frame in self.active_frames.values()
            ],
            "overlaps": sorted(self.overlaps),
            "ambiguous_event_lines": self.ambiguous_events,
        }


@dataclass
class Trace:
    sessions: list[Session] = field(default_factory=list)
    ambiguous_event_lines: list[int] = field(default_factory=list)
    post_close_event_lines: list[int] = field(default_factory=list)
    unassigned_event_lines: list[int] = field(default_factory=list)

    def summary(self) -> dict[str, object]:
        return {
            "sessions": [session.summary() for session in self.sessions],
            "ambiguous_event_lines": self.ambiguous_event_lines,
            "post_close_event_lines": self.post_close_event_lines,
            "unassigned_event_lines": self.unassigned_event_lines,
        }


def _time(line: str) -> float | None:
    match = TIME.search(line)
    return float(match.group(1)) if match else None


def _stream_from_line(line: str) -> int | None:
    match = STREAM_NUMBER.search(line)
    return int(match.group(1)) if match else None


def _live_sessions(trace: Trace) -> list[Session]:
    return [session for session in trace.sessions if session.exit_done_line is None]


def _select_session(trace: Trace, line: str, line_number: int) -> Session | None:
    """Route an event only when its stream is explicit or unambiguous."""
    stream = _stream_from_line(line)
    candidates = _live_sessions(trace)
    if stream is not None:
        candidates = [session for session in candidates if session.stream == stream]
    if len(candidates) == 1:
        return candidates[0]
    if len(candidates) > 1:
        trace.ambiguous_event_lines.append(line_number)
        for session in candidates:
            session.ambiguous_events.append(line_number)
        return None
    if trace.sessions and any(session.exit_done_line is not None for session in trace.sessions):
        trace.post_close_event_lines.append(line_number)
    else:
        trace.unassigned_event_lines.append(line_number)
    return None


def parse_trace(lines: Iterable[str]) -> Trace:
    """Extract explicit lifecycle events while preserving their log order."""
    trace = Trace()
    pending_secure: tuple[int, int] | None = None
    pending_admission_failures: list[str] = []

    for line_number, line in enumerate(lines, 1):
        secure = SECURE.search(line)
        if secure:
            pending_secure = (int(secure.group(1)), line_number)

        if ADMISSION_FAILURE.search(line):
            pending_admission_failures.append(line.strip())

        init = INIT.search(line)
        if init:
            stream = int(init.group(1))
            current = Session(
                ordinal=len(trace.sessions) + 1,
                line=line_number,
                time=_time(line),
                secure=pending_secure[0] if pending_secure else None,
                stream=stream,
                source_mode=int(init.group(2)),
                codec=int(init.group(3)),
                fb=("0x" + init.group(4).lower(), "0x" + init.group(5).lower()),
                es=("0x" + init.group(6).lower(), "0x" + init.group(7).lower()),
                vpu=("0x" + init.group(8).lower(), "0x" + init.group(9).lower()),
                setting="0x" + init.group(10).lower(),
                admission_failures=pending_admission_failures,
            )
            for existing in _live_sessions(trace):
                existing.overlaps.add(current.ordinal)
                current.overlaps.add(existing.ordinal)
            trace.sessions.append(current)
            pending_secure = None
            pending_admission_failures = []
            continue

        exit_begin = EXIT_BEGIN.search(line)
        if exit_begin:
            candidates = [
                session for session in _live_sessions(trace)
                if session.stream == int(exit_begin.group(1))
            ]
            if len(candidates) == 1:
                candidates[0].exit_begin_line = line_number
            elif len(candidates) > 1:
                trace.ambiguous_event_lines.append(line_number)
                for session in candidates:
                    session.ambiguous_events.append(line_number)
            else:
                trace.post_close_event_lines.append(line_number)
            continue

        if "_MApi_VDEC_EX_V2_Exit  Exit Done" in line:
            candidates = [session for session in _live_sessions(trace) if session.exit_begin_line is not None]
            if len(candidates) == 1:
                candidates[0].exit_done_line = line_number
                candidates[0].exit_done_time = _time(line)
            elif len(candidates) > 1:
                trace.ambiguous_event_lines.append(line_number)
                for session in candidates:
                    session.ambiguous_events.append(line_number)
            else:
                trace.post_close_event_lines.append(line_number)
            continue

        ndec_range = NDEC_RANGE.search(line)
        task = TASK.search(line)
        get = GET.search(line)
        release = RELEASE.search(line)
        first_frame = "first frame ready" in line
        if not (ndec_range or task or first_frame or get or release):
            continue
        selected = _select_session(trace, line, line_number)
        if selected is None:
            continue
        if ndec_range:
            selected.ndec_ranges[ndec_range.group(1).upper()] = (
                "0x" + ndec_range.group(2).lower(),
                "0x" + ndec_range.group(3).lower(),
            )
        if task:
            selected.task = {
                "id": "0x" + task.group(1).lower(),
                "command": "0x" + task.group(2).lower(),
                "argument": "0x" + task.group(3).lower(),
                "bbu_id": int(task.group(4)),
                "offset": int(task.group(5)),
            }
        if first_frame:
            selected.first_frame_ready = True
        if get:
            selected.acquire(Frame(get.group(2).lower(), int(get.group(3)), line_number, _time(line)))
        if release:
            selected.release(Frame(release.group(1).lower(), int(release.group(2)), line_number, _time(line)))

    return trace


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="retained text trace to parse")
    parser.add_argument("--json", action="store_true", help="emit stable JSON")
    args = parser.parse_args()
    result = parse_trace(args.trace.read_text(encoding="utf-8", errors="replace").splitlines()).summary()
    if args.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    else:
        for item in result["sessions"]:
            print(
                "session {ordinal}: secure={secure_mode} stream={stream} codec={codec} "
                "get/release={get_count}/{release_count} matched={matched_get_count} "
                "orphan={orphan_release_count} duplicate={duplicate_release_count} "
                "active={unmatched_get_count} exit={exit_done_time}".format(**item)
            )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
