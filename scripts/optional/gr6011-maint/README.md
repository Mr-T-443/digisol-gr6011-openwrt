# `gr6011-maint` — Optional RAM-Only Maintenance Scheduler

Standalone, optional POSIX shell script (`BusyBox ash` compatible) for the **DIGISOL DG-GR6011** OpenWrt port. It is **not** baked into firmware release images; copy it onto your router only if you want automated daily PON/PPPoE cycling and conditional weekly reboots.

## What It Does

1. **Daily PON + PPPoE reconnection (`06:00` local time, once per day)**
   - Brings `wan` (and optional `voip`) down, stops `oamd`, toggles optical TX off via kernel debugfs (`/sys/kernel/debug/rtl9603d-pon/laser`), and sets `pon0` down.
   - Holds offline for `OFFLINE_SEC` (`60` s default) measured with monotonic `/proc/uptime` seconds (immune to NTP wall-clock jumps).
   - Restores `pon0 up`, `laser=1`, and `oamd`, waits for `oam_up` + `llid 0 valid`, brings `wan` (and `voip`) back up, verifies internet + DNS + services, and logs NTP status.
   - An `EXIT`/`INT`/`TERM`/`HUP` trap restores `pon0`, `laser=1`, `oamd`, `wan`, and `voip` if interrupted mid-cycle.
2. **Weekly conditional reboot (`Monday 06:00` local time)**
   - Checks all **5 gates** before calling `reboot`:
     1. **PON:** `oamd` running, `pon0` carrier/link up, `laser=1`, `signal_detect=1`, `rx_sync=1`, `oam_up=1`, `llid 0 valid=1`.
     2. **PPPoE:** `wan` `up=true`, `pending!=true`, valid non-loopback/non-APIPA IPv4 (optional `REQUIRE_IPV6=1` / `REQUIRE_VOIP=1`).
     3. **Internet:** `ping` quorum (`2/3` targets).
     4. **DNS:** `nslookup` quorum (`2/2` targets with valid `Address` after `Name:`, ignoring errors/NXDOMAIN/`0.0.0.0`).
     5. **NTP:** `chronyd` running, no conflicting `ntpd`, no `local` stratum directive in `chrony.conf`, epoch `>= MIN_VALID_EPOCH`, `Leap status: Normal`, Stratum `1..4`, valid non-`7F7F` RefID, `|offset| <= 0.5 s`, root dispersion/delay `<= 0.5 s`, at least `1` selected (`^*`) source, and at least `3` reachable (`^*`/`^+`/`^-`) sources.
   - Also enforces `MIN_UPTIME_SEC=3600` (anti-reboot-loop guard) and `MIN_VALID_EPOCH` (rejects unsynced 1970 clocks).
   - **Coordination:** On a Monday (or a deferred retry day) where all checks pass, the reboot **replaces** the daily reconnect. If any check fails, it writes a RAM-only deferral marker (`/var/run/gr6011-maint/reboot-pending`), skips the reboot, falls back to the normal 60 s daily reconnect, and retries the conditional reboot at `06:00` the following day until one succeeds.
3. **Flash-wear protection & NTP safety**
   - Runtime state (`daily-done`, `reboot-pending`), overlap lock (`flock -n 9`), and logs (RAM syslog ring buffer via `logger`) never touch `/overlay`.
   - Laser toggling uses kernel debugfs rather than rewriting `/etc/config/gr6011`, so an unexpected power cut during the 60 s hold still boots cleanly online.
   - Unexpected power cuts clear RAM `reboot-pending` naturally because the power loss already performed a cold reboot.
   - `ensure_services()` restarts only missing daemons (and `sqm` only if `cake` is missing on the WAN L3 device), avoiding unnecessary `https-dns-proxy` restarts that trigger `uci commit dhcp`.
   - File descriptor `9` (the `flock` lock) is closed (`9>&-`) on external/daemon calls so child processes cannot keep the lock held.
   - Works without `local stratum` in `chrony.conf` so unsynced `chronyd` never claims valid time (serves `Leap=3 / Stratum=0`).

## Files

- `gr6011-maint` — standalone POSIX shell executable.
- `gr6011-maint.conf.example` — optional configuration template (`KEY=VALUE`, parsed with an allowlisted pure-shell parser, no `eval`).
- `test_gr6011_maint.sh` — 15-scenario isolated mock test harness (no real network or reboot calls).

## Installation

