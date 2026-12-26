#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Read-only RTL9603CVD / DIGISOL DG-GR6011 unused internal PHY (0..2) & clock
# audit helper.
#
# STRICTLY READ-ONLY: This script NEVER writes MDIO registers, MMIO registers,
# sysfs attributes, or debugfs files. It provides:
#   - `status` (default): inspect lan1 (PHY 3, PROTECTED), pon0, eth0, thermal,
#     tx-disable GPIO status, MDIO sysfs entries, and optional 1-arg read-only
#     sysctl/switch register snapshots (--devmem).
#   - `--dry-run` / `--plan`: compute and display the safe BMCR_PDOWN (BIT(11),
#     0x0800) read-modify-write check plan and rollback values for unused
#     internal PHYs 0..2 ONLY.
#
# HARD SAFETY GUARDS (always rejected with non-zero exit):
#   - PHY 3 / port 3 / lan1 (the sole wired GbE RJ45 port)
#   - Port 4 / pon0, port 5 / cpu / gmac0
#   - tx-disable / tx_disable / txdis / laser / gpio0-2 (GN25L95 hard laser gate)
#   - switch0 global power/reset
#   - Any write/apply/reset/power-down flag or subcommand

set -eu

SYSFS_MDIO_DIR="${SYSFS_MDIO_DIR:-/sys/bus/mdio_bus/devices}"
SYSFS_NET_DIR="${SYSFS_NET_DIR:-/sys/class/net}"
SYSFS_THERMAL_PATH="${SYSFS_THERMAL_PATH:-/sys/class/thermal/thermal_zone0/temp}"
DEBUG_GPIO_PATH="${DEBUG_GPIO_PATH:-/sys/kernel/debug/gpio}"
MDIO_READ_CMD="${MDIO_READ_CMD:-}"
DEVMEM_CMD="${DEVMEM_CMD:-devmem}"
TARGET_PHYS="${TARGET_PHYS:-0 1 2}"

BMCR_PDOWN=$((0x0800))
BMCR_ANENABLE=$((0x1000))
BMCR_ANRESTART=$((0x0200))
BMSR_LSTATUS=$((0x0004))

MODE="status"
USE_DEVMEM=0
USE_MDIO_READ=0
DRY_RUN=0
PHY_ARG_SET=0
PHY_LIST=""

# Verified RTL9603CVD read-only register allowlist (strictly 32-bit hex).
# Keep unverified adjacent words explicitly labelled; NEVER write any register.
AUDIT_REGS="
0x1b0000ec:WRAP_GPHY_MISC(verified:PHY_PATCH_DONE)
0x1b000200:SDS_CFG(verified:0x1f=OFF,0x0c=EPON,0x08=GPON)
0x1b023014:IO_MODE_EN(verified:BIT12=i2c_mst1,BIT14=SLIC_9603D)
0x18000600:ip_en_rst(verified_VoIP_mask=BIT26|0x1805;USB/PCIe_bits_UNVERIFIED)
0x18000604:sysctl_0x604(UNVERIFIED_bit_layout)
0x1800063c:SYSCTL_BLOCK_EN(verified:BIT5=PKTBUF_MUST_STAY_1;other_bits_UNVERIFIED)
0x18000640:sysctl_0x640(UNVERIFIED_bit_layout)
"

usage() {
	cat <<'EOF'
Usage: gr6011_phy_audit.sh [status] [--devmem] [--mdio-read]
       gr6011_phy_audit.sh (--dry-run | --plan) [--phy <0|1|2|0,1,2>] [--mdio-read] [--devmem]
       gr6011_phy_audit.sh -h | --help

Strictly read-only audit tool for DIGISOL DG-GR6011 (RTL9603CVD) unused
internal GPHYs 0..2 and SoC clock/reset status. NEVER writes hardware, MDIO,
sysfs, debugfs, or MMIO registers.

Modes / Options:
  status                 Read-only summary (default)
  --plan, --dry-run      Print safe BMCR_PDOWN (0x0800) RMW plan for PHYs 0..2
                         only (computes planned & rollback values; zero writes)
  --phy <list>           Target PHY(s) for --plan: strictly 0, 1, or 2
                         (comma- or space-separated; default: "0 1 2")
  --mdio-read            Invoke MDIO_READ_CMD <phy> <reg> (read-only, PHYs 0..2)
  --devmem               Read verified read-only allowlisted registers (1-arg
                         32-bit hex only; skipped if --dry-run/--plan is set)
  -h, --help             Show this help message

Protected targets (always hard-rejected):
  PHY 3 / port 3 / lan1, port 4 / pon0, port 5 / cpu / gmac0,
  tx-disable / txdis / laser / gpio0-2, switch0, and any write/reset command.

Environment overrides (for testing/mocking):
  SYSFS_MDIO_DIR         MDIO sysfs devices dir (default: /sys/bus/mdio_bus/devices)
  SYSFS_NET_DIR          Netdev sysfs dir (default: /sys/class/net)
  SYSFS_THERMAL_PATH     Die thermal file (default: /sys/class/thermal/thermal_zone0/temp)
  DEBUG_GPIO_PATH        Debugfs gpio file (default: /sys/kernel/debug/gpio)
  MDIO_READ_CMD          Optional read-only helper: called as "$MDIO_READ_CMD <phy> <reg>"
  DEVMEM_CMD             Optional read-only devmem command (default: devmem)
  TARGET_PHYS            Default target PHY list for --plan (default: "0 1 2")
EOF
}

