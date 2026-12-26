#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Safe RTL9603CVD / DIGISOL DG-GR6011 LED & GPIO live-probe helper.
#
# Default mode is strictly read-only. Register access (when --devmem is passed)
# is strictly read-only (single validated 32-bit hex address argument only).
# Sysfs LED blinking requires explicit --toggle-sysfs <led> --live and is
# guarded against laser/tx-disable, reset-button, SLIC, and path-traversal names.
#
# Verified RTL9603CVD (chip id 0x96032000) register map (switch base 0x1b000000,
# SoC base 0x18000000; U-Boot aliases 0xbb000000 / 0xb8000000):
#   0x1b000038  IO_REG_0x38       (verified offset; RTL9607C IO_GPIO_EN, NOT RTL9603CVD)
#   0x1b00003c  IO_GPIO_EN_BANK0  (verified: gpio0 pins 0..31; gpio0-2 = TX_DISABLE)
#   0x1b000040  IO_GPIO_EN_BANK1  (verified: IO_GPIO_EN+4, gpio1 pins 32..63; 3=power, 5=reset, 7=wan)
#   0x1b000044  IO_GPIO_EN_BANK2  (verified: IO_GPIO_EN+8, gpio2 pins 64..95)
#   0x1b000200  SDS_CFG           (verified: 0x1f=MODE_OFF, 0x08=MODE_GPON)
#   0x1b000270  PINMUX_0x270      (verified: stock PON_serdes_disable.sh / SLIC init)
#   0x1b023014  IO_MODE_EN        (verified: BIT(12)=i2c_mst1 GN25L95, BIT(14)=SLIC)
#   0x18003300  GPIO0_CNR         (verified: SoC gpio0 control)
#   0x18003308  GPIO0_DIR         (verified: SoC gpio0 direction)
#   0x1800330c  GPIO0_DAT         (verified: SoC gpio0 data)
#   0x1800331c  GPIO1_BASE        (verified: stock DTB / 01-stock-firmware-240813.md)
#   0x18003340  GPIO2_BASE        (verified: stock DTB / 01-stock-firmware-240813.md)
#
# Candidate / UNVERIFIED register names (NO confirmed RTL9603CVD address in repo
# docs or stock dumps — intentionally NOT read via devmem):
#   IO_LED_EN, LED_PAR_CFG, DATA_LED_CFG
#
# Candidate front-panel LED GPIOs (stock RE / engboard; confirm live before DTS changes):
#   power    : gpio1-3 (global 35), active-low [verified DTB]
#   internet : gpio1-7 (global 39), active-low [verified DTB; overlaps unused pcie1 rst]
#   lan      : pled5 = gpio0-12 (global 12), LED_TYPE_UTP3 [verified code; physical mapping inferred]
#   pon      : pled4 = gpio0-10 (global 10) [candidate/inferred]
#   los      : pled14 = gpio0-21 (global 21) [candidate/inferred]
#
# Forbidden / safety-protected lines (NEVER toggled by this tool):
#   gpio0-2  (global 2 / 514): GN25L95 hard TX_DISABLE (active-high = laser OFF)
#   gpio0-5  (global 5 / 517): DUSLIC XS reset candidate
#   gpio1-5  (global 37 / 549): Reset button (KEY_RESTART)

set -eu

SYSFS_LEDS_DIR="${SYSFS_LEDS_DIR:-/sys/class/leds}"
DEBUG_GPIO_PATH="${DEBUG_GPIO_PATH:-/sys/kernel/debug/gpio}"
DMESG_CMD="${DMESG_CMD:-dmesg}"
DEVMEM_CMD="${DEVMEM_CMD:-devmem}"
SLEEP_CMD="${SLEEP_CMD:-sleep}"
BLINK_COUNT="${BLINK_COUNT:-3}"
BLINK_DELAY="${BLINK_DELAY:-0.25}"
if [ "$SLEEP_CMD" = "sleep" ] && ! sleep 0.1 2>/dev/null; then
	BLINK_DELAY=1
fi

MODE="status"
USE_DEVMEM=0
DRY_RUN=0
LIVE=0
TOGGLE_LED=""

RESTORE_NEEDED=0
RESTORING=0
SLEEP_PID=""
ORIG_LED_DIR=""
ORIG_TRIGGER=""
ORIG_BRIGHTNESS=""