1. **Set local timezone first** (OpenWrt defaults to `UTC`, so `06:00` cron would otherwise fire at `11:30` IST). On BusyBox OpenWrt without extra `zoneinfo` packages, POSIX strings like `IST-5:30` work directly:
   ```sh
   uci set system.@system[0].zonename='Asia/Kolkata'
   uci set system.@system[0].timezone='IST-5:30'
   uci commit system
   /etc/init.d/system reload
   date
   ```
2. **Copy script and optional config onto the router:**
   ```sh
   # From your workstation (replace <ROUTER_IP> with your router address, e.g. 192.168.3.1)
   scp scripts/optional/gr6011-maint/gr6011-maint root@<ROUTER_IP>:/usr/sbin/gr6011-maint
   scp scripts/optional/gr6011-maint/gr6011-maint.conf.example root@<ROUTER_IP>:/etc/gr6011-maint.conf
   ssh root@<ROUTER_IP> "chmod 755 /usr/sbin/gr6011-maint && chmod 600 /etc/gr6011-maint.conf"
   ```
3. **Add cron entries** (preserving any existing `gr6011-tidy` line):
   ```sh
   crontab -l 2>/dev/null; echo "0 6 * * * /usr/sbin/gr6011-maint scheduled"; echo "15 6 * * * /usr/sbin/gr6011-maint scheduled --catchup"
   ```
   Install those lines via `crontab -e` (or pipe cleanly into `crontab -`) and restart cron:
   ```sh
   /etc/init.d/cron enable && /etc/init.d/cron restart
   ```
   The `06:15` `--catchup` entry handles a missed `06:00` trigger (e.g., brief power blip) within `CATCHUP_WINDOW_MIN` (`30` min) without duplicating runs already stamped in `/var/run/gr6011-maint/daily-done`.

## Configuration Notes

- Edit `/etc/gr6011-maint.conf` only if you want to override defaults (e.g., `VOIP_IFACE=` on non-VoIP builds, `REQUIRE_IPV6=1`, `REQUIRE_VOIP=1`, `REBOOT_WEEKDAY=1`..`7`, `OFFLINE_SEC=60`, `MIN_UPTIME_SEC=3600`, or NTP thresholds).
- Keep `/etc/gr6011-maint.conf` mode `0600`. All keys are optional; the script runs cleanly on defaults if the file is removed.

## Testing & Verification

- **Host/router mock suite (15 tests, zero side effects):**
  ```sh
  ./test_gr6011_maint.sh
  ```
- **Read-only live checks on the router:**
  ```sh
  /usr/sbin/gr6011-maint status
  /usr/sbin/gr6011-maint reboot-check
  /usr/sbin/gr6011-maint --dry-run scheduled
  ```
- **Manual live reconnect cycle** (disconnects PON/PPPoE for `OFFLINE_SEC` seconds):
  ```sh
  /usr/sbin/gr6011-maint -v reconnect
  ```
- **View RAM syslog entries:**
  ```sh
  logread -e gr6011-maint
  ```

## Troubleshooting

- **`cron` fires at the wrong hour:** Confirm `date` prints local time and `/etc/TZ` holds your POSIX string (e.g. `IST-5:30`), then run `/etc/init.d/cron restart`.
- **`ntp:chronyc-tracking-failed`:** Check `/var/run/chrony/chronyd.sock` and `pidof chronyd`; never run a temporary test `chronyd` without its own `bindcmdaddress`. Restart `/etc/init.d/chronyd` to recover the socket.
- **`ntp:sources-X-of-3` or `ntp:leap-Not synchronised`:** Give `chronyd` a few minutes after PPPoE reconnect, or verify upstream NTP reachability with `chronyc -n sources`.
- **`pon:epon_status-unreadable`:** Check that `/sys/kernel/debug/rtl9603d-pon/epon_status` is mounted and that you are running an EPON `rtl960x` DG-GR6011 build.
- **Repeated skipped reboots:** Inspect `/usr/sbin/gr6011-maint status` and `/var/run/gr6011-maint/reboot-pending` to see the exact failing gate reason.
- **Lock stuck message (`another gr6011-maint instance is running`):** Confirm with `ps w | grep gr6011-maint`; if a manual script crashed mid-run, wait for any spawned child to exit or inspect `ls -l /proc/*/fd/* | grep gr6011-maint`.

## Removal

```sh
crontab -l | grep -v gr6011-maint | crontab -
/etc/init.d/cron restart
rm -rf /usr/sbin/gr6011-maint /etc/gr6011-maint.conf /var/run/gr6011-maint
```
