#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Offline mock test suite for tools/wan-failover/wan-failover and wan-failover.init.

set -eu

TOOL_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
SCRIPT="${TOOL_DIR}/wan-failover"
INIT_SCRIPT="${TOOL_DIR}/wan-failover.init"
PASS=0
FAIL=0
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

ok() { PASS=$((PASS + 1)); printf 'PASS: %s\n' "$1"; }
fail() { FAIL=$((FAIL + 1)); printf 'FAIL: %s\n' "$1" >&2; }

assert_eq() {
	got="$1"; want="$2"; name="$3"
	if [ "$got" = "$want" ]; then
		ok "$name"
	else
		fail "$name (got='$got', want='$want')"
	fi
}

assert_contains() {
	file="$1"; needle="$2"; name="$3"
	if grep -qF -- "$needle" "$file"; then
		ok "$name"
	else
		fail "$name (missing '$needle' in $(cat "$file"))"
	fi
}

assert_not_contains() {
	file="$1"; needle="$2"; name="$3"
	if grep -qF -- "$needle" "$file"; then
		fail "$name (unexpected '$needle' in $(cat "$file"))"
	else
		ok "$name"
	fi
}

setup_env() {
	rm -rf "$TMP/env"
	mkdir -p "$TMP/env/var/run" "$TMP/env/bin" "$TMP/env/ubus"
	: > "$TMP/env/ip.log"
	: > "$TMP/env/ping.log"
	: > "$TMP/env/hooks.log"
	printf '0\n' > "$TMP/env/ping.rc"

	cat > "$TMP/env/bin/ubus" <<EOF
#!/bin/sh
# Expects: ubus call network.interface.<name> status
iface=\$(printf '%s\n' "\$2" | sed 's/^network\.interface\.//')
if [ -r "${TMP}/env/ubus/\${iface}.json" ]; then
	cat "${TMP}/env/ubus/\${iface}.json"
else
	exit 1
fi
EOF

	cat > "$TMP/env/bin/jsonfilter" <<'EOF'
#!/bin/sh
# Minimal offline mock of OpenWrt jsonfilter for up, l3_device, device, route nexthop.
expr=""
while [ "$#" -gt 0 ]; do
	if [ "$1" = "-e" ]; then
		expr="$2"
		shift 2
	else
		shift
	fi
done
input=$(cat)
case "$expr" in
	'@.up')
		printf '%s\n' "$input" | sed -n 's/.*"up"[[:space:]]*:[[:space:]]*\(true\|false\).*/\1/p' | head -n1
		;;
	'@.l3_device')
		printf '%s\n' "$input" | sed -n 's/.*"l3_device"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1
		;;
	'@.device')
		printf '%s\n' "$input" | sed -n 's/.*"device"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1
		;;
	*'nexthop'*)
		printf '%s\n' "$input" | sed -n 's/.*"nexthop"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1
		;;
esac
EOF

	cat > "$TMP/env/bin/ip" <<EOF
#!/bin/sh
if [ "\$1" = "-4" ] && [ "\$2" = "route" ] && [ "\$3" = "show" ]; then
	if [ -r "${TMP}/env/ip_route_show.txt" ]; then
		cat "${TMP}/env/ip_route_show.txt"
	fi
	exit 0
fi
printf 'IP %s\n' "\$*" >> "${TMP}/env/ip.log"
exit 0
EOF

	cat > "$TMP/env/bin/ping" <<EOF
#!/bin/sh
printf 'PING %s\n' "\$*" >> "${TMP}/env/ping.log"
if [ -r "${TMP}/env/ping.allow" ]; then
	target=""
	for a in "\$@"; do target="\$a"; done
	if grep -qxF -- "\$target" "${TMP}/env/ping.allow"; then
		exit 0
	fi
	exit 1
fi
rc=\$(cat "${TMP}/env/ping.rc" 2>/dev/null || printf '1')
exit "\$rc"
EOF

	cat > "$TMP/env/bin/chronyc" <<EOF
#!/bin/sh
printf 'CHRONYC %s\n' "\$*" >> "${TMP}/env/hooks.log"
EOF

	cat > "$TMP/env/bin/onu-sync" <<EOF
#!/bin/sh
printf 'ONU_SYNC %s\n' "\$*" >> "${TMP}/env/hooks.log"
EOF

	chmod 0755 "$TMP/env/bin/"*
	set_iface wan true pppoe-wan ""
	set_iface wwan true phy0-sta0 192.168.43.1
}

