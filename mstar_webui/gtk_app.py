"""GTK3 dashboard for read-only inspection and explicitly gated controls.

The GUI is deliberately conservative: it can query the documented getters and
offer fixed, reversible app/source/native-UI controls only after the user
enables the control gate and confirms each action.  It does not send arbitrary
deep-links, arbitrary native-UI strings, key-injection frames, or exploit
payloads.
"""

from __future__ import annotations

import json
import threading
from datetime import datetime
from pathlib import Path
from typing import Any, Callable

import gi

gi.require_version("Gdk", "3.0")
gi.require_version("GdkPixbuf", "2.0")
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GdkPixbuf, GLib, Gtk

from .client import READ_COMMANDS, WebUIError
from .config import config_path, load_saved_discoveries, save_discoveries
from .control import FIXED_NATIVE_UI, KNOWN_APPS, MStarWebUIControlClient
from .discovery import DiscoveryCandidate, discover_candidates
from .home_assistant import HomeAssistantClient, HomeAssistantError


REMOTE_KEYS = (
    ("UP", 61442),
    ("DOWN", 61443),
    ("LEFT", 61440),
    ("RIGHT", 61441),
    ("RETURN", 13),
    ("BACK", 61557),
    ("INFO", 61460),
    ("HOME", 61445),
    ("PLAY", 61521),
    ("PAUSE", 61450),
    ("STOP", 61522),
    ("RED", 61506),
    ("GREEN", 61507),
    ("YELLOW", 61508),
    ("CYAN", 61509),
)

REMOTE_ORDER = (
    "power",
    "mute",
    "vol_down",
    "vol_up",
    "ch_down",
    "ch_up",
    "source",
    "menu",
    "up",
    "down",
    "left",
    "right",
    "enter",
    "exit",
    "info",
    "recall",
    "sleep",
    "red",
    "green",
    "yellow",
    "blue",
    "play",
    "pause",
    "stop",
    "rew",
    "fwd",
    "skip_prev",
    "skip_next",
    "0",
    "1",
    "2",
    "3",
    "4",
    "5",
    "6",
    "7",
    "8",
    "9",
)

REMOTE_LABELS = {
    "power": "⏻ Power",
    "mute": "Mute",
    "vol_down": "Volume −",
    "vol_up": "Volume +",
    "ch_down": "Channel −",
    "ch_up": "Channel +",
    "source": "Source",
    "menu": "Menu",
    "up": "▲",
    "down": "▼",
    "left": "◀",
    "right": "▶",
    "enter": "OK",
    "exit": "Exit",
    "info": "Info",
    "recall": "Recall",
    "sleep": "Sleep",
    "red": "Red",
    "green": "Green",
    "yellow": "Yellow",
    "blue": "Blue",
    "play": "Play",
    "pause": "Pause",
    "stop": "Stop",
    "rew": "Rewind",
    "fwd": "Fast-forward",
    "skip_prev": "Previous",
    "skip_next": "Next",
}

# Coordinates are relative to the bundled 272x1200 crop. They are deliberately
# approximate hit areas over the visible keys, not a new protocol surface.
REMOTE_HITBOXES = (
    ("power", 34, 32, 66, 66),
    ("mute", 174, 32, 66, 66),
    ("1", 35, 112, 64, 64),
    ("2", 104, 112, 64, 64),
    ("3", 173, 112, 64, 64),
    ("4", 35, 181, 64, 64),
    ("5", 104, 181, 64, 64),
    ("6", 173, 181, 64, 64),
    ("7", 35, 250, 64, 64),
    ("8", 104, 250, 64, 64),
    ("9", 173, 250, 64, 64),
    ("sleep", 35, 319, 64, 64),
    ("0", 104, 319, 64, 64),
    ("epg", 173, 319, 64, 64),
    ("info", 35, 388, 64, 54),
    ("recall", 173, 388, 64, 54),
    ("up", 94, 400, 84, 82),
    ("left", 35, 462, 64, 82),
    ("enter", 98, 453, 78, 90),
    ("right", 173, 462, 64, 82),
    ("down", 94, 525, 84, 82),
    ("menu", 35, 584, 64, 54),
    ("exit", 173, 584, 64, 54),
    ("vol_up", 35, 742, 64, 66),
    ("vol_down", 35, 820, 64, 66),
    ("source", 104, 742, 64, 72),
    ("audio", 104, 820, 64, 64),
    ("ch_up", 173, 742, 64, 66),
    ("ch_down", 173, 820, 64, 66),
    # The lower transport keys are deliberately narrow: the printed buttons
    # are small, slanted capsules rather than a regular rectangular grid.
    ("text", 35, 887, 54, 32),
    ("hold", 94, 887, 54, 32),
    ("sleep", 153, 887, 54, 32),
    ("source", 212, 887, 26, 32),
    ("play", 35, 927, 54, 32),
    ("pause", 94, 927, 54, 32),
    ("stop", 153, 927, 54, 32),
    ("rec", 207, 927, 31, 32),
    ("rew", 35, 968, 54, 32),
    ("skip_prev", 94, 968, 54, 32),
    ("skip_next", 153, 968, 54, 32),
    ("fwd", 207, 968, 31, 32),
    ("red", 35, 1020, 52, 52),
    ("green", 86, 1020, 52, 52),
    ("yellow", 137, 1020, 52, 52),
    ("blue", 188, 1020, 52, 52),
)

# Natural gaps between control groups in the reference image. These are
# intentionally unequal: a slice boundary must not bisect a physical key.
REMOTE_SLICE_BOUNDARIES = {
    1: (0, 1200),
    2: (0, 640, 1200),
    3: (0, 380, 740, 1200),
    4: (0, 380, 740, 895, 1200),
    5: (0, 380, 740, 895, 1015, 1200),
}

FINDINGS = (
    (
        "CONFIRMED",
        "MStar WebUI: unauthenticated LAN API",
        "TCP/3697 accepts the owner-registration sequence and exposes read-only getters plus separate state-changing methods.",
        "findings.md",
    ),
    (
        "OFFLINE",
        "Empty root password / ttyS0 shell",
        "Confirmed only in the recovered v1.1.8 image. Not verified against the installed v1.1.9 filesystem.",
        "analysis/persistence-audit.md",
    ),
    (
        "OFFLINE",
        "World-writable /Customer startup hooks",
        "A local file-write primitive would be needed; no LAN file-write path is confirmed.",
        "analysis/persistence-audit.md",
    ),
    (
        "LOCAL",
        "TvManager Binder transaction 83",
        "Shell-capable local Binder candidate; no WebUI-to-Binder route was established.",
        "findings.md",
    ),
    (
        "NOT EXPOSED",
        "HbbTV Wall Clock malformed datagram",
        "Static v1.1.8 out-of-bounds-read candidate; UDP/7682 was closed in the tested boot. No probe is exposed here.",
        "analysis/hbbtv-wallclock-audit.md",
    ),
    (
        "OFFLINE",
        "DIAL dial_data parser candidate",
        "Memory-safety defect reproduced in a local harness; the live route returned 403. No malformed request is sent by this GUI.",
        "analysis/dial-audit.md",
    ),
    (
        "UNCONFIRMED",
        "Chromium 47 / media parser candidates",
        "Old vendor fork and native parser hypotheses remain unconfirmed; no exploit payload is included.",
        "analysis/chromium47-source-audit.md",
    ),
)


