#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Strictly read-only A/B monotonic snapshot & first-fail collector for DG-GR6011.
# Reads debugfs/sysfs/proc/var under AB_ROOT (default: /), computes per-interval
# deltas and rpt0/gate0 ratio, and redacts MAC and non-example IPv4/IPv6 addresses.
# NEVER writes to /sys, /proc, or /dev.

set -eu
export LC_ALL=C

usage() {
	cat <<'HELP'
Usage: gr6011_ab_capture.sh [-h|--help]

Strictly read-only monotonic snapshot collector for EPON A/B diagnostics.

Environment overrides (for offline/mock testing or custom paths):
  AB_ROOT        Filesystem root prefix (default: /; empty also means /)
  AB_OUT         Output file path (default: stdout; '-' means stdout)
                 Refuses paths under /sys, /proc, or /dev
  AB_INTERVAL_S  Seconds between samples, 0..86400 (default: 10)
  AB_SAMPLES     Number of samples, 1..86400 (default: 2)
  AB_ETHTOOL_CMD Command/path for optional `ethtool -S pon0` (default: ethtool)

Collected read-only sources (missing optional files are reported as MISSING/NA):
  - <AB_ROOT>/sys/kernel/debug/rtl9603d-pon/epon
      0x036004 (EPON_ASIC_TIMING_ADJUST1): CFG_EP_IPG[31:24], RPT_TMG[23:16]
      0x036014 (EPON_DEBUG1): MODE0_7FFF_HANDLE[16], CHURN_MODE[15],
               DIS_RANDOM_DELAY_EN[13]
      0x036044 (LLID0 W2): RPT_TIMER[21:16], RPT_TIMEOUT[22]
      0x036104 (EPON_GATE_ANA_CNT): NOT_FORCE_RPT[31:16],
               HIDDEN_GNT_CNT[15:8], BTB_GNT_CNT[7:0]
      0x036168 (EPON_GRANT_INDACS_DATA2): raw hex + [6:0]
  - <AB_ROOT>/sys/kernel/debug/rtl9603d-pon/serdes
      0x090 (WSDS_DIG_18), 0x0a4 (WSDS_DIG_1D),
      0x800 (SDS_REG0), 0x808 (SDS_REG2 / 0x040808:
      SP_FRC_IPG[13:12], SP_SDS_FRC_AN[9:8])
  - optional `ethtool -S pon0` (AB_ETHTOOL_CMD override):
      dot1dTpPortInDiscards, etherStatsDropEvents, etherStatsCrcAlignErrors
  - <AB_ROOT>/sys/devices/platform/1b040000.pon/epon_status (preferred)
    or <AB_ROOT>/sys/kernel/debug/rtl9603d-pon/epon_status (fallback)
  - <AB_ROOT>/sys/kernel/debug/rtl9603d-pon/epon_trace (optional)
  - <AB_ROOT>/var/run/oamd.status
  - <AB_ROOT>/sys/class/net/pon0/statistics/
      rx_errors, rx_length_errors, rx_dropped, rx_packets, tx_packets
  - <AB_ROOT>/sys/class/hwmon/hwmon* (prefers name=gn25l95, else hwmon0)
      temp1_input, curr1_input, power1_input, power2_input (and in0_input)
  - <AB_ROOT>/proc/uptime (monotonic timestamp)

All emitted output is auto-redacted for MAC addresses and non-example
IPv4 (outside RFC 5737) / IPv6 (outside RFC 3849) addresses.
HELP
}

die() {
	printf 'ERROR: %s\n' "$1" >&2
	exit 2
}

if [ "$#" -gt 0 ]; then
	case "$1" in
	-h|--help)
		if [ "$#" -ne 1 ]; then
			die "unexpected arguments after $1"
		fi
		usage
		exit 0
		;;
	*)
		die "unknown argument: $1 (see --help)"
		;;
	esac
fi

validate_uint() {
	val="$1"
	max="$2"
	name="$3"
	case "$val" in
	''|*[!0-9]*) die "$name must be a non-negative integer" ;;
	0?*) die "$name must not have leading zeros" ;;
	esac
	[ "${#val}" -le 9 ] || die "$name out of range"
	[ "$val" -le "$max" ] || die "$name must be <= $max"
}

AB_ROOT="${AB_ROOT:-}"
# Normalize root prefix: "/" or "" -> "" so "${ROOT}/sys/..." has no double slash.
case "$AB_ROOT" in
''|'/') ROOT="" ;;
*/) ROOT="${AB_ROOT%/}" ;;
*) ROOT="$AB_ROOT" ;;
esac

AB_OUT="${AB_OUT:-}"
AB_INTERVAL_S="${AB_INTERVAL_S:-10}"
AB_SAMPLES="${AB_SAMPLES:-2}"
AB_ETHTOOL_CMD="${AB_ETHTOOL_CMD:-ethtool}"

validate_uint "$AB_INTERVAL_S" 86400 "AB_INTERVAL_S"
validate_uint "$AB_SAMPLES" 86400 "AB_SAMPLES"
[ "$AB_SAMPLES" -ge 1 ] || die "AB_SAMPLES must be >= 1"