# Verified RTL9603CVD read-only probe addresses (strictly 32-bit hex).
VERIFIED_REGS="
0x1b000038:IO_REG_0x38(RTL9607C_IO_GPIO_EN_not_9603CVD)
0x1b00003c:IO_GPIO_EN_BANK0(pins_0..31)
0x1b000040:IO_GPIO_EN_BANK1(pins_32..63)
0x1b000044:IO_GPIO_EN_BANK2(pins_64..95)
0x1b000200:SDS_CFG(0x1f=OFF,0x08=GPON)
0x1b000270:PINMUX_0x270(PON_serdes/SLIC)
0x1b023014:IO_MODE_EN(BIT12=i2c_mst1,BIT14=SLIC)
0x18003300:GPIO0_CNR
0x18003308:GPIO0_DIR
0x1800330c:GPIO0_DAT
0x1800331c:GPIO1_BASE
0x18003340:GPIO2_BASE
"

usage() {
	cat <<'EOF'
Usage: gr6011_led_probe.sh [status] [options]
       gr6011_led_probe.sh --toggle-sysfs <led> (--live | --dry-run)

Read-only default mode inspects sysfs LEDs, debugfs GPIO, and dmesg.
Register reads require --devmem and NEVER write. Toggling requires
--toggle-sysfs <led> AND --live, and hard-blocks laser/tx-disable,
reset-button, SLIC, and raw GPIO/register writes.

Options:
  status                 Read-only status dump (default)
  --devmem               In status mode, read verified RTL9603CVD registers (read-only)
  --toggle-sysfs <led>   Blink a safe sysfs LED 3x and restore trigger/brightness
  --live                 Required to allow writes with --toggle-sysfs
  --dry-run              Show planned actions without writing or running devmem
  -h, --help             Show this help message

Environment overrides (for testing/mocking):
  SYSFS_LEDS_DIR         Path to sysfs leds dir (default: /sys/class/leds)
  DEBUG_GPIO_PATH        Path to debugfs gpio file (default: /sys/kernel/debug/gpio)
  DMESG_CMD              dmesg command or path (default: dmesg)
  DEVMEM_CMD             devmem command or path (default: devmem)
  SLEEP_CMD              sleep command or path (default: sleep)
  BLINK_COUNT            Number of blink cycles 1..10 (default: 3)
  BLINK_DELAY            Delay per half-cycle in seconds (default: 0.25)

Unverified register names (omitted from devmem reads):
  IO_LED_EN, LED_PAR_CFG, DATA_LED_CFG
EOF
}

die() {
	printf 'ERROR: %s\n' "$1" >&2
	exit 1
}

