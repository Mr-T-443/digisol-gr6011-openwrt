#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Offline mock test suite for tools/gr6011_ab_capture.sh.
# Uses only synthetic 02:xx MACs and RFC 5737 / RFC 3849 example IPs in fixtures.

set -eu

REPO_ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SCRIPT="${REPO_ROOT}/tools/gr6011_ab_capture.sh"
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
	if grep -Fq -- "$needle" "$file"; then
		ok "$name"
	else
		fail "$name (missing '$needle')"
	fi
}

assert_not_contains() {
	file="$1"; needle="$2"; name="$3"
	if grep -Fq -- "$needle" "$file"; then
		fail "$name (unexpectedly found '$needle')"
	else
		ok "$name"
	fi
}

get_section_val() {
	file="$1"; section="$2"; key="$3"
	awk -v sec="$section" -v k="$key" '
		$0 == sec { in_sec = 1; next }
		in_sec && /^\[/ { exit }
		in_sec && index($0, k "=") == 1 {
			print substr($0, length(k) + 2)
			exit
		}
	' "$file"
}

setup_base() {
	rm -rf "${TMP:?}/env" "${TMP:?}/bin"
	mkdir -p "$TMP/env/proc" \
		"$TMP/env/var/run" \
		"$TMP/env/sys/kernel/debug/rtl9603d-pon" \
		"$TMP/env/sys/devices/platform/1b040000.pon" \
		"$TMP/env/sys/class/net/pon0/statistics" \
		"$TMP/env/sys/class/hwmon/hwmon0" \
		"$TMP/bin"
	printf '100.00 0.00\n' > "$TMP/env/proc/uptime"
}

write_pon_counters() {
	printf '%s\n' "$1" > "$TMP/env/sys/class/net/pon0/statistics/rx_errors"
	printf '%s\n' "$2" > "$TMP/env/sys/class/net/pon0/statistics/rx_length_errors"
	printf '%s\n' "$3" > "$TMP/env/sys/class/net/pon0/statistics/rx_dropped"
	printf '%s\n' "$4" > "$TMP/env/sys/class/net/pon0/statistics/rx_packets"
	printf '%s\n' "$5" > "$TMP/env/sys/class/net/pon0/statistics/tx_packets"
}

write_epon_regs() {
	cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<EOF
0x036000: 0x000c8000
0x036044: $1
0x03614c: 0x00000000
EOF
}

write_serdes_regs() {
	cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/serdes" <<EOF
0x000: 0x00000000
0x090: $1
0x0a4: $2
0x800: $3
0x808: $4
EOF
}

write_epon_status() {
	dest="$1"
	rpt0="$2"; gate0="$3"; orx="$4"; otx="$5"; dereg="$6"
	cat > "$dest" <<EOF
mode epon
signal_detect 1
rx_sync 1
oam_up 1 loopback 0 data_hold 0 cdr_resets 0
llid 0 valid 1 llid 0x0001 mac 02:aa:bb:cc:dd:01 flows 1
cnt_032e80 disc=0 fec_corr=2 fec_uncorr=0 crc8=0
cnt_032ea8 reg_ack=1 rpt0=${rpt0} gate0=${gate0} reg_req=1
oam_rx=${orx} oam_rx_drop=0 oam_tx=${otx} oam_tx_drop=0 gate_rx=10 reg_done=1 dereg=${dereg} refused=0
EOF
}

write_oamd_status() {
	dereg="$1"; lost="$2"; orx="$3"; otx="$4"
	cat > "$TMP/env/var/run/oamd.status" <<EOF
state up
mac 02:11:22:33:44:55
auth ok
olt_oui 00:13:25
deregistered ${dereg}
oam_lost ${lost}
oam_rx ${orx}
oam_tx ${otx}
oam_dropped 0
oam_unanswered 0
register_tries 1
register_refused 0
los 0
ctc_get_unknown 1
EOF
}

write_hwmon() {
	dir="$1"; name="$2"; temp="$3"; curr="$4"; ptx="$5"; prx="$6"
	mkdir -p "$dir"
	printf '%s\n' "$name" > "$dir/name"
	printf '%s\n' "$temp" > "$dir/temp1_input"
	printf '3270\n' > "$dir/in0_input"
	printf '%s\n' "$curr" > "$dir/curr1_input"
	printf '%s\n' "$ptx" > "$dir/power1_input"
	printf '%s\n' "$prx" > "$dir/power2_input"
}

# Test 1: Missing optional files (epon_trace, hwmon, serdes, epon, oamd.status, epon_status, pon0).
rm -rf "$TMP/empty"
mkdir -p "$TMP/empty"
OUT="$TMP/t1.out"
AB_ROOT="$TMP/empty" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_src)" "missing" "missing epon handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_src)" "missing" "missing serdes handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_status_src)" "missing" "missing epon_status handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" oamd_src)" "missing" "missing oamd.status handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_src)" "missing" "missing hwmon handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_trace_src)" "missing" "missing epon_trace handled"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_timer)" "NA" "missing epon yields rpt_timer=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" pon0_rx_length_errors)" "NA" "missing pon0 yields NA"
assert_not_contains "$OUT" "[delta" "single sample emits no delta block"

