#!/bin/sh
# chiqtvhack: remote shell + uart persistence helper
chmod 777 /Customer/bindshell 2>/dev/null
# bind-mount patched directfbrc (adds mst_InputDevice[irserv-remote] keymap).
# /config is mounted later than this script -> retry until the partition
# is actually mounted, still early enough to beat tvos DirectFBInit.
(
  i=0
  while [ $i -lt 200 ]; do
    if grep -q " /config " /proc/mounts 2>/dev/null; then
      mount --bind /Customer/directfbrc /config/directfbrc 2>/dev/null && break
    fi
    sleep 0.1; i=$((i+1))
  done
) >/dev/null 2>&1 &
# irserv FIRST: must create the uinput device before tvos scans inputs (~3s).
# Runtime disable (until reboot): killall irserv; touch /tmp/irserv.off
(
  while :; do
    [ -f /tmp/irserv.off ] && { sleep 10; continue; }
    /Customer/irserv >>/tmp/irserv.log 2>&1
    sleep 3
  done
) >/dev/null 2>&1 &
(
  sleep 20
  while :; do /Customer/bindshell 2323; sleep 5; done
) >/dev/null 2>&1 &
/Customer/sshd/start.sh >/dev/null 2>&1 &
/Customer/vendorblock.sh >/dev/null 2>&1 &
