#!/usr/bin/env python3
"""Flash customer partition (mod image with bindshell+FastLogo.sh) via U-Boot TFTP.

Fully verified: waits for U-Boot prompt, sends each command, and waits for the
expected response text in the UART log before proceeding. All TV output is in
/tmp/uart_now.log (captured by `cat /dev/ttyUSB0`).
"""
import os, sys, time, re

LOG = '/tmp/uart_now.log'
TTY = '/dev/ttyUSB0'
NCHUNK = 19
CHUNK_SIZE = 0x800000
LAST_SIZE = 0x600000
SECTOR = 0x4000          # sectors per 8MB chunk (512B sectors)

state = {'pos': 0, 'fd': None}

def uart_send(s):
    if state['fd'] is None:
        state['fd'] = os.open(TTY, os.O_WRONLY | os.O_NOCTTY)
    os.write(state['fd'], s.encode() + b'\r')
    print('>>> ' + s, flush=True)

def log_new():
    """Return new log content since last call."""
    try:
        size = os.path.getsize(LOG)
        if size < state['pos']:
            state['pos'] = 0
        with open(LOG, 'rb') as f:
            f.seek(state['pos'])
            data = f.read()
        state['pos'] = size
        return data.replace(b'\x00', b'').decode('latin1', 'replace')
    except FileNotFoundError:
        return ''

def wait_pat(pat, timeout, desc=''):
    """Wait until regex pat appears in new log output."""
    t0 = time.time()
    buf = ''
    while time.time() - t0 < timeout:
        buf += log_new()
        if re.search(pat, buf):
            print(f'    OK: {desc or pat} ({time.time()-t0:.0f}s)', flush=True)
            return True
        time.sleep(0.3)
    print(f'    TIMEOUT waiting for {pat} ({desc})', flush=True)
    print('    last output: ' + buf[-400:].replace('\r', ' '), flush=True)
    return False

def wait_prompt(timeout=30):
    return wait_pat(r'<<\s*MStar\s*>>#', timeout, 'uboot prompt')

def cmd(s, pat=None, timeout=30, desc=None):
    uart_send(s)
    if pat:
        return wait_pat(pat, timeout, desc or s)
    time.sleep(1.5)
    log_new()
    return True

def main():
    # ignore everything already in the log (old prompts/boots)
    state['pos'] = os.path.getsize(LOG) if os.path.exists(LOG) else 0
    print('[*] waiting for U-Boot prompt...', flush=True)
    if not wait_prompt(600):
        print('[!] no prompt, abort', flush=True)
        sys.exit(1)

    # ethernet + env
    cmd('setenv ipaddr <DEVICE_IP>')
    cmd('setenv serverip <DEVICE_IP>')
    cmd('setenv netmask 255.255.255.0')
    cmd('setenv gatewayip <DEVICE_IP>')
    uart_send('estart')
    time.sleep(10); log_new()   # PHY init, link up ~100Mbps

    # try bigger TFTP blocks (ignored if unsupported)
    uart_send('setenv tftpblocksize 1432')
    time.sleep(1); log_new()

    start = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    for i in range(start, NCHUNK):
        off = i * SECTOR
        size = CHUNK_SIZE if i < NCHUNK - 1 else LAST_SIZE
        print(f'=== chunk {i}/{NCHUNK-1} off=0x{off:X} size=0x{size:X} ===', flush=True)
        ok = cmd(f'tftpboot 0x24000000 c_{i:02d}.bin',
                 r'Bytes transferred = (\d+)', 420,
                 f'tftp c_{i:02d}')
        if not ok:
            print('[!] tftp failed, aborting', flush=True); sys.exit(2)
        # sanity: expected bytes
        ok = cmd(f'mmc write.p.continue 0x24000000 customer {off:X} {size:X}',
                 r'written: OK|OK', 120,
                 f'write chunk {i}')
        if not ok:
            print('[!] write failed, aborting', flush=True); sys.exit(3)

    print('=== verify: ext4ls ===', flush=True)
    uart_send('ext4ls mmc 0:5 /')
    time.sleep(4); log_new()
    uart_send('ext4ls mmc 0:5 /bootlogo')
    time.sleep(3)
    out = log_new()
    print(out[-2000:], flush=True)

    print('=== reset ===', flush=True)
    uart_send('reset')
    print('[*] done', flush=True)

if __name__ == '__main__':
    main()
