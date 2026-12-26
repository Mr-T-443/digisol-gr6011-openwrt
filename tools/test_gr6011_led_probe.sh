#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Self-contained mock tests for tools/gr6011_led_probe.sh.

set -eu

ROOT="$(CDPATH='' cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$ROOT/tools/gr6011_led_probe.sh"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

PASS=0
FAIL=0

pass() {
	PASS=$((PASS + 1))
	printf 'PASS: %s\n' "$1"
}

fail() {
	FAIL=$((FAIL + 1))
	printf 'FAIL: %s\n' "$1" >&2
}

assert_contains() {
	_hay="$1"
	_needle="$2"
	_label="$3"
	if printf '%s\n' "$_hay" | grep -Fq "$_needle"; then
		pass "$_label"
	else
		fail "$_label (missing: $_needle)"
	fi
}

make_led() {
	_dir="$1"
	_bri="$2"
	_max="$3"
	_trig="$4"
	mkdir -p "$_dir"
	printf '%s\n' "$_bri" > "$_dir/brightness"
	printf '%s\n' "$_max" > "$_dir/max_brightness"
	printf '%s\n' "$_trig" > "$_dir/trigger"
}

# Set up mock sysfs LEDs.
MOCK_LEDS="$TMP/leds"
make_led "$MOCK_LEDS/green:power" "1" "1" "none [default-on] heartbeat"
make_led "$MOCK_LEDS/green:wan" "0" "255" "[none] netdev timer"
make_led "$MOCK_LEDS/amber:mystery" "1" "1" "none [default-on]"

# Set up mock debugfs gpio.
MOCK_GPIO="$TMP/gpio"
cat > "$MOCK_GPIO" <<'EOF'
gpiochip0: GPIOs 512-543, parent: platform/18003300.gpio, 18003300.gpio:
 gpio-514 (                    |tx-disable          ) out hi
 gpio-517 (                    |amber:mystery       ) out lo tx-disable

gpiochip1: GPIOs 544-575, parent: platform/1800331c.gpio, 1800331c.gpio:
 gpio-547 (                    |green:power         ) out lo ACTIVE LOW
 gpio-549 (                    |reset               ) in  hi IRQ ACTIVE LOW
 gpio-551 (                    |green:wan           ) out hi ACTIVE LOW
EOF

# Set up mock dmesg.
MOCK_DMESG="$TMP/mock_dmesg"
cat > "$MOCK_DMESG" <<'EOF'
#!/bin/sh
printf '[    0.100] pinctrl-rtl9607c 1b000038.pinmux: initialized\n'
printf '[    0.200] unrelated kernel line\n'
printf '[    0.300] gpio-leds leds: registered green:power\n'
EOF
chmod 0755 "$MOCK_DMESG"

# Set up mock devmem that records all invocations and rejects write args.
DEVMEM_LOG="$TMP/devmem.log"
MOCK_DEVMEM="$TMP/mock_devmem"
cat > "$MOCK_DEVMEM" <<EOF
#!/bin/sh
printf '%s|%s\n' "\$#" "\$*" >> "$DEVMEM_LOG"
if [ "\$#" -ne 1 ]; then
	echo "MOCK_DEVMEM_WRITE_DETECTED" >&2
	exit 99
fi
printf '0xDEADBEEF\n'
EOF
chmod 0755 "$MOCK_DEVMEM"

# Set up fast mock sleep.
MOCK_SLEEP="$TMP/mock_sleep"
cat > "$MOCK_SLEEP" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod 0755 "$MOCK_SLEEP"

# 1. status with mock sysfs, debugfs gpio, and dmesg.
OUT="$(SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" DMESG_CMD="$MOCK_DMESG" \
	"$SCRIPT" status)"
assert_contains "$OUT" "led=green:power brightness=1 max_brightness=1 active_trigger=default-on" "status reads green:power"
assert_contains "$OUT" "led=green:wan brightness=0 max_brightness=255 active_trigger=none" "status reads green:wan"
assert_contains "$OUT" "gpio-514" "status dumps debugfs gpio"
assert_contains "$OUT" "pinctrl-rtl9607c" "status filters dmesg matching lines"
assert_contains "$OUT" "0x1b00003c" "status documents verified IO_GPIO_EN"
if printf '%s\n' "$OUT" | grep -Fq "unrelated kernel line"; then
	fail "status leaked unrelated dmesg line"
