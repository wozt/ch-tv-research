"""Safe, read-only MStar WebUI client.

The TV exposes a JSON protocol over WebSocket on TCP/3697.  This module only
implements the owner-registration step and the getter commands documented in
the repository findings.  Mutating WebUI/APM commands are deliberately not
part of this client API.
"""

from __future__ import annotations

import json
from collections.abc import Mapping
from typing import Any

DEFAULT_PORT = 3697
DEFAULT_OWNER_URL = "file:///index.html"
DEFAULT_SUBPROTOCOL = "mstar-webui-c2s"

READ_COMMANDS = (
    "GetApiVersion",
    "GetNetworkInfo",
    "GetAppList",
    "GetSourceList",
    "GetCurrentInputSource",
    "GetUsbInfo",
    "GetUIConfig",
    "GetDtvTime",
)
_READ_COMMAND_SET = frozenset(READ_COMMANDS)


class WebUIError(RuntimeError):
    """Base class for client and protocol failures."""


class WebUIConnectionError(WebUIError):
    """The WebSocket could not be opened or was closed unexpectedly."""


class WebUITimeoutError(WebUIError, TimeoutError):
    """The TV did not answer within the configured timeout."""


class WebUIProtocolError(WebUIError):
    """The peer returned a malformed or unexpected WebUI message."""


class MStarWebUIClient:
    """Synchronous, read-only client for MStar WebUI TCP/3697.

    ``websockets`` is imported lazily so importing this package does not make
    a network connection or require the optional dependency for documentation
    tooling.  Call :meth:`connect`, then :meth:`register_session_owner`, and
    finally one of the getter methods.
    """

    def __init__(
        self,
        host: str,
        *,
        port: int = DEFAULT_PORT,
        timeout: float = 5.0,
        owner_url: str = DEFAULT_OWNER_URL,
        subprotocol: str = DEFAULT_SUBPROTOCOL,
    ) -> None:
        if not host:
            raise ValueError("host must not be empty")
        if port < 1 or port > 65535:
            raise ValueError("port must be between 1 and 65535")
        if timeout <= 0:
            raise ValueError("timeout must be positive")
        if not owner_url:
            raise ValueError("owner_url must not be empty")
        if not subprotocol:
            raise ValueError("subprotocol must not be empty")

        self.host = host
        self.port = port
        self.timeout = timeout
        self.owner_url = owner_url
        self.subprotocol = subprotocol
        self._socket: Any | None = None
        self._sequence = 0

    @property
    def connected(self) -> bool:
        """Whether the client currently owns an open WebSocket."""

        return self._socket is not None

    def connect(self) -> None:
        """Open the WebSocket without sending a WebUI command."""

        if self._socket is not None:
            return
        try:
            from websockets.sync.client import connect
        except ImportError as exc:  # pragma: no cover - environment dependent
            raise WebUIConnectionError(
                "websockets is required; install the project dependencies"
            ) from exc

        try:
            self._socket = connect(
                f"ws://{self.host}:{self.port}",
                subprotocols=[self.subprotocol],
                open_timeout=self.timeout,
                close_timeout=self.timeout,
                ping_interval=None,
                max_size=1 << 20,
                proxy=None,
            )
        except Exception as exc:
            raise WebUIConnectionError(
                f"could not connect to {self.host}:{self.port}: {exc}"
            ) from exc

    def close(self) -> None:
        """Close the WebSocket, if open."""

        socket, self._socket = self._socket, None
        if socket is not None:
            try:
                socket.close()
            except Exception:
                pass

    def __enter__(self) -> "MStarWebUIClient":
        self.connect()
        return self

    def __exit__(self, exc_type: Any, exc: Any, traceback: Any) -> None:
        self.close()

    def register_session_owner(self) -> dict[str, Any]:
        """Register the public owner URL required by the WebUI service."""

        response = self._request(
            "RegisterSessionOwner", {"url": self.owner_url}
        )
        result = response.get("args", {}).get("res")
        if result != 0:
            raise WebUIProtocolError(
                f"RegisterSessionOwner failed with result {result!r}"
            )
        return response

    def call_read(
        self, command: str, args: Mapping[str, Any] | None = None
    ) -> dict[str, Any]:
        """Call one of the allow-listed getter commands.

        This method rejects state-changing commands such as ``OpenApp``,
        ``OpenNativeUI`` and ``SetInputSource`` before anything is sent.
        """

        if command not in _READ_COMMAND_SET:
            raise ValueError(
                f"{command!r} is not a read-only WebUI command; "
                f"allowed commands: {', '.join(READ_COMMANDS)}"
            )
        if args is not None and not isinstance(args, Mapping):
            raise TypeError("args must be a mapping or None")
        return self._request(command, dict(args or {}))

    def get_api_version(self) -> dict[str, Any]:
        return self.call_read("GetApiVersion")

    def get_network_info(self) -> dict[str, Any]:
        return self.call_read("GetNetworkInfo")

    def get_app_list(self) -> dict[str, Any]:
        return self.call_read("GetAppList")

    def get_source_list(self) -> dict[str, Any]:
        return self.call_read("GetSourceList")

    def get_current_input_source(self) -> dict[str, Any]:
        return self.call_read("GetCurrentInputSource")

    def get_usb_info(self) -> dict[str, Any]:
        return self.call_read("GetUsbInfo")

    def get_ui_config(self) -> dict[str, Any]:
        return self.call_read("GetUIConfig")

    def get_dtv_time(self) -> dict[str, Any]:
        return self.call_read("GetDtvTime")

    def _request(self, name: str, args: Mapping[str, Any]) -> dict[str, Any]:
        socket = self._socket
        if socket is None:
            raise WebUIConnectionError("connect() must be called first")

        sequence = self._sequence
        self._sequence += 1
        request = {"sn": sequence, "name": name, "args": dict(args)}
        try:
            socket.send(json.dumps(request, separators=(",", ":")))
            while True:
                raw = socket.recv(timeout=self.timeout)
                if isinstance(raw, bytes):
                    raw = raw.decode("utf-8")
                if not isinstance(raw, str):
                    raise WebUIProtocolError("WebUI response is not text")
                try:
                    response = json.loads(raw)
                except json.JSONDecodeError as exc:
                    raise WebUIProtocolError(
                        f"invalid JSON response: {raw[:120]!r}"
                    ) from exc
                if not isinstance(response, dict):
                    raise WebUIProtocolError("WebUI response is not an object")
                response_sn = response.get("sn")
                if response_sn is not None and response_sn != sequence:
                    continue
                return response
        except WebUIError:
            raise
        except TimeoutError as exc:
            raise WebUITimeoutError(
                f"timeout waiting for {name} response"
            ) from exc
        except Exception as exc:
            raise WebUIConnectionError(
                f"WebSocket failed while calling {name}: {exc}"
            ) from exc
