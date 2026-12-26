#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Self-contained mock tests for tools/gr6011_phy_audit.sh.

set -eu

ROOT="$(CDPATH='' cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$ROOT/tools/gr6011_phy_audit.sh"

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

assert_not_contains() {
	_hay="$1"
	_needle="$2"
	_label="$3"
	if printf '%s\n' "$_hay" | grep -Fq "$_needle"; then
		fail "$_label (unexpected: $_needle)"
	else
		pass "$_label"
	fi
}

make_netdev() {
	_dir="$1"
	_state="$2"
	_carrier="$3"
	_speed="$4"
	_duplex="$5"
	mkdir -p "$_dir/statistics"
	printf '%s\n' "$_state" > "$_dir/operstate"
	printf '%s\n' "$_carrier" > "$_dir/carrier"
	printf '%s\n' "$_speed" > "$_dir/speed"
	printf '%s\n' "$_duplex" > "$_dir/duplex"
	printf '0\n' > "$_dir/statistics/rx_dropped"
	printf '0\n' > "$_dir/statistics/tx_dropped"
}

make_mdio() {
	_dir="$1"
	_phy_id="$2"
	_attached="$3"
	mkdir -p "$_dir"
	printf '%s\n' "$_phy_id" > "$_dir/phy_id"
	printf '%s\n' "$_attached" > "$_dir/attached_dev"
}

# Set up mock sysfs netdevs.
MOCK_NET="$TMP/net"
make_netdev "$MOCK_NET/lan1" "up" "1" "1000" "full"
make_netdev "$MOCK_NET/pon0" "up" "1" "1000" "full"
make_netdev "$MOCK_NET/eth0" "up" "1" "1000" "full"

# Set up mock thermal.
MOCK_THERMAL="$TMP/temp"
printf '40000\n' > "$MOCK_THERMAL"

# Set up mock debugfs gpio.
MOCK_GPIO="$TMP/gpio"
cat > "$MOCK_GPIO" <<'EOF'
gpiochip0: GPIOs 512-543, parent: platform/18003300.gpio, 18003300.gpio:
 gpio-514 (                    |tx-disable          ) out hi
gpiochip1: GPIOs 544-575, parent: platform/1800331c.gpio, 1800331c.gpio:
 gpio-547 (                    |green:power         ) out lo ACTIVE LOW
EOF

# Set up mock sysfs MDIO dir (PHYs 0..3).
MOCK_MDIO="$TMP/mdio"
make_mdio "$MOCK_MDIO/rtl960x-0:00" "0x001cc916" "none"
make_mdio "$MOCK_MDIO/rtl960x-0:01" "0x001cc916" "none"
make_mdio "$MOCK_MDIO/rtl960x-0:02" "0xffffffff" "none"
make_mdio "$MOCK_MDIO/rtl960x-0:03" "0x001cc916" "lan1"

# Set up mock read-only MDIO_READ_CMD (logs every call, forbids PHY 3 & >2 args).
MDIO_LOG="$TMP/mdio.log"
MOCK_MDIO_CMD="$TMP/mock_mdio_read"
cat > "$MOCK_MDIO_CMD" <<EOF
#!/bin/sh
printf '%s|%s\n' "\$#" "\$*" >> "$MDIO_LOG"
if [ "\$#" -ne 2 ]; then
	echo "MOCK_MDIO_WRITE_DETECTED" >&2
	exit 99
fi
_p="\$1"
_r="\$2"
case "\$_p:\$_r" in
0:0) printf '0x1140\n' ;;
0:1) printf '0x7989\n' ;;
0:2) printf '0x001c\n' ;;
0:3) printf '0xc916\n' ;;
1:0) printf '0x1940\n' ;;
1:1) printf '0x7989\n' ;;
1:2) printf '0x001c\n' ;;
1:3) printf '0xc916\n' ;;
2:0) printf '0xffff\n' ;;
2:1) printf '0xffff\n' ;;
2:2) printf '0xffff\n' ;;
2:3) printf '0xffff\n' ;;
*) echo "MOCK_MDIO_FORBIDDEN_TARGET:\$_p:\$_r" >&2; exit 98 ;;
esac
EOF
chmod 0755 "$MOCK_MDIO_CMD"