# Test 2: Valid 0x036044 bit decoding (RPT_TIMER[21:16], RPT_TIMEOUT[22]) & SerDes extraction.
setup_base
# 0x00050000 => RPT_TIMER=5, RPT_TIMEOUT=0
write_epon_regs "0x00050000"
write_serdes_regs "0x00009880" "0x0001c000" "0x00001403" "0x000051e0"
OUT="$TMP/t2a.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" llid0_w2)" "0x00050000" "0x036044 raw hex extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_timer)" "5" "RPT_TIMER=5 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_timeout)" "0" "RPT_TIMEOUT=0 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_0x090_WSDS_DIG_18)" "0x00009880" "serdes 0x090 extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_0x0a4_WSDS_DIG_1D)" "0x0001c000" "serdes 0x0a4 extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_0x800_SDS_REG0)" "0x00001403" "serdes 0x800 extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_0x808_SDS_REG2)" "0x000051e0" "serdes 0x808 extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_dig18_b11)" "1" "WSDS_DIG_18 bit11 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_dig18_b7)" "1" "WSDS_DIG_18 bit7 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_dig1d_b14)" "1" "WSDS_DIG_1D bit14 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_ipg_13_12)" "0x1" "SDS_REG2[13:12] decoded"

# Bit 31 set + RPT_TIMEOUT=1 + RPT_TIMER=0x2a (42): 0x806a0000
write_epon_regs "0x806a0000"
OUT="$TMP/t2b.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_timer)" "42" "RPT_TIMER=42 with bit31 set"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_timeout)" "1" "RPT_TIMEOUT=1 with bit31 set"

# Test 3: epon_status sysfs preference and debugfs fallback + gn25l95 hwmon selection.
setup_base
write_epon_status "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" 100 200 10 10 0
write_epon_status "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_status" 999 999 99 99 9
write_hwmon "$TMP/env/sys/class/hwmon/hwmon0" "soc_thermal" 45000 0 0 0
write_hwmon "$TMP/env/sys/class/hwmon/hwmon1" "gn25l95" 35500 11200 1650 6
OUT="$TMP/t3a.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_status_src)" "sysfs" "sysfs epon_status preferred"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_rpt0)" "100" "sysfs rpt0 read"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_src)" "hwmon1" "prefers gn25l95 hwmon"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_temp1_input)" "35500" "gn25l95 temp read"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_curr1_input)" "11200" "gn25l95 bias read"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_power1_input)" "1650" "gn25l95 tx power read"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hwmon_power2_input)" "6" "gn25l95 rx power read"

rm -f "$TMP/env/sys/devices/platform/1b040000.pon/epon_status"
OUT="$TMP/t3b.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_status_src)" "debugfs" "debugfs epon_status fallback"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_rpt0)" "999" "debugfs rpt0 read"

