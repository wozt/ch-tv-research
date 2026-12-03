"""Command-line interface for the read-only MStar WebUI client."""

from __future__ import annotations

import argparse
import json
import sys
from typing import Sequence

from .client import MStarWebUIClient, READ_COMMANDS, WebUIError


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Read-only client for an MStar WebUI service on TCP/3697."
    )
    parser.add_argument("host", help="TV hostname or private LAN address")
    parser.add_argument("--port", type=int, default=3697)
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument(
        "--get",
        dest="commands",
        action="append",
        choices=READ_COMMANDS,
        metavar="COMMAND",
        help="getter to call; repeat it to select multiple (default: all)",
    )
    parser.add_argument(
        "--owner-url",
        default="file:///index.html",
        help="owner URL used by RegisterSessionOwner",
    )
    parser.add_argument(
        "--subprotocol",
        default="mstar-webui-c2s",
        choices=("mstar-webui-c2s", "mstar-webui-s2c"),
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    commands = args.commands or list(READ_COMMANDS)
    try:
        with MStarWebUIClient(
            args.host,
            port=args.port,
            timeout=args.timeout,
            owner_url=args.owner_url,
            subprotocol=args.subprotocol,
        ) as client:
            client.register_session_owner()
            for command in commands:
                response = client.call_read(command)
                print(json.dumps(response, indent=2, sort_keys=True))
    except (WebUIError, ValueError) as exc:
        print(f"mstar-webui-read: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
