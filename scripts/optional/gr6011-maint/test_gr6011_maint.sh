#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Isolated mock test harness for scripts/optional/gr6011-maint/gr6011-maint.
# Runs on Linux/OpenWrt (BusyBox ash, dash, or bash) with zero real network/reboot calls.
set -eu

DIR=$(CDPATH='' cd "$(dirname "$0")" && pwd)
SCRIPT="$DIR/gr6011-maint"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

PASS=0
fail() { printf 'FAIL: %s\n' "$1" >&2; exit 1; }
ok() { PASS=$((PASS + 1)); printf 'PASS [%02d]: %s\n' "$PASS" "$1"; }

sh -n "$SCRIPT"
ok "POSIX syntax check (sh -n)"

# Build isolated mock environment
BIN="$TMP/bin"
STATE="$TMP/state"
PONDBG="$TMP/pondbg"
NETSYS="$TMP/net"
RCDIR="$TMP/rc.d"
INITDIR="$TMP/init.d"
LOG="$TMP/calls.log"
CONF="$TMP/maint.conf"
UPTIME="$TMP/uptime"
CHRCONF="$TMP/chrony.conf"
MOCKDIR="$TMP/mock"
mkdir -p "$BIN" "$STATE" "$PONDBG" "$NETSYS/pon0" "$RCDIR" "$INITDIR" "$MOCKDIR"