reject_protected_path() {
	p="$1"
	case "$p" in
	/sys|/sys/*|/proc|/proc/*|/dev|/dev/*)
		die "refusing to write to protected path: $p"
		;;
	esac
	dir=$(dirname -- "$p")
	base=$(basename -- "$p")
	if [ -d "$dir" ]; then
		resolved_dir=$(CDPATH='' cd -- "$dir" 2>/dev/null && pwd -P) || die "cannot resolve output directory: $dir"
		case "${resolved_dir}/${base}" in
		/sys|/sys/*|/proc|/proc/*|/dev|/dev/*)
			die "refusing to write to protected path: ${resolved_dir}/${base}"
			;;
		esac
	fi
}

if [ -n "$AB_OUT" ] && [ "$AB_OUT" != "-" ]; then
	reject_protected_path "$AB_OUT"
	if [ -L "$AB_OUT" ]; then
		die "refusing to write through symlink: $AB_OUT"
	fi
fi

# Strictly read-only paths.
EPON_DBG="${ROOT}/sys/kernel/debug/rtl9603d-pon/epon"
SERDES_DBG="${ROOT}/sys/kernel/debug/rtl9603d-pon/serdes"
EPON_STATUS_SYSFS="${ROOT}/sys/devices/platform/1b040000.pon/epon_status"
EPON_STATUS_DBG="${ROOT}/sys/kernel/debug/rtl9603d-pon/epon_status"
EPON_TRACE_DBG="${ROOT}/sys/kernel/debug/rtl9603d-pon/epon_trace"
OAMD_STATUS="${ROOT}/var/run/oamd.status"
PON0_STATS="${ROOT}/sys/class/net/pon0/statistics"
HWMON_BASE="${ROOT}/sys/class/hwmon"
PROC_UPTIME="${ROOT}/proc/uptime"

# Read a single hex register value matching target offset (e.g. 0x036044 or 0x090).
read_hex_reg() {
	file="$1"
	target="$2"
	awk -v want="$target" '
	BEGIN {
		wl = tolower(want)
		sub(/^0x/, "", wl)
		sub(/^0+/, "", wl)
		if (wl == "") wl = "0"
	}
	{
		line = tolower($0)
		if (match(line, /^[[:space:]]*0x[0-9a-f]+[[:space:]]*:[[:space:]]*0x[0-9a-f]+/)) {
			s = substr(line, RSTART, RLENGTH)
			sub(/^[[:space:]]+/, "", s)
			split(s, parts, ":")
			off = parts[1]
			val = parts[2]
			gsub(/[[:space:]]/, "", off)
			gsub(/[[:space:]]/, "", val)
			sub(/^0x/, "", off)
			sub(/^0+/, "", off)
			if (off == "") off = "0"
			if (off == wl) {
				sub(/^0x/, "", val)
				if (length(val) <= 8) {
					while (length(val) < 8) val = "0" val
					print "0x" val
					found = 1
					exit
				}
			}
		}
	}
	END {
		if (!found) exit 1
	}
	' "$file" 2>/dev/null
}

# Validate strict 32-bit hex literal before shell arithmetic.
is_hex32() {
	case "$1" in
	0x[0-9a-fA-F]|0x[0-9a-fA-F][0-9a-fA-F]|0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]|\
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]|\
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]|\
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]|\
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]|\
	0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F])
		return 0
		;;
	*)
		return 1
		;;
	esac
}

# Extract unsigned decimal counter file value, or "NA".
read_uint_file() {
	file="$1"
	if [ -r "$file" ]; then
		val=$(awk 'NR==1 { gsub(/[[:space:]]+/, ""); if ($0 ~ /^[0-9]+$/) print $0; else print "NA"; exit }' "$file" 2>/dev/null) || val="NA"
		[ -n "$val" ] || val="NA"
		printf '%s\n' "$val"
	else
		printf 'NA\n'
	fi
}

# Extract signed integer (e.g. hwmon temp1_input) or "NA".
read_int_file() {
	file="$1"
	if [ -r "$file" ]; then
		val=$(awk 'NR==1 { gsub(/[[:space:]]+/, ""); if ($0 ~ /^-?[0-9]+$/) print $0; else print "NA"; exit }' "$file" 2>/dev/null) || val="NA"
		[ -n "$val" ] || val="NA"
		printf '%s\n' "$val"
	else
		printf 'NA\n'
	fi
}

read_uptime() {
	if [ -r "$PROC_UPTIME" ]; then
		val=$(awk 'NR==1 { if ($1 ~ /^[0-9]+([.][0-9]+)?$/) print $1; else print "NA"; exit }' "$PROC_UPTIME" 2>/dev/null) || val="NA"
		[ -n "$val" ] || val="NA"
		printf '%s\n' "$val"
	else
		printf 'NA\n'
	fi
}

find_hwmon_dir() {
	if [ ! -d "$HWMON_BASE" ]; then
		return 1
	fi
	fallback=""
	for d in "$HWMON_BASE"/hwmon*; do
		[ -d "$d" ] || continue
		if [ -r "$d/name" ]; then
			nm=$(awk 'NR==1 { gsub(/[[:space:]]+/, ""); print $0; exit }' "$d/name" 2>/dev/null) || nm=""
			if [ "$nm" = "gn25l95" ]; then
				printf '%s\n' "$d"
				return 0
			fi
		fi
		if [ -z "$fallback" ] && [ "$(basename -- "$d")" = "hwmon0" ]; then
			fallback="$d"
		fi
	done
	if [ -n "$fallback" ]; then
		printf '%s\n' "$fallback"
		return 0
	fi
	return 1
}

# Compute unsigned delta cur - prev; returns "RESET" if cur < prev, "NA" if missing.
calc_delta() {
	prev="$1"
	cur="$2"
	awk -v p="$prev" -v c="$cur" '
	BEGIN {
		if (p !~ /^[0-9]+$/ || c !~ /^[0-9]+$/) {
			print "NA"
			exit
		}
		if (c + 0 < p + 0) {
			print "RESET"
			exit
		}
		printf "%.0f\n", (c + 0) - (p + 0)
	}
	'
}

# Compute floating-point elapsed time cur - prev (2 decimals), or "NA"/"RESET".
calc_dt() {
	prev="$1"
	cur="$2"
	awk -v p="$prev" -v c="$cur" '
	BEGIN {
		if (p !~ /^[0-9]+([.][0-9]+)?$/ || c !~ /^[0-9]+([.][0-9]+)?$/) {
			print "NA"
			exit
		}
		dt = (c + 0) - (p + 0)
		if (dt < 0) {
			print "RESET"
			exit
		}
		printf "%.2f\n", dt
	}
	'
}

# Compute rpt0/gate0 ratio safely with divide-by-zero and reset guards.
calc_ratio() {
	drpt="$1"
	dgate="$2"
	awk -v r="$drpt" -v g="$dgate" '
	BEGIN {
		if (r == "RESET" || g == "RESET") {
			print "RESET"
			exit
		}
		if (r !~ /^[0-9]+$/ || g !~ /^[0-9]+$/) {
			print "NA"
			exit
		}
		if (g + 0 == 0) {
			print "NA"
			exit
		}
		printf "%.4f\n", (r + 0) / (g + 0)
	}
	'
}

# Redact 6-byte MAC addresses and non-example IPv4 (not RFC 5737) / IPv6 (not RFC 3849).
redact_stream() {
	awk '
	function is_hex_str(s, minl, maxl,    l) {
		l = length(s)
		return (l >= minl && l <= maxl && s ~ /^[0-9A-Fa-f]+$/)
	}
	function hex_val(s,    i, c, v, k) {
		s = tolower(s)
		v = 0
		for (i = 1; i <= length(s); i++) {
			c = substr(s, i, 1)
			k = index("0123456789abcdef", c) - 1
			if (k < 0) return -1
			v = v * 16 + k
		}
		return v
	}
	function is_mac(s,    parts, n, sep, i) {
		if (length(s) != 17) return 0
		sep = substr(s, 3, 1)
		if (sep != ":" && sep != "-") return 0
		if (substr(s, 6, 1) != sep || substr(s, 9, 1) != sep ||
		    substr(s, 12, 1) != sep || substr(s, 15, 1) != sep) return 0
		n = split(s, parts, sep)
		if (n != 6) return 0
		for (i = 1; i <= 6; i++) {
			if (!is_hex_str(parts[i], 2, 2)) return 0
		}
		return 1
	}
	function is_ipv4(s,    parts, n, i, v) {
		n = split(s, parts, ".")
		if (n != 4) return 0
		for (i = 1; i <= 4; i++) {
			if (parts[i] !~ /^[0-9]{1,3}$/) return 0
			v = parts[i] + 0
			if (v < 0 || v > 255) return 0
		}
		return 1
	}
	function is_rfc5737(s,    parts, a, b, c) {
		split(s, parts, ".")
		a = parts[1] + 0
		b = parts[2] + 0
		c = parts[3] + 0
		if (a == 192 && b == 0 && c == 2) return 1
		if (a == 198 && b == 51 && c == 100) return 1
		if (a == 203 && b == 0 && c == 113) return 1
		return 0
	}
	# Returns: 0 = not ipv6, 1 = non-example ipv6 (redact), 2 = RFC 3849 example (preserve)
	function check_ipv6(s,    dcol, left, right, lp, rp, ln, rn, i, total, last, v4_ok, v4_ex, g1, g2) {
		if (index(s, ":::") > 0) return 0
		if (index(s, ":") == 0) return 0
		dcol = index(s, "::")
		if (dcol > 0) {
			left = substr(s, 1, dcol - 1)
			right = substr(s, dcol + 2)
			if (index(right, "::") > 0) return 0
		} else {
			left = s
			right = ""
		}
		ln = 0
		if (left != "") {
			if (substr(left, 1, 1) == ":" || substr(left, length(left), 1) == ":") return 0
			ln = split(left, lp, ":")
		}
		rn = 0
		if (right != "") {
			if (substr(right, 1, 1) == ":" || substr(right, length(right), 1) == ":") return 0
			rn = split(right, rp, ":")
		}
		if (dcol == 0 && ln == 0) return 0
		# Reject trailing single colon when no ::
		if (dcol == 0 && substr(s, length(s), 1) == ":") return 0
		# Reject leading single colon when no ::
		if (dcol == 0 && substr(s, 1, 1) == ":") return 0
		v4_ok = 0
		v4_ex = 1
		total = 0
		for (i = 1; i <= ln; i++) {
			if (dcol == 0 && i == ln && index(lp[i], ".") > 0) {
				if (!is_ipv4(lp[i])) return 0
				v4_ok = 1
				v4_ex = is_rfc5737(lp[i])
				total += 2
			} else {
				if (!is_hex_str(lp[i], 1, 4)) return 0
				total += 1
			}
		}
		for (i = 1; i <= rn; i++) {
			if (i == rn && index(rp[i], ".") > 0) {
				if (!is_ipv4(rp[i])) return 0
				v4_ok = 1
				v4_ex = is_rfc5737(rp[i])
				total += 2
			} else {
				if (!is_hex_str(rp[i], 1, 4)) return 0
				total += 1
			}
		}
		if (dcol > 0) {
			if (total >= 8) return 0
		} else {
			if (total != 8) return 0
		}
		# Require at least 2 colons overall so short tokens like 12:34 are ignored.
		if (gsub(/:/, ":", s) < 2) return 0
		# RFC 3849 is 2001:db8::/32
		if (ln >= 2) {
			g1 = hex_val(lp[1])
			g2 = hex_val(lp[2])
			if (g1 == 8193 && g2 == 3512) {
				if (v4_ok && !v4_ex) return 1
				return 2
			}
		}
		return 1
	}
	function is_hex_ch(c) { return c ~ /[0-9A-Fa-f]/ }
	function is_mac_ch(c) { return c ~ /[0-9A-Fa-f:-]/ }
	function is_v6_ch(c) { return c ~ /[0-9A-Fa-f:.]/ }
	function is_v4_ch(c) { return c ~ /[0-9.]/ }
	function redact_line(line,    out, i, len, ch, sub17, prev, nxt, tok, j, k, cls, trim, trail) {
		out = ""
		i = 1
		len = length(line)
		while (i <= len) {
			# 1. Check 6-byte MAC address
			if (i + 16 <= len) {
				sub17 = substr(line, i, 17)
				prev = (i > 1) ? substr(line, i - 1, 1) : ""
				nxt = (i + 17 <= len) ? substr(line, i + 17, 1) : ""
				if ((prev == "" || !is_mac_ch(prev)) && (nxt == "" || !is_mac_ch(nxt)) && is_mac(sub17)) {
					out = out "[REDACTED_MAC]"
					i += 17
					continue
				}
			}
			ch = substr(line, i, 1)
			prev = (i > 1) ? substr(line, i - 1, 1) : ""
			# 2. Check IPv6 literal starting with hex or ":"
			if ((ch == ":" || is_hex_ch(ch)) && (prev == "" || !is_v6_ch(prev))) {
				j = i
				while (j <= len && is_v6_ch(substr(line, j, 1))) j++
				tok = substr(line, i, j - i)
				if (index(tok, ":") > 0) {
					# Strip trailing single punctuation colon/dot (keep "::")
					trail = ""
					trim = tok
					while (length(trim) > 0) {
						lastc = substr(trim, length(trim), 1)
						if (lastc == ".") {
							trim = substr(trim, 1, length(trim) - 1)
							trail = lastc trail
						} else if (lastc == ":" && (length(trim) < 2 || substr(trim, length(trim) - 1, 1) != ":")) {
							trim = substr(trim, 1, length(trim) - 1)
							trail = lastc trail
						} else {
							break
						}
					}
					cls = check_ipv6(trim)
					if (cls == 1) {
						out = out "[REDACTED_IP]" trail
						i = j
						continue
					} else if (cls == 2) {
						out = out trim trail
						i = j
						continue
					}
				}
			}
			# 3. Check IPv4 literal
			if (ch ~ /[0-9]/ && (prev == "" || !is_v4_ch(prev))) {
				k = i
				while (k <= len && is_v4_ch(substr(line, k, 1))) k++
				tok = substr(line, i, k - i)
				trail = ""
				trim = tok
				while (length(trim) > 0 && substr(trim, length(trim), 1) == ".") {
					trim = substr(trim, 1, length(trim) - 1)
					trail = "." trail
				}
				if (is_ipv4(trim)) {
					if (is_rfc5737(trim)) {
						out = out trim trail
					} else {
						out = out "[REDACTED_IP]" trail
					}
					i = k
					continue
				}
			}
			out = out ch
			i++
		}
		return out
	}
	{ print redact_line($0) }
	'
}

# Parse epon_status key=value and positional lines into shell-safe assignments.
parse_epon_status() {
	file="$1"
	awk '
	BEGIN {
		mode="NA"; sig="NA"; sync="NA"; oam_up="NA"; cdr="NA"
		llid0_v="NA"; llid0_f="NA"; llid0_m="NA"
		fec_c="NA"; fec_u="NA"; crc8="NA"
		rpt0="NA"; gate0="NA"
		orx="NA"; otx="NA"; orxd="NA"; otxd="NA"; dereg="NA"; ref="NA"
	}
	$1 == "mode" && NF >= 2 { mode = $2 }
	$1 == "signal_detect" && NF >= 2 { sig = $2 }
	$1 == "rx_sync" && NF >= 2 { sync = $2 }
	$1 == "oam_up" {
		for (i = 1; i < NF; i += 2) {
			if ($i == "oam_up") oam_up = $(i+1)
			if ($i == "cdr_resets") cdr = $(i+1)
		}
	}
	$1 == "llid" && $2 == "0" {
		for (i = 3; i < NF; i++) {
			if ($i == "valid") llid0_v = $(i+1)
			if ($i == "flows") llid0_f = $(i+1)
			if ($i == "mac") llid0_m = $(i+1)
		}
	}
	{
		for (i = 1; i <= NF; i++) {
			tok = $i
			eq = index(tok, "=")
			if (eq > 0) {
				k = substr(tok, 1, eq - 1)
				v = substr(tok, eq + 1)
				if (k == "fec_corr") fec_c = v
				else if (k == "fec_uncorr") fec_u = v
				else if (k == "crc8") crc8 = v
				else if (k == "rpt0") rpt0 = v
				else if (k == "gate0") gate0 = v
				else if (k == "oam_rx") orx = v
				else if (k == "oam_tx") otx = v
				else if (k == "oam_rx_drop") orxd = v
				else if (k == "oam_tx_drop") otxd = v
				else if (k == "dereg") dereg = v
				else if (k == "refused") ref = v
			}
		}
	}
	END {
		printf "EP_MODE=%s\nEP_SIG=%s\nEP_SYNC=%s\nEP_OAM_UP=%s\nEP_CDR=%s\n", mode, sig, sync, oam_up, cdr
		printf "EP_LLID0_V=%s\nEP_LLID0_F=%s\nEP_LLID0_M=%s\n", llid0_v, llid0_f, llid0_m
		printf "EP_FEC_C=%s\nEP_FEC_U=%s\nEP_CRC8=%s\n", fec_c, fec_u, crc8
		printf "EP_RPT0=%s\nEP_GATE0=%s\n", rpt0, gate0
		printf "EP_ORX=%s\nEP_OTX=%s\nEP_ORXD=%s\nEP_OTXD=%s\nEP_DEREG=%s\nEP_REF=%s\n", orx, otx, orxd, otxd, dereg, ref
	}
	' "$file" 2>/dev/null
}

# Parse /var/run/oamd.status key-value lines safely.
parse_oamd_status() {
	file="$1"
	awk '
	BEGIN {
		st="NA"; auth="NA"; mac="NA"; dereg="NA"; lost="NA"
		orx="NA"; otx="NA"; odrop="NA"; ounans="NA"
		rtries="NA"; rref="NA"; los="NA"; ctc_gu="NA"
	}
	NF >= 2 {
		k = $1; v = $2
		if (k == "state") st = v
		else if (k == "auth") auth = v
		else if (k == "mac") mac = v
		else if (k == "deregistered") dereg = v
		else if (k == "oam_lost") lost = v
		else if (k == "oam_rx") orx = v
		else if (k == "oam_tx") otx = v
		else if (k == "oam_dropped") odrop = v
		else if (k == "oam_unanswered") ounans = v
		else if (k == "register_tries") rtries = v
		else if (k == "register_refused") rref = v
		else if (k == "los") los = v
		else if (k == "ctc_get_unknown") ctc_gu = v
	}
	END {
		printf "OM_STATE=%s\nOM_AUTH=%s\nOM_MAC=%s\nOM_DEREG=%s\nOM_LOST=%s\n", st, auth, mac, dereg, lost
		printf "OM_ORX=%s\nOM_OTX=%s\nOM_ODROP=%s\nOM_OUNANS=%s\n", orx, otx, odrop, ounans
		printf "OM_RTRIES=%s\nOM_RREF=%s\nOM_LOS=%s\nOM_CTC_GU=%s\n", rtries, rref, los, ctc_gu
	}
	' "$file" 2>/dev/null
}

# Assign a single sanitized KEY=VAL line safely without eval.
set_ep_var() {
	k="${1%%=*}"
	v="${1#*=}"
	case "$k" in
	EP_MODE) EP_MODE="$v" ;;
	EP_SIG) EP_SIG="$v" ;;
	EP_SYNC) EP_SYNC="$v" ;;
	EP_OAM_UP) EP_OAM_UP="$v" ;;
	EP_CDR) EP_CDR="$v" ;;
	EP_LLID0_V) EP_LLID0_V="$v" ;;
	EP_LLID0_F) EP_LLID0_F="$v" ;;
	EP_LLID0_M) EP_LLID0_M="$v" ;;
	EP_FEC_C) EP_FEC_C="$v" ;;
	EP_FEC_U) EP_FEC_U="$v" ;;
	EP_CRC8) EP_CRC8="$v" ;;
	EP_RPT0) EP_RPT0="$v" ;;
	EP_GATE0) EP_GATE0="$v" ;;
	EP_ORX) EP_ORX="$v" ;;
	EP_OTX) EP_OTX="$v" ;;
	EP_ORXD) EP_ORXD="$v" ;;
	EP_OTXD) EP_OTXD="$v" ;;
	EP_DEREG) EP_DEREG="$v" ;;
	EP_REF) EP_REF="$v" ;;
	esac
}

set_om_var() {
	k="${1%%=*}"
	v="${1#*=}"
	case "$k" in
	OM_STATE) OM_STATE="$v" ;;
	OM_AUTH) OM_AUTH="$v" ;;
	OM_MAC) OM_MAC="$v" ;;
	OM_DEREG) OM_DEREG="$v" ;;
	OM_LOST) OM_LOST="$v" ;;
	OM_ORX) OM_ORX="$v" ;;
	OM_OTX) OM_OTX="$v" ;;
	OM_ODROP) OM_ODROP="$v" ;;
	OM_OUNANS) OM_OUNANS="$v" ;;
	OM_RTRIES) OM_RTRIES="$v" ;;
	OM_RREF) OM_RREF="$v" ;;
	OM_LOS) OM_LOS="$v" ;;
	OM_CTC_GU) OM_CTC_GU="$v" ;;
	esac
}

# Run optional `ethtool -S pon0` read-only via AB_ETHTOOL_CMD override.
run_ethtool_pon0() {
	if ! _et_bin=$(command -v "$AB_ETHTOOL_CMD" 2>/dev/null) || [ -z "$_et_bin" ]; then
		return 127
	fi
	"$AB_ETHTOOL_CMD" -S pon0 2>/dev/null
}

# Extract selected non-data RMON/MIB counters from `ethtool -S pon0` output.
parse_ethtool_stats() {
	awk '
	BEGIN { disc="NA"; drop="NA"; crc="NA" }
	{
		line = $0
		sub(/^[[:space:]]+/, "", line)
		sub(/[[:space:]]+$/, "", line)
		if (match(line, /^dot1dTpPortInDiscards[[:space:]]*:[[:space:]]*[0-9]+$/)) {
			sub(/^[^:]*:[[:space:]]*/, "", line)
			disc = line
		} else if (match(line, /^etherStatsDropEvents[[:space:]]*:[[:space:]]*[0-9]+$/)) {
			sub(/^[^:]*:[[:space:]]*/, "", line)
			drop = line
		} else if (match(line, /^etherStatsCrcAlignErrors[[:space:]]*:[[:space:]]*[0-9]+$/)) {
			sub(/^[^:]*:[[:space:]]*/, "", line)
			crc = line
		}
	}
	END {
		printf "ET_DISC=%s\nET_DROP=%s\nET_CRC=%s\n", disc, drop, crc
	}
	'
}

