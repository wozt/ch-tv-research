#!/usr/bin/env python3
"""Dump eMMC devices from the TV over the bindshell TCP :2323.

For each device: connect, run `echo __BEGIN__; cat /dev/X; echo __END__`,
stream the exact byte count to analysis/dump/. Marker lines isolate payload.
"""
import socket, sys, time, os

HOST, PORT = '<DEVICE_IP>', 2323
OUT = '/home/wozt/dev/chiqtvhack/analysis/dump'

DEVICES = [
    ('mmcblk0',      '/tmp/emmc',        7634944 * 512),   # whole eMMC ~3.9GB
    ('mmcblk0boot0', '/tmp/emmc_boot0',  4096 * 512),     # boot part A (MBOOT)
    ('mmcblk0boot1', '/tmp/emmc_boot1',  4096 * 512),     # boot part B
]

def read_until_marker(sock):
    """Read until __BEGIN__ line ends; return leftover bytes after it."""
    buf = b''
    while True:
        chunk = sock.recv(65536)
        if not chunk:
            raise ConnectionError('eof waiting for marker')
        buf += chunk
        idx = buf.find(b'__BEGIN__')
        if idx >= 0:
            eol = buf.find(b'\n', idx)
            if eol >= 0:
                return buf[eol + 1:]

def dump(devname, path, size):
    out = os.path.join(OUT, devname + '.bin')
    print(f'[*] {path} -> {out} ({size} bytes)', flush=True)
    s = socket.create_connection((HOST, PORT), timeout=15)
    s.settimeout(60)
    s.sendall(b'echo __BEGIN__\ncat ' + path.encode() + b'\necho __END__\n')
    leftover = read_until_marker(s)
    got = 0
    t0 = time.time()
    with open(out, 'wb') as f:
        # write leftover first (bytes already past the marker)
        if leftover:
            f.write(leftover[:size])
            got = min(len(leftover), size)
        while got < size:
            chunk = s.recv(min(1 << 20, size - got))
            if not chunk:
                raise ConnectionError(f'eof at {got}/{size}')
            f.write(chunk)
            got += len(chunk)
            if got % (512 << 20) < (1 << 20):
                dt = time.time() - t0
                print(f'    {got/1e6:.0f}/{size/1e6:.0f} MB  {got/dt/1e6:.1f} MB/s', flush=True)
    s.close()
    print(f'[+] {devname}: {got} bytes in {time.time()-t0:.0f}s', flush=True)

def main():
    os.makedirs(OUT, exist_ok=True)
    only = sys.argv[1:] if len(sys.argv) > 1 else None
    for name, path, size in DEVICES:
        if only and name not in only:
            continue
        for attempt in (1, 2):
            try:
                dump(name, path, size)
                break
            except Exception as e:
                print(f'[!] {name} attempt {attempt} FAILED: {e}', flush=True)
                time.sleep(2)

if __name__ == '__main__':
    main()
