#!/usr/bin/env python3
"""tvctl - CLI control for tvtool (GUI or --headless).

Talks to tvtool over /tmp/tvtool.sock (Unix socket).

Usage:
  tvctl.py ping                      # check tvtool is alive
  tvctl.py status                    # uart/tcp/ws/prompt state
  tvctl.py uart [dev|off]          # open/close UART (auto-scan if no dev)
  tvctl.py sh "<cmd>"              # one-shot SSH exec on the TV (via tvtool)
  tvctl.py poweroff                # power the TV off (cold boot next time)
  tvctl.py quit                    # close tvtool cleanly
  tvctl.py restartgui              # restart tvtool (UART auto-reconnects)
  tvctl.py send "printenv"           # send U-Boot/shell cmd + CR
  tvctl.py raw "\\r"                 # send raw bytes (no CR appended)
  tvctl.py recv                      # dump all pending UART output, clear buf
  tvctl.py tail [n]                  # last n bytes (default 4096), no clear
  tvctl.py dump <path>               # save UART RX buffer to a file
  tvctl.py get <remote> <local> [gz] # pull file/partition img via SSH
  tvctl.py put <local> <remote>      # push file to TV via SCP
  tvctl.py patch                     # runtime secure-boot auth bypass
  tvctl.py autopatch on|off          # auto PATCH AUTH when U-Boot prompt appears
  tvctl.py spam on|off               # \\r spam to capture U-Boot prompt
  tvctl.py flash <part> <path>       # chunked TFTP flash (e.g. customer /img)
  tvctl.py reboot                    # reboot TV via SSH>UART>WebUI order
  tvctl.py seq                       # flash/sequence engine status
  tvctl.py dif                       # diff-flash scan status
  tvctl.py sendtcp "<cmd>"           # send to TCP shell (if connected) instead of UART
  tvctl.py tcpshell [host] [port|off] # open/close TCP shell link (default TV_IP:2323)
  tvctl.py tcrecv                     # dump pending TCP shell output
  tvctl.py tctail [n]                 # last n bytes of TCP shell output
  tvctl.py expect "<pat>" [tmo_s]    # wait until pat appears in UART stream
  tvctl.py help                      # list commands

Typical U-Boot session:
  tvtool --headless --dev /dev/ttyUSB0 &   # or inside screen/tmux
  tvctl.py spam on                        # power-cycle TV, wait for prompt
  tvctl.py status                         # prompt=1 when << MStar >># seen
  tvctl.py patch                          # bypass signed-partition auth
  tvctl.py send "mmc part"
  tvctl.py recv
"""
import socket, sys, os

SOCK = os.environ.get("TVTOOL_SOCK", "/tmp/tvtool.sock")