set_et_var() {
	k="${1%%=*}"
	v="${1#*=}"
	case "$k" in
	ET_DISC) ET_DISC="$v" ;;
	ET_DROP) ET_DROP="$v" ;;
	ET_CRC) ET_CRC="$v" ;;
	esac
}

collect_all() {
	printf '# gr6011_ab_capture schema=1 samples=%s interval_s=%s\n' "$AB_SAMPLES" "$AB_INTERVAL_S"

	prev_mono="NA"
	prev_dereg_src="none"
	prev_dereg="NA"
	prev_oam_lost="NA"
	prev_oam_src="none"
	prev_oam_rx="NA"
	prev_oam_tx="NA"
	prev_ep_dereg="NA"
	prev_ep_orx="NA"
	prev_ep_otx="NA"
	prev_ep_cdr="NA"
	prev_ep_fec_c="NA"
	prev_ep_fec_u="NA"
	prev_ep_crc8="NA"
	prev_ep_rpt0="NA"
	prev_ep_gate0="NA"
	prev_not_force_rpt="NA"
	prev_rx_err="NA"
	prev_rx_len="NA"
	prev_rx_drop="NA"
	prev_rx_pkt="NA"
	prev_tx_pkt="NA"
	prev_et_disc="NA"
	prev_et_drop="NA"
	prev_et_crc="NA"

	idx=1
	while [ "$idx" -le "$AB_SAMPLES" ]; do
		mono=$(read_uptime)
		printf '\n[sample %s]\n' "$idx"
		printf 'mono_s=%s\n' "$mono"

		# 1. epon debugfs: LLID0 W2 (0x036044) and rtl9607c EPON decodes
		if [ -r "$EPON_DBG" ]; then
			printf 'epon_src=present\n'
			w2=$(read_hex_reg "$EPON_DBG" "0x036044") || w2="NA"
			printf 'llid0_w2_addr=0x036044\n'
			printf 'llid0_w2=%s\n' "$w2"
			if is_hex32 "$w2"; then
				rpt_timer=$(( (w2 >> 16) & 0x3f ))
				rpt_timeout=$(( (w2 >> 22) & 0x1 ))
			else
				rpt_timer="NA"
				rpt_timeout="NA"
			fi
			printf 'rpt_timer=%s\n' "$rpt_timer"
			printf 'rpt_timeout=%s\n' "$rpt_timeout"

			# 0x036004 EPON_ASIC_TIMING_ADJUST1: CFG_EP_IPG[31:24], RPT_TMG[23:16]
			tadj1=$(read_hex_reg "$EPON_DBG" "0x036004") || tadj1="NA"
			printf 'epon_asic_timing_adjust1_addr=0x036004\n'
			printf 'epon_asic_timing_adjust1=%s\n' "$tadj1"
			if is_hex32 "$tadj1"; then
				cfg_ep_ipg=$(( (tadj1 >> 24) & 0xff ))
				rpt_tmg=$(( (tadj1 >> 16) & 0xff ))
			else
				cfg_ep_ipg="NA"
				rpt_tmg="NA"
			fi
			printf 'cfg_ep_ipg=%s\n' "$cfg_ep_ipg"
			printf 'rpt_tmg=%s\n' "$rpt_tmg"

			# 0x036014 EPON_DEBUG1: MODE0_7FFF_HANDLE[16], CHURN_MODE[15], DIS_RANDOM_DELAY_EN[13]
			dbg1=$(read_hex_reg "$EPON_DBG" "0x036014") || dbg1="NA"
			printf 'epon_debug1_addr=0x036014\n'
			printf 'epon_debug1=%s\n' "$dbg1"
			if is_hex32 "$dbg1"; then
				mode0_7fff_handle=$(( (dbg1 >> 16) & 0x1 ))
				churn_mode=$(( (dbg1 >> 15) & 0x1 ))
				dis_random_delay_en=$(( (dbg1 >> 13) & 0x1 ))
			else
				mode0_7fff_handle="NA"
				churn_mode="NA"
				dis_random_delay_en="NA"
			fi
			printf 'mode0_7fff_handle=%s\n' "$mode0_7fff_handle"
			printf 'churn_mode=%s\n' "$churn_mode"
			printf 'dis_random_delay_en=%s\n' "$dis_random_delay_en"

			# 0x036104 EPON_GATE_ANA_CNT: NOT_FORCE_RPT[31:16], HIDDEN_GNT_CNT[15:8], BTB_GNT_CNT[7:0]
			gate_ana=$(read_hex_reg "$EPON_DBG" "0x036104") || gate_ana="NA"
			printf 'epon_gate_ana_cnt_addr=0x036104\n'
			printf 'epon_gate_ana_cnt=%s\n' "$gate_ana"
			if is_hex32 "$gate_ana"; then
				not_force_rpt=$(( (gate_ana >> 16) & 0xffff ))
				hidden_gnt_cnt=$(( (gate_ana >> 8) & 0xff ))
				btb_gnt_cnt=$(( gate_ana & 0xff ))
			else
				not_force_rpt="NA"
				hidden_gnt_cnt="NA"
				btb_gnt_cnt="NA"
			fi
			printf 'not_force_rpt=%s\n' "$not_force_rpt"
			printf 'hidden_gnt_cnt=%s\n' "$hidden_gnt_cnt"
			printf 'btb_gnt_cnt=%s\n' "$btb_gnt_cnt"

			# 0x036168 EPON_GRANT_INDACS_DATA2: raw hex + [6:0]
			gind2=$(read_hex_reg "$EPON_DBG" "0x036168") || gind2="NA"
			printf 'epon_grant_indacs_data2_addr=0x036168\n'
			printf 'epon_grant_indacs_data2=%s\n' "$gind2"
			if is_hex32 "$gind2"; then
				gind2_6_0=$(( gind2 & 0x7f ))
			else
				gind2_6_0="NA"
			fi
			printf 'epon_grant_indacs_data2_6_0=%s\n' "$gind2_6_0"
		else
			printf 'epon_src=missing\n'
			printf 'llid0_w2_addr=0x036044\n'
			printf 'llid0_w2=NA\n'
			printf 'rpt_timer=NA\n'
			printf 'rpt_timeout=NA\n'
			printf 'epon_asic_timing_adjust1_addr=0x036004\n'
			printf 'epon_asic_timing_adjust1=NA\n'
			printf 'cfg_ep_ipg=NA\n'
			printf 'rpt_tmg=NA\n'
			printf 'epon_debug1_addr=0x036014\n'
			printf 'epon_debug1=NA\n'
			printf 'mode0_7fff_handle=NA\n'
			printf 'churn_mode=NA\n'
			printf 'dis_random_delay_en=NA\n'
			printf 'epon_gate_ana_cnt_addr=0x036104\n'
			printf 'epon_gate_ana_cnt=NA\n'
			not_force_rpt="NA"
			printf 'not_force_rpt=NA\n'
			printf 'hidden_gnt_cnt=NA\n'
			printf 'btb_gnt_cnt=NA\n'
			printf 'epon_grant_indacs_data2_addr=0x036168\n'
			printf 'epon_grant_indacs_data2=NA\n'
			printf 'epon_grant_indacs_data2_6_0=NA\n'
		fi

		# 2. serdes debugfs: 0x090, 0x0a4, 0x800, 0x808 (0x040808 SDS_REG2: SP_FRC_IPG[13:12], SP_SDS_FRC_AN[9:8])
		if [ -r "$SERDES_DBG" ]; then
			printf 'serdes_src=present\n'
			s090=$(read_hex_reg "$SERDES_DBG" "0x090") || s090="NA"
			s0a4=$(read_hex_reg "$SERDES_DBG" "0x0a4") || s0a4="NA"
			s800=$(read_hex_reg "$SERDES_DBG" "0x800") || s800="NA"
			s808=$(read_hex_reg "$SERDES_DBG" "0x808") || s808="NA"
			printf 'serdes_0x090_WSDS_DIG_18=%s\n' "$s090"
			printf 'serdes_0x0a4_WSDS_DIG_1D=%s\n' "$s0a4"
			printf 'serdes_0x800_SDS_REG0=%s\n' "$s800"
			printf 'serdes_0x808_SDS_REG2=%s\n' "$s808"
			if is_hex32 "$s090"; then
				printf 'serdes_dig18_b11=%s\n' "$(( (s090 >> 11) & 1 ))"
				printf 'serdes_dig18_b7=%s\n' "$(( (s090 >> 7) & 1 ))"
			fi
			if is_hex32 "$s0a4"; then
				printf 'serdes_dig1d_b14=%s\n' "$(( (s0a4 >> 14) & 1 ))"
			fi
			if is_hex32 "$s800"; then
				printf 'serdes_reg0_b12=%s\n' "$(( (s800 >> 12) & 1 ))"
				printf 'serdes_reg0_b10=%s\n' "$(( (s800 >> 10) & 1 ))"
				printf 'serdes_reg0_b4=%s\n' "$(( (s800 >> 4) & 1 ))"
				printf 'serdes_reg0_b0=%s\n' "$(( s800 & 1 ))"
			fi
			if is_hex32 "$s808"; then
				printf 'serdes_reg2_b14=%s\n' "$(( (s808 >> 14) & 1 ))"
				printf 'serdes_reg2_ipg_13_12=0x%x\n' "$(( (s808 >> 12) & 0x3 ))"
				printf 'serdes_reg2_sp_frc_ipg_13_12=0x%x\n' "$(( (s808 >> 12) & 0x3 ))"
				printf 'serdes_reg2_sp_sds_frc_an_9_8=0x%x\n' "$(( (s808 >> 8) & 0x3 ))"
			fi
		else
			printf 'serdes_src=missing\n'
			printf 'serdes_0x090_WSDS_DIG_18=NA\n'
			printf 'serdes_0x0a4_WSDS_DIG_1D=NA\n'
			printf 'serdes_0x800_SDS_REG0=NA\n'
			printf 'serdes_0x808_SDS_REG2=NA\n'
		fi

		# 3. epon_status: sysfs preferred, debugfs fallback
		EP_MODE="NA"; EP_SIG="NA"; EP_SYNC="NA"; EP_OAM_UP="NA"; EP_CDR="NA"
		EP_LLID0_V="NA"; EP_LLID0_F="NA"; EP_LLID0_M="NA"
		EP_FEC_C="NA"; EP_FEC_U="NA"; EP_CRC8="NA"
		EP_RPT0="NA"; EP_GATE0="NA"
		EP_ORX="NA"; EP_OTX="NA"; EP_ORXD="NA"; EP_OTXD="NA"; EP_DEREG="NA"; EP_REF="NA"
		ep_src="missing"
		ep_path=""
		if [ -r "$EPON_STATUS_SYSFS" ]; then
			ep_src="sysfs"
			ep_path="$EPON_STATUS_SYSFS"
		elif [ -r "$EPON_STATUS_DBG" ]; then
			ep_src="debugfs"
			ep_path="$EPON_STATUS_DBG"
		fi
		printf 'epon_status_src=%s\n' "$ep_src"
		if [ -n "$ep_path" ]; then
			ep_parsed=$(parse_epon_status "$ep_path") || ep_parsed=""
			if [ -n "$ep_parsed" ]; then
				old_ifs="$IFS"
				IFS='
'
				for line in $ep_parsed; do
					set_ep_var "$line"
				done
				IFS="$old_ifs"
			fi
		fi
		printf 'epon_mode=%s\n' "$EP_MODE"
		printf 'epon_signal_detect=%s\n' "$EP_SIG"
		printf 'epon_rx_sync=%s\n' "$EP_SYNC"
		printf 'epon_oam_up=%s\n' "$EP_OAM_UP"
		printf 'epon_cdr_resets=%s\n' "$EP_CDR"
		printf 'epon_llid0_valid=%s\n' "$EP_LLID0_V"
		printf 'epon_llid0_flows=%s\n' "$EP_LLID0_F"
		printf 'epon_llid0_mac=%s\n' "$EP_LLID0_M"
		printf 'epon_fec_corr=%s\n' "$EP_FEC_C"
		printf 'epon_fec_uncorr=%s\n' "$EP_FEC_U"
		printf 'epon_crc8=%s\n' "$EP_CRC8"
		printf 'epon_rpt0=%s\n' "$EP_RPT0"
		printf 'epon_gate0=%s\n' "$EP_GATE0"
		printf 'epon_oam_rx=%s\n' "$EP_ORX"
		printf 'epon_oam_tx=%s\n' "$EP_OTX"
		printf 'epon_oam_rx_drop=%s\n' "$EP_ORXD"
		printf 'epon_oam_tx_drop=%s\n' "$EP_OTXD"
		printf 'epon_dereg=%s\n' "$EP_DEREG"
		printf 'epon_refused=%s\n' "$EP_REF"

		# 4. /var/run/oamd.status
		OM_STATE="NA"; OM_AUTH="NA"; OM_MAC="NA"; OM_DEREG="NA"; OM_LOST="NA"
		OM_ORX="NA"; OM_OTX="NA"; OM_ODROP="NA"; OM_OUNANS="NA"
		OM_RTRIES="NA"; OM_RREF="NA"; OM_LOS="NA"; OM_CTC_GU="NA"
		if [ -r "$OAMD_STATUS" ]; then
			printf 'oamd_src=present\n'
			om_parsed=$(parse_oamd_status "$OAMD_STATUS") || om_parsed=""
			if [ -n "$om_parsed" ]; then
				old_ifs="$IFS"
				IFS='
'
				for line in $om_parsed; do
					set_om_var "$line"
				done
				IFS="$old_ifs"
			fi
		else
			printf 'oamd_src=missing\n'
		fi
		printf 'oamd_state=%s\n' "$OM_STATE"
		printf 'oamd_auth=%s\n' "$OM_AUTH"
		printf 'oamd_mac=%s\n' "$OM_MAC"
		printf 'oamd_dereg=%s\n' "$OM_DEREG"
		printf 'oamd_oam_lost=%s\n' "$OM_LOST"
		printf 'oamd_oam_rx=%s\n' "$OM_ORX"
		printf 'oamd_oam_tx=%s\n' "$OM_OTX"
		printf 'oamd_oam_dropped=%s\n' "$OM_ODROP"
		printf 'oamd_oam_unanswered=%s\n' "$OM_OUNANS"
		printf 'oamd_register_tries=%s\n' "$OM_RTRIES"
		printf 'oamd_register_refused=%s\n' "$OM_RREF"
		printf 'oamd_los=%s\n' "$OM_LOS"
		printf 'oamd_ctc_get_unknown=%s\n' "$OM_CTC_GU"

		# 5. pon0 netdev counters
		rx_err=$(read_uint_file "${PON0_STATS}/rx_errors")
		rx_len=$(read_uint_file "${PON0_STATS}/rx_length_errors")
		rx_drop=$(read_uint_file "${PON0_STATS}/rx_dropped")
		rx_pkt=$(read_uint_file "${PON0_STATS}/rx_packets")
		tx_pkt=$(read_uint_file "${PON0_STATS}/tx_packets")
		printf 'pon0_rx_errors=%s\n' "$rx_err"
		printf 'pon0_rx_length_errors=%s\n' "$rx_len"
		printf 'pon0_rx_dropped=%s\n' "$rx_drop"
		printf 'pon0_rx_packets=%s\n' "$rx_pkt"
		printf 'pon0_tx_packets=%s\n' "$tx_pkt"

		# 6. BOSA hwmon temp/bias/tx/rx (optional)
		if hw_dir=$(find_hwmon_dir); then
			hw_name="NA"
			if [ -r "$hw_dir/name" ]; then
				hw_name=$(awk 'NR==1 { gsub(/[[:space:]]+/, ""); print $0; exit }' "$hw_dir/name" 2>/dev/null) || hw_name="NA"
				[ -n "$hw_name" ] || hw_name="NA"
			fi
			printf 'hwmon_src=%s\n' "$(basename -- "$hw_dir")"
			printf 'hwmon_name=%s\n' "$hw_name"
			printf 'hwmon_temp1_input=%s\n' "$(read_int_file "$hw_dir/temp1_input")"
			printf 'hwmon_in0_input=%s\n' "$(read_uint_file "$hw_dir/in0_input")"
			printf 'hwmon_curr1_input=%s\n' "$(read_uint_file "$hw_dir/curr1_input")"
			printf 'hwmon_power1_input=%s\n' "$(read_uint_file "$hw_dir/power1_input")"
			printf 'hwmon_power2_input=%s\n' "$(read_uint_file "$hw_dir/power2_input")"
		else
			printf 'hwmon_src=missing\n'
			printf 'hwmon_name=NA\n'
			printf 'hwmon_temp1_input=NA\n'
			printf 'hwmon_in0_input=NA\n'
			printf 'hwmon_curr1_input=NA\n'
			printf 'hwmon_power1_input=NA\n'
			printf 'hwmon_power2_input=NA\n'
		fi

		# 7. epon_trace (optional)
		if [ -r "$EPON_TRACE_DBG" ]; then
			printf 'epon_trace_src=present\n'
			printf 'epon_trace_begin=1\n'
			awk '{ print "trace: " $0 }' "$EPON_TRACE_DBG" 2>/dev/null || true
			printf 'epon_trace_end=1\n'
		else
			printf 'epon_trace_src=missing\n'
		fi

		# 8. optional ethtool -S pon0 (AB_ETHTOOL_CMD override)
		ET_DISC="NA"; ET_DROP="NA"; ET_CRC="NA"
		et_rc=0
		et_raw=$(run_ethtool_pon0) || et_rc=$?
		if [ "$et_rc" -eq 0 ]; then
			printf 'ethtool_src=present\n'
			et_parsed=$(printf '%s\n' "$et_raw" | redact_stream | parse_ethtool_stats) || et_parsed=""
			if [ -n "$et_parsed" ]; then
				old_ifs="$IFS"
				IFS='
'
				for line in $et_parsed; do
					set_et_var "$line"
				done
				IFS="$old_ifs"
			fi
		elif [ "$et_rc" -eq 127 ]; then
			printf 'ethtool_src=missing\n'
		else
			printf 'ethtool_src=error\n'
		fi
		printf 'ethtool_dot1dTpPortInDiscards=%s\n' "$ET_DISC"
		printf 'ethtool_etherStatsDropEvents=%s\n' "$ET_DROP"
		printf 'ethtool_etherStatsCrcAlignErrors=%s\n' "$ET_CRC"

		# Choose preferred source for unified dereg and oam_rx/tx deltas.
		case "$OM_DEREG" in
		*[!0-9]*|'') dereg_src="epon"; cur_dereg="$EP_DEREG" ;;
		*) dereg_src="oamd"; cur_dereg="$OM_DEREG" ;;
		esac
		case "${OM_ORX}:${OM_OTX}" in
		*[!0-9:]*|:|*:) oam_src="epon"; cur_oam_rx="$EP_ORX"; cur_oam_tx="$EP_OTX" ;;
		*) oam_src="oamd"; cur_oam_rx="$OM_ORX"; cur_oam_tx="$OM_OTX" ;;
		esac

		# Emit per-interval delta after sample 1.
		if [ "$idx" -gt 1 ]; then
			prev_i=$((idx - 1))
			printf '\n[delta %s->%s]\n' "$prev_i" "$idx"
			printf 'mono_dt_s=%s\n' "$(calc_dt "$prev_mono" "$mono")"
			if [ "$prev_dereg_src" != "$dereg_src" ]; then
				d_dereg="RESET"
			else
				d_dereg=$(calc_delta "$prev_dereg" "$cur_dereg")
			fi
			if [ "$prev_oam_src" != "$oam_src" ]; then
				d_orx="RESET"
				d_otx="RESET"
			else
				d_orx=$(calc_delta "$prev_oam_rx" "$cur_oam_rx")
				d_otx=$(calc_delta "$prev_oam_tx" "$cur_oam_tx")
			fi
			d_rpt=$(calc_delta "$prev_ep_rpt0" "$EP_RPT0")
			d_gate=$(calc_delta "$prev_ep_gate0" "$EP_GATE0")
			printf 'dereg_src=%s\n' "$dereg_src"
			printf 'delta_dereg=%s\n' "$d_dereg"
			printf 'delta_oam_lost=%s\n' "$(calc_delta "$prev_oam_lost" "$OM_LOST")"
			printf 'oam_src=%s\n' "$oam_src"
			printf 'delta_oam_rx=%s\n' "$d_orx"
			printf 'delta_oam_tx=%s\n' "$d_otx"
			printf 'delta_rx_errors=%s\n' "$(calc_delta "$prev_rx_err" "$rx_err")"
			printf 'delta_rx_length_errors=%s\n' "$(calc_delta "$prev_rx_len" "$rx_len")"
			printf 'delta_rx_dropped=%s\n' "$(calc_delta "$prev_rx_drop" "$rx_drop")"
			printf 'delta_rx_packets=%s\n' "$(calc_delta "$prev_rx_pkt" "$rx_pkt")"
			printf 'delta_tx_packets=%s\n' "$(calc_delta "$prev_tx_pkt" "$tx_pkt")"
			printf 'delta_epon_dereg=%s\n' "$(calc_delta "$prev_ep_dereg" "$EP_DEREG")"
			printf 'delta_epon_oam_rx=%s\n' "$(calc_delta "$prev_ep_orx" "$EP_ORX")"
			printf 'delta_epon_oam_tx=%s\n' "$(calc_delta "$prev_ep_otx" "$EP_OTX")"
			printf 'delta_cdr_resets=%s\n' "$(calc_delta "$prev_ep_cdr" "$EP_CDR")"
			printf 'delta_fec_corr=%s\n' "$(calc_delta "$prev_ep_fec_c" "$EP_FEC_C")"
			printf 'delta_fec_uncorr=%s\n' "$(calc_delta "$prev_ep_fec_u" "$EP_FEC_U")"
			printf 'delta_crc8=%s\n' "$(calc_delta "$prev_ep_crc8" "$EP_CRC8")"
			printf 'delta_rpt0=%s\n' "$d_rpt"
			printf 'delta_gate0=%s\n' "$d_gate"
			printf 'rpt0_gate0_ratio=%s\n' "$(calc_ratio "$d_rpt" "$d_gate")"
			printf 'delta_not_force_rpt=%s\n' "$(calc_delta "$prev_not_force_rpt" "$not_force_rpt")"
			printf 'delta_ethtool_dot1dTpPortInDiscards=%s\n' "$(calc_delta "$prev_et_disc" "$ET_DISC")"
			printf 'delta_ethtool_etherStatsDropEvents=%s\n' "$(calc_delta "$prev_et_drop" "$ET_DROP")"
			printf 'delta_ethtool_etherStatsCrcAlignErrors=%s\n' "$(calc_delta "$prev_et_crc" "$ET_CRC")"
		fi

		prev_mono="$mono"
		prev_dereg_src="$dereg_src"
		prev_dereg="$cur_dereg"
		prev_oam_lost="$OM_LOST"
		prev_oam_src="$oam_src"
		prev_oam_rx="$cur_oam_rx"
		prev_oam_tx="$cur_oam_tx"
		prev_ep_dereg="$EP_DEREG"
		prev_ep_orx="$EP_ORX"
		prev_ep_otx="$EP_OTX"
		prev_ep_cdr="$EP_CDR"
		prev_ep_fec_c="$EP_FEC_C"
		prev_ep_fec_u="$EP_FEC_U"
		prev_ep_crc8="$EP_CRC8"
		prev_ep_rpt0="$EP_RPT0"
		prev_ep_gate0="$EP_GATE0"
		prev_not_force_rpt="$not_force_rpt"
		prev_rx_err="$rx_err"
		prev_rx_len="$rx_len"
		prev_rx_drop="$rx_drop"
		prev_rx_pkt="$rx_pkt"
		prev_tx_pkt="$tx_pkt"
		prev_et_disc="$ET_DISC"
		prev_et_drop="$ET_DROP"
		prev_et_crc="$ET_CRC"

		if [ "$idx" -lt "$AB_SAMPLES" ] && [ "$AB_INTERVAL_S" -gt 0 ]; then
			sleep "$AB_INTERVAL_S"
		fi
		idx=$((idx + 1))
	done
}

if [ -n "$AB_OUT" ] && [ "$AB_OUT" != "-" ]; then
	collect_all | redact_stream > "$AB_OUT"
else
	collect_all | redact_stream
fi
