"""Low-impact LAN discovery for the MStar WebUI service.

Discovery only performs TCP connect checks and, for confirmed WebUI candidates,
the existing read-only WebSocket snapshot.  It never sends a control command.
MAC/OUI matching is a ranking hint, not an identity check: Wi-Fi interfaces can
use locally administered addresses and the ARP table may not contain a MAC.
"""

from __future__ import annotations

import ipaddress
import json
import re
import socket
import subprocess
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
from typing import Iterable

WEBUI_PORT = 3697
AUXILIARY_PORTS = (7681, 56789, 56790)
MAX_DISCOVERY_HOSTS = 1024

# IEEE-assigned prefixes associated with Sichuan Changhong Electric.  Keep
# these as a hint only; the WebUI protocol is the actual confirmation.
CHANGHONG_OUIS = frozenset(
    {
        "00:14:49",
        "00:6c:fd",
        "00:e4:00",
        "18:99:f5",
        "64:88:ff",
        "84:2c:80",
        "98:2f:3c",
        "b4:60:77",
        "b4:9e:80",
        "c0:13:2b",
        "d8:47:10",
    }
)


@dataclass(frozen=True)
class DiscoveryCandidate:
    host: str
    mac: str | None
    changhong_oui: bool
    open_ports: tuple[int, ...]

    @property
    def label(self) -> str:
        mac = self.mac or "MAC unavailable"
        hint = "Changhong OUI" if self.changhong_oui else "WebUI port"
        ports = ",".join(str(port) for port in self.open_ports)
        return f"{self.host} — {hint}; {mac}; TCP {ports}"


def normalize_mac(value: str | None) -> str | None:
    if not value:
        return None
    compact = re.sub(r"[^0-9a-fA-F]", "", value)
    if len(compact) != 12:
        return None
    return ":".join(compact[index : index + 2].lower() for index in range(0, 12, 2))


def mac_from_arp(host: str) -> str | None:
    """Read one MAC from the local neighbour table without generating traffic."""

    try:
        output = subprocess.run(
            ["ip", "neigh", "show", host],
            check=False,
            capture_output=True,
            text=True,
            timeout=1,
        ).stdout
    except (OSError, subprocess.SubprocessError):
        return None
    for token in output.split():
        mac = normalize_mac(token)
        if mac:
            return mac
    return None


def local_ipv4_networks() -> tuple[ipaddress.IPv4Network, ...]:
    """Return directly connected IPv4 networks from ``ip route``."""

    try:
        result = subprocess.run(
            ["ip", "-j", "-4", "route", "show", "scope", "link"],
            check=False,
            capture_output=True,
            text=True,
            timeout=2,
        )
        routes = json.loads(result.stdout or "[]")
    except (OSError, subprocess.SubprocessError, json.JSONDecodeError):
        return ()

    networks: list[ipaddress.IPv4Network] = []
    for route in routes:
        destination = route.get("dst")
        if not destination or destination == "default":
            continue
        try:
            network = ipaddress.ip_network(destination, strict=False)
        except ValueError:
            continue
        if isinstance(network, ipaddress.IPv4Network) and network.prefixlen >= 16:
            networks.append(network)
    return tuple(dict.fromkeys(networks))


def _tcp_open(host: str, port: int, timeout: float) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except (OSError, TimeoutError):
        return False


def probe_host(host: str, *, timeout: float = 0.35) -> DiscoveryCandidate | None:
    """Check WebUI first, then auxiliary ports for a single IPv4 host."""

    if not _tcp_open(host, WEBUI_PORT, timeout):
        return None
    open_ports = [WEBUI_PORT]
    for port in AUXILIARY_PORTS:
        if _tcp_open(host, port, timeout):
            open_ports.append(port)
    mac = mac_from_arp(host)
    prefix = mac[:8] if mac else None
    return DiscoveryCandidate(
        host=host,
        mac=mac,
        changhong_oui=prefix in CHANGHONG_OUIS,
        open_ports=tuple(open_ports),
    )


def discover_candidates(
    networks: Iterable[ipaddress.IPv4Network] | None = None,
    *,
    timeout: float = 0.35,
    max_workers: int = 32,
) -> tuple[DiscoveryCandidate, ...]:
    """Scan directly connected, bounded IPv4 networks for TCP/3697."""

    selected = tuple(networks or local_ipv4_networks())
    hosts: list[str] = []
    for network in selected:
        if network.num_addresses > MAX_DISCOVERY_HOSTS:
            continue
        hosts.extend(str(host) for host in network.hosts())
    if not hosts:
        return ()

    candidates: list[DiscoveryCandidate] = []
    with ThreadPoolExecutor(max_workers=max_workers) as executor:
        futures = {
            executor.submit(probe_host, host, timeout=timeout): host
            for host in hosts
        }
        for future in as_completed(futures):
            candidate = future.result()
            if candidate is not None:
                candidates.append(candidate)
    return tuple(
        sorted(candidates, key=lambda item: (not item.changhong_oui, item.host))
    )