cmd_exists() {
	case "$1" in
	*/*) [ -x "$1" ] ;;
	*) command -v "$1" >/dev/null 2>&1 ;;
	esac
}

validate_hex_addr() {
	case "$1" in
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F])
		return 0
		;;
	*)
		return 1
		;;
	esac
}

validate_blink_count() {
	case "$1" in
	[1-9]|10) return 0 ;;
	*) return 1 ;;
	esac
}

extract_active_trigger() {
	_trig_file="$1"
	if [ ! -r "$_trig_file" ]; then
		printf 'none\n'
		return 0
	fi
	awk '
	{
		for (i = 1; i <= NF; i++) {
			if (substr($i, 1, 1) == "[" && substr($i, length($i), 1) == "]") {
				print substr($i, 2, length($i) - 2)
				found = 1
				exit
			}
		}
		if (first == "" && NF >= 1) first = $1
	}
	END {
		if (!found) print (first != "" ? first : "none")
	}' "$_trig_file"
}

read_first_line() {
	_path="$1"
	if [ -r "$_path" ]; then
		IFS= read -r _line < "$_path" || _line=""
		printf '%s' "$_line"
	else
		printf 'unreadable'
	fi
}

to_lower() {
	printf '%s' "$1" | tr '[:upper:]' '[:lower:]'
}

is_forbidden_token() {
	_tok="$(to_lower "$1")"
	case "$_tok" in
	*tx-disable*|*tx_disable*|*txdisable*|*tx-dis*|*tx_dis*|*txdis*) return 0 ;;
	*pon_tx*|*pon-tx*|*pontx*) return 0 ;;
	*laser*|*bosa*|*optics*) return 0 ;;
	*reset*|*btn*|*button*) return 0 ;;
	rst|rst[-_]*|*[-_]rst|*[-_]rst[-_]*) return 0 ;;
	*slic*|*fxs*) return 0 ;;
	gpio0-2|gpio0_2|gpio-2|gpio_2|gpio2|gpio-514|gpio_514) return 0 ;;
	*gpio0-2*|*gpio0_2*|*gpio-514*) return 0 ;;
	gpio0-5|gpio0_5|gpio-5|gpio_5|gpio5|gpio-517|gpio_517) return 0 ;;
	*gpio0-5*|*gpio0_5*|*gpio-517*) return 0 ;;
	gpio1-5|gpio1_5|gpio-37|gpio_37|gpio37|gpio-549|gpio_549) return 0 ;;
	*gpio1-5*|*gpio1_5*|*gpio-549*) return 0 ;;
	*) return 1 ;;
	esac
}

validate_led_name() {
	_name="$1"
	[ -n "$_name" ] || die "LED name must not be empty"

	case "$_name" in
	*/*|*..*)
		die "refusing LED name with path traversal: $_name"
		;;
	.*)
		die "refusing hidden LED name: $_name"
		;;
	esac

	# Allow only safe sysfs LED name characters.
	_bad="$(printf '%s' "$_name" | tr -d 'A-Za-z0-9._:-')"
	if [ -n "$_bad" ]; then
		die "refusing LED name with unsafe characters: $_name"
	fi

	# Reject raw GPIO/register names outright.
	_low="$(to_lower "$_name")"
	case "$_low" in
	0x*)
		die "refusing raw address as LED name: $_name"
		;;
	gpio[0-9]*|gpio-[0-9]*|gpio_[0-9]*)
		die "refusing raw GPIO name (sysfs LEDs only): $_name"
		;;
	esac

	if is_forbidden_token "$_name"; then
		die "SAFETY BLOCK: refusing to toggle protected LED/line '$_name'"
	fi
}

check_debugfs_gpio_guard() {
	_led="$1"
	[ -r "$DEBUG_GPIO_PATH" ] || return 0

	_match_reason="$(awk -v target="$_led" '
	function is_bad_line(s, low) {
		low = tolower(s)
		if (low ~ /tx[-_]?dis(able)?|pon[-_]?tx|laser|bosa|optics/) return "tx-disable/laser"
		if (low ~ /reset|btn|button|(^|[^a-z0-9_])rst([^a-z0-9_]|$)/) return "reset/button"
		if (low ~ /slic|fxs/) return "slic/fxs"
		if (low ~ /gpio0[-_]2([^0-9]|$)|gpio[-_]?514([^0-9]|$)|gpio-2([^0-9]|$)/) return "gpio0-2(TX_DISABLE)"
		if (low ~ /gpio0[-_]5([^0-9]|$)|gpio[-_]?517([^0-9]|$)|gpio-5([^0-9]|$)/) return "gpio0-5(SLIC)"
		if (low ~ /gpio1[-_]5([^0-9]|$)|gpio[-_]?549([^0-9]|$)|gpio-37([^0-9]|$)/) return "gpio1-5(reset)"
		return ""
	}
	{
		low_line = tolower($0)
		low_tgt = tolower(target)
		idx = index(low_line, low_tgt)
		if (idx > 0) {
			before = (idx > 1) ? substr(low_line, idx - 1, 1) : " "
			after_pos = idx + length(low_tgt)
			after = (after_pos <= length(low_line)) ? substr(low_line, after_pos, 1) : " "
			if (before !~ /[a-z0-9_:-]/ && after !~ /[a-z0-9_:-]/) {
				reason = is_bad_line($0)
				if (reason != "") {
					print reason ": " $0
					exit
				}
			}
		}
	}' "$DEBUG_GPIO_PATH")"

	if [ -n "$_match_reason" ]; then
		die "SAFETY BLOCK: LED '$_led' matches protected debugfs GPIO line ($_match_reason)"
	fi
}

