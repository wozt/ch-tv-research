# LAN discovery audit

The GTK dashboard's `Auto-discover LAN` action is read-only:

1. Read directly connected IPv4 routes using `ip -j -4 route`.
2. Skip networks larger than 1024 addresses.
3. Try a short TCP connect to port `3697` on each host.
4. For WebUI candidates, check ports `7681`, `56789`, and `56790`, read the
   local neighbour-table MAC, and run the normal WebSocket owner registration
   plus getter snapshot.

The WebUI protocol, not the MAC address, confirms a candidate. OUI matching is
only a ranking hint because the neighbour table can be empty and interfaces can
use locally administered addresses. The default Changhong hint list is kept in
`mstar_webui/discovery.py`; it includes the public OUI assignments listed for
Sichuan Changhong Electric (for example `B4:9E:80`).

No UDP discovery, authentication attempt, DIAL request, state-changing WebUI
command, malformed input, or exploit payload is used.
