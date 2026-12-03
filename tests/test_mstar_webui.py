from __future__ import annotations

import ipaddress
import json
import os
from pathlib import Path
import tempfile
import threading
import unittest
from unittest.mock import patch

from websockets.sync.server import serve

from mstar_webui import (
    ControlNotEnabledError,
    MStarWebUIClient,
    MStarWebUIControlClient,
    READ_COMMANDS,
    WebUIProtocolError,
)
from mstar_webui.discovery import (
    CHANGHONG_OUIS,
    discover_candidates,
    normalize_mac,
    probe_host,
)
from mstar_webui.config import load_saved_discoveries, save_discoveries
from mstar_webui.home_assistant import (
    HomeAssistantClient,
    HomeAssistantError,
    load_dotenv,
)


class FakeWebUI:
    def __init__(self, *, respond: bool = True, malformed: bool = False) -> None:
        self.respond = respond
        self.malformed = malformed
        self.messages: list[dict] = []
        self.subprotocol: str | None = None
        self._server = None
        self._thread: threading.Thread | None = None

    def __enter__(self) -> "FakeWebUI":
        def handler(connection) -> None:
            self.subprotocol = connection.subprotocol
            for raw in connection:
                message = json.loads(raw)
                self.messages.append(message)
                if not self.respond:
                    continue
                if self.malformed:
                    connection.send("not-json")
                    continue
                name = message["name"]
                if name == "RegisterSessionOwner":
                    args = {"res": 0}
                else:
                    args = {"value": name}
                connection.send(
                    json.dumps(
                        {"sn": message["sn"], "name": name, "args": args}
                    )
                )

        self._server = serve(
            handler,
            "127.0.0.1",
            0,
            subprotocols=["mstar-webui-c2s"],
        )
        self._thread = threading.Thread(
            target=self._server.serve_forever, daemon=True
        )
        self._thread.start()
        return self

    @property
    def port(self) -> int:
        assert self._server is not None
        return self._server.socket.getsockname()[1]

    def __exit__(self, exc_type, exc, traceback) -> None:
        assert self._server is not None
        self._server.shutdown()
        if self._thread is not None:
            self._thread.join(timeout=2)


class MStarWebUIClientTests(unittest.TestCase):
    def test_registration_and_read_command(self) -> None:
        with FakeWebUI() as server:
            with MStarWebUIClient("127.0.0.1", port=server.port) as client:
                client.register_session_owner()
                response = client.get_api_version()

        self.assertEqual(server.subprotocol, "mstar-webui-c2s")
        self.assertEqual(response["args"]["value"], "GetApiVersion")
        self.assertEqual(
            [message["name"] for message in server.messages],
            ["RegisterSessionOwner", "GetApiVersion"],
        )
        self.assertEqual(
            server.messages[0]["args"], {"url": "file:///index.html"}
        )

    def test_all_documented_getters_are_allow_listed(self) -> None:
        with FakeWebUI() as server:
            with MStarWebUIClient("127.0.0.1", port=server.port) as client:
                client.register_session_owner()
                for command in READ_COMMANDS:
                    self.assertEqual(
                        client.call_read(command)["args"]["value"], command
                    )

        self.assertEqual(
            [message["name"] for message in server.messages[1:]],
            list(READ_COMMANDS),
        )

    def test_state_changing_commands_are_rejected_before_send(self) -> None:
        with FakeWebUI() as server:
            with MStarWebUIClient("127.0.0.1", port=server.port) as client:
                with self.assertRaises(ValueError):
                    client.call_read("OpenApp")
        self.assertEqual(server.messages, [])

    def test_timeout_is_reported(self) -> None:
        with FakeWebUI(respond=False) as server:
            with MStarWebUIClient(
                "127.0.0.1", port=server.port, timeout=0.05
            ) as client:
                with self.assertRaises(TimeoutError):
                    client.register_session_owner()

    def test_malformed_response_is_reported(self) -> None:
        with FakeWebUI(malformed=True) as server:
            with MStarWebUIClient("127.0.0.1", port=server.port) as client:
                with self.assertRaises(WebUIProtocolError):
                    client.register_session_owner()

    def test_control_gate_blocks_before_any_control_frame(self) -> None:
        with FakeWebUI() as server:
            with MStarWebUIControlClient(
                "127.0.0.1", port=server.port
            ) as client:
                client.register_session_owner()
                with self.assertRaises(ControlNotEnabledError):
                    client.open_app("Netflix")
        self.assertEqual(
            [message["name"] for message in server.messages],
            ["RegisterSessionOwner"],
        )

    def test_fixed_controls_use_allow_listed_arguments(self) -> None:
        with FakeWebUI() as server:
            with MStarWebUIControlClient(
                "127.0.0.1", port=server.port
            ) as client:
                client.register_session_owner()
                client.set_state_changes_enabled(True)
                client.open_app("Netflix")
                client.open_native_ui("settings")
                client.return_to_input_source("hdmi 1")

        self.assertEqual(
            [message["name"] for message in server.messages],
            [
                "RegisterSessionOwner",
                "OpenApp",
                "OpenNativeUI",
                "ReturnToInputSource",
            ],
        )
        self.assertEqual(
            server.messages[1]["args"],
            {"appName": "Netflix", "deepLink": None},
        )
        self.assertEqual(
            server.messages[2]["args"],
            {"command": "open_settings: default"},
        )
        self.assertEqual(
            server.messages[3]["args"],
            {"inputSource": "hdmi 1"},
        )