# Test 4: Per-interval delta calculation & rpt0/gate0 ratio via mock sleep hook.
setup_base
write_epon_regs "0x00050000"
write_serdes_regs "0x00009000" "0x0001c000" "0x00001403" "0x000051e0"
write_epon_status "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" 5000 10000 100 100 1
write_oamd_status 1 0 100 100
write_pon_counters 10 10 100 1000 500
cat > "$TMP/bin/sleep" <<EOF
#!/bin/sh
printf '110.00 0.00\n' > "$TMP/env/proc/uptime"
cat > "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" <<E2
mode epon
signal_detect 1
rx_sync 1
oam_up 1 loopback 0 data_hold 0 cdr_resets 1
llid 0 valid 1 llid 0x0001 mac 02:aa:bb:cc:dd:01 flows 1
cnt_032e80 disc=0 fec_corr=5 fec_uncorr=1 crc8=2
cnt_032ea8 reg_ack=1 rpt0=5527 gate0=11055 reg_req=1
oam_rx=112 oam_rx_drop=0 oam_tx=111 oam_tx_drop=0 gate_rx=20 reg_done=1 dereg=3 refused=0
E2
cat > "$TMP/env/var/run/oamd.status" <<O2
state up
mac 02:11:22:33:44:55
auth ok
olt_oui 00:13:25
deregistered 3
oam_lost 2
oam_rx 112
oam_tx 111
oam_dropped 0
oam_unanswered 0
register_tries 2
register_refused 0
los 0
ctc_get_unknown 1
O2
printf '14\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_errors"
printf '14\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_length_errors"
printf '175\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_dropped"
printf '1250\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_packets"
printf '700\n' > "$TMP/env/sys/class/net/pon0/statistics/tx_packets"
EOF
chmod 0755 "$TMP/bin/sleep"
OUT="$TMP/t4.out"
PATH="$TMP/bin:$PATH" AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=10 AB_SAMPLES=2 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" mono_dt_s)" "10.00" "monotonic dt computed"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_dereg)" "2" "delta_dereg=2"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_oam_lost)" "2" "delta_oam_lost=2"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_oam_rx)" "12" "delta_oam_rx=12"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_oam_tx)" "11" "delta_oam_tx=11"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_length_errors)" "4" "delta_rx_length_errors=4"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_dropped)" "75" "delta_rx_dropped=75"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_errors)" "4" "delta_rx_errors=4"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_packets)" "250" "delta_rx_packets=250"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_tx_packets)" "200" "delta_tx_packets=200"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rpt0)" "527" "delta_rpt0=527"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_gate0)" "1055" "delta_gate0=1055"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" rpt0_gate0_ratio)" "0.4995" "rpt0/gate0 ratio=0.4995"

# Test 5: Counter reset safety (no negative deltas or bogus ratios).
setup_base
write_epon_status "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" 5000 10000 100 100 5
write_oamd_status 5 4 100 100
write_pon_counters 20 20 500 2000 1000
cat > "$TMP/bin/sleep" <<EOF
#!/bin/sh
printf '110.00 0.00\n' > "$TMP/env/proc/uptime"
cat > "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" <<E2
mode epon
cnt_032ea8 reg_ack=1 rpt0=100 gate0=200 reg_req=1
oam_rx=10 oam_rx_drop=0 oam_tx=10 oam_tx_drop=0 gate_rx=2 reg_done=1 dereg=1 refused=0
E2
cat > "$TMP/env/var/run/oamd.status" <<O2
state up
deregistered 1
oam_lost 0
oam_rx 10
oam_tx 10
O2
printf '2\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_errors"
printf '2\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_length_errors"
printf '50\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_dropped"
printf '100\n' > "$TMP/env/sys/class/net/pon0/statistics/rx_packets"
printf '50\n' > "$TMP/env/sys/class/net/pon0/statistics/tx_packets"
EOF
chmod 0755 "$TMP/bin/sleep"
OUT="$TMP/t5.out"
PATH="$TMP/bin:$PATH" AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=10 AB_SAMPLES=2 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_dereg)" "RESET" "dereg reset yields RESET"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_oam_lost)" "RESET" "oam_lost reset yields RESET"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_oam_rx)" "RESET" "oam_rx reset yields RESET"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_length_errors)" "RESET" "rx_length_errors reset yields RESET"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rx_dropped)" "RESET" "rx_dropped reset yields RESET"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" rpt0_gate0_ratio)" "RESET" "rpt0/gate0 reset yields RESET"

