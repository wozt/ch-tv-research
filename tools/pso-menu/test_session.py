"""Exercise the real host launcher and supervisor with an isolated fake app."""
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import tempfile
import time


root = Path(__file__).resolve().parents[2] / "buildenv/pso/host"
binary = root / "bin/pso-supervisor"
app = root / "bin/pso-app-test"


def wait_log(path, event, after):
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        if path.exists():
            records = path.read_text().splitlines()
            for index, line in enumerate(records[after:], after + 1):
                item = json.loads(line)
                if item["event"] == event:
                    return index, item["pid"]
        time.sleep(.025)
    raise AssertionError((event, path.read_text() if path.exists() else "no log"))


def exercise():
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        config = Path(tmp) / "config.json"
        cfg = json.loads((root / "example.json").read_text())
        log = root / "pso-menu" / f"test-{os.getpid()}.log"
        state = log.with_suffix(".json")
        cfg["supervisor"].update(log=str(log), state=str(state))
        cfg["apps"][0].update(executable=str(app), arguments=["literal ; argument"], grace_ms=500)
        config.touch(mode=0o600)
        for bad in ({"enabled": 1}, {"apps": cfg["apps"] * 2}, {"unknown": 1},
                    {"apps": [dict(cfg["apps"][0], executable="/bin/sh")]},
                    {"apps": [dict(cfg["apps"][0], environment={"LD_PRELOAD": "x"})]}):
            config.write_text(json.dumps(cfg | bad))
            assert subprocess.run([binary, config, "--check"]).returncode == 2
        config.write_text(json.dumps(cfg))
        remote, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        with remote, child:
            cmd = [binary, config, str(child.fileno())]
            proc = subprocess.Popen(cmd, pass_fds=(child.fileno(),))
            try:
                offset, menu = wait_log(log, "MENU_RUNNING", 0)
                assert subprocess.run(cmd, pass_fds=(child.fileno(),)).returncode == 3
                child.close()
                # Open/close the card options modal, then launch twice.
                remote.send(b"358 1")
                remote.send(b"158 1")
                for crash in (False, True):
                    remote.send(b"28 1")
                    offset, pid = wait_log(log, "APP_RUNNING", offset)
                    assert not Path(f"/proc/{menu}").exists()
                    assert json.loads(state.read_text())["selected"] == "interactive-test-pattern"
                    time.sleep(.15)
                    assert Path(f"/proc/{pid}").exists()
                    if crash:
                        os.kill(pid, signal.SIGKILL)
                    else:
                        remote.send(b"104 1")
                    offset, menu = wait_log(log, "MENU_RUNNING", offset)
                    assert not Path(f"/proc/{pid}").exists()
                remote.send(b"104 1")
                assert proc.wait(5) == 0
                assert json.loads(state.read_text())["focus"] == 5
                assert any(x["event"] == "SIGNAL" and x["status"] == 9
                           for x in map(json.loads, log.read_text().splitlines()))
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(5)


if __name__ == "__main__":
    with app.open("x") as out:
        out.write("""#!/usr/bin/python3
import signal, sys
assert sys.argv[1:] == ["literal ; argument"]
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
signal.pause()
""")
    try:
        app.chmod(0o700)
        exercise()
        print("PASS: validation, singleton, modal, exclusive handoff, return, crash, restore, toggle")
    finally:
        app.unlink()