else
	pass "status excludes unrelated dmesg lines"
fi

# 2. status with missing debugfs gpio succeeds gracefully.
OUT_NOGPIO="$(SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$TMP/no_such_gpio" DMESG_CMD="$MOCK_DMESG" \
	"$SCRIPT" status)"
assert_contains "$OUT_NOGPIO" "unavailable" "status handles missing debugfs gpio gracefully"

# 3. status --devmem performs read-only 1-arg calls only and omits unverified regs.
: > "$DEVMEM_LOG"
OUT_DM="$(SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" DMESG_CMD="$MOCK_DMESG" \
	DEVMEM_CMD="$MOCK_DEVMEM" "$SCRIPT" status --devmem)"
assert_contains "$OUT_DM" "0x1b00003c (IO_GPIO_EN_BANK0" "status --devmem reads 0x1b00003c"
assert_contains "$OUT_DM" "0x1b023014 (IO_MODE_EN" "status --devmem reads 0x1b023014"
BAD_DM="$(awk -F'|' '$1 != 1 || $2 !~ /^0x[0-9a-fA-F]{8}$/ {print}' "$DEVMEM_LOG")"
if [ -z "$BAD_DM" ] && [ -s "$DEVMEM_LOG" ]; then
	pass "devmem calls are strictly 1-arg read-only hex addresses"
else
	fail "devmem received unexpected args: $BAD_DM"
fi

# 3b. status --devmem with missing devmem succeeds gracefully.
OUT_NODM="$(SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" DMESG_CMD="$MOCK_DMESG" \
	DEVMEM_CMD="$TMP/missing_devmem" "$SCRIPT" status --devmem)"
assert_contains "$OUT_NODM" "skipping register reads" "status --devmem handles missing devmem gracefully"

# 4. Safety guard rejects forbidden names, raw GPIOs, traversal, and debugfs tx-disable match.
for bad in "gpio0-2" "tx-disable" "txdis" "laser" "reset" "../foo" "a/b" "amber:mystery" "0x1b00003c"; do
	if SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" \
		"$SCRIPT" --toggle-sysfs "$bad" --live >/dev/null 2>&1; then
		fail "safety guard allowed forbidden target: $bad"
	else
		pass "safety guard blocked: $bad"
	fi
done

# 4b. Forbidden --toggle-gpio option rejected.
if "$SCRIPT" --toggle-gpio 2 >/dev/null 2>&1; then
	fail "safety guard allowed --toggle-gpio"
else
	pass "safety guard blocked --toggle-gpio"
fi

# 5. --toggle-sysfs refuses without --live.
if SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" \
	"$SCRIPT" --toggle-sysfs "green:wan" >/dev/null 2>&1; then
	fail "--toggle-sysfs allowed write without --live"
else
	pass "--toggle-sysfs refused without --live"
fi

# 6. --dry-run prints plan and performs NO writes.
DRY_LEDS="$TMP/dry_leds"
make_led "$DRY_LEDS/green:wan" "0" "255" "[none] netdev timer"
DRY_OUT="$(SYSFS_LEDS_DIR="$DRY_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" \
	"$SCRIPT" --toggle-sysfs "green:wan" --dry-run)"
assert_contains "$DRY_OUT" "DRY-RUN: restore trigger=none brightness=0" "dry-run shows planned restore"
if [ "$(cat "$DRY_LEDS/green:wan/trigger")" = "[none] netdev timer" ] && [ "$(cat "$DRY_LEDS/green:wan/brightness")" = "0" ]; then
	pass "dry-run made no writes to sysfs"
else
	fail "dry-run modified sysfs files"
fi

# 6b. status --devmem --dry-run invokes no devmem calls.
: > "$DEVMEM_LOG"
DRY_DM="$(SYSFS_LEDS_DIR="$MOCK_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" DMESG_CMD="$MOCK_DMESG" \
	DEVMEM_CMD="$MOCK_DEVMEM" "$SCRIPT" status --devmem --dry-run)"
assert_contains "$DRY_DM" "DRY-RUN:" "status --devmem --dry-run prints plan"
if [ ! -s "$DEVMEM_LOG" ]; then
	pass "status --devmem --dry-run did not invoke devmem"
else
	fail "status --devmem --dry-run invoked devmem"