# Test 6: rpt0/gate0 divide-by-zero guard (delta_gate0 == 0).
setup_base
write_epon_status "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" 500 1000 10 10 0
OUT="$TMP/t6.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=2 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_rpt0)" "0" "static rpt0 delta is 0"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_gate0)" "0" "static gate0 delta is 0"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" rpt0_gate0_ratio)" "NA" "divide-by-zero returns NA"

# Test 7: MAC and non-example IPv4/IPv6 redaction; preserve RFC 5737 / RFC 3849 / OUI / regs.
setup_base
write_epon_regs "0x00050000"
write_epon_status "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" 500 1000 10 10 0
write_oamd_status 0 0 10 10
# Build non-example test IPs dynamically from octets/hextets (RFC1918 / ULA / doc-neighbor).
NONEX_V4_A=$(printf '%s.%s.%s.%s' 10 255 0 1)
NONEX_V4_B=$(printf '%s.%s.%s.%s' 192 168 250 2)
NONEX_V6_A=$(printf '%s:%s::1' fd00 1234)
NONEX_V6_B=$(printf '%s:%s::42' 2001 db9)
SYN_MAC_COLON="02:aa:bb:cc:dd:ee"
SYN_MAC_DASH="02-DE-AD-BE-EF-01"
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_trace" <<EOF
event mac=${SYN_MAC_COLON} peer=${NONEX_V4_A}:5060 alt=${SYN_MAC_DASH}
ex1=192.0.2.10 ex2=198.51.100.20 ex3=203.0.113.30
nonex_v4=${NONEX_V4_B} nonex_v6=[${NONEX_V6_A}]:443 alt_v6=${NONEX_V6_B}
ex_v6=2001:db8::1 ex_v6_full=2001:0DB8:0001::cafe oui=00:13:25 time=12:34:56
EOF
OUT="$TMP/t7.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" oamd_mac)" "[REDACTED_MAC]" "oamd_mac redacted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_llid0_mac)" "[REDACTED_MAC]" "epon_llid0_mac redacted"
assert_not_contains "$OUT" "$SYN_MAC_COLON" "colon MAC absent from output"
assert_not_contains "$OUT" "$SYN_MAC_DASH" "dash MAC absent from output"
assert_not_contains "$OUT" "$NONEX_V4_A" "non-example IPv4 A redacted"
assert_not_contains "$OUT" "$NONEX_V4_B" "non-example IPv4 B redacted"
assert_not_contains "$OUT" "$NONEX_V6_A" "non-example IPv6 A redacted"
assert_not_contains "$OUT" "$NONEX_V6_B" "non-example IPv6 B redacted"
assert_contains "$OUT" "192.0.2.10" "RFC 5737 TEST-NET-1 preserved"
assert_contains "$OUT" "198.51.100.20" "RFC 5737 TEST-NET-2 preserved"
assert_contains "$OUT" "203.0.113.30" "RFC 5737 TEST-NET-3 preserved"
assert_contains "$OUT" "2001:db8::1" "RFC 3849 IPv6 preserved"
assert_contains "$OUT" "2001:0DB8:0001::cafe" "RFC 3849 uppercase IPv6 preserved"
assert_contains "$OUT" "00:13:25" "3-byte IEEE OUI preserved"
assert_contains "$OUT" "12:34:56" "HH:MM:SS timestamp preserved"
assert_contains "$OUT" "llid0_w2=0x00050000" "register hex value preserved"