set_iface() {
	name="$1"; up="$2"; dev="$3"; gw="$4"
	if [ -n "$gw" ]; then
		cat > "$TMP/env/ubus/${name}.json" <<EOF
{"up": ${up}, "l3_device": "${dev}", "route": [{"target": "0.0.0.0", "mask": 0, "nexthop": "${gw}"}]}
EOF
	else
		cat > "$TMP/env/ubus/${name}.json" <<EOF
{"up": ${up}, "l3_device": "${dev}", "route": []}
EOF
	fi
}

set_ping() {
	rm -f "$TMP/env/ping.allow"
	printf '%s\n' "$1" > "$TMP/env/ping.rc"
}

run_wf() {
	WAN_FAILOVER_ROOT="$TMP/env" \
	WAN_FAILOVER_NO_UCI=1 \
	WAN_FAILOVER_NO_SYSLOG=1 \
	WAN_FAILOVER_UBUS="$TMP/env/bin/ubus" \
	WAN_FAILOVER_JSONFILTER="$TMP/env/bin/jsonfilter" \
	WAN_FAILOVER_IP="$TMP/env/bin/ip" \
	WAN_FAILOVER_PING="$TMP/env/bin/ping" \
	WAN_FAILOVER_CHRONYC="$TMP/env/bin/chronyc" \
	WAN_FAILOVER_ONU_SYNC="$TMP/env/bin/onu-sync" \
	"$SCRIPT" "$@" 2>/dev/null
}

get_state() {
	sed -n "s/^${1}=//p" "$TMP/env/var/run/wan-failover.state" | head -n1
}

# 1. Normal operation: primary healthy, probes via primary l3_device, no route override.
setup_env
set_ping 0
run_wf check
assert_eq "$(get_state mode)" "primary" "normal: mode stays primary"
assert_eq "$(get_state override_active)" "0" "normal: override_active=0"
assert_eq "$(get_state fail_count)" "0" "normal: fail_count=0"
assert_eq "$(get_state reason)" "primary_healthy" "normal: reason=primary_healthy"
assert_contains "$TMP/env/ping.log" "PING -I pppoe-wan -c 1 -W 2 1.1.1.1" "normal: probes via primary l3_device"
assert_eq "$(cat "$TMP/env/ip.log")" "" "normal: no ip route changes"
assert_eq "$(cat "$TMP/env/hooks.log")" "" "normal: no hooks called"

# 1b. Partial target success (first fails, second succeeds) keeps primary healthy.
: > "$TMP/env/ping.log"
printf '9.9.9.9\n' > "$TMP/env/ping.allow"
run_wf check
assert_eq "$(get_state mode)" "primary" "partial probe: stays primary when second target responds"
assert_eq "$(get_state fail_count)" "0" "partial probe: fail_count stays 0"
assert_contains "$TMP/env/ping.log" "PING -I pppoe-wan -c 1 -W 2 9.9.9.9" "partial probe: falls through to second target"

# 2. Blackhole failover: primary link up, all probes fail -> triggers on 3rd failure (30s).
setup_env
set_ping 1
run_wf check
assert_eq "$(get_state mode)" "primary" "blackhole: poll 1 stays primary"
assert_eq "$(get_state fail_count)" "1" "blackhole: poll 1 fail_count=1"
assert_eq "$(cat "$TMP/env/ip.log")" "" "blackhole: poll 1 no override route"

run_wf check
assert_eq "$(get_state mode)" "primary" "blackhole: poll 2 stays primary"
assert_eq "$(get_state fail_count)" "2" "blackhole: poll 2 fail_count=2"
assert_eq "$(cat "$TMP/env/ip.log")" "" "blackhole: poll 2 no override route"

run_wf check
assert_eq "$(get_state mode)" "backup" "blackhole: poll 3 transitions to backup"
assert_eq "$(get_state override_active)" "1" "blackhole: override_active=1"
assert_eq "$(get_state fail_count)" "3" "blackhole: fail_count=3"
assert_eq "$(get_state reason)" "primary_blackhole" "blackhole: reason=primary_blackhole"
assert_contains "$TMP/env/ip.log" "IP -4 route replace default via 192.168.43.1 dev phy0-sta0 metric 5" "blackhole: installs metric 5 override route"
assert_contains "$TMP/env/hooks.log" "CHRONYC onoffline" "blackhole: notifies chronyc onoffline"
assert_contains "$TMP/env/hooks.log" "ONU_SYNC auto" "blackhole: notifies onu-sync auto"

# 3. Hysteresis: requires 12 consecutive steady WAN passes; a single dip resets pass_count.
: > "$TMP/env/ip.log"
: > "$TMP/env/hooks.log"
set_ping 0
i=1
while [ "$i" -le 11 ]; do
	run_wf check
	i=$((i + 1))
done
assert_eq "$(get_state mode)" "backup" "hysteresis: 11 passes stays on backup (no premature failback)"
assert_eq "$(get_state override_active)" "1" "hysteresis: override remains active at 11/12"
assert_eq "$(get_state pass_count)" "11" "hysteresis: pass_count=11"
assert_eq "$(cat "$TMP/env/ip.log")" "" "hysteresis: no route del before threshold"

# Flaky dip resets pass_count to 0.
set_ping 1
run_wf check
assert_eq "$(get_state mode)" "backup" "hysteresis: dip keeps backup mode"
assert_eq "$(get_state pass_count)" "0" "hysteresis: dip resets pass_count to 0"

# Now 12 consecutive steady passes trigger failback.
set_ping 0
i=1
while [ "$i" -le 11 ]; do
	run_wf check
	i=$((i + 1))
done
assert_eq "$(get_state mode)" "backup" "hysteresis: 11 consecutive passes after dip still on backup"
run_wf check
assert_eq "$(get_state mode)" "primary" "hysteresis: 12th steady pass fails back to primary"
assert_eq "$(get_state override_active)" "0" "hysteresis: override_active cleared on failback"
assert_eq "$(get_state pass_count)" "0" "hysteresis: pass_count reset on failback"
assert_eq "$(get_state reason)" "primary_recovered" "hysteresis: reason=primary_recovered"
assert_contains "$TMP/env/ip.log" "IP -4 route del default metric 5" "hysteresis: removes metric 5 override route"
assert_contains "$TMP/env/hooks.log" "CHRONYC onoffline" "hysteresis: notifies chronyc on failback"
assert_contains "$TMP/env/hooks.log" "ONU_SYNC auto" "hysteresis: notifies onu-sync on failback"

# 4. Backup disconnect cleanup: removes metric 5 override immediately when backup drops.
setup_env
set_ping 1
run_wf check; run_wf check; run_wf check
assert_eq "$(get_state mode)" "backup" "backup-drop setup: in backup mode"
: > "$TMP/env/ip.log"
: > "$TMP/env/hooks.log"
set_iface wwan false "" ""
run_wf check
assert_eq "$(get_state override_active)" "0" "backup-drop: override_active cleared"
assert_eq "$(get_state mode)" "primary" "backup-drop: returns to primary when primary iface is up"
assert_eq "$(get_state reason)" "backup_disconnected" "backup-drop: reason=backup_disconnected"
assert_contains "$TMP/env/ip.log" "IP -4 route del default metric 5" "backup-drop: removes metric 5 override route"
assert_contains "$TMP/env/hooks.log" "CHRONYC onoffline" "backup-drop: notifies chronyc"
assert_contains "$TMP/env/hooks.log" "ONU_SYNC auto" "backup-drop: notifies onu-sync"

# 5. Primary-down instant fallback (1 check, no 30s wait) + DHCP wan_r3 config support.
setup_env
set_iface wan_r3 false "" ""
set_iface wwan true wlan0 192.168.43.1
WAN_FAILOVER_PRIMARY=wan_r3 run_wf check
assert_eq "$(get_state mode)" "backup" "primary-down: instant fallback on first check"
assert_eq "$(get_state override_active)" "1" "primary-down: override_active=1"
assert_eq "$(get_state reason)" "primary_down" "primary-down: reason=primary_down"
assert_contains "$TMP/env/ip.log" "IP -4 route replace default via 192.168.43.1 dev wlan0 metric 5" "primary-down: installs metric 5 override immediately"
assert_contains "$TMP/env/hooks.log" "CHRONYC onoffline" "primary-down: notifies chronyc"
assert_contains "$TMP/env/hooks.log" "ONU_SYNC auto" "primary-down: notifies onu-sync"

# 5b. Primary-down + backup-down -> degraded, no override route installed.
setup_env
set_iface wan false "" ""
set_iface wwan false "" ""
run_wf check
assert_eq "$(get_state mode)" "degraded" "both-down: mode=degraded"
assert_eq "$(get_state override_active)" "0" "both-down: override_active=0"
assert_eq "$(get_state reason)" "both_down" "both-down: reason=both_down"
assert_eq "$(cat "$TMP/env/ip.log")" "" "both-down: no override route added"