die() {
	printf 'ERROR: %s\n' "$1" >&2
	exit 1
}

read_first_line() {
	_rf="$1"
	if [ -r "$_rf" ]; then
		sed -n '1p' "$_rf" 2>/dev/null || true
	fi
}

# Validate a single PHY token strictly in {0, 1, 2}. Reject protected targets.
validate_phy_token() {
	_tok="$1"
	_lc="$(printf '%s' "$_tok" | LC_ALL=C tr '[:upper:]' '[:lower:]')"

	case "$_lc" in
	""|*/*|*..*)
		die "rejected invalid/traversal PHY target: '$_tok'"
		;;
	3|phy3|phy-3|phy_3|port3|port-3|port_3|lan1|lan|eth0.3)
		die "PROTECTED target rejected: '$_tok' (PHY 3 / lan1 is the sole wired LAN port)"
		;;
	4|phy4|port4|pon0|pon|5|phy5|port5|cpu|gmac0|eth0)
		die "PROTECTED target rejected: '$_tok' (PON/CPU switch port)"
		;;
	*tx-disable*|*tx_disable*|*txdisable*|*txdis*|*laser*|*gpio0-2*|*gpio0_2*|*gpio2*|*514*|*bosa*)
		die "PROTECTED target rejected: '$_tok' (GN25L95 laser TX_DISABLE interlock)"
		;;
	*switch0*|*switch*|*all*)
		die "PROTECTED target rejected: '$_tok' (switch0 global power/reset is forbidden)"
		;;
	0|1|2)
		return 0
		;;
	*)
		die "rejected unsupported PHY target '$_tok' (allowed: 0, 1, 2 only)"
		;;
	esac
}

# Parse and deduplicate a comma- or space-separated PHY list, validating every item.
normalize_phy_list() {
	_raw="$1"
	_out=""
	_split="$(printf '%s' "$_raw" | tr ',' ' ')"

	[ -n "$(printf '%s' "$_split" | tr -d ' \t')" ] || die "empty PHY list"

	for _item in $_split; do
		validate_phy_token "$_item"
		case " $_out " in
		*" $_item "*) ;;
		*) _out="${_out:+$_out }$_item" ;;
		esac
	done

	[ -n "$_out" ] || die "empty PHY list"
	printf '%s\n' "$_out"
}

# Validate a 16-bit hex register value (accepts 0xXXXX or XXXX). Returns 0xXXXX.
parse_hex16() {
	_val="$(printf '%s' "$1" | tr -d ' \t\r\n' | LC_ALL=C tr '[:upper:]' '[:lower:]')"
	case "$_val" in
	0x[0-9a-f]|0x[0-9a-f][0-9a-f]|0x[0-9a-f][0-9a-f][0-9a-f]|0x[0-9a-f][0-9a-f][0-9a-f][0-9a-f])
		printf '%s\n' "$_val"
		return 0
		;;
	[0-9a-f]|[0-9a-f][0-9a-f]|[0-9a-f][0-9a-f][0-9a-f]|[0-9a-f][0-9a-f][0-9a-f][0-9a-f])
		printf '0x%s\n' "$_val"
		return 0
		;;
	*)
		return 1
		;;
	esac
}

is_cmd_available() {
	_c="$1"
	[ -n "$_c" ] || return 1
	case "$_c" in
	*/*) [ -x "$_c" ] ;;
	*) command -v "$_c" >/dev/null 2>&1 ;;
	esac
}

# Read-only MDIO read helper (strictly PHY 0..2, reg 0..3).
mdio_read_reg() {
	_phy="$1"
	_reg="$2"
	validate_phy_token "$_phy"
	case "$_reg" in
	0|1|2|3) ;;
	*) die "internal guard: disallowed MDIO reg '$_reg'" ;;
	esac

	[ "$USE_MDIO_READ" -eq 1 ] || return 2
	is_cmd_available "$MDIO_READ_CMD" || return 2

	_raw="$("$MDIO_READ_CMD" "$_phy" "$_reg" 2>/dev/null | sed -n '1p' || true)"
	parse_hex16 "$_raw"
}