# Test 8: Protected output path rejection (zero writes to /sys, /proc, /dev).
if AB_ROOT="$TMP/empty" AB_OUT="/sys/kernel/debug/gr6011_should_not_write" AB_SAMPLES=1 sh "$SCRIPT" >/dev/null 2>&1; then
	fail "refuses AB_OUT under /sys"
else
	ok "refuses AB_OUT under /sys"
fi
if AB_ROOT="$TMP/empty" AB_OUT="/proc/gr6011_should_not_write" AB_SAMPLES=1 sh "$SCRIPT" >/dev/null 2>&1; then
	fail "refuses AB_OUT under /proc"
else
	ok "refuses AB_OUT under /proc"
fi
if AB_ROOT="$TMP/empty" AB_OUT="/dev/gr6011_should_not_write" AB_SAMPLES=1 sh "$SCRIPT" >/dev/null 2>&1; then
	fail "refuses AB_OUT under /dev"
else
	ok "refuses AB_OUT under /dev"
fi

# Test 9: Invalid args exit nonzero.
if sh "$SCRIPT" --bogus >/dev/null 2>&1; then
	fail "rejects unknown CLI arg"
else
	ok "rejects unknown CLI arg"
fi
if AB_SAMPLES=0 sh "$SCRIPT" >/dev/null 2>&1; then
	fail "rejects AB_SAMPLES=0"
else
	ok "rejects AB_SAMPLES=0"
fi

# Test 10: Static check — script contains no write redirections to /sys, /proc, or /dev.
if sed 's|2>/dev/null||g; s|<AB_ROOT>/||g' "$SCRIPT" | grep -En '>[[:space:]]*["'\'']?/(sys|proc|dev)(/|["'\'']|[[:space:]]|$)'; then
	fail "no write redirections to /sys, /proc, /dev"
else
	ok "no write redirections to /sys, /proc, /dev"
fi

# Test 11: Official rtl9607c EPON decodes and SDS_REG2 SP_SDS_FRC_AN/SP_FRC_IPG.
setup_base
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<EOF
0x036000: 0x000c8000
0x036004: 0x8c040000
0x036014: 0x0001a000
0x036044: 0x00050000
0x036104: 0x8003050a
0x036168: 0xffffff5a
EOF
write_serdes_regs "0x00009880" "0x0001c000" "0x00001403" "0x000062e0"
OUT="$TMP/t11a.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/no-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_asic_timing_adjust1)" "0x8c040000" "0x036004 raw hex extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" cfg_ep_ipg)" "140" "CFG_EP_IPG[31:24]=140 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_tmg)" "4" "RPT_TMG[23:16]=4 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_debug1)" "0x0001a000" "0x036014 raw hex extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" mode0_7fff_handle)" "1" "MODE0_7FFF_HANDLE[16]=1 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" churn_mode)" "1" "CHURN_MODE[15]=1 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" dis_random_delay_en)" "1" "DIS_RANDOM_DELAY_EN[13]=1 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_gate_ana_cnt)" "0x8003050a" "0x036104 raw hex extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" not_force_rpt)" "32771" "NOT_FORCE_RPT[31:16]=32771 with bit31 set"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hidden_gnt_cnt)" "5" "HIDDEN_GNT_CNT[15:8]=5 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" btb_gnt_cnt)" "10" "BTB_GNT_CNT[7:0]=10 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_grant_indacs_data2)" "0xffffff5a" "0x036168 raw hex extracted"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_grant_indacs_data2_6_0)" "90" "0x036168[6:0]=90 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_sp_frc_ipg_13_12)" "0x2" "SDS_REG2 SP_FRC_IPG[13:12]=0x2"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_ipg_13_12)" "0x2" "SDS_REG2 legacy ipg_13_12=0x2"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_sp_sds_frc_an_9_8)" "0x2" "SDS_REG2 SP_SDS_FRC_AN[9:8]=0x2"

