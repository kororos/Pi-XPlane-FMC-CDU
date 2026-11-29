#!/usr/bin/env bash
# pi-diagnostics-setup.sh -- one-time Pi settings to catch (and recover
# from) freezes of the FMC Pi. Safe to run more than once.
#
#   sudo ./pi-diagnostics-setup.sh
#
# 1. System log kept on disk and written every 10 s (default: every 5 min,
#    so the last minutes before a freeze were lost).
# 2. Every minute, logs power/throttling state, temperature and free memory
#    (tag "fmc-health"), so a power dip or overheating shows up in the log.
# 3. Hardware watchdog: if the Pi freezes, it reboots itself after ~15 s.
# 4. Wi-Fi power saving off (it can make the Zero 2 W drop off Wi-Fi).
#
# After the next freeze/reboot, look at the end of the previous session:
#   journalctl -b -1 -n 60 --no-pager
#   journalctl -b -1 -t fmc-health --no-pager | tail
set -euo pipefail
[ "$(id -u)" -eq 0 ] || { echo "Please run with sudo"; exit 1; }

echo "==> 1. Persistent system log, written every 10 s"
mkdir -p /var/log/journal /etc/systemd/journald.conf.d
cat > /etc/systemd/journald.conf.d/fmc-diagnostics.conf <<'EOF'
[Journal]
Storage=persistent
SyncIntervalSec=10s
SystemMaxUse=200M
EOF
systemctl restart systemd-journald

echo "==> 2. Health log every minute (tag fmc-health)"
cat > /usr/local/bin/fmc-health-log <<'EOF'
#!/bin/sh
# throttled=0x0 is healthy; bit 0 = under-voltage now, bit 16 = since boot,
# bit 2/18 = throttled, bit 3/19 = soft temperature limit
T=$(vcgencmd get_throttled 2>/dev/null)
C=$(vcgencmd measure_temp 2>/dev/null)
M=$(awk '/MemAvailable/ {printf "mem_avail=%dM", $2/1024}' /proc/meminfo)
L=$(cut -d' ' -f1-3 /proc/loadavg)
logger -t fmc-health "$T $C $M load=$L"
EOF
chmod 755 /usr/local/bin/fmc-health-log
echo "* * * * * root /usr/local/bin/fmc-health-log" > /etc/cron.d/fmc-health
chmod 644 /etc/cron.d/fmc-health
/usr/local/bin/fmc-health-log

echo "==> 3. Hardware watchdog (reboot after ~15 s if the Pi freezes)"
BOOTCFG=/boot/config.txt
[ -f /boot/firmware/config.txt ] && BOOTCFG=/boot/firmware/config.txt
NEED_REBOOT=0
if ! grep -q "^dtparam=watchdog=on" "$BOOTCFG"; then
  echo "dtparam=watchdog=on" >> "$BOOTCFG"
  NEED_REBOOT=1
fi
mkdir -p /etc/systemd/system.conf.d
cat > /etc/systemd/system.conf.d/fmc-watchdog.conf <<'EOF'
[Manager]
# The Pi's watchdog allows at most ~15 s
RuntimeWatchdogSec=14
EOF
systemctl daemon-reexec
if [ -e /dev/watchdog ]; then
  echo "    watchdog device present; systemd now feeds it every few seconds"
else
  echo "    watchdog device appears after the reboot"
  NEED_REBOOT=1
fi

echo "==> 4. Wi-Fi power saving off (also after every boot)"
IW=$(command -v iw)
cat > /etc/systemd/system/wifi-powersave-off.service <<EOF
[Unit]
Description=Turn off Wi-Fi power saving
After=sys-subsystem-net-devices-wlan0.device network.target
Wants=sys-subsystem-net-devices-wlan0.device

[Service]
Type=oneshot
ExecStart=$IW dev wlan0 set power_save off
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
EOF
systemctl daemon-reload
systemctl enable --now wifi-powersave-off.service >/dev/null
"$IW" dev wlan0 get power_save | sed 's/^/    /'

echo
echo "Done."
echo "  Health log:  journalctl -t fmc-health -n 5 --no-pager"
if [ "$NEED_REBOOT" = 1 ]; then
  echo "  Reboot once to activate the watchdog:  sudo reboot"
fi