class DiscoveryTests(unittest.TestCase):
    def test_normalize_mac_and_changhong_prefix(self) -> None:
        mac = normalize_mac("<MAC_ADDRESS>")
        self.assertEqual(mac, "<MAC_ADDRESS>")
        self.assertIn(mac[:8], CHANGHONG_OUIS)
        self.assertIsNone(normalize_mac("not-a-mac"))

    def test_probe_requires_webui_and_reports_auxiliary_ports(self) -> None:
        def fake_open(host: str, port: int, timeout: float) -> bool:
            return port in {3697, 56789}

        with patch("mstar_webui.discovery._tcp_open", side_effect=fake_open):
            with patch(
                "mstar_webui.discovery.mac_from_arp",
                return_value="<MAC_ADDRESS>",
            ):
                candidate = probe_host("192.0.2.1")

        assert candidate is not None
        self.assertEqual(candidate.open_ports, (3697, 56789))
        self.assertTrue(candidate.changhong_oui)

    def test_discovery_is_bounded_to_small_networks(self) -> None:
        with patch(
            "mstar_webui.discovery.probe_host", return_value=None
        ) as probe:
            discover_candidates(
                [ipaddress.ip_network("192.0.2.0/30")],
                max_workers=2,
            )
        self.assertEqual(probe.call_count, 2)

    def test_discovery_metadata_round_trip_is_local_only(self) -> None:
        from mstar_webui.discovery import DiscoveryCandidate

        with tempfile.TemporaryDirectory() as directory:
            with patch.dict(os.environ, {"XDG_CONFIG_HOME": directory}):
                save_discoveries(
                    [
                        DiscoveryCandidate(
                            host="192.0.2.10",
                            mac="<MAC_ADDRESS>",
                            changhong_oui=True,
                            open_ports=(3697, 56789),
                        )
                    ]
                )
                saved = load_saved_discoveries()
                with open(
                    os.path.join(directory, "chiqtvhack", "config.json"),
                    encoding="utf-8",
                ) as handle:
                    config_text = handle.read()

        self.assertEqual(saved[0]["host"], "192.0.2.10")
        self.assertNotIn("GetNetworkInfo", config_text)
        self.assertNotIn("serial", config_text.lower())


class HomeAssistantTests(unittest.TestCase):
    def test_dotenv_parser_and_changhong_entity_allowlist(self) -> None:
        with tempfile.NamedTemporaryFile("w+", encoding="utf-8") as handle:
            handle.write("HA_URL=http://192.0.2.2:8123\n")
            handle.write("HA_TOKEN='secret-value'\n")
            handle.flush()
            values = load_dotenv(Path(handle.name))
        self.assertEqual(values["HA_URL"], "http://192.0.2.2:8123")
        self.assertEqual(values["HA_TOKEN"], "secret-value")

        client = HomeAssistantClient(values["HA_URL"], values["HA_TOKEN"])
        client.get_states = lambda: [  # type: ignore[method-assign]
            {
                "entity_id": "script.changhong_power",
                "attributes": {"friendly_name": "Power Changhong"},
            },
            {
                "entity_id": "script.freebox_button_tv",
                "attributes": {"friendly_name": "Freebox TV"},
            },
        ]
        self.assertEqual(
            client.discover_changhong_scripts(),
            {"Power Changhong": "script.changhong_power"},
        )

    def test_script_call_is_restricted_to_changhong_entities(self) -> None:
        client = HomeAssistantClient("http://192.0.2.2:8123", "secret")
        calls = []
        client._request = lambda method, endpoint, payload: calls.append(  # type: ignore[method-assign]
            (method, endpoint, payload)
        )
        client.turn_on_script("script.changhong_power")
        with self.assertRaises(HomeAssistantError):
            client.turn_on_script("script.freebox_button_tv")
        self.assertEqual(
            calls,
            [("POST", "/api/services/script/turn_on", {"entity_id": "script.changhong_power"})],
        )


if __name__ == "__main__":
    unittest.main()