cleanup() {
	_rc=$?
	if [ "$RESTORING" -eq 1 ]; then
		exit "$_rc"
	fi
	RESTORING=1

	if [ -n "$SLEEP_PID" ]; then
		kill "$SLEEP_PID" 2>/dev/null || true
		wait "$SLEEP_PID" 2>/dev/null || true
		SLEEP_PID=""
	fi

	if [ "$RESTORE_NEEDED" -eq 1 ] && [ -n "$ORIG_LED_DIR" ]; then
		RESTORE_NEEDED=0
		if [ -w "$ORIG_LED_DIR/trigger" ] && [ -n "$ORIG_TRIGGER" ]; then
			printf '%s\n' "$ORIG_TRIGGER" > "$ORIG_LED_DIR/trigger" 2>/dev/null || true
		fi
		if [ -w "$ORIG_LED_DIR/brightness" ] && [ -n "$ORIG_BRIGHTNESS" ]; then
			printf '%s\n' "$ORIG_BRIGHTNESS" > "$ORIG_LED_DIR/brightness" 2>/dev/null || true
		fi
		printf 'RESTORED: trigger=%s brightness=%s\n' "$ORIG_TRIGGER" "$ORIG_BRIGHTNESS"
	fi
	exit "$_rc"
}

sleep_interruptible() {
	_dur="$1"
	"$SLEEP_CMD" "$_dur" &
	SLEEP_PID=$!
	wait "$SLEEP_PID" 2>/dev/null || true
	SLEEP_PID=""
}

print_register_notes() {
	printf '=== RTL9603CVD REGISTER MAP NOTES ===\n'
	printf 'Verified offsets (read-only only):\n'
	for entry in $VERIFIED_REGS; do
		_addr="${entry%%:*}"
		_label="${entry#*:}"
		printf '  %s  %s\n' "$_addr" "$_label"
	done
	printf 'Unverified names (NO confirmed RTL9603CVD offset; NOT read):\n'
	printf '  IO_LED_EN, LED_PAR_CFG, DATA_LED_CFG\n'
}