reset_mocks() {
	: > "$LOG"
	rm -rf "$STATE"/*
	printf '1\n' > "$PONDBG/laser"
	printf '1\n' > "$NETSYS/pon0/carrier"
	cat > "$PONDBG/epon_status" <<'E'
mode epon
laser 1 (auth=1 tx_dis_optic=0 burst_oe=1 dig18=0x00009880 force_ben=0x00000000)
signal_detect 1
rx_sync 1
oam_up 1 loopback 0 data_hold 0 cdr_resets 0
llid 0 valid 1 llid 0x002b mac 00:11:22:33:44:55 flows 1
E
	printf '7200.50 14000.00\n' > "$UPTIME"
	cat > "$CHRCONF" <<'E'
minsources 3
bindaddress 0.0.0.0
deny ::/0
E
	rm -f "$RCDIR"/*
	touch "$RCDIR/S15chronyd" "$RCDIR/S19dnsmasq" "$RCDIR/S20https-dns-proxy" "$RCDIR/S50siproxd" "$RCDIR/S50sqm"

	# Reset per-mock behavior flags
	echo "2026-12-28 06:00:00 1 1798417800" > "$MOCKDIR/date"  # Monday 06:00
	echo "oamd chronyd dnsmasq odhcpd https-dns-proxy siproxd" > "$MOCKDIR/pids"
	echo "true" > "$MOCKDIR/wan_up"
	echo "false" > "$MOCKDIR/wan_pending"
	echo "203.0.113.10" > "$MOCKDIR/wan_ip"
	echo "true" > "$MOCKDIR/voip_up"
	echo "0" > "$MOCKDIR/ping_fail"
	echo "ok" > "$MOCKDIR/dns_mode"
	echo "Normal" > "$MOCKDIR/ntp_leap"
	echo "2" > "$MOCKDIR/ntp_stratum"
	echo "0E8B3C6A" > "$MOCKDIR/ntp_refid"
	echo "0.000548212" > "$MOCKDIR/ntp_offset"
	echo "0.000940297" > "$MOCKDIR/ntp_disp"
	echo "0.036993623" > "$MOCKDIR/ntp_delay"
	echo "ok" > "$MOCKDIR/ntp_sources"
	echo "cake" > "$MOCKDIR/tc_qdisc"
	echo "0" > "$MOCKDIR/sleep_real"
	echo "0" > "$MOCKDIR/pon_delay_polls"

	cat > "$CONF" <<EOF_C
OFFLINE_SEC=3
PON_WAIT_SEC=10
PON_RETRY_WAIT_SEC=6
WAN_WAIT_SEC=10
VOIP_WAIT_SEC=4
MIN_UPTIME_SEC=3600
REBOOT_DELAY_SEC=0
PING_TARGETS="1.1.1.1 8.8.8.8 9.9.9.9"
PING_QUORUM=2
DNS_TARGETS="cloudflare.com example.org"
DNS_QUORUM=2
EOF_C
}

# Mock commands
cat > "$BIN/date" <<'EOF_M'
#!/bin/sh
read -r d t u ep < "$MOCKDIR/date"
case "${1:-}" in
	+%s) echo "$ep" ;;
	+%Y-%m-%d) echo "$d" ;;
	+%u) echo "$u" ;;
	+%H) echo "${t%%:*}" ;;
	+%M) tmp="${t#*:}"; echo "${tmp%%:*}" ;;
	*) echo "$d $t MOCK" ;;
esac
EOF_M

cat > "$BIN/logger" <<'EOF_M'
#!/bin/sh
echo "logger $*" >> "$MOCK_LOG"
EOF_M

cat > "$BIN/pidof" <<'EOF_M'
#!/bin/sh
found=""
for p in $(cat "$MOCKDIR/pids"); do
	[ "$p" = "$1" ] && found="1234"
done
[ -n "$found" ] && { echo "$found"; exit 0; }
exit 1
EOF_M

cat > "$BIN/ip" <<'EOF_M'
#!/bin/sh
echo "ip $*" >> "$MOCK_LOG"
if [ "${1:-}" = "link" ] && [ "${2:-}" = "set" ] && [ "${4:-}" = "down" ]; then
	printf '0\n' > "$GR6011_MAINT_NET_SYS/pon0/carrier"
elif [ "${1:-}" = "link" ] && [ "${2:-}" = "set" ] && [ "${4:-}" = "up" ]; then
	printf '1\n' > "$GR6011_MAINT_NET_SYS/pon0/carrier"
fi
exit 0
EOF_M

cat > "$BIN/uci" <<'EOF_M'
#!/bin/sh
[ "${1:-}" = "-q" ] && shift
[ "${1:-}" = "get" ] && shift
case "${1:-}" in
	network.wan|network.voip) echo "interface"; exit 0 ;;
	sqm.wan.enabled) echo "1"; exit 0 ;;
	*) exit 1 ;;
esac
EOF_M

cat > "$BIN/ifdown" <<'EOF_M'
#!/bin/sh
echo "ifdown $*" >> "$MOCK_LOG"
if [ "${1:-}" = "wan" ]; then echo "false" > "$MOCKDIR/wan_up"; fi
if [ "${1:-}" = "voip" ]; then echo "false" > "$MOCKDIR/voip_up"; fi
exit 0
EOF_M

cat > "$BIN/ifup" <<'EOF_M'
#!/bin/sh
echo "ifup $*" >> "$MOCK_LOG"
if [ "${1:-}" = "wan" ]; then echo "true" > "$MOCKDIR/wan_up"; fi
if [ "${1:-}" = "voip" ]; then echo "true" > "$MOCKDIR/voip_up"; fi
exit 0
EOF_M

cat > "$BIN/ifstatus" <<'EOF_M'
#!/bin/sh
if [ "${1:-}" = "wan" ]; then
	printf '{"up":%s,"pending":%s,"l3_device":"pppoe-wan","ipv4-address":[{"address":"%s"}]}\n' \
		"$(cat "$MOCKDIR/wan_up")" "$(cat "$MOCKDIR/wan_pending")" "$(cat "$MOCKDIR/wan_ip")"
elif [ "${1:-}" = "voip" ]; then
	printf '{"up":%s,"l3_device":"pon0.1831"}\n' "$(cat "$MOCKDIR/voip_up")"
elif [ "${1:-}" = "wan_6" ]; then
	printf '{"up":true,"l3_device":"pppoe-wan"}\n'
fi
EOF_M

cat > "$BIN/jsonfilter" <<'EOF_M'
#!/bin/sh
# Tiny mock supporting exact expressions used by gr6011-maint
expr=""
[ "${1:-}" = "-e" ] && expr="$2"
data=$(cat)
case "$expr" in
	'@.up') printf '%s' "$data" | sed -n 's/.*"up":\([a-z]*\).*/\1/p' ;;
	'@.pending') printf '%s' "$data" | sed -n 's/.*"pending":\([a-z]*\).*/\1/p' ;;
	'@.l3_device') printf '%s' "$data" | sed -n 's/.*"l3_device":"\([^"]*\)".*/\1/p' ;;
	'@["ipv4-address"][0].address') printf '%s' "$data" | sed -n 's/.*"address":"\([^"]*\)".*/\1/p' ;;
esac
EOF_M

cat > "$BIN/ping" <<'EOF_M'
#!/bin/sh
f=$(cat "$MOCKDIR/ping_fail")
if [ "$f" = "all" ]; then exit 1; fi
if [ "$f" = "two" ]; then
	for a in "$@"; do
		case "$a" in 1.1.1.1|8.8.8.8) exit 1 ;; esac
	done
fi
if [ "$f" = "one" ]; then
	for a in "$@"; do
		case "$a" in 1.1.1.1) exit 1 ;; esac
	done