# Read-only single-argument 32-bit hex devmem wrapper.
devmem_read32() {
	_addr="$1"
	case "$_addr" in
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F])
		;;
	*)
		die "internal guard: invalid read-only devmem address '$_addr'"
		;;
	esac
	"$DEVMEM_CMD" "$_addr"
}

print_net_iface() {
	_if="$1"
	_role="$2"
	_dir="$SYSFS_NET_DIR/$_if"
	if [ ! -d "$_dir" ]; then
		printf '  iface=%s (%s): unavailable (missing %s)\n' "$_if" "$_role" "$_dir"
		return 0
	fi
	_state="$(read_first_line "$_dir/operstate")"
	_carrier="$(read_first_line "$_dir/carrier")"
	_speed="$(read_first_line "$_dir/speed")"
	_duplex="$(read_first_line "$_dir/duplex")"
	_rx_drop="$(read_first_line "$_dir/statistics/rx_dropped")"
	_tx_drop="$(read_first_line "$_dir/statistics/tx_dropped")"
	printf '  iface=%s (%s): operstate=%s carrier=%s speed=%s duplex=%s rx_drop=%s tx_drop=%s\n' \
		"$_if" "$_role" \
		"${_state:-unknown}" "${_carrier:-unknown}" \
		"${_speed:-unknown}" "${_duplex:-unknown}" \
		"${_rx_drop:-unknown}" "${_tx_drop:-unknown}"
}