# Set up mock read-only DEVMEM_CMD (logs every call, rejects non-1-arg calls).
DEVMEM_LOG="$TMP/devmem.log"
MOCK_DEVMEM="$TMP/mock_devmem"
cat > "$MOCK_DEVMEM" <<EOF
#!/bin/sh
printf '%s|%s\n' "\$#" "\$*" >> "$DEVMEM_LOG"
if [ "\$#" -ne 1 ]; then
	echo "MOCK_DEVMEM_WRITE_DETECTED" >&2
	exit 99
fi
case "\$1" in
0x1b0000ec) printf '0x00000001\n' ;;
0x18000600) printf '0xf000ffff\n' ;;
0x1800063c) printf '0x065c07f0\n' ;;
*) printf '0x00000000\n' ;;
esac
EOF
chmod 0755 "$MOCK_DEVMEM"

# 1. --help documents env hooks and read-only contract.
HELP_OUT="$("$SCRIPT" --help)"
assert_contains "$HELP_OUT" "SYSFS_MDIO_DIR" "--help documents SYSFS_MDIO_DIR"
assert_contains "$HELP_OUT" "SYSFS_NET_DIR" "--help documents SYSFS_NET_DIR"
assert_contains "$HELP_OUT" "DEBUG_GPIO_PATH" "--help documents DEBUG_GPIO_PATH"
assert_contains "$HELP_OUT" "MDIO_READ_CMD" "--help documents MDIO_READ_CMD"
assert_contains "$HELP_OUT" "DEVMEM_CMD" "--help documents DEVMEM_CMD"
assert_contains "$HELP_OUT" "Strictly read-only" "--help states read-only contract"

# 2. Default status mode with mock sysfs/debugfs.
ST_OUT="$(SYSFS_NET_DIR="$MOCK_NET" SYSFS_MDIO_DIR="$MOCK_MDIO" \
	SYSFS_THERMAL_PATH="$MOCK_THERMAL" DEBUG_GPIO_PATH="$MOCK_GPIO" \
	"$SCRIPT")"
assert_contains "$ST_OUT" "iface=lan1 (PHY 3 - PROTECTED): operstate=up carrier=1 speed=1000" "status reports lan1"
assert_contains "$ST_OUT" "iface=pon0 (port 4 - PON): operstate=up" "status reports pon0"
assert_contains "$ST_OUT" "thermal_zone0=40000 mC" "status reports thermal"
assert_contains "$ST_OUT" "gpio-514" "status reports tx-disable GPIO"
assert_contains "$ST_OUT" "rtl960x-0:03" "status lists MDIO PHY 3"
assert_contains "$ST_OUT" "PROTECTED - NEVER POWER DOWN" "status marks PHY 3 protected"
assert_contains "$ST_OUT" "UNUSED CANDIDATE" "status marks PHYs 0..2 candidates"

# 3. Missing debugfs and sysfs handled gracefully (exit 0).
MISS_OUT="$(SYSFS_NET_DIR="$TMP/no_net" SYSFS_MDIO_DIR="$TMP/no_mdio" \
	SYSFS_THERMAL_PATH="$TMP/no_temp" DEBUG_GPIO_PATH="$TMP/no_gpio" \
	"$SCRIPT" status)"
assert_contains "$MISS_OUT" "unavailable: $TMP/no_net missing" "missing net sysfs handled gracefully"
assert_contains "$MISS_OUT" "unavailable: $TMP/no_mdio missing" "missing mdio sysfs handled gracefully"
assert_contains "$MISS_OUT" "unavailable: $TMP/no_temp missing" "missing thermal handled gracefully"
assert_contains "$MISS_OUT" "unavailable: $TMP/no_gpio missing" "missing debugfs gpio handled gracefully"

# 4. status --devmem strictly 1-arg read-only hex calls.
: > "$DEVMEM_LOG"
DM_OUT="$(SYSFS_NET_DIR="$MOCK_NET" SYSFS_MDIO_DIR="$MOCK_MDIO" \
	SYSFS_THERMAL_PATH="$MOCK_THERMAL" DEBUG_GPIO_PATH="$MOCK_GPIO" \
	DEVMEM_CMD="$MOCK_DEVMEM" "$SCRIPT" status --devmem)"
