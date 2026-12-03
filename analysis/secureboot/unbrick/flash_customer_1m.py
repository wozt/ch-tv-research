#!/usr/bin/env python3
"""Flash customer partition with 1MiB chunks via U-Boot TFTP.

Single-process: floods CR until the U-Boot prompt appears (self-terminating),
drains, then sends verified commands. U-Boot TFTP stalls ~50s into transfers,
so chunks are 1MiB (~30s each). All responses verified in /tmp/uart_now.log.
"""
import os, sys, time, re

LOG = '/tmp/uart_now.log'
TTY = '/dev/ttyUSB0'
NCHUNK = 150
CHUNK = 0x100000          # 1 MiB
SECTOR = 0x800            # 512B sectors per MiB
PROMPT = re.compile(r'<<\s*MStar\s*>>#')

state = {'pos': 0, 'fd': None}

def uart_raw(b):
    if state['fd'] is None:
        state['fd'] = os.open(TTY, os.O_WRONLY | os.O_NOCTTY)
    os.write(state['fd'], b)

def uart_send(s):
    uart_raw(s.encode() + b'\r')
    print('>>> ' + s, flush=True)
    time.sleep(0.4)   # spacing: avoid UART input overruns

def log_new():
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
    t0 = time.time()
    buf = ''
    while time.time() - t0 < timeout:
        buf += log_new()
        if re.search(pat, buf):
            print(f'    OK: {desc or pat} ({time.time()-t0:.0f}s)', flush=True)
            return True
        time.sleep(0.3)
    print(f'    TIMEOUT waiting for {pat} ({desc})', flush=True)
    print('    tail: ' + buf[-300:].replace('\r', ' '), flush=True)
    return False

def catch_prompt(timeout=900):
    """Flood CR until U-Boot prompt shows up in the log."""
    t0 = time.time()
    buf = ''
    while time.time() - t0 < timeout:
        uart_raw(b'\r')
        buf += log_new()
        if PROMPT.search(buf):
            print(f'[+] prompt caught ({time.time()-t0:.0f}s)', flush=True)
            time.sleep(2.0)      # let flooded CRs drain
            log_new()
            return True
        time.sleep(0.08)
    return False

def abort_tftp():
    uart_raw(b'\x03')
    time.sleep(1)
    uart_raw(b'\r')
    return wait_pat(PROMPT, 30, 'prompt after abort')

def tftp_chunk(i):
    name = f'f_{i:03d}.bin'
    for attempt in (1, 2):
        uart_send(f'tftpboot 0x24000000 {name}')
        if wait_pat(r'Bytes transferred = \d+', 150, f'tftp {name}'):
            return True
        print(f'    tftp attempt {attempt} failed, aborting...', flush=True)
        if not abort_tftp():
            print('[!] prompt lost after abort', flush=True)
            return False
    return False

def write_chunk(i):
    off = i * SECTOR
    uart_send(f'mmc write.p.continue 0x24000000 customer {off:X} {CHUNK:X}')
    return wait_pat(r'written: OK|OK', 60, f'write {i}')

def main():
    state['pos'] = os.path.getsize(LOG) if os.path.exists(LOG) else 0
    print('[*] arming: flood CR until U-Boot prompt...', flush=True)
    if not catch_prompt():
        print('[!] no prompt, abort', flush=True); sys.exit(1)

    uart_send('setenv ipaddr <DEVICE_IP>')
    uart_send('setenv serverip <DEVICE_IP>')
    uart_send('setenv netmask 255.255.255.0')
    uart_send('setenv gatewayip <DEVICE_IP>')
    uart_send('estart')
    time.sleep(10); log_new()

    print('[*] sanity tftp test1m.bin', flush=True)
    uart_send('tftpboot 0x24000000 test1m.bin')
    if not wait_pat(r'Bytes transferred = \d+', 150, 'tftp test'):
        print('[!] sanity tftp failed -> server/network problem', flush=True)
        sys.exit(2)

    for i in range(NCHUNK):
        print(f'=== chunk {i}/{NCHUNK-1} ===', flush=True)
        if not tftp_chunk(i):
            print('[!] tftp failed twice, abort', flush=True); sys.exit(3)
        if not write_chunk(i):
            print('[!] write failed, abort', flush=True); sys.exit(4)

    print('=== verify ===', flush=True)
    uart_send('ext4ls mmc 0:5 /bootlogo')
    time.sleep(4); log_new()
    uart_send('reset')
    print('[*] done', flush=True)

if __name__ == '__main__':
    main()