# Individual bit checks on 0x036014 and 0x040808 SP_SDS_FRC_AN=0x3.
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<EOF
0x036014: 0x00002000
EOF
write_serdes_regs "0x00009880" "0x0001c000" "0x00001403" "0x000053e0"
OUT="$TMP/t11b.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/no-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" mode0_7fff_handle)" "0" "MODE0_7FFF_HANDLE[16]=0 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" churn_mode)" "0" "CHURN_MODE[15]=0 decoded"
assert_eq "$(get_section_val "$OUT" "[sample 1]" dis_random_delay_en)" "1" "DIS_RANDOM_DELAY_EN[13]=1 isolated"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_sp_frc_ipg_13_12)" "0x1" "SDS_REG2 SP_FRC_IPG[13:12]=0x1"
assert_eq "$(get_section_val "$OUT" "[sample 1]" serdes_reg2_sp_sds_frc_an_9_8)" "0x3" "SDS_REG2 SP_SDS_FRC_AN[9:8]=0x3"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_gate_ana_cnt)" "NA" "partial epon yields NA for 0x036104"
assert_eq "$(get_section_val "$OUT" "[sample 1]" not_force_rpt)" "NA" "partial epon yields NA for not_force_rpt"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_asic_timing_adjust1)" "NA" "partial epon yields NA for 0x036004"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_grant_indacs_data2)" "NA" "partial epon yields NA for 0x036168"

# Missing epon file yields NA for all new EPON decode keys.
rm -f "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon"
OUT="$TMP/t11c.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/no-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_gate_ana_cnt)" "NA" "missing epon yields 0x036104=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" not_force_rpt)" "NA" "missing epon yields not_force_rpt=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" hidden_gnt_cnt)" "NA" "missing epon yields hidden_gnt_cnt=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" btb_gnt_cnt)" "NA" "missing epon yields btb_gnt_cnt=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" epon_grant_indacs_data2_6_0)" "NA" "missing epon yields 0x036168[6:0]=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" cfg_ep_ipg)" "NA" "missing epon yields cfg_ep_ipg=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" rpt_tmg)" "NA" "missing epon yields rpt_tmg=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" mode0_7fff_handle)" "NA" "missing epon yields mode0_7fff_handle=NA"

# Test 12: delta_not_force_rpt increment and counter reset safety.
setup_base
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<EOF
0x036104: 0x000a0201
EOF
cat > "$TMP/bin/sleep" <<EOF
#!/bin/sh
printf '110.00 0.00\n' > "$TMP/env/proc/uptime"
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<E2
0x036104: 0x00190302
E2
EOF
chmod 0755 "$TMP/bin/sleep"
OUT="$TMP/t12a.out"
PATH="$TMP/bin:$PATH" AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=10 AB_SAMPLES=2 AB_ETHTOOL_CMD="$TMP/bin/no-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_not_force_rpt)" "15" "delta_not_force_rpt=15 computed"

cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<EOF
0x036104: 0x01f40201
EOF
cat > "$TMP/bin/sleep" <<EOF
#!/bin/sh
printf '110.00 0.00\n' > "$TMP/env/proc/uptime"
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<E2
0x036104: 0x00030001
E2
EOF
chmod 0755 "$TMP/bin/sleep"
OUT="$TMP/t12b.out"
PATH="$TMP/bin:$PATH" AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=10 AB_SAMPLES=2 AB_ETHTOOL_CMD="$TMP/bin/no-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_not_force_rpt)" "RESET" "not_force_rpt reset yields RESET"

# Test 13: Optional mockable ethtool -S pon0 capture, redaction, missing and error fallbacks.
setup_base
ET_NONEX_IP=$(printf '%s.%s.%s.%s' 10 255 0 9)
ET_SYN_MAC="02:de:ad:be:ef:99"
ET_STATE="$TMP/et_state"
printf '1
' > "$ET_STATE"
cat > "$TMP/bin/mock-ethtool" <<EOF
#!/bin/sh
if [ "\$1" != "-S" ] || [ "\$2" != "pon0" ]; then
	exit 2
