#!/usr/bin/env python3
"""Raw WebUI TCP/3697 client for controlled non-read commands.

Usage: python3 webui_raw.py <host> <command> [key=value ...]
Sends JSON {"sn":N,"name":cmd,"args":{...}} after RegisterSessionOwner.
"""
import json
import sys

from websockets.sync.client import connect


def main():
    host = sys.argv[1]
    command = sys.argv[2]
    args = {}
    for kv in sys.argv[3:]:
        k, _, v = kv.partition("=")
        args[k] = v

    with connect(
        f"ws://{host}:3697",
        subprotocols=["mstar-webui-c2s"],
        open_timeout=5,
        close_timeout=2,
        ping_interval=None,
        max_size=1 << 20,
        proxy=None,
    ) as ws:
        ws.send(json.dumps({"sn": 0, "name": "RegisterSessionOwner",
                            "args": {"url": "file:///index.html"}}))
        print("owner:", ws.recv(timeout=5))
        ws.send(json.dumps({"sn": 1, "name": command, "args": args}))
        print(command, "->", ws.recv(timeout=8))


if __name__ == "__main__":
    main()
