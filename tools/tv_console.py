#!/usr/bin/env python3
"""tv_console - GTK frontend for CHiQ U43H7L debug console.

Connections:
  - UART  : /dev/ttyUSB0 @115200 (TV TX pin2 / RX pin14 / GND pin17 on HDMI2)
  - Shell : TCP bindshell on TV :2323 (root shell, once customer patch is flashed)

Features: VTE terminal, preset command buttons, session log.
"""
import os, sys, time, socket, termios, threading, queue, datetime
import gi
gi.require_version('Gtk', '3.0')
gi.require_version('Vte', '2.91')
from gi.repository import Gtk, Vte, GLib, Gdk

LOG = os.path.expanduser('~/dev/chiqtvhack/analysis/tvtool_session.log')

# ---------------------------------------------------------------- I/O backends
class SerialConn:
    name = 'uart'
    def __init__(self, dev='/dev/ttyUSB0', baud=termios.B115200):
        self.fd = os.open(dev, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(self.fd)
        a[4] = a[5] = baud
        a[0] = a[1] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[3] = 0
        a[6][termios.VMIN] = 0
        a[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
    def fileno(self): return self.fd
    def read(self, n=65536):
        try: return os.read(self.fd, n)
        except OSError: return b''
    def write(self, b):
        try: os.write(self.fd, b)
        except OSError: pass
    def close(self):
        try: os.close(self.fd)
        except OSError: pass

class TcpConn:
    name = 'tcp'
    def __init__(self, host, port):
        self.sock = socket.create_connection((host, port), timeout=5)
        self.sock.setblocking(False)
    def fileno(self): return self.sock.fileno()
    def read(self, n=65536):
        try: return self.sock.recv(n)
        except OSError: return b''
    def write(self, b):
        try: self.sock.sendall(b)
        except OSError: pass
    def close(self):
        try: self.sock.close()
        except OSError: pass

def open_conn(kind, dev, host, port):
    if kind == 'uart': return SerialConn(dev)
    return TcpConn(host, port)

# ---------------------------------------------------------------- main window
class TvTool(Gtk.Window):
    def __init__(self):
        super().__init__(title='CHiQ U43H7L Console')
        self.set_default_size(1000, 700)
        self.conn = None
        self.logf = open(LOG, 'ab', buffering=0)
        self.q = queue.Queue()
        self._build()
        GLib.timeout_add(50, self._poll)
        GLib.timeout_add(100, self._pump_rx)
        self.connect('destroy', Gtk.main_quit)

    # ---- UI ---------------------------------------------------------
    def _build(self):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.add(box)

        # top bar
        bar = Gtk.Box(spacing=6)
        box.pack_start(bar, False, False, 4)
        bar.pack_start(Gtk.Label(label='Link:'), False, False, 0)
        self.kind = Gtk.ComboBoxText()
        self.kind.append_text('UART'); self.kind.append_text('Shell TCP :2323')
        self.kind.set_active(0)
        bar.pack_start(self.kind, False, False, 0)
        self.dev = Gtk.Entry(); self.dev.set_text('/dev/ttyUSB0'); self.dev.set_width_chars(14)
        bar.pack_start(self.dev, False, False, 0)
        self.host = Gtk.Entry(); self.host.set_text('<DEVICE_IP>'); self.host.set_width_chars(14)
        bar.pack_start(self.host, False, False, 0)
        self.port = Gtk.Entry(); self.port.set_text('2323'); self.port.set_width_chars(6)
        bar.pack_start(self.port, False, False, 0)
        self.btn_conn = Gtk.Button(label='Connect')
        self.btn_conn.connect('clicked', self.on_connect)
        bar.pack_start(self.btn_conn, False, False, 0)
        self.status = Gtk.Label(label='offline')
        bar.pack_start(self.status, False, False, 0)

        # notebook: terminal + presets
        nb = Gtk.Notebook()
        box.pack_start(nb, True, True, 0)

        self.term = Vte.Terminal()
        self.term.set_scrollback_lines(10000)
        self.term.connect('commit', self.on_term_commit)
        nb.append_page(self.term, Gtk.Label(label='Terminal'))

        nb.append_page(self._panel_page(), Gtk.Label(label='Panel'))
        nb.append_page(self._apps_page(), Gtk.Label(label='Apps'))
        nb.append_page(self._sys_page(), Gtk.Label(label='System'))
        nb.append_page(self._uboot_page(), Gtk.Label(label='U-Boot'))

        # bottom: raw command entry
        cmdbar = Gtk.Box(spacing=6)
        box.pack_start(cmdbar, False, False, 4)
        cmdbar.pack_start(Gtk.Label(label='cmd>'), False, False, 0)
        self.cmd = Gtk.Entry()
        self.cmd.set_hexpand(True)
        self.cmd.connect('activate', self.on_cmd)
        cmdbar.pack_start(self.cmd, True, True, 0)
        b = Gtk.Button(label='Send'); b.connect('clicked', self.on_cmd)
        cmdbar.pack_start(b, False, False, 0)

    def _scroll(self, w):
        sw = Gtk.ScrolledWindow(); sw.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        sw.add(w); return sw

    def _panel_page(self):
        w = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        w.set_border_width(10)
        w.pack_start(Gtk.Label(label='dataIndex_73.ini panel variants (needs root shell)'), False, False, 0)
        info = Gtk.Label(label='Switch = copy dataIndex_N.ini over dataIndex_73.ini after remounting /cusdata rw.\n'
                                'Variants: 10/14/17/8=UHG7LSS01 (current-ish), 48/49=UCG7LSS01, 33=UHG7NSS01, 41=UCG7NSS01')
        info.set_line_wrap(True)
        w.pack_start(info, False, False, 0)
        grid = Gtk.Grid(column_spacing=6, row_spacing=6)
        w.pack_start(grid, False, False, 0)
        self.panel_btns = {}
        for i, (name, di) in enumerate([
            ('UHG7LSS01 (di10)', 10), ('UHG7LSS01 (di14)', 14), ('UHG7LSS01 (di17)', 17),
            ('UHG7LSS01 (di8)', 8), ('UCG7LSS01 (di48)', 48), ('UCG7LSS01 (di49)', 49),
            ('UHG7NSS01 (di33)', 33), ('UCG7NSS01 (di41)', 41)]):
            b = Gtk.Button(label=name)
            b.connect('clicked', lambda _w, n=di: self.send_lines([
                'mount -o remount,rw /cusdata 2>/dev/null',
                f'cp /cusdata/config/dataIndex/dataIndex_{n}.ini /cusdata/config/dataIndex/dataIndex_73.ini',
                'sync', 'echo PANEL_SET_%d; reboot' % n]))
            grid.attach(b, i % 2, i // 2, 1, 1)
            self.panel_btns[di] = b
        w.pack_start(Gtk.Label(label='Panel change reboots the TV. Watch the Terminal tab for boot logs.'), False, False, 0)
        return self._scroll(w)

    def _apps_page(self):
        w = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        w.set_border_width(10)
        w.pack_start(Gtk.Label(label='App management (root shell). /applications is mounted ro - remount rw first.'), False, False, 0)
        btns = [
            ('List /applications', 'ls /applications'),
            ('Remount /applications rw', 'mount -o remount,rw /applications; mount | grep applications'),
            ('Netflix dir', 'ls -la /applications/Netflix/ 2>/dev/null | head -30'),
            ('Remove Netflix app', 'mount -o remount,rw /applications; mv /applications/Netflix /applications/Netflix.disabled; sync'),
            ('Restore Netflix', 'mount -o remount,rw /applications; mv /applications/Netflix.disabled /applications/Netflix; sync'),
            ('Remove YouTube/Cobalt', 'mount -o remount,rw /applications; ls /applications | grep -i -E "youtube|cobalt|ytv"'),
            ('WebUI config dir', 'ls -la /cusdata/config/WebUIConfig/ 2>/dev/null'),
        ]
        for label, cmd in btns:
            b = Gtk.Button(label=label)
            b.connect('clicked', lambda _w, c=cmd: self.send_lines(c.split('; ')))
            w.pack_start(b, False, False, 0)
        return self._scroll(w)

    def _sys_page(self):
        w = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        w.set_border_width(10)
        rows = [
            ('id / uname', 'id; uname -a'),
            ('mounts', 'mount'),
            ('netstat listeners', 'netstat -tlnp 2>/dev/null || netstat -tln'),
            ('ifconfig', 'ifconfig -a 2>/dev/null | head -40'),
            ('tail kernel log', 'dmesg | tail -40'),
            ('RAM/disk', 'free; df -h'),
            ('UART pin probe (devmem)', 'devmem 0x1e000000 32; devmem 0x1e000004 32'),
            ('Reboot TV', 'reboot'),
            ('Poweroff', 'poweroff'),
        ]
        for label, cmd in rows:
            b = Gtk.Button(label=label)
            b.connect('clicked', lambda _w, c=cmd: self.send_lines(c.split('; ')))
            w.pack_start(b, False, False, 0)
        return self._scroll(w)

    def _uboot_page(self):
        w = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        w.set_border_width(10)
        w.pack_start(Gtk.Label(label='U-Boot helpers (connect via UART, interrupt autoboot with Enter).'), False, False, 0)
        rows = [
            ('printenv bootargs', 'printenv bootargs'),
            ('mmc part', 'mmc part'),
            ('estart (PHY)', 'estart'),
            ('ext4ls cusdata dataIndex', 'ext4ls mmc 0:19 /config/dataIndex'),
            ('ext4load dataIndex_73 -> check', 'ext4load mmc 0:19 0x24000000 /config/dataIndex/dataIndex_73.ini; md.b 0x24000000 60'),
            ('tftp payload test', 'tftpboot 0x24000000 payload.bin'),
            ('reset', 'reset'),
        ]
        for label, cmd in rows:
            b = Gtk.Button(label=label)
            b.connect('clicked', lambda _w, c=cmd: self.send_lines([c]))
            w.pack_start(b, False, False, 0)
        return self._scroll(w)

    # ---- comms -------------------------------------------------------
    def on_connect(self, _w):
        self.disconnect()
        kind = 0 if self.kind.get_active() == 0 else 1
        try:
            if kind == 0:
                self.conn = SerialConn(self.dev.get_text().strip() or '/dev/ttyUSB0')
            else:
                self.conn = TcpConn(self.host.get_text().strip(), int(self.port.get_text().strip() or '2323'))
            self.status.set_text('connected')
            self.term.feed('*** connected %s ***\r\n' % ('uart' if kind == 0 else 'tcp'))
        except Exception as e:
            self.status.set_text('error: %s' % e)
            self.term.feed('*** connect failed: %s ***\r\n' % e)

    def disconnect(self):
        if self.conn:
            self.conn.close(); self.conn = None
            self.status.set_text('offline')

    def send_lines(self, lines):
        if not self.conn:
            self.term.feed('*** not connected ***\r\n'); return
        for ln in lines:
            self.conn.write(ln.encode() + b'\r')
            time.sleep(0.15)
            self.logf.write(b'>>> ' + ln.encode() + b'\n')

    def on_cmd(self, _w):
        t = self.cmd.get_text().strip()
        if t:
            self.send_lines([t]); self.cmd.set_text('')

    def on_term_commit(self, _t, s):
        if self.conn: self.conn.write(s.encode())

    # ---- RX pump -----------------------------------------------------
    def _pump_rx(self):
        if self.conn:
            d = self.conn.read()
            if d:
                self.q.put(d)
                self.logf.write(d)
        return True

    def _poll(self):
        try:
            while True:
                d = self.q.get_nowait()
                self.term.feed(d.decode('utf-8', 'replace'))
        except queue.Empty:
            pass
        return True

if __name__ == '__main__':
    app = TvTool()
    app.show_all()
    Gtk.main()