assert_contains "$DM_OUT" "0x1b0000ec (WRAP_GPHY_MISC" "status --devmem reads 0x1b0000ec"
assert_contains "$DM_OUT" "0x1800063c (SYSCTL_BLOCK_EN" "status --devmem reads 0x1800063c"
assert_contains "$DM_OUT" "BIT5=PKTBUF_MUST_STAY_1" "status --devmem warns about PKTBUF"
assert_contains "$DM_OUT" "UNVERIFIED" "status --devmem flags unverified bits"
BAD_DM="$(awk -F'|' '$1 != 1 || $2 !~ /^0x[0-9a-fA-F]{8}$/ {print}' "$DEVMEM_LOG")"
if [ -z "$BAD_DM" ] && [ -s "$DEVMEM_LOG" ]; then
	pass "devmem calls strictly 1-arg 32-bit hex (read-only)"
else
	fail "devmem received unexpected args: $BAD_DM"
fi

# 4b. status --devmem with missing devmem succeeds gracefully.
NODM_OUT="$(SYSFS_NET_DIR="$MOCK_NET" SYSFS_MDIO_DIR="$MOCK_MDIO" \
	SYSFS_THERMAL_PATH="$MOCK_THERMAL" DEBUG_GPIO_PATH="$MOCK_GPIO" \
	DEVMEM_CMD="$TMP/missing_devmem" "$SCRIPT" status --devmem)"
assert_contains "$NODM_OUT" "skipping register reads" "missing devmem handled gracefully"

# 5. --plan --mdio-read computes BMCR_PDOWN (0x0800), detects ALREADY_PDOWN & SKIP, never touches PHY 3.
: > "$MDIO_LOG"
PLAN_OUT="$(SYSFS_NET_DIR="$MOCK_NET" SYSFS_MDIO_DIR="$MOCK_MDIO" \
	MDIO_READ_CMD="$MOCK_MDIO_CMD" "$SCRIPT" --plan --mdio-read)"
assert_contains "$PLAN_OUT" "TARGET_PHYS: 0 1 2" "plan targets 0 1 2 only"
assert_contains "$PLAN_OUT" "phy=0 action=PLAN_RMW" "plan computes RMW for PHY 0"
assert_contains "$PLAN_OUT" "orig_bmcr=0x1140 planned_bmcr=0x1940 rollback_bmcr=0x1140" "plan sets BIT(11) 0x0800 accurately"
assert_contains "$PLAN_OUT" "phy=1 action=ALREADY_PDOWN" "plan detects PHY 1 already powered down"
assert_contains "$PLAN_OUT" "phy=2 action=SKIP reason=fused_or_inaccessible" "plan skips PHY 2 (0xffff)"
assert_contains "$PLAN_OUT" "ZERO WRITES PERFORMED" "plan explicitly states zero writes"
BAD_MDIO="$(awk -F'|' '$1 != 2 || $2 !~ /^[012] [0123]$/ {print}' "$MDIO_LOG")"
if [ -z "$BAD_MDIO" ] && [ -s "$MDIO_LOG" ]; then
	pass "mdio read calls strictly 2-arg read-only for PHYs 0..2 only"
else
	fail "mdio read received unexpected args: $BAD_MDIO"
fi

# 6. --dry-run --phy 0,2 --devmem makes zero devmem calls and targets only 0 2.
: > "$DEVMEM_LOG"
: > "$MDIO_LOG"
DRY_OUT="$(SYSFS_NET_DIR="$MOCK_NET" SYSFS_MDIO_DIR="$MOCK_MDIO" \
	MDIO_READ_CMD="$MOCK_MDIO_CMD" DEVMEM_CMD="$MOCK_DEVMEM" \
	"$SCRIPT" --dry-run --phy 0,2 --mdio-read --devmem)"
assert_contains "$DRY_OUT" "TARGET_PHYS: 0 2" "comma PHY list parsed"
assert_not_contains "$DRY_OUT" "phy=1 action=" "PHY 1 excluded when --phy 0,2"
assert_contains "$DRY_OUT" "DRY-RUN: $MOCK_DEVMEM 0x1b0000ec" "dry-run prints devmem read plan"
if [ ! -s "$DEVMEM_LOG" ]; then
	pass "dry-run invoked zero devmem calls"