print_status() {
	printf '=== GR6011 PHY & CLOCK AUDIT (READ-ONLY) ===\n'
	printf 'PROTECTED: PHY 3 (lan1), port 4 (pon0), port 5 (cpu/gmac0), tx-disable (gpio0-2), switch0\n'
	printf 'NOTE: Zero writes performed.\n'

	printf '\n--- Network Interfaces (%s) ---\n' "$SYSFS_NET_DIR"
	if [ -d "$SYSFS_NET_DIR" ]; then
		print_net_iface "lan1" "PHY 3 - PROTECTED"
		print_net_iface "pon0" "port 4 - PON"
		print_net_iface "eth0" "port 5 - GMAC0 CPU"
	else
		printf '  unavailable: %s missing\n' "$SYSFS_NET_DIR"
	fi

	printf '\n--- Thermal Sensor ---\n'
	if [ -r "$SYSFS_THERMAL_PATH" ]; then
		printf '  thermal_zone0=%s mC\n' "$(read_first_line "$SYSFS_THERMAL_PATH")"
	else
		printf '  unavailable: %s missing\n' "$SYSFS_THERMAL_PATH"
	fi

	printf '\n--- Debugfs GPIO Safety Check ---\n'
	if [ -r "$DEBUG_GPIO_PATH" ]; then
		_txline="$(grep -iE 'tx-disable|tx_disable|gpio-514\b' "$DEBUG_GPIO_PATH" 2>/dev/null || true)"
		if [ -n "$_txline" ]; then
			printf '  tx-disable GPIO (PROTECTED):\n'
			printf '%s\n' "$_txline" | sed 's/^/    /'
		else
			printf '  no tx-disable/gpio-514 line reported in %s\n' "$DEBUG_GPIO_PATH"
		fi
	else
		printf '  unavailable: %s missing (debugfs disabled or not mounted)\n' "$DEBUG_GPIO_PATH"
	fi

	printf '\n--- MDIO Sysfs Devices (%s) ---\n' "$SYSFS_MDIO_DIR"
	if [ -d "$SYSFS_MDIO_DIR" ]; then
		_found=0
		for _d in "$SYSFS_MDIO_DIR"/*; do
			[ -e "$_d" ] || continue
			_found=1
			_name="$(basename "$_d")"
			_phy_id="$(read_first_line "$_d/phy_id")"
			_attached="$(read_first_line "$_d/attached_dev")"
			case "$_name" in
			*:03|*:3) _tag=" [PROTECTED - NEVER POWER DOWN]" ;;
			*:00|*:0|*:01|*:1|*:02|*:2) _tag=" [UNUSED CANDIDATE]" ;;
			*) _tag="" ;;
			esac
			printf '  mdio=%s phy_id=%s attached_dev=%s%s\n' \
				"$_name" "${_phy_id:-unknown}" "${_attached:-none}" "$_tag"
		done
		[ "$_found" -eq 1 ] || printf '  (no MDIO devices found)\n'
	else
		printf '  unavailable: %s missing\n' "$SYSFS_MDIO_DIR"
	fi

	if [ "$USE_MDIO_READ" -eq 1 ]; then
		printf '\n--- Read-Only MDIO Probe (PHYs 0..2 only) ---\n'
		if ! is_cmd_available "$MDIO_READ_CMD"; then
			printf '  MDIO_READ_CMD unavailable (%s); skipping direct MDIO reads\n' \
				"${MDIO_READ_CMD:-unset}"
		else
			for _p in 0 1 2; do
				_id1="$(mdio_read_reg "$_p" 2 || printf 'unreadable')"
				_id2="$(mdio_read_reg "$_p" 3 || printf 'unreadable')"
				_bmsr="$(mdio_read_reg "$_p" 1 || printf 'unreadable')"
				_bmcr="$(mdio_read_reg "$_p" 0 || printf 'unreadable')"
				printf '  phy=%s physid1=%s physid2=%s bmsr=%s bmcr=%s\n' \
					"$_p" "$_id1" "$_id2" "$_bmsr" "$_bmcr"
			done
		fi
	fi

	if [ "$USE_DEVMEM" -eq 1 ]; then
		printf '\n--- Read-Only Register Snapshot (allowlisted 1-arg devmem) ---\n'
		if [ "$DRY_RUN" -eq 1 ]; then
			printf '  DRY-RUN: would read allowlisted registers via %s (zero calls executed)\n' "$DEVMEM_CMD"
			for _entry in $AUDIT_REGS; do
				[ -n "$_entry" ] || continue
				_a="${_entry%%:*}"
				_desc="${_entry#*:}"
				printf '  DRY-RUN: %s %s  # %s\n' "$DEVMEM_CMD" "$_a" "$_desc"
			done
		elif ! is_cmd_available "$DEVMEM_CMD"; then
			printf '  devmem unavailable (%s); skipping register reads\n' "$DEVMEM_CMD"
		else
			for _entry in $AUDIT_REGS; do
				[ -n "$_entry" ] || continue
				_a="${_entry%%:*}"
				_desc="${_entry#*:}"
				_v="$(devmem_read32 "$_a" 2>/dev/null | sed -n '1p' || printf 'read_error')"
				printf '  %s (%s) = %s\n' "$_a" "$_desc" "$_v"
			done
		fi
	fi
}

print_plan() {
	_phys="$(normalize_phy_list "${PHY_LIST:-$TARGET_PHYS}")"

	printf '=== GR6011 UNUSED PHY BMCR_PDOWN PLAN (DRY-RUN / READ-ONLY) ===\n'
	printf 'TARGET_PHYS: %s (strictly subset of 0 1 2)\n' "$_phys"
	printf 'PROTECTED: PHY 3 (lan1), port 4 (pon0), port 5 (cpu/gmac0), tx-disable (gpio0-2), switch0\n'
	printf 'BMCR_PDOWN mask: BIT(11) = 0x%04x\n' "$BMCR_PDOWN"
	printf 'MODE: READ-ONLY PLAN -- ZERO WRITES PERFORMED\n'

	printf '\n--- Pre-Check Protected lan1 (PHY 3) ---\n'
	print_net_iface "lan1" "PHY 3 - PROTECTED"

	printf '\n--- Per-PHY Plan ---\n'
	for _p in $_phys; do
		validate_phy_token "$_p"
		if [ "$USE_MDIO_READ" -eq 1 ] && is_cmd_available "$MDIO_READ_CMD"; then
			_id1="$(mdio_read_reg "$_p" 2 || true)"
			_id2="$(mdio_read_reg "$_p" 3 || true)"
			_bmsr="$(mdio_read_reg "$_p" 1 || true)"
			_bmcr="$(mdio_read_reg "$_p" 0 || true)"

			if [ -z "$_bmcr" ] || [ -z "$_bmsr" ] || [ -z "$_id1" ] || [ -z "$_id2" ]; then
				printf '  phy=%s action=SKIP reason=mdio_read_failed\n' "$_p"
				continue
			fi
			if [ "$_id1" = "0xffff" ] || [ "$_id1" = "0x0000" ] || [ "$_bmcr" = "0xffff" ]; then
				printf '  phy=%s action=SKIP reason=fused_or_inaccessible physid1=%s physid2=%s bmcr=%s\n' \
					"$_p" "$_id1" "$_id2" "$_bmcr"
				continue
			fi

			_bmsr_n=$((_bmsr))
			_bmcr_n=$((_bmcr))
			if [ $((_bmsr_n & BMSR_LSTATUS)) -ne 0 ]; then
				printf '  phy=%s action=ABORT reason=unexpected_link_up bmsr=%s bmcr=%s\n' \
					"$_p" "$_bmsr" "$_bmcr"
				continue
			fi
			if [ $((_bmcr_n & BMCR_PDOWN)) -ne 0 ]; then
				printf '  phy=%s action=ALREADY_PDOWN (no-op) orig_bmcr=%s bmsr=%s physid=%s:%s\n' \
					"$_p" "$_bmcr" "$_bmsr" "$_id1" "$_id2"
				continue
			fi

			_new_n=$(( (_bmcr_n | BMCR_PDOWN) & 0xffff ))
			_rb_n=$(( _bmcr_n & (~BMCR_PDOWN & 0xffff) ))
			if [ $((_bmcr_n & BMCR_ANENABLE)) -ne 0 ]; then
				_rb_note="orig_or_restart_an=$(printf '0x%04x' $(( (_rb_n | BMCR_ANENABLE | BMCR_ANRESTART) & 0xffff )))"
			else
				_rb_note="orig_no_an=$(printf '0x%04x' "$_rb_n")"
			fi

			printf '  phy=%s action=PLAN_RMW physid=%s:%s bmsr=%s orig_bmcr=0x%04x planned_bmcr=0x%04x rollback_bmcr=0x%04x (%s) [NO WRITE]\n' \
				"$_p" "$_id1" "$_id2" "$_bmsr" "$_bmcr_n" "$_new_n" "$_rb_n" "$_rb_note"
		else
			printf '  phy=%s action=NEEDS_LIVE_MDIO_READ formula="new_bmcr = (orig_bmcr | 0x0800) & 0xffff" rollback="orig_bmcr & ~0x0800" [NO WRITE]\n' \
				"$_p"
		fi
	done

	if [ "$USE_DEVMEM" -eq 1 ]; then
		printf '\n--- Register Read Plan (zero calls executed) ---\n'
		for _entry in $AUDIT_REGS; do
			[ -n "$_entry" ] || continue
			_a="${_entry%%:*}"
			_desc="${_entry#*:}"
			printf '  DRY-RUN: %s %s  # %s\n' "$DEVMEM_CMD" "$_a" "$_desc"
		done
	fi

	printf '\n--- Post-Step Safety Checklist (manual, one PHY at a time) ---\n'
	printf '  1. Read back MII_BMCR (reg 0): confirm (rb & 0x0800) == 0x0800.\n'
	printf '  2. Verify lan1 (PHY 3) carrier=1, speed unchanged, 0 drops, ERR: 0.\n'
	printf '  3. Verify pon0/oamd state and tx-disable (gpio0-2) unchanged.\n'
	printf '  4. Rollback: write saved orig_bmcr (clear BIT(11) 0x0800); cold power-cycle resets MDIO.\n'
}

# Parse CLI arguments strictly; reject all write/modify/protected options.
while [ "$#" -gt 0 ]; do
	case "$1" in
	status)
		MODE="status"
		shift
		;;
	--dry-run|--plan|plan)
		MODE="plan"
		DRY_RUN=1
		shift
		;;
	--devmem)
		USE_DEVMEM=1
		shift
		;;
	--mdio-read)
		USE_MDIO_READ=1
		shift
		;;
	--phy|--target)
		[ "$#" -ge 2 ] || die "$1 requires a PHY list argument (0, 1, or 2)"
		PHY_ARG_SET=1
		PHY_LIST="${PHY_LIST:+$PHY_LIST,}$2"
		shift 2
		;;
	--phy=*|--target=*)
		PHY_ARG_SET=1
		PHY_LIST="${PHY_LIST:+$PHY_LIST,}${1#*=}"
		shift
		;;
	-h|--help|help)
		usage
		exit 0
		;;
	--write|--apply|--live|--set|--enable|--disable|--power-down|--pdown|--force|--mdio-write|--devmem-write|--reset|--toggle-*|write|apply|set|pdown|power-down|reset|enable|disable)
		die "disallowed write/control option '$1' (gr6011_phy_audit.sh is strictly read-only)"
		;;
	*)
		die "unknown or disallowed argument '$1' (use --help)"
		;;
	esac
done

# Validate PHY targets immediately even if mode is status.
if [ "$PHY_ARG_SET" -eq 1 ]; then
	PHY_LIST="$(normalize_phy_list "$PHY_LIST")"
else
	TARGET_PHYS="$(normalize_phy_list "$TARGET_PHYS")"
fi

if [ "$MODE" = "plan" ]; then
	print_plan
else
	print_status
fi
