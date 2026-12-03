"""Minimal Home Assistant REST client for the local CHiQ remote scripts.

The client reads ``HA_URL`` and ``HA_TOKEN`` from a local dotenv file, but
never exposes the token in logs or UI.  Discovery is restricted to
``script.changhong_*`` entities; execution is restricted to those discovered
entity IDs and the ``script.turn_on`` service.
"""

from __future__ import annotations

import json
import re
from pathlib import Path
from typing import Any
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


class HomeAssistantError(RuntimeError):
    """Home Assistant configuration, transport, or API failure."""


_ENTITY_RE = re.compile(r"^script\.changhong_[a-z0-9_]+$")


def load_dotenv(path: Path) -> dict[str, str]:
    """Parse simple KEY=VALUE dotenv entries without executing the file."""

    values: dict[str, str] = {}
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeError):
        return values
    for raw in lines:
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.removeprefix("export ").strip()
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1]
        values[key] = value
    return values


class HomeAssistantClient:
    def __init__(self, base_url: str, token: str, *, timeout: float = 5.0) -> None:
        base_url = base_url.strip().rstrip("/")
        if not base_url or not token:
            raise ValueError("HA_URL and HA_TOKEN are required")
        if not base_url.startswith(("http://", "https://")):
            raise ValueError("HA_URL must use http:// or https://")
        if timeout <= 0:
            raise ValueError("timeout must be positive")
        self.base_url = base_url
        self._token = token
        self.timeout = timeout

    @classmethod
    def from_dotenv(cls, path: Path, *, timeout: float = 5.0) -> "HomeAssistantClient":
        values = load_dotenv(path)
        try:
            return cls(values["HA_URL"], values["HA_TOKEN"], timeout=timeout)
        except KeyError as exc:
            raise HomeAssistantError(
                f"missing {exc.args[0]} in {path}"
            ) from exc

    def _request(
        self, method: str, endpoint: str, payload: dict[str, Any] | None = None
    ) -> Any:
        body = None
        headers = {
            "Authorization": f"Bearer {self._token}",
            "Content-Type": "application/json",
        }
        if payload is not None:
            body = json.dumps(payload, separators=(",", ":")).encode("utf-8")
        request = Request(
            f"{self.base_url}{endpoint}",
            data=body,
            headers=headers,
            method=method,
        )
        try:
            with urlopen(request, timeout=self.timeout) as response:
                raw = response.read()
        except (HTTPError, URLError, TimeoutError, OSError) as exc:
            raise HomeAssistantError(
                f"Home Assistant request failed ({method} {endpoint}): {exc}"
            ) from exc
        if not raw:
            return None
        try:
            return json.loads(raw.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise HomeAssistantError("Home Assistant returned invalid JSON") from exc

    def get_states(self) -> list[dict[str, Any]]:
        result = self._request("GET", "/api/states")
        if not isinstance(result, list):
            raise HomeAssistantError("Home Assistant /api/states response is not a list")
        return [item for item in result if isinstance(item, dict)]

    def discover_changhong_scripts(self) -> dict[str, str]:
        scripts: dict[str, str] = {}
        for state in self.get_states():
            entity_id = state.get("entity_id")
            if not isinstance(entity_id, str) or not _ENTITY_RE.fullmatch(entity_id):
                continue
            friendly_name = str(
                (state.get("attributes") or {}).get("friendly_name") or entity_id
            )
            scripts[friendly_name] = entity_id
        return dict(sorted(scripts.items(), key=lambda item: item[0].casefold()))

    def turn_on_script(self, entity_id: str) -> Any:
        if not _ENTITY_RE.fullmatch(entity_id):
            raise HomeAssistantError("entity is not an allow-listed Changhong script")
        return self._request(
            "POST", "/api/services/script/turn_on", {"entity_id": entity_id}
        )
