"""Small local configuration store for the GTK dashboard.

Only discovery metadata is persisted. WebUI snapshots, credentials, serial
numbers, and control state are intentionally not written to disk.
"""

from __future__ import annotations

import json
import os
import tempfile
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Iterable

from .discovery import DiscoveryCandidate

CONFIG_FILENAME = "config.json"


def config_path() -> Path:
    base = os.environ.get("XDG_CONFIG_HOME")
    root = Path(base).expanduser() if base else Path.home() / ".config"
    return root / "chiqtvhack" / CONFIG_FILENAME


def load_saved_discoveries() -> list[dict[str, Any]]:
    path = config_path()
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError):
        return []
    entries = raw.get("discoveries", []) if isinstance(raw, dict) else []
    if not isinstance(entries, list):
        return []
    valid: list[dict[str, Any]] = []
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        host = entry.get("host")
        if not isinstance(host, str) or not host or len(host) > 255:
            continue
        raw_ports = entry.get("open_ports", [])
        if not isinstance(raw_ports, list):
            raw_ports = []
        open_ports = [
            int(port) for port in raw_ports if str(port).isdigit()
        ][:8]
        raw_port = entry.get("port", 3697)
        port = int(raw_port) if str(raw_port).isdigit() else 3697
        if not 1 <= port <= 65535:
            port = 3697
        valid.append(
            {
                "host": host,
                "port": port,
                "mac": entry.get("mac") if isinstance(entry.get("mac"), str) else None,
                "changhong_oui": bool(entry.get("changhong_oui", False)),
                "open_ports": open_ports,
                "seen_at": entry.get("seen_at")
                if isinstance(entry.get("seen_at"), str)
                else None,
            }
        )
    return valid


def save_discoveries(candidates: Iterable[DiscoveryCandidate], *, port: int = 3697) -> None:
    """Merge current candidates into the local config without storing snapshots."""

    current = {entry["host"]: entry for entry in load_saved_discoveries()}
    seen_at = datetime.now(timezone.utc).isoformat(timespec="seconds")
    for candidate in candidates:
        current[candidate.host] = {
            "host": candidate.host,
            "port": port,
            "mac": candidate.mac,
            "changhong_oui": candidate.changhong_oui,
            "open_ports": list(candidate.open_ports),
            "seen_at": seen_at,
        }
    entries = sorted(current.values(), key=lambda entry: entry["host"])
    payload = {"version": 1, "discoveries": entries}
    path = config_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(
        prefix=".config-", suffix=".tmp", dir=path.parent
    )
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as handle:
            json.dump(payload, handle, indent=2, sort_keys=True)
            handle.write("\n")
        os.replace(temporary, path)
    except Exception:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise
