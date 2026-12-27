#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Offline mock tests for tools/onu-mon/usr/sbin/onu-sync and 99-onu-wan-led.
set -eu

REPO_ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SYNC_SCRIPT="$REPO_ROOT/tools/onu-mon/usr/sbin/onu-sync"
HOTPLUG_SCRIPT="$REPO_ROOT/tools/onu-mon/etc/hotplug.d/iface/99-onu-wan-led"

TMPDIR=$(mktemp -d)
trap 'rm -rf "$TMPDIR"' EXIT

PASS=0
FAIL=0

ok() { PASS=$((PASS + 1)); }
bad() { printf 'FAIL: %s\n' "$1" >&2; FAIL=$((FAIL + 1)); }

assert_contains() {
	file=$1; needle=$2; msg=$3
	if grep -qF -- "$needle" "$file"; then
		ok
	else
		bad "$msg (missing '$needle' in $(cat "$file"))"
	fi
}

assert_not_contains() {
	file=$1; needle=$2; msg=$3
	if grep -qF -- "$needle" "$file"; then
		bad "$msg (unexpected '$needle' in $(cat "$file"))"
	else
		ok
	fi
}

mkdir -p "$TMPDIR/bin"
LOG="$TMPDIR/calls.log"
KEY="$TMPDIR/test_key"
: > "$KEY"

cat > "$TMPDIR/bin/ssh" <<EOF
#!/bin/sh
printf 'SSH %s\n' "\$*" >> "$LOG"
EOF
cat > "$TMPDIR/bin/logger" <<EOF
#!/bin/sh
printf 'LOG %s\n' "\$*" >> "$LOG"
EOF
cat > "$TMPDIR/bin/ubus" <<'EOF'
#!/bin/sh
cat "${MOCK_UBUS_FILE}"
EOF
cat > "$TMPDIR/bin/jsonfilter" <<'EOF'
#!/bin/sh
sed -n 's/.*"up"[[:space:]]*:[[:space:]]*\([a-z]*\).*/\1/p'
EOF
cat > "$TMPDIR/bin/date" <<'EOF'
#!/bin/sh
if [ "$1" = "-u" ] && [ "$2" = "+%s" ]; then
	printf '%s\n' "${MOCK_EPOCH:-1798351422}"
else
	command date "$@"
fi
EOF
chmod +x "$TMPDIR/bin/"*

MON_CONF="$TMPDIR/onu-mon.conf"
cat > "$MON_CONF" <<EOF
ONU_HOST=192.168.3.1
ONU_USER=root
ONU_KEY=$KEY
ONU_TIMEOUT=3
EOF

# 1. Explicit up syncs green:wan netdev pon0 rx+tx interval=150 and UTC epoch.
: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_EPOCH=1798351422 sh "$SYNC_SCRIPT" up
assert_contains "$LOG" 'echo netdev > /sys/class/leds/green:wan/trigger' 'up sets netdev trigger'
assert_contains "$LOG" 'echo pon0 > /sys/class/leds/green:wan/device_name' 'up uses pon0'
assert_contains "$LOG" 'echo 0 > /sys/class/leds/green:wan/link' 'up keeps link=0'
assert_contains "$LOG" 'echo 1 > /sys/class/leds/green:wan/rx' 'up enables rx'
assert_contains "$LOG" 'echo 1 > /sys/class/leds/green:wan/tx' 'up enables tx'
assert_contains "$LOG" 'echo 150 > /sys/class/leds/green:wan/interval' 'up sets interval=150'
assert_contains "$LOG" 'date -u -s @1798351422' 'up syncs valid epoch'

# 2. Explicit down turns green:wan OFF and skips time set.
: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_EPOCH=1798351422 sh "$SYNC_SCRIPT" down
assert_contains "$LOG" 'echo none > /sys/class/leds/green:wan/trigger' 'down sets trigger none'
assert_contains "$LOG" 'echo 0 > /sys/class/leds/green:wan/brightness' 'down sets brightness 0'
assert_not_contains "$LOG" 'date -u -s' 'down skips clock sync'

# 3. Unsynced local clock (< min_epoch) never sets ONU back in time.
: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_EPOCH=1000 sh "$SYNC_SCRIPT" up
assert_not_contains "$LOG" 'date -u -s' 'unsynced epoch rejected'
assert_contains "$LOG" 'local_clock_unsynced' 'unsynced clock logged'

# 4. time-only mode updates clock without touching LED.
: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_EPOCH=1798352000 sh "$SYNC_SCRIPT" time
assert_contains "$LOG" 'date -u -s @1798352000' 'time mode sets epoch'
assert_not_contains "$LOG" 'green:wan' 'time mode leaves LED untouched'

# 5. auto mode tracks ubus wan.up=true / false.
UBUS_UP="$TMPDIR/ubus_up"
UBUS_DOWN="$TMPDIR/ubus_down"
printf '{"up": true}\n' > "$UBUS_UP"
printf '{"up": false}\n' > "$UBUS_DOWN"

: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_UBUS_FILE="$UBUS_UP" MOCK_EPOCH=1798352001 sh "$SYNC_SCRIPT" auto
assert_contains "$LOG" 'echo netdev > /sys/class/leds/green:wan/trigger' 'auto up enables LED'

: > "$LOG"
PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$TMPDIR/missing" \
	MOCK_UBUS_FILE="$UBUS_DOWN" MOCK_EPOCH=1798352001 sh "$SYNC_SCRIPT" auto
assert_contains "$LOG" 'echo none > /sys/class/leds/green:wan/trigger' 'auto down disables LED'

# 6. Injection / bad config key rejected.
BAD_CONF="$TMPDIR/bad.conf"
printf 'ONU_HOST=192.168.3.1;id\n' > "$BAD_CONF"
if PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$BAD_CONF" ONU_SYNC_CONF="$TMPDIR/missing" sh "$SYNC_SCRIPT" up >/dev/null 2>&1; then
	bad 'command injection in ONU_HOST must fail'
else
	ok
fi

# 7. Bad interval out of range rejected.
SYNC_CONF="$TMPDIR/onu-sync.conf"
printf 'ONU_WAN_INTERVAL=10\n' > "$SYNC_CONF"
if PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$SYNC_CONF" sh "$SYNC_SCRIPT" up >/dev/null 2>&1; then
	bad 'interval < 50 must fail'
else
	ok
fi

# 8. Unknown config key rejected.
printf 'EVIL=1\n' > "$SYNC_CONF"
if PATH="$TMPDIR/bin:$PATH" ONU_MON_CONF="$MON_CONF" ONU_SYNC_CONF="$SYNC_CONF" sh "$SYNC_SCRIPT" up >/dev/null 2>&1; then
	bad 'unknown key must fail'
else
	ok
fi

# 9. Hotplug filters interface and runs up/down cleanly.
FAKE_BIN="$TMPDIR/fake-onu-sync"
cat > "$FAKE_BIN" <<EOF
#!/bin/sh
printf 'CALL %s\n' "\$*" >> "$LOG"
EOF
chmod +x "$FAKE_BIN"

: > "$LOG"
ONU_SYNC_BIN="$FAKE_BIN" INTERFACE=voip ACTION=ifup sh "$HOTPLUG_SCRIPT"
sleep 0.1
if [ -s "$LOG" ]; then bad 'hotplug should ignore non-wan interface'; else ok; fi

ONU_SYNC_BIN="$FAKE_BIN" INTERFACE=wan ACTION=ifup sh "$HOTPLUG_SCRIPT"
sleep 0.2
assert_contains "$LOG" 'CALL up' 'hotplug triggers up on wan ifup'

: > "$LOG"
ONU_SYNC_BIN="$FAKE_BIN" INTERFACE=wan ACTION=ifdown sh "$HOTPLUG_SCRIPT"
sleep 0.2
assert_contains "$LOG" 'CALL down' 'hotplug triggers down on wan ifdown'

printf 'test_onu_sync: PASS=%d FAIL=%d\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