def ctl(lines, timeout=30):
    """Send commands, read replies. recv/tail end with <<<EOF>>>;
    other commands end at first newline."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(SOCK)
    s.sendall(("\n".join(lines) + "\n").encode())
    out = b""
    want_eof = any(l.split()[0] in ("recv", "tail", "tcrecv", "tctail")
                   for l in lines if l.strip())
    try:
        while True:
            d = s.recv(65536)
            if not d:
                break
            out += d
            if want_eof:
                if b"<<<EOF>>>" in out:
                    break
            elif b"\n" in out:
                break
    except socket.timeout:
        pass
    s.close()
    return out


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    cmd = sys.argv[1]
    arg = " ".join(sys.argv[2:])

    if cmd == "ping":
        print(ctl(["ping"]).decode(errors="replace").strip())
    elif cmd == "status":
        print(ctl(["status"]).decode(errors="replace").strip())
    elif cmd == "uart":
        # uart [dev|off] — open (auto-scan) or close the UART link
        print(ctl(["uart" + (" " + arg if arg else "")]).decode(errors="replace").strip())
    elif cmd == "sh":
        # sh "<cmd>" — one-shot SSH exec on the TV via tvtool (fork+timeout).
        # Result lands in /tmp/tvtool_sh.out; we poll the .done marker.
        import time
        for f in ("/tmp/tvtool_sh.out", "/tmp/tvtool_sh.done"):
            try: os.remove(f)
            except OSError: pass
        print(ctl(["sh " + arg]).decode(errors="replace").strip())
        t0 = time.time()
        while time.time() - t0 < 30:
            if os.path.exists("/tmp/tvtool_sh.done"):
                break
            time.sleep(0.3)
        try:
            with open("/tmp/tvtool_sh.out", "rb") as f:
                sys.stdout.buffer.write(f.read())
        except OSError:
            print("(no output)")
    elif cmd == "send":
        print(ctl(["send " + arg]).decode(errors="replace").strip())
    elif cmd == "raw":
        # interpret common escapes
        arg = arg.encode().decode("unicode_escape")
        print(ctl(["raw " + arg]).decode(errors="replace").strip())
    elif cmd == "recv":
        sys.stdout.buffer.write(ctl(["recv"], timeout=10))
    elif cmd == "tail":
        sys.stdout.buffer.write(ctl(["tail " + arg], timeout=10))
    elif cmd == "dump":
        if not arg:
            print("usage: tvctl.py dump <abspath>")
            return 1
        print(ctl(["dump " + arg]).decode(errors="replace").strip())
    elif cmd in ("patch", "spam", "reboot", "autopatch", "poweroff",
                 "quit", "restartgui"):
        # poweroff = TV power off (cold boot next time — avoids warm-reboot
        # MBOOT panel loop); quit/restartgui = tvtool lifecycle
        print(ctl([cmd + (" " + arg if arg else "")]).decode(errors="replace").strip())
    elif cmd == "flash":
        # tvctl.py flash <part> <path>
        parts = sys.argv[2:]
        if len(parts) < 2:
            print("usage: tvctl.py flash <part> <abspath>")
            return 1
        print(ctl(["flash " + parts[0] + " " + " ".join(parts[1:])]).decode(errors="replace").strip())
    elif cmd == "help":
        print(ctl(["help"]).decode(errors="replace").strip())
    elif cmd == "seq":
        print(ctl(["seq"]).decode(errors="replace").strip())
    elif cmd == "dif":
        print(ctl(["dif"]).decode(errors="replace").strip())
    elif cmd == "sendtcp":
        print(ctl(["sendtcp " + arg]).decode(errors="replace").strip())
    elif cmd == "tcpshell":
        # tcpshell [host] [port|off] — open/close the TCP shell link.
        # headless tvtool has no GUI connect button; this is the CLI path.
        # Default host = tvtool's built-in TV_IP (:2323 bindshell).
        print(ctl(["tcpshell" + (" " + arg if arg else "")])
              .decode(errors="replace").strip())
    elif cmd == "tcrecv":
        sys.stdout.buffer.write(ctl(["tcrecv"], timeout=10))
    elif cmd == "tctail":
        sys.stdout.buffer.write(ctl(["tctail " + arg], timeout=10))
    elif cmd == "expect":
        # tvctl.py expect "<pattern>" [timeout_s]  -> FOUND/TIMEOUT
        tmo = arg.split()[-1] if arg.split() and arg.split()[-1].replace(".", "", 1).isdigit() else "20"
        pat = arg
        if pat.split() and pat.split()[-1].replace(".", "", 1).isdigit():
            pat = " ".join(pat.split()[:-1])
        print(ctl([f"expect {pat} {tmo}"], timeout=float(tmo) + 10)
              .decode(errors="replace").strip())
    elif cmd == "get":
        # tvctl.py get <remote> <local> [gz] — pull a file/partition image
        # from the TV over SSH (key ~/.ssh/tv_chiq_key, tries .201 then .154).
        # [gz] wraps the stream in gzip -1 (use for raw partitions).
        import subprocess
        parts = sys.argv[2:]
        if len(parts) < 2:
            print("usage: tvctl.py get <remote> <local> [gz]")
            return 1
        remote, local = parts[0], parts[1]
        gz = len(parts) > 2 and parts[2] == "gz"
        key = os.path.expanduser("~/.ssh/tv_chiq_key")
        opts = ["-i", key, "-o", "StrictHostKeyChecking=no",
                "-o", "ConnectTimeout=4", "-o", "BatchMode=yes",
                "-o", "UserKnownHostsFile=/dev/null"]
        src = f"gzip -1 -c {remote}" if gz else f"cat {remote}"
        for ip in ("<DEVICE_IP>", "<DEVICE_IP>"):
            r = subprocess.run(
                ["ssh"] + opts + [f"root@{ip}", src],
                stdout=open(local, "wb"), stderr=subprocess.PIPE)
            if r.returncode == 0:
                print(f"OK pulled {remote} -> {local}"
                      + (" (gzipped)" if gz else ""))
                return 0
        print("ERR ssh pull failed on both hosts")
        return 1
    elif cmd == "getdir":
        # tvctl.py getdir <remote_dir> <local_dir> — recursive pull of a
        # directory over SSH via tar stream (dropbear has no scp/sftp).
        # Remote paths are relative to / unless absolute.
        import subprocess
        parts = sys.argv[2:]
        if len(parts) < 2:
            print("usage: tvctl.py getdir <remote_dir> <local_dir>")
            return 1
        remote, local = parts[0], parts[1]
        key = os.path.expanduser("~/.ssh/tv_chiq_key")
        opts = ["-i", key, "-o", "StrictHostKeyChecking=no",
                "-o", "ConnectTimeout=4", "-o", "BatchMode=yes",
                "-o", "UserKnownHostsFile=/dev/null"]
        rdir = remote if remote.startswith("/") else "/" + remote
        base = rdir.rstrip("/").rsplit("/", 1)[-1]
        os.makedirs(local, exist_ok=True)
        for ip in ("<DEVICE_IP>", "<DEVICE_IP>"):
            r = subprocess.run(
                ["ssh"] + opts + [f"root@{ip}",
                 f"tar czf - -C {rdir} ."],
                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if r.returncode != 0:
                continue
            p = subprocess.run(
                ["tar", "xzf", "-", "-C", local, "--strip-components=0"],
                input=r.stdout, stderr=subprocess.PIPE)
            if p.returncode == 0:
                print(f"OK pulled dir {rdir} -> {local} "
                      f"({len(r.stdout)} bytes gz)")
                return 0
            print(f"ERR tar extract failed for {ip}")
            return 1
        print("ERR ssh pull failed on both hosts")
        return 1
    elif cmd == "gettree":
        # tvctl.py gettree <local.tar.gz> [remote_dir ...] — stream a tar.gz
        # of remote dirs (default: full / tree minus virtual fs) to a LOCAL
        # file. Unlike getdir this never buffers in memory -> safe for GBs.
        # Nothing is written on the TV (pure read stream).
        import subprocess
        parts = sys.argv[2:]
        if not parts:
            print("usage: tvctl.py gettree <local.tar.gz> [remote_dir ...]")
            return 1
        local = parts[0]
        dirs = parts[1:] or ["/"]
        key = os.path.expanduser("~/.ssh/tv_chiq_key")
        opts = ["-i", key, "-o", "StrictHostKeyChecking=no",
                "-o", "ConnectTimeout=4", "-o", "BatchMode=yes",
                "-o", "UserKnownHostsFile=/dev/null"]
        # NB: TV tar is BusyBox — NO --exclude support. Paths are passed
        # relative to / so the tree structure is preserved. Callers must
        # list wanted entries explicitly (skip proc/sys/dev/tmp and any
        # block-device nodes such as /home/chiq/mmcblk0*).
        remote_cmd = "tar czf - -C / " + " ".join(
            d.strip('/') or '.' for d in dirs)
        for ip in ("<DEVICE_IP>", "<DEVICE_IP>"):
            with open(local, "wb") as out:
                r = subprocess.run(
                    ["ssh"] + opts + [f"root@{ip}", remote_cmd],
                    stdout=out, stderr=subprocess.PIPE)
            if r.returncode == 0:
                import os as _os
                print(f"OK streamed {remote_cmd[:60]}... -> {local} "
                      f"({_os.path.getsize(local)} bytes)")
                return 0
        print("ERR ssh pull failed on both hosts")
        return 1
    elif cmd == "put":
        # tvctl.py put <local> <remote> — push a file to the TV over SSH
        # (dropbear has no scp: stream via 'cat > remote').
        import subprocess
        parts = sys.argv[2:]
        if len(parts) < 2:
            print("usage: tvctl.py put <local> <remote>")
            return 1
        local, remote = parts[0], parts[1]
        key = os.path.expanduser("~/.ssh/tv_chiq_key")
        opts = ["-i", key, "-o", "StrictHostKeyChecking=no",
                "-o", "ConnectTimeout=4", "-o", "BatchMode=yes",
                "-o", "UserKnownHostsFile=/dev/null"]
        # dropbear has no scp/sftp-server: stream via ssh 'cat > remote'
        with open(local, "rb") as f:
            data = f.read()
        for ip in ("<DEVICE_IP>", "<DEVICE_IP>"):
            r = subprocess.run(
                ["ssh"] + opts + [f"root@{ip}", f"cat > {remote}"],
                input=data, stderr=subprocess.PIPE)
            if r.returncode == 0:
                print(f"OK pushed {local} -> {ip}:{remote} "
                      f"({len(data)} bytes)")
                return 0
        print("ERR ssh push failed on both hosts")
        return 1
    elif cmd == "exec":
        # tvctl.py exec <shell command> — run a command on the TV over
        # direct SSH (no tvtool socket needed). stdout+stderr returned.
        import subprocess
        arg = " ".join(sys.argv[2:])
        if not arg:
            print("usage: tvctl.py exec <shell command>")
            return 1
        key = os.path.expanduser("~/.ssh/tv_chiq_key")
        opts = ["-i", key, "-o", "StrictHostKeyChecking=no",
                "-o", "ConnectTimeout=4", "-o", "BatchMode=yes",
                "-o", "UserKnownHostsFile=/dev/null"]
        for ip in ("<DEVICE_IP>", "<DEVICE_IP>"):
            r = subprocess.run(
                ["ssh"] + opts + [f"root@{ip}", arg],
                capture_output=True)
            if r.returncode != 255:  # 255 = ssh-level failure, try next host
                sys.stdout.buffer.write(r.stdout)
                sys.stderr.buffer.write(r.stderr)
                return r.returncode
        print("ERR ssh exec failed on both hosts")
        return 1
    elif cmd in ("qseq", "fullboot", "bootoad", "rootfsboot",
                 "gocustom", "gostock", "stock"):
        # qseq "cmd1;cmd2;..."  — queue+run a literal U-Boot sequence
        # fullboot               — stock manual boot (readKL path)
        # bootoad [img] [bootargs...] — custom boot from /OAD
        #   (default img /KL_pristine.bin; bootargs = full setenv string, e.g.
        #    root=/dev/mmcblk0p21 rootfstype=ext4 rw for the custom rootfs)
        # rootfsboot             — one-click custom rootfs: KL_pristine.bin +
        #   validated p21 bootargs (static .154, dropbear+ttylink prompt)
        # gocustom               — STOCK->CUSTOM: reboot + catch U-Boot prompt
        #   + auto custom-rootfs boot (one-click mode switch)
        # gostock / stock        — CUSTOM->STOCK: plain reboot -> stock autoboot
        print(ctl([cmd + (" " + arg if arg else "")]).decode(errors="replace").strip())
    else:
        print(f"unknown cmd {cmd!r} — try: ping status uart seq dif send sendtcp tcpshell tcrecv tctail raw recv tail dump expect patch autopatch spam flash reboot poweroff quit restartgui sh get put getdir gettree exec qseq fullboot bootoad rootfsboot gocustom gostock help")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
