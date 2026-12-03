"""Explicitly gated, small set of reversible WebUI controls.

This module is intentionally separate from :mod:`mstar_webui.client`, whose
API is read-only.  It does not expose arbitrary application arguments or
arbitrary native-UI strings: only the fixed actions observed in the shipped
HomePortal configuration are accepted.
"""

from __future__ import annotations

from collections.abc import Mapping
from typing import Any

from .client import MStarWebUIClient, WebUIError

CONTROL_COMMANDS = frozenset(
    {"OpenApp", "OpenNativeUI", "ReturnToInputSource", "SetInputSource"}
)

FIXED_NATIVE_UI = {
    "settings": "open_settings: default",
    "media": "open_media_player: main",
    "screen-cast": "open_miracast: default",
}

# Names observed in the HomePortal UI configuration.  The live GetAppList
# result is still used by the GUI before rendering app buttons.
KNOWN_APPS = frozenset(
    {
        "Netflix",
        "Cobalt YTTV",
        "AMAZON",
        "AmazonInstantVideo",
        "Youtube Kids",
        "Sraf OpenBrowser",
        "QJY GLOBOPLAY",
        "QJY Facebook_widget",
        "QJY Twitter_widget",
        "QJY YAHOOWEATHER",
        "QJY NETRANGE",
        "QJY TOONGOGGLES",
        "Screen Cast",
    }
)


class ControlNotEnabledError(WebUIError):
    """Raised when a mutating operation is attempted without the GUI gate."""


class MStarWebUIControlClient(MStarWebUIClient):
    """Read client plus explicitly enabled, allow-listed reversible controls."""

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        super().__init__(*args, **kwargs)
        self.state_changes_enabled = False

    def set_state_changes_enabled(self, enabled: bool) -> None:
        self.state_changes_enabled = bool(enabled)

    def call_control(
        self, command: str, args: Mapping[str, Any] | None = None
    ) -> dict[str, Any]:
        if not self.state_changes_enabled:
            raise ControlNotEnabledError(
                "state-changing controls are disabled; enable the explicit GUI gate"
            )
        if command not in CONTROL_COMMANDS:
            raise ValueError(f"unsupported control command: {command}")
        if args is not None and not isinstance(args, Mapping):
            raise TypeError("args must be a mapping or None")
        return self._request(command, dict(args or {}))

    def open_app(self, app_name: str) -> dict[str, Any]:
        if app_name not in KNOWN_APPS:
            raise ValueError(f"app is not in the fixed allow-list: {app_name!r}")
        # No deep-link or application argument is accepted by this safe UI.
        return self.call_control(
            "OpenApp", {"appName": app_name, "deepLink": None}
        )

    def open_native_ui(self, action: str) -> dict[str, Any]:
        try:
            command = FIXED_NATIVE_UI[action]
        except KeyError as exc:
            raise ValueError(f"unknown fixed native-UI action: {action}") from exc
        return self.call_control("OpenNativeUI", {"command": command})

    def return_to_input_source(self, input_source: str) -> dict[str, Any]:
        if not input_source or len(input_source) > 32:
            raise ValueError("invalid input source")
        return self.call_control(
            "ReturnToInputSource", {"inputSource": input_source}
        )

    def set_input_source(self, input_source: str) -> dict[str, Any]:
        if not input_source or len(input_source) > 32:
            raise ValueError("invalid input source")
        return self.call_control("SetInputSource", {"inputSource": input_source})