fi
n=\$(cat "$ET_STATE")
if [ "\$n" = "1" ]; then
	printf '2\n' > "$ET_STATE"
	cat <<E1
NIC statistics:
     dot1dTpPortInDiscards: 12
     etherStatsDropEvents: 7
     etherStatsCrcAlignErrors: 3
     peer_mac: ${ET_SYN_MAC}
     olt_ip: ${ET_NONEX_IP}
E1
else
	cat <<E2
NIC statistics:
     dot1dTpPortInDiscards: 20
     etherStatsDropEvents: 10
     etherStatsCrcAlignErrors: 1
E2
fi
EOF
chmod 0755 "$TMP/bin/mock-ethtool"
cat > "$TMP/bin/sleep" <<EOF
#!/bin/sh
printf '110.00 0.00\n' > "$TMP/env/proc/uptime"
EOF
chmod 0755 "$TMP/bin/sleep"
OUT="$TMP/t13a.out"
PATH="$TMP/bin:$PATH" AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=10 AB_SAMPLES=2 AB_ETHTOOL_CMD="$TMP/bin/mock-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_src)" "present" "mock ethtool_src=present"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_dot1dTpPortInDiscards)" "12" "ethtool dot1dTpPortInDiscards=12"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_etherStatsDropEvents)" "7" "ethtool etherStatsDropEvents=7"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_etherStatsCrcAlignErrors)" "3" "ethtool etherStatsCrcAlignErrors=3"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_ethtool_dot1dTpPortInDiscards)" "8" "delta dot1dTpPortInDiscards=8"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_ethtool_etherStatsDropEvents)" "3" "delta etherStatsDropEvents=3"
assert_eq "$(get_section_val "$OUT" "[delta 1->2]" delta_ethtool_etherStatsCrcAlignErrors)" "RESET" "etherStatsCrcAlignErrors reset yields RESET"
assert_not_contains "$OUT" "$ET_SYN_MAC" "MAC from ethtool output absent"
assert_not_contains "$OUT" "$ET_NONEX_IP" "non-example IP from ethtool output absent"

# Missing ethtool command fails gracefully.
OUT="$TMP/t13b.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/no-such-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_src)" "missing" "missing ethtool yields ethtool_src=missing"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_dot1dTpPortInDiscards)" "NA" "missing ethtool yields discards=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_etherStatsDropEvents)" "NA" "missing ethtool yields drops=NA"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_etherStatsCrcAlignErrors)" "NA" "missing ethtool yields crc=NA"

# Failing ethtool command (exit 1) fails gracefully.
cat > "$TMP/bin/fail-ethtool" <<'EOF'
#!/bin/sh
exit 1
EOF
chmod 0755 "$TMP/bin/fail-ethtool"
OUT="$TMP/t13c.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/fail-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_src)" "error" "failing ethtool yields ethtool_src=error"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_dot1dTpPortInDiscards)" "NA" "failing ethtool yields discards=NA"

# ethtool returning 0 without target keys yields NA cleanly.
cat > "$TMP/bin/empty-ethtool" <<'EOF'
#!/bin/sh
printf 'NIC statistics:
     rx_packets: 100
'
EOF
chmod 0755 "$TMP/bin/empty-ethtool"
OUT="$TMP/t13d.out"
AB_ROOT="$TMP/env" AB_OUT="$OUT" AB_INTERVAL_S=0 AB_SAMPLES=1 AB_ETHTOOL_CMD="$TMP/bin/empty-ethtool" sh "$SCRIPT"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_src)" "present" "empty ethtool yields ethtool_src=present"
assert_eq "$(get_section_val "$OUT" "[sample 1]" ethtool_dot1dTpPortInDiscards)" "NA" "absent ethtool key yields NA"

printf '\nSUMMARY: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