fi
exit 0
EOF_M

cat > "$BIN/nslookup" <<'EOF_M'
#!/bin/sh
m=$(cat "$MOCKDIR/dns_mode")
case "$m" in
	nx) echo "** server can't find $1: NXDOMAIN"; exit 1 ;;
	empty) printf 'Server:\t\t127.0.0.1\nAddress:\t127.0.0.1:53\n'; exit 0 ;;
	zero) printf 'Server:\t\t127.0.0.1\nAddress:\t127.0.0.1:53\n\nName:\t%s\nAddress: 0.0.0.0\n' "$1"; exit 0 ;;
	ok) printf 'Server:\t\t127.0.0.1\nAddress:\t127.0.0.1:53\n\nName:\t%s\nAddress: 104.16.132.229\n' "$1"; exit 0 ;;
esac
EOF_M

cat > "$BIN/chronyc" <<'EOF_M'
#!/bin/sh
shift 2>/dev/null || true
if [ "${1:-}" = "tracking" ]; then
	cat <<EOT
Reference ID    : $(cat "$MOCKDIR/ntp_refid") (14.139.60.106)
Stratum         : $(cat "$MOCKDIR/ntp_stratum")
System time     : $(cat "$MOCKDIR/ntp_offset") seconds fast of NTP time
Root delay      : $(cat "$MOCKDIR/ntp_delay") seconds
Root dispersion : $(cat "$MOCKDIR/ntp_disp") seconds
Leap status     : $(cat "$MOCKDIR/ntp_leap")
EOT
elif [ "${1:-}" = "sources" ]; then
	s=$(cat "$MOCKDIR/ntp_sources")
	if [ "$s" = "ok" ]; then
		cat <<'EOS'
^* 14.139.60.106   1  5  377  76  -971us +/- 19ms
^+ 118.143.17.82   2  6  377  35  +2066us +/- 54ms
^- 164.100.255.122 2  5  377  24  -1861us +/- 20ms
EOS
	elif [ "$s" = "nosel" ]; then
		cat <<'EOS'
^- 14.139.60.106   1  5  377  76  -971us +/- 19ms
^- 118.143.17.82   2  6  377  35  +2066us +/- 54ms
^- 164.100.255.122 2  5  377  24  -1861us +/- 20ms
EOS
	else
		cat <<'EOS'
^* 14.139.60.106   1  5  377  76  -971us +/- 19ms
^? 162.159.200.1   3  8  377  30  +5691us +/- 58ms
EOS
	fi
fi
EOF_M

cat > "$BIN/tc" <<'EOF_M'
#!/bin/sh
cat "$MOCKDIR/tc_qdisc"
EOF_M

cat > "$BIN/sync" <<'EOF_M'
#!/bin/sh
echo "sync" >> "$MOCK_LOG"
EOF_M

cat > "$BIN/reboot" <<'EOF_M'
#!/bin/sh
echo "REBOOT_CALLED" >> "$MOCK_LOG"
EOF_M

cat > "$BIN/sleep" <<'EOF_M'
#!/bin/sh
echo "sleep $1" >> "$MOCK_LOG"
# Advance simulated monotonic clock in /proc/uptime!
IFS=. read -r up frac < "$GR6011_MAINT_UPTIME"
printf '%s.%s 0.00\n' "$((up + $1))" "$frac" > "$GR6011_MAINT_UPTIME"
if [ "$(cat "$MOCKDIR/sleep_real")" = "1" ]; then
	/bin/sleep 1
fi
EOF_M

for svc in oamd dnsmasq odhcpd chronyd https-dns-proxy siproxd sqm; do
	cat > "$INITDIR/$svc" <<EOF_S
#!/bin/sh
echo "init.$svc \$*" >> "\$MOCK_LOG"
exit 0
EOF_S
	chmod +x "$INITDIR/$svc"
