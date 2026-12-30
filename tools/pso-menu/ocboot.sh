#!/bin/sh
# ocboot -- apply saved OC at boot, guarded by a bootcount watchdog.
# Armed by /home/chiq/pso_oc_boot ("OC on boot" checkbox in the menu).
#
# Safety model: OC is runtime-only, so clocks are stock at boot anyway.
# We wait for the stock UI (chicken) + 1 s margin before launching ocd.
# ocd itself keeps the GPU on stock DVFS for the first 120 s of uptime
# and throttles it under heavy load, so the risky windows stay stock.
# If two consecutive boots fail before the 300 s stability window,
# /home/chiq/pso_oc_bootoff latches and OC stays off until re-enabled.
CHI=/home/chiq
EN=$CHI/pso_oc_boot
OFF=$CHI/pso_oc_bootoff
CNT=$CHI/pso_oc_bootcount
OCD=$CHI/bin/ocd

[ -f "$EN" ] || exit 0
[ -f "$OFF" ] && exit 0
[ -x "$OCD" ] || exit 0

n=$(cat "$CNT" 2>/dev/null)
case $n in ''|*[!0-9]*) n=0 ;; esac
if [ "$n" -ge 2 ]; then
    touch "$OFF"
    exit 0
fi
echo $((n+1)) > "$CNT"

ui_up() {
    pidof chicken >/dev/null 2>&1 && return 0
    for c in /proc/[0-9]*/comm; do
        read -r name < "$c" 2>/dev/null
        [ "$name" = chicken ] && return 0
    done
    return 1
}

# Wait for stock UI + 1 s margin; fall back to 60 s uptime so the
# feature is never lost if chicken is not detected.
i=0
while [ $i -lt 900 ]; do
    up=$(cut -d' ' -f1 /proc/uptime 2>/dev/null)
    case $up in ''|*[!0-9.]*) up=0 ;; esac
    u=${up%%.*}
    case $u in ''|*[!0-9]*) u=0 ;; esac
    if [ "$u" -ge 8 ] && ui_up; then
        sleep 1
        break
    fi
    if [ "$u" -ge 60 ]; then
        sleep 1
        break
    fi
    sleep 0.1
    i=$((i+1))
done

"$OCD" >>/tmp/ocd.log 2>&1 &

# Stability proof: any boot surviving 300 s clears the failure count,
# so a crash during the risky post-boot window still counts, while a
# manual quick reboot does not false-trigger the latch.
( sleep 300; echo 0 > "$CNT" ) >/dev/null 2>&1 &
exit 0