else
	fail "dry-run invoked devmem unexpectedly"
fi

# 7. --plan without --mdio-read prints safe formula without invoking MDIO_READ_CMD.
: > "$MDIO_LOG"
NOMDIO_OUT="$(SYSFS_NET_DIR="$MOCK_NET" MDIO_READ_CMD="$MOCK_MDIO_CMD" "$SCRIPT" --plan)"
assert_contains "$NOMDIO_OUT" "NEEDS_LIVE_MDIO_READ" "plan without --mdio-read stays safe"
assert_contains "$NOMDIO_OUT" "0x0800" "plan formula mentions 0x0800"
if [ ! -s "$MDIO_LOG" ]; then
	pass "plan without --mdio-read invoked zero MDIO calls"
else
	fail "plan without --mdio-read invoked MDIO unexpectedly"
fi

# 8. Edge-case BMCR_PDOWN arithmetic (0x0000 -> 0x0800, 0x3100 -> 0x3900).
EDGE_MDIO="$TMP/edge_mdio_read"
cat > "$EDGE_MDIO" <<'EOF'
#!/bin/sh
case "$1:$2" in
0:0) printf '0x0000\n' ;;
0:1) printf '0x7989\n' ;;
0:2) printf '0x001c\n' ;;
0:3) printf '0xc916\n' ;;
1:0) printf '0x3100\n' ;;
1:1) printf '0x7989\n' ;;
1:2) printf '0x001c\n' ;;
1:3) printf '0xc916\n' ;;
2:0) printf '0x1140\n' ;;
2:1) printf '0x798d\n' ;;
2:2) printf '0x001c\n' ;;
2:3) printf '0xc916\n' ;;
esac
EOF
chmod 0755 "$EDGE_MDIO"
EDGE_OUT="$(SYSFS_NET_DIR="$MOCK_NET" MDIO_READ_CMD="$EDGE_MDIO" "$SCRIPT" --plan --mdio-read)"
assert_contains "$EDGE_OUT" "orig_bmcr=0x0000 planned_bmcr=0x0800 rollback_bmcr=0x0000 (orig_no_an=0x0000)" "edge calc 0x0000->0x0800"
assert_contains "$EDGE_OUT" "orig_bmcr=0x3100 planned_bmcr=0x3900 rollback_bmcr=0x3100" "edge calc 0x3100->0x3900"
assert_contains "$EDGE_OUT" "phy=2 action=ABORT reason=unexpected_link_up" "unexpected active link on unused PHY triggers ABORT"

# 9. Hard guards reject PHY 3, lan1, pon0, cpu, tx-disable, laser, gpio0-2, switch0, traversal, invalid.
for bad in 3 phy3 port3 lan1 4 pon0 5 cpu gmac0 tx-disable tx_disable txdis laser gpio0-2 switch0 all "0,3" "../3" "a/b" abc; do
	if "$SCRIPT" --plan --phy "$bad" >/dev/null 2>&1; then
		fail "guard allowed forbidden --phy target: $bad"
	else
		pass "guard rejected --phy $bad"
	fi
done

if TARGET_PHYS="0 3" "$SCRIPT" --plan >/dev/null 2>&1; then
	fail "guard allowed TARGET_PHYS containing 3"
else
	pass "guard rejected TARGET_PHYS='0 3'"
fi

# 10. Hard guards reject any write/apply/reset/power-down flag or subcommand.
for bad_opt in --write --apply --live --set --enable --disable --power-down --pdown --force --mdio-write --devmem-write --reset write apply set pdown reset --toggle-gpio; do
	if "$SCRIPT" "$bad_opt" >/dev/null 2>&1; then
		fail "guard allowed write/control option: $bad_opt"
	else
		pass "guard rejected option: $bad_opt"
	fi
done

# 11. Mock netdev/mdio files untouched (strictly read-only).
if [ "$(cat "$MOCK_NET/lan1/operstate")" = "up" ] && [ "$(cat "$MOCK_MDIO/rtl960x-0:03/attached_dev")" = "lan1" ]; then
	pass "mock sysfs state unmodified"
else
	fail "mock sysfs state was modified"
fi

printf '\nSUMMARY: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