def response_args(response: dict[str, Any]) -> dict[str, Any]:
    args = response.get("args", {})
    return args if isinstance(args, dict) else {}


class RemoteCompositeCanvas(Gtk.DrawingArea):
    """One stable widget that renders 1–5 non-uniform image slices."""

    def __init__(
        self,
        image_path: Path,
        hitboxes: tuple[tuple[str, int, int, int, int], ...],
        actions: dict[str, tuple[str, str]],
        on_click: Callable[[str, str, str], None],
        on_hover: Callable[[str | None], None],
        zoom: float = 0.62,
        slices: int = 3,
    ) -> None:
        super().__init__()
        self.pixbuf = GdkPixbuf.Pixbuf.new_from_file(str(image_path))
        self.hitboxes = hitboxes
        self.actions = actions
        self.on_click = on_click
        self.on_hover = on_hover
        self.zoom = zoom
        self.slices = slices
        self.gap = 12
        self.hovered: str | None = None
        self.canvas_width = round(self.pixbuf.get_width() * zoom)
        self.canvas_height = round(self.pixbuf.get_height() * zoom)
        self.set_size_request(
            self.canvas_width * 5 + self.gap * 4,
            self.canvas_height,
        )
        self.add_events(
            Gdk.EventMask.BUTTON_PRESS_MASK
            | Gdk.EventMask.POINTER_MOTION_MASK
            | Gdk.EventMask.LEAVE_NOTIFY_MASK
        )
        self.connect("draw", self._draw)
        self.connect("button-press-event", self._button_press)
        self.connect("motion-notify-event", self._motion)
        self.connect("leave-notify-event", self._leave)

    def set_slices(self, slices: int) -> None:
        self.slices = max(1, min(slices, 5))
        self.hovered = None
        self.queue_draw()

    def _boundaries(self) -> tuple[int, ...]:
        return REMOTE_SLICE_BOUNDARIES[self.slices]

    def _origin_x(self) -> float:
        content_width = self.canvas_width * self.slices + self.gap * (self.slices - 1)
        return max(0.0, (self.canvas_width * 5 + self.gap * 4 - content_width) / 2)

    def _hit(self, x: float, y: float) -> str | None:
        origin = self._origin_x()
        relative = x - origin
        if relative < 0:
            return None
        step = self.canvas_width + self.gap
        index = int(relative // step)
        if index >= self.slices or relative - index * step > self.canvas_width:
            return None
        boundaries = self._boundaries()
        local_y = y / self.zoom
        slice_height = boundaries[index + 1] - boundaries[index]
        if local_y < 0 or local_y > slice_height:
            return None
        global_y = boundaries[index] + local_y
        for suffix, left, top, width, height in self.hitboxes:
            if suffix in self.actions and left <= relative - index * step <= left + width and top <= global_y <= top + height:
                return suffix
        return None

    def _draw(self, _widget: Gtk.DrawingArea, cr: Any) -> bool:
        cr.set_source_rgb(0.12, 0.13, 0.14)
        cr.paint()
        boundaries = self._boundaries()
        origin = self._origin_x()
        for index in range(self.slices):
            start, end = boundaries[index], boundaries[index + 1]
            height = end - start
            sub = self.pixbuf.new_subpixbuf(0, start, self.pixbuf.get_width(), height)
            scaled = sub.scale_simple(self.canvas_width, round(height * self.zoom), GdkPixbuf.InterpType.BILINEAR)
            x = origin + index * (self.canvas_width + self.gap)
            Gdk.cairo_set_source_pixbuf(cr, scaled, x, 0)
            cr.paint()
        if self.hovered is not None:
            for suffix, left, top, width, height in self.hitboxes:
                if suffix != self.hovered:
                    continue
                for index in range(self.slices):
                    start, end = boundaries[index], boundaries[index + 1]
                    if start <= top <= end:
                        x = origin + index * (self.canvas_width + self.gap) + left * self.zoom
                        y = (top - start) * self.zoom
                        cr.set_source_rgba(0.16, 0.63, 1.0, 0.45)
                        cr.rectangle(x, y, width * self.zoom, height * self.zoom)
                        cr.fill_preserve()
                        cr.set_source_rgba(0.75, 0.92, 1.0, 0.95)
                        cr.set_line_width(2.0)
                        cr.stroke()
                        break
        return False

    def _motion(self, _widget: Gtk.DrawingArea, event: Gdk.EventMotion) -> bool:
        suffix = self._hit(event.x, event.y)
        if suffix != self.hovered:
            self.hovered = suffix
            self.on_hover(suffix)
            self.queue_draw()
        return False

    def _leave(self, _widget: Gtk.DrawingArea, _event: Gdk.EventCrossing) -> bool:
        if self.hovered is not None:
            self.hovered = None
            self.on_hover(None)
            self.queue_draw()
        return False

    def _button_press(self, _widget: Gtk.DrawingArea, event: Gdk.EventButton) -> bool:
        if event.button != 1:
            return False
        suffix = self._hit(event.x, event.y)
        if suffix is None:
            return False
        friendly_name, entity_id = self.actions[suffix]
        self.on_click(suffix, friendly_name, entity_id)
        return True


class TVSession:
    """Thread-safe owner of one WebUI connection."""

    def __init__(self, host: str, port: int, timeout: float) -> None:
        self.host = host
        self.port = port
        self.timeout = timeout
        self.client: MStarWebUIControlClient | None = None
        self.lock = threading.RLock()

    def connect_and_snapshot(self) -> dict[str, dict[str, Any]]:
        with self.lock:
            client = MStarWebUIControlClient(
                self.host, port=self.port, timeout=self.timeout
            )
            try:
                client.connect()
                client.register_session_owner()
                snapshot = {
                    command: client.call_read(command)
                    for command in READ_COMMANDS
                }
            except Exception:
                client.close()
                raise
            self.client = client
            return snapshot

    def refresh(self) -> dict[str, dict[str, Any]]:
        with self.lock:
            if self.client is None:
                raise WebUIError("not connected")
            return {
                command: self.client.call_read(command)
                for command in READ_COMMANDS
            }

    def refresh_command(self, command: str) -> dict[str, Any]:
        with self.lock:
            if self.client is None:
                raise WebUIError("not connected")
            return self.client.call_read(command)

    def set_controls_enabled(self, enabled: bool) -> None:
        with self.lock:
            if self.client is not None:
                self.client.set_state_changes_enabled(enabled)

    def control(self, operation: Callable[[MStarWebUIControlClient], Any]) -> Any:
        with self.lock:
            if self.client is None:
                raise WebUIError("not connected")
            return operation(self.client)

    def close(self) -> None:
        with self.lock:
            if self.client is not None:
                self.client.close()
                self.client = None


class TVControlWindow(Gtk.ApplicationWindow):
    def __init__(self, application: Gtk.Application) -> None:
        super().__init__(application=application)
        self.set_title("CHiQ U43H7L — WebUI control")
        self.set_default_size(1120, 760)
        self.session: TVSession | None = None
        self.control_buttons: list[Gtk.Widget] = []
        self.app_buttons: list[Gtk.Widget] = []
        self.source_buttons: list[Gtk.Widget] = []
        self.snapshot: dict[str, dict[str, Any]] = {}
        self.app_names: list[str] = []
        self.summary_values: dict[str, Gtk.Label] = {}
        self.last_snapshot_time: str | None = None
        self.ha_client: HomeAssistantClient | None = None
        self.ha_scripts: dict[str, str] = {}
        self.ha_buttons: list[Gtk.Button] = []
        self.ha_image_buttons: list[Gtk.Button] = []
        self.remote_image_available = False
        self.remote_image_canvases: list[RemoteCompositeCanvas] = []
        self.remote_image_canvas: RemoteCompositeCanvas | None = None
        self.remote_image_actions: dict[str, tuple[str, str]] = {}
        self.remote_image_path = (
            Path(__file__).resolve().parents[1]
            / "assets"
            / "chiq-u43h7lx-remote.png"
        )
        self.dotenv_path = Path(__file__).resolve().parents[1] / "secret" / ".env"
        self.discovery_results: list[
            tuple[DiscoveryCandidate, dict[str, dict[str, Any]], TVSession | None]
        ] = []
        self.saved_discoveries = load_saved_discoveries()

        self._build_ui()
        self._populate_saved_discoveries()
        self._set_connected(False)

    def _build_ui(self) -> None:
        root = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        root.set_border_width(10)
        self.add(root)

        connection = Gtk.Grid(column_spacing=8, row_spacing=6)
        root.pack_start(connection, False, False, 0)
        connection.attach(Gtk.Label(label="TV host"), 0, 0, 1, 1)
        self.host_entry = Gtk.Entry()
        self.host_entry.set_placeholder_text("private LAN address or hostname")
        self.host_entry.set_hexpand(True)
        connection.attach(self.host_entry, 1, 0, 1, 1)
        connection.attach(Gtk.Label(label="Port"), 2, 0, 1, 1)
        self.port_entry = Gtk.Entry(text="3697")
        self.port_entry.set_width_chars(6)
        connection.attach(self.port_entry, 3, 0, 1, 1)
        connection.attach(Gtk.Label(label="Timeout"), 4, 0, 1, 1)
        self.timeout_entry = Gtk.Entry(text="5")
        self.timeout_entry.set_width_chars(5)
        connection.attach(self.timeout_entry, 5, 0, 1, 1)
        self.connect_button = Gtk.Button(label="Connect")
        self.connect_button.connect("clicked", self._on_connect)
        connection.attach(self.connect_button, 6, 0, 1, 1)
        self.refresh_button = Gtk.Button(label="Refresh read-only state")
        self.refresh_button.connect("clicked", self._on_refresh)
        connection.attach(self.refresh_button, 7, 0, 1, 1)
        self.discover_button = Gtk.Button(label="Auto-discover LAN")
        self.discover_button.set_tooltip_text(
            "Read-only scan of directly connected IPv4 networks for TCP/3697"
        )
        self.discover_button.connect("clicked", self._on_discover)
        connection.attach(self.discover_button, 8, 0, 1, 1)

        self.controls_check = Gtk.CheckButton(
            label="Enable reversible remote controls"
        )
        self.controls_check.set_tooltip_text(
            "Required before any app, source, settings, media, or screen-cast action."
        )
        self.controls_check.connect("toggled", self._on_controls_toggled)
        connection.attach(self.controls_check, 1, 1, 3, 1)
        self.status_label = Gtk.Label(label="Disconnected")
        self.status_label.set_xalign(0)
        connection.attach(self.status_label, 4, 1, 5, 1)
        self.discovery_combo = Gtk.ComboBoxText()
        self.discovery_combo.set_hexpand(True)
        self.discovery_combo.set_sensitive(False)
        self.discovery_combo.set_tooltip_text(
            "WebUI candidates found by the read-only LAN scan"
        )
        self.discovery_combo.connect("changed", self._on_discovery_selected)
        connection.attach(Gtk.Label(label="Discovered TVs"), 0, 2, 1, 1)
        connection.attach(self.discovery_combo, 1, 2, 8, 1)
        self.saved_combo = Gtk.ComboBoxText()
        self.saved_combo.set_hexpand(True)
        self.saved_combo.set_sensitive(False)
        self.saved_combo.set_tooltip_text(
            f"Local discovery metadata: {config_path()}"
        )
        connection.attach(Gtk.Label(label="Saved TVs"), 0, 3, 1, 1)
        connection.attach(self.saved_combo, 1, 3, 6, 1)
        self.use_saved_button = Gtk.Button(label="Use saved")
        self.use_saved_button.connect("clicked", self._on_use_saved)
        connection.attach(self.use_saved_button, 7, 3, 2, 1)

        self.notebook = Gtk.Notebook()
        self.notebook.set_hexpand(True)
        self.notebook.set_vexpand(True)
        root.pack_start(self.notebook, True, True, 0)

        self.dashboard_box = Gtk.Box(
            orientation=Gtk.Orientation.VERTICAL, spacing=8
        )
        self.dashboard_box.set_border_width(10)
        self.dashboard_summary = Gtk.Grid(column_spacing=14, row_spacing=6)
        self.dashboard_box.pack_start(self.dashboard_summary, False, False, 0)
        for column, (key, title) in enumerate(
            (
                ("api", "WebUI API"),
                ("network", "Network"),
                ("input", "Input"),
                ("usb", "USB"),
                ("apps", "Apps"),
                ("sources", "Sources"),
            )
        ):
            frame = Gtk.Frame(label=title)
            value = Gtk.Label(label="—", xalign=0)
            value.set_margin_start(8)
            value.set_margin_end(8)
            value.set_margin_top(6)
            value.set_margin_bottom(6)
            frame.add(value)
            self.dashboard_summary.attach(frame, column % 3, column // 3, 1, 1)
            self.summary_values[key] = value

        dashboard_actions = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
        self.copy_snapshot_button = Gtk.Button(label="Copy JSON")
        self.copy_snapshot_button.connect("clicked", self._on_copy_snapshot)
        dashboard_actions.pack_start(self.copy_snapshot_button, False, False, 0)
        self.export_snapshot_button = Gtk.Button(label="Export JSON…")
        self.export_snapshot_button.connect("clicked", self._on_export_snapshot)
        dashboard_actions.pack_start(self.export_snapshot_button, False, False, 0)
        dashboard_actions.pack_start(
            Gtk.Label(label="Read-only getter:"), False, False, 8
        )
        self.getter_combo = Gtk.ComboBoxText()
        for command in READ_COMMANDS:
            self.getter_combo.append_text(command)
        self.getter_combo.set_active(0)
        dashboard_actions.pack_start(self.getter_combo, False, False, 0)
        self.refresh_getter_button = Gtk.Button(label="Refresh getter")
        self.refresh_getter_button.connect("clicked", self._on_refresh_getter)
        dashboard_actions.pack_start(self.refresh_getter_button, False, False, 0)
        self.dashboard_box.pack_start(dashboard_actions, False, False, 0)
        self.dashboard_view = self._make_text_view()
        self.dashboard_box.pack_start(self._scroll(self.dashboard_view), True, True, 0)
        self.notebook.append_page(
            self.dashboard_box, Gtk.Label(label="Dashboard")
        )

        self.apps_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        self.apps_box.set_border_width(10)
        self.app_search = Gtk.SearchEntry()
        self.app_search.set_placeholder_text("Filter discovered applications")
        self.app_search.connect("search-changed", self._on_app_filter_changed)
        self.apps_box.pack_start(self.app_search, False, False, 0)
        self.apps_box.pack_start(
            Gtk.Label(
                label="Known applications from GetAppList. Launching an app requires the control gate and confirmation."
            ),
            False,
            False,
            0,
        )
        self.apps_grid = Gtk.Grid(column_spacing=8, row_spacing=8)
        self.apps_box.pack_start(self.apps_grid, False, False, 0)
        self.notebook.append_page(self._scroll(self.apps_box), Gtk.Label(label="Apps"))

        self.sources_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        self.sources_box.set_border_width(10)
        self.sources_box.pack_start(
            Gtk.Label(label="ReturnToInputSource is the source-switch path used by HomePortal."),
            False,
            False,
            0,
        )
        self.sources_grid = Gtk.Grid(column_spacing=8, row_spacing=8)
        self.sources_box.pack_start(self.sources_grid, False, False, 0)
        native_frame = Gtk.Frame(label="Fixed native UI actions")
        native_grid = Gtk.Grid(column_spacing=8, row_spacing=8)
        native_grid.set_border_width(8)
        native_frame.add(native_grid)
        self.sources_box.pack_start(native_frame, False, False, 8)
        for column, (action, label) in enumerate(
            (("settings", "Settings"), ("media", "Media player"), ("screen-cast", "Screen Cast"))
        ):
            button = Gtk.Button(label=label)
            button.connect("clicked", self._on_native_action, action, label)
            native_grid.attach(button, column, 0, 1, 1)
            self.control_buttons.append(button)
        self.notebook.append_page(self._scroll(self.sources_box), Gtk.Label(label="Sources"))

        self.remote_box = self._build_remote_tab()
        self.notebook.append_page(self._scroll(self.remote_box), Gtk.Label(label="Remote"))

        self.findings_box = self._build_findings_tab()
        self.notebook.append_page(self._scroll(self.findings_box), Gtk.Label(label="Findings"))

        self.log_view = self._make_text_view()
        self.log_view.set_size_request(-1, 100)
        root.pack_start(Gtk.Label(label="Activity log", xalign=0), False, False, 0)
        root.pack_start(self._scroll(self.log_view), False, False, 0)

    @staticmethod
    def _make_text_view() -> Gtk.TextView:
        view = Gtk.TextView()
        view.set_editable(False)
        view.set_cursor_visible(False)
        view.set_monospace(True)
        view.set_wrap_mode(Gtk.WrapMode.WORD_CHAR)
        return view

    @staticmethod
    def _scroll(widget: Gtk.Widget) -> Gtk.ScrolledWindow:
        scroll = Gtk.ScrolledWindow()
        scroll.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        scroll.add(widget)
        return scroll

    def _build_remote_tab(self) -> Gtk.Box:
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        box.set_border_width(10)
        info = Gtk.Label(
            label=(
                "Home Assistant bridge: commands are loaded from the local .env "
                "and discovered script.changhong_* entities. No token is displayed."
            )
        )
        info.set_line_wrap(True)
        info.set_xalign(0)
        box.pack_start(info, False, False, 0)

        ha_controls = Gtk.Grid(column_spacing=8, row_spacing=6)
        self.ha_load_button = Gtk.Button(label="Load Home Assistant remote")
        self.ha_load_button.connect("clicked", self._on_ha_load)
        ha_controls.attach(self.ha_load_button, 0, 0, 1, 1)
        self.ha_refresh_button = Gtk.Button(label="Refresh commands")
        self.ha_refresh_button.set_sensitive(False)
        self.ha_refresh_button.connect("clicked", self._on_ha_refresh)
        ha_controls.attach(self.ha_refresh_button, 1, 0, 1, 1)
        self.ha_status_label = Gtk.Label(label="Home Assistant not loaded", xalign=0)
        ha_controls.attach(self.ha_status_label, 2, 0, 2, 1)
        self.ha_controls_check = Gtk.CheckButton(
            label="Enable Home Assistant remote actions"
        )
        self.ha_controls_check.set_sensitive(False)
        self.ha_controls_check.connect("toggled", self._on_ha_controls_toggled)
        ha_controls.attach(self.ha_controls_check, 0, 1, 2, 1)
        ha_controls.attach(Gtk.Label(label="Grid columns:"), 2, 1, 1, 1)
        self.remote_layout_combo = Gtk.ComboBoxText()
        for columns in range(1, 6):
            self.remote_layout_combo.append_text(str(columns))
        self.remote_layout_combo.set_active(3)
        self.remote_layout_combo.connect("changed", self._on_remote_layout_changed)
        ha_controls.attach(self.remote_layout_combo, 3, 1, 1, 1)
        ha_controls.attach(Gtk.Label(label="Image slices:"), 4, 1, 1, 1)
        self.remote_slices_combo = Gtk.ComboBoxText()
        for slices in range(1, 6):
            self.remote_slices_combo.append_text(str(slices))
        # Three horizontal slices keep the full handset visible in the normal
        # dashboard window; 1, 2, 4, and 5 remain available for other layouts.
        self.remote_slices_combo.set_active(2)
        self.remote_slices_combo.connect("changed", self._on_remote_slices_changed)
        ha_controls.attach(self.remote_slices_combo, 5, 1, 1, 1)
        ha_controls.attach(Gtk.Label(label="View:"), 6, 1, 1, 1)
        self.remote_mode_combo = Gtk.ComboBoxText()
        self.remote_mode_combo.append_text("Interactive image")
        self.remote_mode_combo.append_text("Button grid")
        self.remote_mode_combo.set_active(0)
        self.remote_mode_combo.connect("changed", self._on_remote_mode_changed)
        ha_controls.attach(self.remote_mode_combo, 7, 1, 1, 1)
        box.pack_start(ha_controls, False, False, 0)

        self.remote_hint_label = Gtk.Label(
            label="Load the bridge, enable actions, then move over a key to see its mapping."
        )
        self.remote_hint_label.set_xalign(0)
        self.remote_hint_label.set_line_wrap(True)
        box.pack_start(self.remote_hint_label, False, False, 0)

        self.remote_flow = Gtk.FlowBox()
        self.remote_flow.set_selection_mode(Gtk.SelectionMode.NONE)
        self.remote_flow.set_row_spacing(8)
        self.remote_flow.set_column_spacing(8)
        self.remote_flow.set_homogeneous(True)
        self.remote_flow.set_min_children_per_line(4)
        self.remote_flow.set_max_children_per_line(4)
        self.remote_flow.set_valign(Gtk.Align.START)
        self.remote_flow.add(
            Gtk.Label(label="Load Home Assistant to populate the remote buttons.")
        )
        remote_scroll = Gtk.ScrolledWindow()
        remote_scroll.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        remote_scroll.set_vexpand(True)
        remote_scroll.add(self.remote_flow)

        self.remote_image_stack = Gtk.Stack()
        self.remote_image_stack.set_halign(Gtk.Align.FILL)
        self.remote_image_stack.set_hexpand(True)
        self.remote_image_stack.set_transition_type(Gtk.StackTransitionType.CROSSFADE)
        self.remote_image_stack.add_named(remote_scroll, "grid")
        if self.remote_image_path.exists():
            self.remote_image_available = True
            self.remote_image_canvas = RemoteCompositeCanvas(
                self.remote_image_path,
                REMOTE_HITBOXES,
                self.remote_image_actions,
                self._on_remote_canvas_click,
                self._on_remote_hover,
                slices=3,
            )
            image_scroll = Gtk.ScrolledWindow()
            image_scroll.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
            image_scroll.set_vexpand(True)
            image_scroll.set_hexpand(True)
            image_scroll.add(self.remote_image_canvas)
            self.remote_image_stack.add_named(image_scroll, "image")
            self.remote_image_stack.show_all()
            self.remote_image_stack.set_visible_child_name("image")
        else:
            self.remote_image_box = None
            self.remote_image_stack.set_visible_child_name("grid")
        box.pack_start(self.remote_image_stack, True, True, 0)
        # Render the reference immediately; loading Home Assistant only adds
        # the mapped hit areas and must not leave an empty remote pane.
        self._rebuild_remote_image()

        reference = Gtk.Label(
            label=(
                "Reference image: similar CHiQ handset, not guaranteed to match "
                "the U43H7L exactly. Highlighted hit areas call only your "
                "discovered Home Assistant scripts."
            )
        )
        reference.set_line_wrap(True)
        reference.set_xalign(0)
        box.pack_start(reference, False, False, 0)
        reference_link = Gtk.LinkButton.new_with_label(
            "https://www.emerx.cz/images/stories/1625945/chiq-l32h7n.jpg",
            "Open CHiQ remote reference image",
        )
        reference_link.set_halign(Gtk.Align.START)
        box.pack_start(reference_link, False, False, 0)
        return box

    def _on_ha_load(self, _button: Gtk.Button) -> None:
        self.ha_load_button.set_sensitive(False)
        self.ha_status_label.set_text("Loading Home Assistant entities…")
        try:
            timeout = max(0.5, min(float(self.timeout_entry.get_text()), 10.0))
        except ValueError:
            timeout = 5.0

        def work() -> tuple[HomeAssistantClient, dict[str, str]]:
            client = HomeAssistantClient.from_dotenv(
                self.dotenv_path, timeout=timeout
            )
            return client, client.discover_changhong_scripts()

        self._run_async(work, self._ha_loaded, self._ha_failed)

    def _on_ha_refresh(self, _button: Gtk.Button) -> None:
        self._on_ha_load(_button)

    def _ha_loaded(
        self, result: tuple[HomeAssistantClient, dict[str, str]]
    ) -> None:
        self.ha_client, self.ha_scripts = result
        self.ha_load_button.set_sensitive(True)
        self.ha_refresh_button.set_sensitive(True)
        self.ha_controls_check.set_sensitive(bool(self.ha_scripts))
        self.ha_status_label.set_text(
            f"Loaded {len(self.ha_scripts)} Changhong Home Assistant commands"
        )
        self._render_ha_buttons()
        self._log(f"Loaded {len(self.ha_scripts)} Home Assistant remote commands")

    def _ha_failed(self, exc: Exception) -> None:
        self.ha_load_button.set_sensitive(True)
        self.ha_refresh_button.set_sensitive(self.ha_client is not None)
        self.ha_controls_check.set_sensitive(False)
        self.ha_status_label.set_text("Home Assistant unavailable")
        self._show_error(str(exc))
        self._log(f"Home Assistant error: {exc}")

    def _render_ha_buttons(self) -> None:
        for child in self.remote_flow.get_children():
            self.remote_flow.remove(child)
        self.ha_buttons = []
        self.ha_image_buttons = []
        self.remote_image_actions = {
            entity_id.split("changhong_", 1)[-1]: (friendly, entity_id)
            for friendly, entity_id in self.ha_scripts.items()
        }
        if not self.ha_scripts:
            self.remote_flow.add(
                Gtk.Label(label="No script.changhong_* entity was found.")
            )
            self.remote_flow.show_all()
            self._rebuild_remote_image()
            return

        order = {suffix: index for index, suffix in enumerate(REMOTE_ORDER)}
        commands = sorted(
            self.ha_scripts.items(),
            key=lambda item: (
                order.get(item[1].split("changhong_", 1)[-1], 1000),
                item[0].casefold(),
            ),
        )
        for friendly_name, entity_id in commands:
            suffix = entity_id.split("changhong_", 1)[-1]
            label = REMOTE_LABELS.get(suffix, friendly_name)
            button = Gtk.Button(label=label)
            button.set_tooltip_text(f"{friendly_name}  ({entity_id})")
            button.connect(
                "clicked", self._on_ha_remote_clicked, friendly_name, entity_id
            )
            self.remote_flow.add(button)
            self.ha_buttons.append(button)
        self.remote_flow.show_all()
        self._rebuild_remote_image()
        self._update_ha_sensitivity()

    def _rebuild_remote_image(self) -> None:
        if not self.remote_image_available or self.remote_image_canvas is None:
            return
        try:
            slices = int(self.remote_slices_combo.get_active_text() or "1")
        except ValueError:
            slices = 1
        slices = max(1, min(slices, 5))
        self.remote_image_canvas.actions = self.remote_image_actions
        self.remote_image_canvas.set_slices(slices)
        self.remote_image_canvases = [self.remote_image_canvas]
        self.ha_image_buttons = [self.remote_image_canvas]
        if self.remote_mode_combo.get_active() == 0:
            self.remote_image_stack.set_visible_child_name("image")
        self._update_ha_sensitivity()

    def _on_ha_controls_toggled(self, button: Gtk.CheckButton) -> None:
        self._update_ha_sensitivity()
        self._log(
            "Home Assistant remote "
            + ("enabled" if button.get_active() else "disabled")
        )

    def _update_ha_sensitivity(self) -> None:
        enabled = bool(
            self.ha_client
            and self.ha_scripts
            and self.ha_controls_check.get_active()
        )
        for button in self.ha_buttons:
            button.set_sensitive(enabled)
        for button in self.ha_image_buttons:
            button.set_sensitive(enabled)

    def _on_remote_layout_changed(self, combo: Gtk.ComboBoxText) -> None:
        text = combo.get_active_text()
        if not text:
            return
        columns = max(1, min(int(text), 5))
        self.remote_flow.set_min_children_per_line(columns)
        self.remote_flow.set_max_children_per_line(columns)

    def _on_remote_slices_changed(self, _combo: Gtk.ComboBoxText) -> None:
        self._rebuild_remote_image()

    def _on_remote_hover(self, suffix: str | None) -> None:
        if suffix is None:
            self.remote_hint_label.set_text(
                "Move over a key to see its mapping; click only after enabling actions."
            )
            return
        command = self.remote_image_actions.get(suffix)
        if command is None:
            return
        friendly_name, entity_id = command
        label = REMOTE_LABELS.get(suffix, friendly_name)
        self.remote_hint_label.set_text(f"{label}  ·  {friendly_name}  ·  {entity_id}")

    def _on_remote_mode_changed(self, combo: Gtk.ComboBoxText) -> None:
        if combo.get_active() == 0:
            self.remote_image_stack.set_visible_child_name("image")
        else:
            self.remote_image_stack.set_visible_child_name("grid")

    def _on_remote_canvas_click(
        self, _suffix: str, friendly_name: str, entity_id: str
    ) -> None:
        self._on_ha_remote_clicked(None, friendly_name, entity_id)

    def _on_ha_remote_clicked(
        self, _button: Gtk.Button | None, friendly_name: str, entity_id: str
    ) -> None:
        if self.ha_client is None or not self.ha_controls_check.get_active():
            self._show_error("Enable Home Assistant remote actions first.")
            return
        if not self._confirm(
            f"Send Home Assistant command '{friendly_name}' to the TV?"
        ):
            return
        client = self.ha_client
        self.ha_status_label.set_text(f"Sending {friendly_name}…")
        self._run_async(
            lambda: client.turn_on_script(entity_id),
            lambda _response: self._ha_command_succeeded(friendly_name),
            self._ha_failed,
        )

    def _ha_command_succeeded(self, friendly_name: str) -> None:
        self.ha_status_label.set_text(f"Sent: {friendly_name}")
        self._log(f"Home Assistant remote command sent: {friendly_name}")

    def _build_findings_tab(self) -> Gtk.Box:
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        box.set_border_width(10)
        intro = Gtk.Label(
            label="Known findings are evidence inventory only. This GUI contains no exploit payloads or malformed-input probes."
        )
        intro.set_line_wrap(True)
        intro.set_xalign(0)
        box.pack_start(intro, False, False, 0)
        list_box = Gtk.ListBox()
        list_box.set_selection_mode(Gtk.SelectionMode.NONE)
        for status, title, detail, evidence in FINDINGS:
            row = Gtk.ListBoxRow()
            grid = Gtk.Grid(column_spacing=10, row_spacing=3)
            grid.set_border_width(8)
            badge = Gtk.Label(label=status, xalign=0)
            badge.set_width_chars(13)
            title_label = Gtk.Label(label=title, xalign=0)
            title_label.set_markup(f"<b>{GLib.markup_escape_text(title)}</b>")
            detail_label = Gtk.Label(label=f"{detail}\nEvidence: {evidence}", xalign=0)
            detail_label.set_line_wrap(True)
            detail_label.set_hexpand(True)
            grid.attach(badge, 0, 0, 1, 2)
            grid.attach(title_label, 1, 0, 1, 1)
            grid.attach(detail_label, 1, 1, 1, 1)
            row.add(grid)
            list_box.add(row)
        box.pack_start(list_box, False, False, 0)
        return box

    def _set_connected(self, connected: bool) -> None:
        self.connect_button.set_label("Disconnect" if connected else "Connect")
        self.refresh_button.set_sensitive(connected)
        self.copy_snapshot_button.set_sensitive(bool(self.snapshot))
        self.export_snapshot_button.set_sensitive(bool(self.snapshot))
        self.refresh_getter_button.set_sensitive(connected)
        self.controls_check.set_sensitive(connected)
        self.discover_button.set_sensitive(not connected)
        self.use_saved_button.set_sensitive(bool(self.saved_discoveries) and not connected)
        if not connected:
            self.controls_check.set_active(False)
        self._update_control_sensitivity()

    def _populate_saved_discoveries(self) -> None:
        self.saved_combo.remove_all()
        for entry in self.saved_discoveries:
            seen = entry.get("seen_at") or "unknown date"
            mac = entry.get("mac") or "MAC unavailable"
            self.saved_combo.append_text(
                f"{entry['host']}:{entry.get('port', 3697)} — {mac} — {seen}"
            )
        self.saved_combo.set_active(0 if self.saved_discoveries else -1)
        self.saved_combo.set_sensitive(bool(self.saved_discoveries))
        self.use_saved_button.set_sensitive(bool(self.saved_discoveries))

    def _on_use_saved(self, _button: Gtk.Button) -> None:
        index = self.saved_combo.get_active()
        if index < 0 or index >= len(self.saved_discoveries):
            self._show_error("Select a saved TV first.")
            return
        entry = self.saved_discoveries[index]
        self.host_entry.set_text(entry["host"])
        self.port_entry.set_text(str(entry.get("port", 3697)))
        self.status_label.set_text("Saved candidate loaded; click Connect")
        self._log(f"Loaded saved discovery for {entry['host']}")

    def _on_discover(self, _button: Gtk.Button) -> None:
        if self.session is not None:
            self._show_error("Disconnect from the current TV before scanning.")
            return
        try:
            timeout = min(float(self.timeout_entry.get_text()), 1.0)
        except ValueError:
            self._show_error("Timeout must be numeric.")
            return
        self.discover_button.set_sensitive(False)
        self.status_label.set_text("Scanning local IPv4 networks (TCP/3697)…")

        def work() -> list[
            tuple[DiscoveryCandidate, dict[str, dict[str, Any]], TVSession | None]
        ]:
            results: list[
                tuple[DiscoveryCandidate, dict[str, dict[str, Any]], TVSession | None]
            ] = []
            for candidate in discover_candidates(timeout=timeout):
                session = TVSession(candidate.host, 3697, timeout)
                try:
                    snapshot = session.connect_and_snapshot()
                except Exception:
                    session.close()
                    results.append((candidate, {}, None))
                else:
                    results.append((candidate, snapshot, session))
            return results

        self._run_async(work, self._discovery_finished, self._operation_failed)

    def _discovery_finished(
        self,
        results: list[
            tuple[DiscoveryCandidate, dict[str, dict[str, Any]], TVSession | None]
        ],
    ) -> None:
        # Keep only the first verified session open; other candidates retain
        # their read-only snapshot and can be connected explicitly later.
        for index, (candidate, snapshot, session) in enumerate(results):
            if index > 0 and session is not None:
                session.close()
                results[index] = (candidate, snapshot, None)
        try:
            save_discoveries((candidate for candidate, _snapshot, _session in results))
            self.saved_discoveries = load_saved_discoveries()
            self._populate_saved_discoveries()
        except (OSError, TypeError, ValueError) as exc:
            self._log(f"Could not save discovery metadata: {exc}")
        self.discovery_results = results
        self.discovery_combo.remove_all()
        for candidate, _snapshot, _session in results:
            self.discovery_combo.append_text(candidate.label)
        self.discovery_combo.set_sensitive(bool(results))
        self.discover_button.set_sensitive(self.session is None)
        if not results:
            self.status_label.set_text("No TCP/3697 WebUI candidate found")
            self._log("LAN discovery: no WebUI candidate")
            return

        self.discovery_combo.set_active(0)
        candidate, snapshot, session = results[0]
        self.host_entry.set_text(candidate.host)
        self.snapshot = snapshot
        self.session = session
        if session is not None:
            self._set_connected(True)
            self.status_label.set_text("Auto-discovered; read-only state loaded")
            self._render_snapshot()
            self._render_apps()
            self._render_sources()
        else:
            self.status_label.set_text("Candidate found; WebUI snapshot failed")
        self._log(f"LAN discovery: {candidate.label}")

    def _on_discovery_selected(self, combo: Gtk.ComboBoxText) -> None:
        index = combo.get_active()
        if index < 0 or index >= len(self.discovery_results):
            return
        candidate, snapshot, session = self.discovery_results[index]
        if self.session is not None and self.session is not session:
            self.session.close()
        self.session = session
        self.host_entry.set_text(candidate.host)
        self.snapshot = snapshot
        self._render_snapshot()
        self._render_apps()
        self._render_sources()
        if session is None:
            self._set_connected(False)
            self.status_label.set_text("Candidate selected; click Connect")
        else:
            self._set_connected(True)
            self.status_label.set_text("Auto-discovered; read-only state loaded")

    def _update_control_sensitivity(self) -> None:
        enabled = bool(self.session and self.controls_check.get_active())
        for button in self.control_buttons:
            button.set_sensitive(enabled)

    def _on_connect(self, _button: Gtk.Button) -> None:
        if self.session is not None:
            self._disconnect()
            return
        host = self.host_entry.get_text().strip()
        if not host:
            self._show_error("Enter the TV hostname or private LAN address first.")
            return
        try:
            port = int(self.port_entry.get_text())
            timeout = float(self.timeout_entry.get_text())
        except ValueError:
            self._show_error("Port and timeout must be numeric.")
            return
        self.status_label.set_text("Connecting (read-only snapshot)…")
        self.connect_button.set_sensitive(False)

        def work() -> dict[str, dict[str, Any]]:
            session = TVSession(host, port, timeout)
            snapshot = session.connect_and_snapshot()
            self.session = session
            return snapshot

        self._run_async(work, self._connected, self._connection_failed)

    def _disconnect(self) -> None:
        if self.session is not None:
            self.session.close()
        self.session = None
        self.snapshot = {}
        self.app_names = []
        self.app_search.set_text("")
        self._render_snapshot()
        self._render_apps()
        self._render_sources()
        self._set_connected(False)
        self.status_label.set_text("Disconnected")
        self._log("Disconnected")

    def _on_refresh(self, _button: Gtk.Button) -> None:
        if self.session is None:
            return
        self.status_label.set_text("Refreshing read-only state…")
        self._run_async(self.session.refresh, self._refreshed, self._operation_failed)

    def _on_controls_toggled(self, button: Gtk.CheckButton) -> None:
        if self.session is not None:
            self.session.set_controls_enabled(button.get_active())
        self._update_control_sensitivity()
        self._log(
            "Reversible controls " + ("enabled" if button.get_active() else "disabled")
        )

    def _connected(self, snapshot: dict[str, dict[str, Any]]) -> None:
        self.snapshot = snapshot
        self.connect_button.set_sensitive(True)
        self._set_connected(True)
        self.status_label.set_text("Connected; read-only state loaded")
        self._render_snapshot()
        self._render_apps()
        self._render_sources()
        self._log("Connected and completed read-only snapshot")

    def _refreshed(self, snapshot: dict[str, dict[str, Any]]) -> None:
        self.snapshot = snapshot
        self.status_label.set_text("Connected; state refreshed")
        self._render_snapshot()
        self._render_apps()
        self._render_sources()
        self._log("Read-only state refreshed")

    def _connection_failed(self, exc: Exception) -> None:
        self.connect_button.set_sensitive(True)
        self.status_label.set_text("Connection failed")
        self._show_error(str(exc))
        self._log(f"Connection error: {exc}")

    def _operation_failed(self, exc: Exception) -> None:
        self.status_label.set_text("Operation failed")
        self._show_error(str(exc))
        self._log(f"Operation error: {exc}")

    def _render_snapshot(self) -> None:
        buffer_ = self.dashboard_view.get_buffer()
        buffer_.set_text(json.dumps(self.snapshot, indent=2, sort_keys=True))
        self.last_snapshot_time = datetime.now().astimezone().isoformat(
            timespec="seconds"
        )
        self._render_summary()
        self.copy_snapshot_button.set_sensitive(bool(self.snapshot))
        self.export_snapshot_button.set_sensitive(bool(self.snapshot))

    def _render_summary(self) -> None:
        def value(command: str, key: str, default: Any = "—") -> Any:
            return response_args(self.snapshot.get(command, {})).get(key, default)

        api = value("GetApiVersion", "version")
        if api == "—":
            api = value("GetApiVersion", "apiVersion")
        connected = value("GetNetworkInfo", "isConnected")
        wireless = value("GetNetworkInfo", "isWireless")
        if connected is True:
            network = "connected" + (" / Wi-Fi" if wireless else " / wired")
        elif connected is False:
            network = "disconnected"
        else:
            network = "—"
        input_source = value("GetCurrentInputSource", "inputSource")
        usb = value("GetUsbInfo", "hasStorage")
        if usb is True:
            usb = "storage present"
        elif usb is False:
            usb = "no storage"
        apps = response_args(self.snapshot.get("GetAppList", {})).get(
            "apps",
            response_args(self.snapshot.get("GetAppList", {})).get("appList", []),
        )
        sources = response_args(self.snapshot.get("GetSourceList", {})).get(
            "sourceList",
            response_args(self.snapshot.get("GetSourceList", {})).get("sources", []),
        )
        summaries = {
            "api": api,
            "network": network,
            "input": input_source,
            "usb": usb,
            "apps": len(apps) if isinstance(apps, list) else "—",
            "sources": len(sources) if isinstance(sources, list) else "—",
        }
        for key, label in self.summary_values.items():
            label.set_text(str(summaries.get(key, "—")))

    def _on_copy_snapshot(self, _button: Gtk.Button) -> None:
        if not self.snapshot:
            return
        clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
        clipboard.set_text(json.dumps(self.snapshot, indent=2, sort_keys=True), -1)
        self._log("Copied read-only snapshot JSON to clipboard")

    def _on_export_snapshot(self, _button: Gtk.Button) -> None:
        if not self.snapshot:
            return
        dialog = Gtk.FileChooserDialog(
            title="Export read-only snapshot",
            transient_for=self,
            action=Gtk.FileChooserAction.SAVE,
        )
        dialog.add_buttons(
            Gtk.STOCK_CANCEL,
            Gtk.ResponseType.CANCEL,
            Gtk.STOCK_SAVE,
            Gtk.ResponseType.ACCEPT,
        )
        dialog.set_current_name("chiq-webui-snapshot.json")
        response = dialog.run()
        filename = dialog.get_filename() if response == Gtk.ResponseType.ACCEPT else None
        dialog.destroy()
        if not filename:
            return
        try:
            with open(filename, "w", encoding="utf-8") as handle:
                json.dump(self.snapshot, handle, indent=2, sort_keys=True)
                handle.write("\n")
        except OSError as exc:
            self._show_error(f"Could not export snapshot: {exc}")
            return
        self._log(f"Exported read-only snapshot to {filename}")

    def _on_refresh_getter(self, _button: Gtk.Button) -> None:
        if self.session is None:
            return
        command = self.getter_combo.get_active_text()
        if not command:
            return
        session = self.session
        self.status_label.set_text(f"Refreshing {command}…")
        self._run_async(
            lambda: session.refresh_command(command),
            lambda response: self._getter_refreshed(command, response),
            self._operation_failed,
        )

    def _getter_refreshed(self, command: str, response: dict[str, Any]) -> None:
        self.snapshot[command] = response
        self._render_snapshot()
        self.status_label.set_text(f"{command} refreshed")
        self._log(f"Read-only getter refreshed: {command}")

    def _on_app_filter_changed(self, _entry: Gtk.SearchEntry) -> None:
        self._populate_apps()

    def _render_apps(self) -> None:
        args = response_args(self.snapshot.get("GetAppList", {}))
        apps = args.get("apps", args.get("appList", []))
        if not isinstance(apps, list):
            apps = []
        self.app_names = []
        for app in apps:
            name = app.get("name") if isinstance(app, dict) else app
            if name is not None and str(name) not in self.app_names:
                self.app_names.append(str(name))
        self._populate_apps()

    def _populate_apps(self) -> None:
        for child in self.apps_grid.get_children():
            self.apps_grid.remove(child)
        for button in self.app_buttons:
            if button in self.control_buttons:
                self.control_buttons.remove(button)
        self.app_buttons = []
        query = self.app_search.get_text().strip().casefold()
        names = [
            name for name in self.app_names if not query or query in name.casefold()
        ]
        if not names:
            names = ["No matching discovered application"]
        for index, name in enumerate(names):
            button = Gtk.Button(label=name)
            if name == "No matching discovered application":
                button.set_sensitive(False)
            elif name not in KNOWN_APPS:
                button.set_sensitive(False)
                button.set_tooltip_text(
                    "Discovered by GetAppList; not in the fixed control allow-list."
                )
            else:
                button.connect("clicked", self._on_app_clicked, name)
                self.control_buttons.append(button)
                self.app_buttons.append(button)
            self.apps_grid.attach(button, index % 3, index // 3, 1, 1)
        self.apps_grid.show_all()
        self._update_control_sensitivity()

    def _render_sources(self) -> None:
        for child in self.sources_grid.get_children():
            self.sources_grid.remove(child)
        for button in self.source_buttons:
            if button in self.control_buttons:
                self.control_buttons.remove(button)
        self.source_buttons = []
        args = response_args(self.snapshot.get("GetSourceList", {}))
        sources = args.get("sourceList", args.get("sources", []))
        if not isinstance(sources, list):
            sources = []
        for index, item in enumerate(sources):
            source = item.get("name") if isinstance(item, dict) else item
            source = str(source)
            button = Gtk.Button(label=source)
            button.connect("clicked", self._on_source_clicked, source)
            self.sources_grid.attach(button, index % 4, index // 4, 1, 1)
            self.control_buttons.append(button)
            self.source_buttons.append(button)
        self.sources_grid.show_all()
        self._update_control_sensitivity()

    def _on_app_clicked(self, _button: Gtk.Button, app_name: str) -> None:
        if not self._confirm(f"Open application '{app_name}' on the TV?"):
            return
        self._run_control(
            f"OpenApp {app_name}", lambda client: client.open_app(app_name)
        )

    def _on_source_clicked(self, _button: Gtk.Button, source: str) -> None:
        if not self._confirm(f"Switch TV input to '{source}'?"):
            return
        self._run_control(
            f"ReturnToInputSource {source}",
            lambda client: client.return_to_input_source(source),
        )

    def _on_native_action(
        self, _button: Gtk.Button, action: str, label: str
    ) -> None:
        if not self._confirm(f"Open '{label}' on the TV?"):
            return
        self._run_control(
            f"OpenNativeUI {action}",
            lambda client: client.open_native_ui(action),
        )

    def _run_control(
        self, description: str, operation: Callable[[MStarWebUIControlClient], Any]
    ) -> None:
        if self.session is None or not self.controls_check.get_active():
            self._show_error("Enable the reversible-controls checkbox first.")
            return
        self.status_label.set_text(f"Sending {description}…")
        self._run_async(
            lambda: self.session.control(operation),
            lambda response: self._control_succeeded(description, response),
            self._operation_failed,
        )

    def _control_succeeded(self, description: str, response: Any) -> None:
        self.status_label.set_text("Control completed")
        self._log(f"{description}: {json.dumps(response, sort_keys=True)}")

    def _run_async(
        self,
        operation: Callable[[], Any],
        success: Callable[[Any], None],
        failure: Callable[[Exception], None],
    ) -> None:
        def worker() -> None:
            try:
                result = operation()
            except Exception as exc:  # deliver to GTK main loop
                GLib.idle_add(failure, exc)
            else:
                GLib.idle_add(success, result)

        threading.Thread(target=worker, daemon=True).start()

    def _confirm(self, message: str) -> bool:
        dialog = Gtk.MessageDialog(
            transient_for=self,
            flags=Gtk.DialogFlags.MODAL,
            message_type=Gtk.MessageType.WARNING,
            buttons=Gtk.ButtonsType.OK_CANCEL,
            text=message,
        )
        dialog.format_secondary_text(
            "This is a reversible state-changing TV command; no arbitrary payload is used."
        )
        result = dialog.run()
        dialog.destroy()
        return result == Gtk.ResponseType.OK

    def _show_error(self, message: str) -> None:
        dialog = Gtk.MessageDialog(
            transient_for=self,
            flags=Gtk.DialogFlags.MODAL,
            message_type=Gtk.MessageType.ERROR,
            buttons=Gtk.ButtonsType.OK,
            text=message,
        )
        dialog.run()
        dialog.destroy()

    def _log(self, message: str) -> None:
        buffer_ = self.log_view.get_buffer()
        end = buffer_.get_end_iter()
        buffer_.insert(end, message + "\n")


class TVControlApplication(Gtk.Application):
    def __init__(self) -> None:
        super().__init__(application_id="org.wozt.chiqtvcontrol")

    def do_activate(self) -> None:
        window = TVControlWindow(self)
        window.show_all()
        # GTK3 may select the first Stack child while showing the window.
        # Re-assert the user-facing default after realization so the bundled
        # remote image is visible immediately.
        if window.remote_image_available:
            window.remote_image_stack.set_visible_child_name("image")
        window.present()


def main() -> int:
    application = TVControlApplication()
    return application.run(None)


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