# 6. Daemon lockfile + SIGTERM trap cleanup removes override route and lockfile.
setup_env
set_iface wan false "" ""
WAN_FAILOVER_POLL_S=10 \
WAN_FAILOVER_ROOT="$TMP/env" \
WAN_FAILOVER_NO_UCI=1 \
WAN_FAILOVER_NO_SYSLOG=1 \
WAN_FAILOVER_UBUS="$TMP/env/bin/ubus" \
WAN_FAILOVER_JSONFILTER="$TMP/env/bin/jsonfilter" \
WAN_FAILOVER_IP="$TMP/env/bin/ip" \
WAN_FAILOVER_PING="$TMP/env/bin/ping" \
WAN_FAILOVER_CHRONYC="$TMP/env/bin/chronyc" \
WAN_FAILOVER_ONU_SYNC="$TMP/env/bin/onu-sync" \
	"$SCRIPT" daemon >/dev/null 2>&1 &
dpid=$!

# Wait up to 3s for daemon to write lockfile and state.
w=0
while [ "$w" -lt 30 ]; do
	if [ -f "$TMP/env/var/run/wan-failover.lock" ] && [ -f "$TMP/env/var/run/wan-failover.state" ]; then
		break
	fi
	sleep 0.1
	w=$((w + 1))
done
assert_eq "$(cat "$TMP/env/var/run/wan-failover.lock" 2>/dev/null || true)" "$dpid" "daemon: writes lockfile with pid"
assert_eq "$(get_state override_active)" "1" "daemon: activates override route"

# Second daemon instance sees live lockfile and exits cleanly without overwriting lock.
run_wf daemon
assert_eq "$(cat "$TMP/env/var/run/wan-failover.lock" 2>/dev/null || true)" "$dpid" "daemon: second instance respects lockfile"

: > "$TMP/env/ip.log"
kill -TERM "$dpid" 2>/dev/null || true
wait "$dpid" 2>/dev/null || true
assert_contains "$TMP/env/ip.log" "IP -4 route del default metric 5" "daemon trap: removes metric 5 override on SIGTERM"
if [ ! -e "$TMP/env/var/run/wan-failover.lock" ]; then
	ok "daemon trap: removes lockfile on SIGTERM"
else
	fail "daemon trap: lockfile still exists after SIGTERM"
fi
assert_eq "$(get_state mode)" "stopped" "daemon trap: marks state stopped"

# 7. Status output, non-executable hooks tolerance, and invalid args.
setup_env
set_ping 0
WAN_FAILOVER_CHRONYC="$TMP/env/missing-chronyc" \
WAN_FAILOVER_ONU_SYNC="$TMP/env/missing-onu-sync" \
	run_wf check
status_out=$(run_wf status)
if printf '%s\n' "$status_out" | grep -q '^mode=primary$'; then
	ok "status: prints mode=primary"
else
	fail "status: missing mode=primary"
fi
if printf '%s\n' "$status_out" | grep -q '^override_metric=5$'; then
	ok "status: prints override_metric=5"
else
	fail "status: missing override_metric=5"
fi

if run_wf bogus_cmd >/dev/null 2>&1; then
	fail "invalid arg: bogus_cmd should fail"
else
	ok "invalid arg: bogus_cmd returns nonzero"
fi
if run_wf check extra_arg >/dev/null 2>&1; then
	fail "invalid arg: extra positional arg should fail"
else
	ok "invalid arg: extra positional arg returns nonzero"
fi
if WAN_FAILOVER_PRIMARY='wan;id' run_wf check >/dev/null 2>&1; then
	fail "invalid arg: unsafe primary_iface should fail"
else
	ok "invalid arg: unsafe primary_iface rejected"
fi
if WAN_FAILOVER_BACKUP='wwan|cat' run_wf check >/dev/null 2>&1; then
	fail "invalid arg: unsafe backup_iface should fail"
else
	ok "invalid arg: unsafe backup_iface rejected"
fi

# 8. Procd init script sanity checks.
if sh -n "$INIT_SCRIPT" 2>/dev/null; then
	ok "init: passes sh -n"
else
	fail "init: failed sh -n"
fi
assert_contains "$INIT_SCRIPT" "USE_PROCD=1" "init: uses procd"
assert_contains "$INIT_SCRIPT" "procd_set_param command \"\$PROG\" daemon" "init: launches daemon via procd"

printf '\nSUMMARY: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
