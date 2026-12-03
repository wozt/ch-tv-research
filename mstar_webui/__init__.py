"""Read-only client for the MStar WebUI WebSocket service."""

from .client import (
    DEFAULT_OWNER_URL,
    DEFAULT_PORT,
    READ_COMMANDS,
    MStarWebUIClient,
    WebUIConnectionError,
    WebUIError,
    WebUIProtocolError,
    WebUITimeoutError,
)
from .control import (
    CONTROL_COMMANDS,
    FIXED_NATIVE_UI,
    ControlNotEnabledError,
    MStarWebUIControlClient,
)
from .discovery import CHANGHONG_OUIS, DiscoveryCandidate, discover_candidates

__all__ = [
    "DEFAULT_OWNER_URL",
    "DEFAULT_PORT",
    "READ_COMMANDS",
    "MStarWebUIClient",
    "WebUIConnectionError",
    "WebUIError",
    "WebUIProtocolError",
    "WebUITimeoutError",
    "CONTROL_COMMANDS",
    "FIXED_NATIVE_UI",
    "ControlNotEnabledError",
    "MStarWebUIControlClient",
    "CHANGHONG_OUIS",
    "DiscoveryCandidate",
    "discover_candidates",
]