done
chmod +x "$BIN"/*

run_m() {
	env PATH="$BIN:$PATH" \
		MOCKDIR="$MOCKDIR" \
		MOCK_LOG="$LOG" \
		GR6011_MAINT_CONF="$CONF" \
		GR6011_MAINT_STATE_DIR="$STATE" \
		GR6011_MAINT_PON_DEBUG="$PONDBG" \
		GR6011_MAINT_NET_SYS="$NETSYS" \
		GR6011_MAINT_UPTIME="$UPTIME" \
		GR6011_MAINT_CHRONY_CONF="$CHRCONF" \
		GR6011_MAINT_RC_DIR="$RCDIR" \
		GR6011_MAINT_INIT_DIR="$INITDIR" \
		"$SCRIPT" "$@"
}

# T1: Normal Tuesday daily reconnect (must NOT reboot; must hold exact OFFLINE_SEC, restore, stamp daily-done)
reset_mocks
echo "2026-12-29 06:00:00 2 1798504200" > "$MOCKDIR/date"
run_m scheduled
! grep -q "REBOOT_CALLED" "$LOG" || fail "T1 rebooted on Tuesday"
grep -q "ifdown wan" "$LOG" || fail "T1 missing ifdown wan"
grep -q "init.oamd stop" "$LOG" || fail "T1 missing oamd stop"
grep -q "ip link set pon0 down" "$LOG" || fail "T1 missing pon0 down"
grep -q "sleep 3" "$LOG" || fail "T1 missing monotonic hold"
grep -q "ip link set pon0 up" "$LOG" || fail "T1 missing pon0 up"
grep -q "init.oamd start" "$LOG" || fail "T1 missing oamd start"
grep -q "ifup wan" "$LOG" || fail "T1 missing ifup wan"
! grep -q "init.https-dns-proxy restart" "$LOG" || fail "T1 unnecessarily restarted https-dns-proxy (flash wear!)"
[ "$(cat "$STATE/daily-done")" = "2026-12-29" ] || fail "T1 bad daily-done"
ok "Tuesday daily reconnect (no reboot, no unnecessary https-dns-proxy restart, stamped)"

# T2: Duplicate run same day (e.g. chrony step back across 06:00) MUST skip
: > "$LOG"
run_m scheduled
! grep -q "ifdown wan" "$LOG" || fail "T2 ran twice same day"
ok "Duplicate same-day execution blocked by RAM stamp"

# T3: Catch-up outside window skipped silently
echo "2026-12-30 12:00:00 3 1798612200" > "$MOCKDIR/date"
: > "$LOG"
run_m scheduled --catchup
! grep -q "ifdown wan" "$LOG" || fail "T3 ran outside catchup window"
ok "Catch-up outside window safely skipped"

# T4: Catch-up inside window runs once for missed day
echo "2026-12-30 06:15:00 3 1798591500" > "$MOCKDIR/date"
run_m scheduled --catchup
grep -q "ifdown wan" "$LOG" || fail "T4 missed catchup"
[ "$(cat "$STATE/daily-done")" = "2026-12-30" ] || fail "T4 bad stamp"
ok "Catch-up inside window runs once for missed schedule"

# T5: Monday ALL 5 gates PASS -> REBOOT replaces daily reconnect + clears reboot-pending
reset_mocks
echo "2026-12-28 stale" > "$STATE/reboot-pending"
run_m scheduled
grep -q "REBOOT_CALLED" "$LOG" || fail "T5 did not reboot when all 5 gates passed"
! grep -q "ifdown wan" "$LOG" || fail "T5 ran daily reconnect despite reboot"
[ ! -e "$STATE/reboot-pending" ] || fail "T5 did not clear reboot-pending"
[ "$(cat "$STATE/daily-done")" = "2026-12-28" ] || fail "T5 bad daily-done"
ok "Monday all-pass conditional reboot replaces reconnect & clears pending"

# T6: Monday NTP unsynchronized -> skip reboot, set reboot-pending, fall back to daily reconnect
reset_mocks
echo "Not synchronised" > "$MOCKDIR/ntp_leap"
run_m scheduled
! grep -q "REBOOT_CALLED" "$LOG" || fail "T6 rebooted with unsynced NTP"
[ -f "$STATE/reboot-pending" ] || fail "T6 missing reboot-pending"
grep -q "ifdown wan" "$LOG" || fail "T6 did not fall back to daily reconnect"
ok "Monday unsynced NTP skips reboot, defers, and runs daily reconnect"

# T7: Deferred retry on Tuesday succeeds -> reboots & clears pending!
echo "2026-12-29 06:00:00 2 1798504200" > "$MOCKDIR/date"
echo "Normal" > "$MOCKDIR/ntp_leap"
: > "$LOG"
run_m scheduled
grep -q "REBOOT_CALLED" "$LOG" || fail "T7 did not retry reboot on Tuesday"
[ ! -e "$STATE/reboot-pending" ] || fail "T7 pending not cleared"
ok "Tuesday deferred retry passes, reboots, and clears pending"

# T8: Each remaining reboot gate individually blocks reboot
for case_name in pon_down pppoe_down bad_ip ping_quorum dns_nx dns_empty ntp_local_dir ntp_refid ntp_offset ntp_nosel ntp_lowsrc ntp_stratum low_uptime; do
	reset_mocks
	case "$case_name" in
		pon_down)      sed -i 's/oam_up 1/oam_up 0/' "$PONDBG/epon_status" ;;
		pppoe_down)    echo "false" > "$MOCKDIR/wan_up" ;;
		bad_ip)        echo "127.0.0.1" > "$MOCKDIR/wan_ip" ;;
		ping_quorum)   echo "two" > "$MOCKDIR/ping_fail" ;;
		dns_nx)        echo "nx" > "$MOCKDIR/dns_mode" ;;
		dns_empty)     echo "empty" > "$MOCKDIR/dns_mode" ;;
		ntp_local_dir) echo "local stratum 10" >> "$CHRCONF" ;;
		ntp_refid)     echo "7F7F0101" > "$MOCKDIR/ntp_refid" ;;
		ntp_offset)    echo "1.250000" > "$MOCKDIR/ntp_offset" ;;
		ntp_nosel)     echo "nosel" > "$MOCKDIR/ntp_sources" ;;
		ntp_lowsrc)    echo "low" > "$MOCKDIR/ntp_sources" ;;
		ntp_stratum)   echo "6" > "$MOCKDIR/ntp_stratum" ;;
		low_uptime)    printf '120.00 200.00\n' > "$UPTIME" ;;
	esac
	run_m scheduled
	! grep -q "REBOOT_CALLED" "$LOG" || fail "T8/$case_name rebooted!"
	[ -f "$STATE/reboot-pending" ] || fail "T8/$case_name missing pending"
done
ok "All 13 individual failure gates block reboot & defer (incl. low_uptime anti-loop)"

# T9: Bogus pre-sync wall clock (year 1970) refused completely
reset_mocks
echo "1970-01-01 06:00:00 4 21600" > "$MOCKDIR/date"
if run_m scheduled 2>/dev/null; then fail "T9 accepted 1970 clock"; fi
! grep -q "REBOOT_CALLED" "$LOG" || fail "T9 rebooted in 1970"
[ ! -f "$STATE/daily-done" ] || fail "T9 stamped 1970"
ok "Pre-sync bogus wall clock rejected cleanly"

# T10: Overlapping flock execution blocked
reset_mocks
echo "2026-12-29 06:00:00 2 1798504200" > "$MOCKDIR/date"
(
	exec 9>"$STATE/lock"
	flock -n 9
	run_m scheduled
)
! grep -q "ifdown wan" "$LOG" || fail "T10 overlapped despite flock"
ok "Overlapping execution blocked by flock"

# T11: Missing daemon / missing SQM cake gets restarted; running ones untouched
reset_mocks
echo "oamd chronyd dnsmasq odhcpd https-dns-proxy" > "$MOCKDIR/pids" # siproxd missing
echo "noqueue" > "$MOCKDIR/tc_qdisc" # cake missing
run_m verify || true
grep -q "init.siproxd restart" "$LOG" || fail "T11 did not restart missing siproxd"
grep -q "init.sqm restart" "$LOG" || fail "T11 did not restart missing sqm"
! grep -q "init.https-dns-proxy restart" "$LOG" || fail "T11 unnecessarily restarted healthy https-dns-proxy"
ok "Selective service recovery restarts only missing daemons/qdisc"

# T12: Dry-run performs zero mutations
reset_mocks
run_m --dry-run scheduled
! grep -q "REBOOT_CALLED" "$LOG" || fail "T12 dry-run rebooted"
! grep -q "ifdown wan" "$LOG" || fail "T12 dry-run disconnected"
[ ! -f "$STATE/daily-done" ] || fail "T12 dry-run wrote stamp"
ok "Dry-run performs zero live or state mutations"

# T13: Real ping/DNS/status check smoke (no mocks mutation)
reset_mocks
run_m status >/dev/null
ok "status subcommand exits 0 cleanly"

# T14: Verify dash/BusyBox zero-padded hour/min (08, 09 — octal trap check!)
reset_mocks
echo "2026-12-29 06:08:00 2 1798504680" > "$MOCKDIR/date"
run_m scheduled --catchup
grep -q "ifdown wan" "$LOG" || fail "T14 octal 08 failed"
echo "2026-12-30 06:09:00 3 1798591140" > "$MOCKDIR/date"
run_m scheduled --catchup
[ "$(cat "$STATE/daily-done")" = "2026-12-30" ] || fail "T14 octal 09 failed"
ok "Zero-padded 08/09 minute parsing avoids octal trap"

printf '\nALL %d gr6011-maint MOCK TESTS PASSED\n' "$PASS"