run_status() {
	print_register_notes

	printf '\n=== SYSFS LEDS (%s) ===\n' "$SYSFS_LEDS_DIR"
	if [ -d "$SYSFS_LEDS_DIR" ]; then
		_found=0
		for _entry in "$SYSFS_LEDS_DIR"/*; do
			[ -e "$_entry" ] || continue
			[ -d "$_entry" ] || continue
			_found=1
			_name="$(basename "$_entry")"
			_bri="$(read_first_line "$_entry/brightness")"
			_max="$(read_first_line "$_entry/max_brightness")"
			_trig="$(read_first_line "$_entry/trigger")"
			_act="$(extract_active_trigger "$_entry/trigger")"
			printf 'led=%s brightness=%s max_brightness=%s active_trigger=%s trigger=%s\n' \
				"$_name" "$_bri" "$_max" "$_act" "$_trig"
		done
		if [ "$_found" -eq 0 ]; then
			printf 'none found\n'
		fi
	else
		printf 'unavailable (%s not found)\n' "$SYSFS_LEDS_DIR"
	fi

	printf '\n=== DEBUGFS GPIO (%s) ===\n' "$DEBUG_GPIO_PATH"
	if [ -r "$DEBUG_GPIO_PATH" ]; then
		cat "$DEBUG_GPIO_PATH"
	else
		printf 'unavailable (%s not readable)\n' "$DEBUG_GPIO_PATH"
	fi

	printf '\n=== DMESG (LED / PINCTRL / GPIO) ===\n'
	if cmd_exists "$DMESG_CMD"; then
		"$DMESG_CMD" 2>/dev/null | grep -iE 'led|pinctrl|gpio|hg322|pled' || printf 'no matching lines\n'
	else
		printf 'unavailable (%s not found)\n' "$DMESG_CMD"
	fi

	if [ "$USE_DEVMEM" -eq 1 ]; then
		printf '\n=== DEVMEM (READ-ONLY) ===\n'
		if [ "$DRY_RUN" -eq 1 ]; then
			for entry in $VERIFIED_REGS; do
				_addr="${entry%%:*}"
				_label="${entry#*:}"
				validate_hex_addr "$_addr" || die "internal invalid register address: $_addr"
				printf 'DRY-RUN: %s %s  # %s\n' "$DEVMEM_CMD" "$_addr" "$_label"
			done
		elif cmd_exists "$DEVMEM_CMD"; then
			for entry in $VERIFIED_REGS; do
				_addr="${entry%%:*}"
				_label="${entry#*:}"
				validate_hex_addr "$_addr" || die "internal invalid register address: $_addr"
				_val="$("$DEVMEM_CMD" "$_addr" 2>&1 || printf 'READ_ERR')"
				printf '%s (%s) = %s\n' "$_addr" "$_label" "$_val"
			done
		else
			printf 'unavailable (%s not found; skipping register reads)\n' "$DEVMEM_CMD"
		fi
	fi
}

run_toggle_sysfs() {
	validate_led_name "$TOGGLE_LED"
	check_debugfs_gpio_guard "$TOGGLE_LED"
	validate_blink_count "$BLINK_COUNT" || die "BLINK_COUNT must be an integer 1..10"

	if [ "$DRY_RUN" -eq 0 ] && [ "$LIVE" -ne 1 ]; then
		die "--toggle-sysfs requires --live (or use --dry-run to preview)"
	fi

	_led_dir="${SYSFS_LEDS_DIR}/${TOGGLE_LED}"
	[ -d "$_led_dir" ] || die "LED directory not found: $_led_dir"
	[ -r "$_led_dir/brightness" ] || die "LED brightness not readable: $_led_dir/brightness"
	[ -r "$_led_dir/trigger" ] || die "LED trigger not readable: $_led_dir/trigger"

	_orig_bri="$(read_first_line "$_led_dir/brightness")"
	_orig_trig="$(extract_active_trigger "$_led_dir/trigger")"
	if [ -r "$_led_dir/max_brightness" ]; then
		_max_bri="$(read_first_line "$_led_dir/max_brightness")"
	else
		_max_bri="1"
	fi
	case "$_max_bri" in
	[1-9]|[1-9][0-9]*) _on_val="$_max_bri" ;;
	*) _on_val="1" ;;
	esac

	if [ "$DRY_RUN" -eq 1 ]; then
		printf 'DRY-RUN: target=%s\n' "$_led_dir"
		printf 'DRY-RUN: save trigger=%s brightness=%s max_brightness=%s\n' \
			"$_orig_trig" "$_orig_bri" "$_on_val"
		printf 'DRY-RUN: echo none > %s/trigger\n' "$_led_dir"
		printf 'DRY-RUN: blink %s times (%s <-> 0, delay=%ss)\n' \
			"$BLINK_COUNT" "$_on_val" "$BLINK_DELAY"
		printf 'DRY-RUN: restore trigger=%s brightness=%s\n' "$_orig_trig" "$_orig_bri"
		return 0
	fi

	[ -w "$_led_dir/brightness" ] || die "LED brightness not writable: $_led_dir/brightness"
	[ -w "$_led_dir/trigger" ] || die "LED trigger not writable: $_led_dir/trigger"

	ORIG_LED_DIR="$_led_dir"
	ORIG_TRIGGER="$_orig_trig"
	ORIG_BRIGHTNESS="$_orig_bri"
	RESTORE_NEEDED=1

	trap cleanup EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM

	printf 'TOGGLE: led=%s saved trigger=%s brightness=%s on_val=%s cycles=%s\n' \
		"$TOGGLE_LED" "$ORIG_TRIGGER" "$ORIG_BRIGHTNESS" "$_on_val" "$BLINK_COUNT"

	printf 'none\n' > "$ORIG_LED_DIR/trigger"

	_i=1
	while [ "$_i" -le "$BLINK_COUNT" ]; do
		printf '%s\n' "$_on_val" > "$ORIG_LED_DIR/brightness"
		sleep_interruptible "$BLINK_DELAY"
		printf '0\n' > "$ORIG_LED_DIR/brightness"
		sleep_interruptible "$BLINK_DELAY"
		_i=$((_i + 1))
	done
}

# Parse arguments.
while [ $# -gt 0 ]; do
	case "$1" in
	status)
		MODE="status"
		shift
		;;
	--devmem)
		USE_DEVMEM=1
		shift
		;;
	--toggle-sysfs)
		[ $# -ge 2 ] || die "--toggle-sysfs requires an LED name"
		MODE="toggle"
		TOGGLE_LED="$2"
		shift 2
		;;
	--live)
		LIVE=1
		shift
		;;
	--dry-run)
		DRY_RUN=1
		shift
		;;
	-h|--help)
		usage
		exit 0
		;;
	--toggle-gpio*|--write*|--reg*|--devmem-write*)
		die "SAFETY BLOCK: option '$1' is forbidden (no raw GPIO or register writes allowed)"
		;;
	*)
		die "unknown argument: $1 (see --help)"
		;;
	esac
done

case "$MODE" in
status)
	run_status
	;;
toggle)
	run_toggle_sysfs
	;;
*)
	die "invalid mode: $MODE"
	;;
esac