fi

# 7. --toggle-sysfs <led> --live blinks and restores original [trigger] and brightness on normal exit.
LIVE_LEDS="$TMP/live_leds"
make_led "$LIVE_LEDS/green:wan" "42" "255" "none [timer] netdev"
SYSFS_LEDS_DIR="$LIVE_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" SLEEP_CMD="$MOCK_SLEEP" \
	"$SCRIPT" --toggle-sysfs "green:wan" --live >/dev/null
if [ "$(cat "$LIVE_LEDS/green:wan/trigger")" = "timer" ] && [ "$(cat "$LIVE_LEDS/green:wan/brightness")" = "42" ]; then
	pass "live toggle restored trigger=timer and brightness=42"
else
	fail "live toggle failed restore: trig='$(cat "$LIVE_LEDS/green:wan/trigger")' bri='$(cat "$LIVE_LEDS/green:wan/brightness")'"
fi

# 7b. Verify blink transitions occurred using a recording sleep hook.
REC_LOG="$TMP/blink.log"
REC_SLEEP="$TMP/rec_sleep"
cat > "$REC_SLEEP" <<EOF
#!/bin/sh
printf '%s:%s\n' "\$(cat "$LIVE_LEDS/green:wan/trigger")" "\$(cat "$LIVE_LEDS/green:wan/brightness")" >> "$REC_LOG"
EOF
chmod 0755 "$REC_SLEEP"
make_led "$LIVE_LEDS/green:wan" "42" "255" "none [timer] netdev"
: > "$REC_LOG"
SYSFS_LEDS_DIR="$LIVE_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" SLEEP_CMD="$REC_SLEEP" \
	"$SCRIPT" --toggle-sysfs "green:wan" --live >/dev/null
ON_CNT="$(grep -c '^none:255$' "$REC_LOG" || true)"
OFF_CNT="$(grep -c '^none:0$' "$REC_LOG" || true)"
if [ "$ON_CNT" -eq 3 ] && [ "$OFF_CNT" -eq 3 ]; then
	pass "live toggle blinked 3x using max_brightness (255/0)"
else
	fail "unexpected blink sequence: on=$ON_CNT off=$OFF_CNT log=$(tr '\n' ' ' < "$REC_LOG")"
fi

# 8. --toggle-sysfs <led> --live restores trigger and brightness on SIGTERM mid-blink.
TERM_LEDS="$TMP/term_leds"
TERM_MARKER="$TMP/in_blink"
TERM_SLEEP="$TMP/term_sleep"
cat > "$TERM_SLEEP" <<EOF
#!/bin/sh
touch "$TERM_MARKER"
exec sleep 30
EOF
chmod 0755 "$TERM_SLEEP"
make_led "$TERM_LEDS/green:power" "1" "1" "none [default-on] heartbeat"
rm -f "$TERM_MARKER"
SYSFS_LEDS_DIR="$TERM_LEDS" DEBUG_GPIO_PATH="$MOCK_GPIO" SLEEP_CMD="$TERM_SLEEP" \
	"$SCRIPT" --toggle-sysfs "green:power" --live >/dev/null 2>&1 &
PROBE_PID=$!

WAIT_I=0
while [ ! -f "$TERM_MARKER" ] && [ "$WAIT_I" -lt 50 ]; do
	sleep 0.05
	WAIT_I=$((WAIT_I + 1))
done
if [ ! -f "$TERM_MARKER" ]; then
	kill -TERM "$PROBE_PID" 2>/dev/null || true
	wait "$PROBE_PID" 2>/dev/null || true
	fail "SIGTERM test never reached mid-blink"
else
	kill -TERM "$PROBE_PID"
	RC=0
	wait "$PROBE_PID" || RC=$?
	if [ "$RC" -ne 0 ] && [ "$(cat "$TERM_LEDS/green:power/trigger")" = "default-on" ] && [ "$(cat "$TERM_LEDS/green:power/brightness")" = "1" ]; then
		pass "SIGTERM mid-blink restored trigger=default-on brightness=1 (rc=$RC)"
	else
		fail "SIGTERM restore failed (rc=$RC trig='$(cat "$TERM_LEDS/green:power/trigger")' bri='$(cat "$TERM_LEDS/green:power/brightness")')"
	fi
fi

printf '\nSUMMARY: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
