#!/bin/sh
# Unit tests for hl-mc RTL9603CVD ASIC L2 bypass UCI defaults and boot tuning.
# Exercises 99-gr6011 and gr6011-tune offline using a temp root and mocked
# uci / sysctl / ip / logger commands (never touches host /etc or hardware).
set -eu

REPO_ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
UCI_DEFAULTS="${REPO_ROOT}/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
TUNE_SCRIPT="${REPO_ROOT}/openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-tune"

FAILS=0
PASSES=0
WORK_DIR=$(mktemp -d "${TMPDIR:-/tmp}/test_mc_uci.XXXXXX")
trap 'rm -rf "$WORK_DIR"' EXIT INT TERM

fail() {
	printf 'FAIL: %s\n' "$1" >&2
	FAILS=$((FAILS + 1))
}

pass() {
	printf 'PASS: %s\n' "$1"
	PASSES=$((PASSES + 1))
}

assert_eq() {
	_desc="$1"
	_want="$2"
	_got="$3"
	if [ "$_want" = "$_got" ]; then
		pass "$_desc"
	else
		fail "$_desc (want='$_want', got='$_got')"
	fi
}

assert_contains() {
	_desc="$1"
	_file="$2"
	_needle="$3"
	if [ -f "$_file" ] && grep -qF -- "$_needle" "$_file"; then
		pass "$_desc"
	else
		fail "$_desc (missing '$_needle' in $_file)"
	fi
}

assert_not_contains() {
	_desc="$1"
	_file="$2"
	_needle="$3"
	if [ ! -f "$_file" ] || ! grep -qF -- "$_needle" "$_file"; then
		pass "$_desc"
	else
		fail "$_desc (unexpected '$_needle' in $_file)"
	fi
}

# Create mock binaries in $WORK_DIR/bin.
make_mocks() {
	_bin="${WORK_DIR}/bin"
	mkdir -p "$_bin"

	cat > "${_bin}/uci" <<'EOF_UCI'
#!/bin/sh
set -eu
QUIET=0
while [ "$#" -gt 0 ]; do
	case "$1" in
	-q) QUIET=1; shift ;;
	-*) shift ;;
	*) break ;;
	esac
done

STORE="${MOCK_UCI_DIR}"
mkdir -p "$STORE"

_strip_quotes() {
	_v="$1"
	case "$_v" in
	\'*\') _v="${_v#\'}" ; _v="${_v%\'}" ;;
	\"*\") _v="${_v#\"}" ; _v="${_v%\"}" ;;
	esac
	printf '%s' "$_v"
}

_resolve_sec() {
	_cfg="$1"
	_sec="$2"
	_file="${STORE}/${_cfg}"
	case "$_sec" in
	@*\[*\])
		_want_type="${_sec#@}"
		_want_type="${_want_type%\[*}"
		_want_idx="${_sec#*\[}"
		_want_idx="${_want_idx%\]}"
		[ -f "$_file" ] || return 1
		awk -F '\t' -v t="$_want_type" -v idx="$_want_idx" '
			$1 == "S" && $3 == t {
				if (c == idx) { print $2; found = 1; exit }
				c++
			}
			END { if (!found) exit 1 }
		' "$_file"
		;;
	*)
		printf '%s' "$_sec"
		;;
	esac
}

_cmd_get() {
	_spec="$1"
	_cfg="${_spec%%.*}"
	_rest="${_spec#*.}"
	_sec="${_rest%%.*}"
	_opt=""
	case "$_rest" in
	*.*) _opt="${_rest#*.}" ;;
	esac
	_file="${STORE}/${_cfg}"
	[ -f "$_file" ] || { [ "$QUIET" -eq 1 ] || echo "uci: Entry not found" >&2; return 1; }
	_rsec=$(_resolve_sec "$_cfg" "$_sec") || { [ "$QUIET" -eq 1 ] || echo "uci: Entry not found" >&2; return 1; }
	if [ -z "$_opt" ]; then
		awk -F '\t' -v s="$_rsec" '$1 == "S" && $2 == s { print $3; found = 1; exit } END { if (!found) exit 1 }' "$_file"
	else
		awk -F '\t' -v s="$_rsec" -v o="$_opt" '
			$1 == "O" && $2 == s && $3 == o { val = $4; found = 1 }
			$1 == "L" && $2 == s && $3 == o {
				if (lfound) lval = lval " " $4
				else { lval = $4; lfound = 1 }
			}
			END {
				if (lfound) print lval
				else if (found) print val
				else exit 1
			}
		' "$_file"
	fi
}

_cmd_set() {
	_expr="$1"
	_lhs="${_expr%%=*}"
	_rhs=$(_strip_quotes "${_expr#*=}")
	_cfg="${_lhs%%.*}"
	_rest="${_lhs#*.}"
	_sec="${_rest%%.*}"
	_file="${STORE}/${_cfg}"
	[ -f "$_file" ] || : > "$_file"
	_rsec=$(_resolve_sec "$_cfg" "$_sec") || _rsec="$_sec"
	case "$_rest" in
	*.*)
		_opt="${_rest#*.}"
		_tmp="${_file}.tmp"
		awk -F '\t' -v s="$_rsec" -v o="$_opt" '!(($1 == "O" || $1 == "L") && $2 == s && $3 == o)' "$_file" > "$_tmp"
		printf 'O\t%s\t%s\t%s\n' "$_rsec" "$_opt" "$_rhs" >> "$_tmp"
		mv "$_tmp" "$_file"
		;;
	*)
		_tmp="${_file}.tmp"
		awk -F '\t' -v s="$_rsec" '!($1 == "S" && $2 == s)' "$_file" > "$_tmp"
		printf 'S\t%s\t%s\n' "$_rsec" "$_rhs" >> "$_tmp"
		mv "$_tmp" "$_file"
		;;
	esac
}

_cmd_add_list() {
	_expr="$1"
	_lhs="${_expr%%=*}"
	_rhs=$(_strip_quotes "${_expr#*=}")
	_cfg="${_lhs%%.*}"
	_rest="${_lhs#*.}"
	_sec="${_rest%%.*}"
	_opt="${_rest#*.}"
	_file="${STORE}/${_cfg}"
	[ -f "$_file" ] || : > "$_file"
	_rsec=$(_resolve_sec "$_cfg" "$_sec") || _rsec="$_sec"
	printf 'L\t%s\t%s\t%s\n' "$_rsec" "$_opt" "$_rhs" >> "$_file"
}

_cmd_delete() {
	_spec="$1"
	_cfg="${_spec%%.*}"
	_rest="${_spec#*.}"
	_sec="${_rest%%.*}"
	_file="${STORE}/${_cfg}"
	[ -f "$_file" ] || return 0
	_rsec=$(_resolve_sec "$_cfg" "$_sec") || return 0
	_tmp="${_file}.tmp"
	case "$_rest" in
	*.*)
		_opt="${_rest#*.}"
		awk -F '\t' -v s="$_rsec" -v o="$_opt" '!(($1 == "O" || $1 == "L") && $2 == s && $3 == o)' "$_file" > "$_tmp"
		;;
	*)
		awk -F '\t' -v s="$_rsec" '$2 != s' "$_file" > "$_tmp"
		;;
	esac
	mv "$_tmp" "$_file"
}

_cmd_show() {
	_cfg="${1:-}"
	_file="${STORE}/${_cfg}"
	[ -f "$_file" ] || return 0
	awk -F '\t' -v cfg="$_cfg" '
		$1 == "S" {
			sec = $2
			if (!(sec in seen)) { seen[sec] = 1; order[++n] = sec }
			stype[sec] = $3
		}
		$1 == "O" {
			sec = $2
			if (!(sec in seen)) { seen[sec] = 1; order[++n] = sec }
			opt_key = sec "\034" $3
			if (!(opt_key in opt_seen)) { opt_seen[opt_key] = 1; opt_list[sec, ++opt_n[sec]] = $3 }
			opt_val[opt_key] = $4
		}
		$1 == "L" {
			sec = $2
			if (!(sec in seen)) { seen[sec] = 1; order[++n] = sec }
			opt_key = sec "\034" $3
			if (!(opt_key in opt_seen)) { opt_seen[opt_key] = 1; opt_list[sec, ++opt_n[sec]] = $3 }
			val = sprintf("'\''%s'\''", $4)
			if (opt_key in opt_val) opt_val[opt_key] = opt_val[opt_key] " " val
			else opt_val[opt_key] = val
		}
		END {
			for (i = 1; i <= n; i++) {
				s = order[i]
				if (s in stype) printf "%s.%s=%s\n", cfg, s, stype[s]
				for (j = 1; j <= opt_n[s]; j++) {
					o = opt_list[s, j]
					k = s "\034" o
					if (opt_val[k] ~ /^'\''/) printf "%s.%s.%s=%s\n", cfg, s, o, opt_val[k]
					else printf "%s.%s.%s='\''%s'\''\n", cfg, s, o, opt_val[k]
				}
			}
		}
	' "$_file"
}

_dispatch() {
	_sub="$1"
	shift
	case "$_sub" in
	get) _cmd_get "$@" ;;
	set) _cmd_set "$@" ;;
	add_list) _cmd_add_list "$@" ;;
	delete) _cmd_delete "$@" ;;
	show) _cmd_show "$@" ;;
	commit)
		_c="${1:-}"
		if [ -n "$_c" ] && [ -n "${GR6011_ROOT:-}" ]; then
			mkdir -p "${GR6011_ROOT}/etc/config"
			: > "${GR6011_ROOT}/etc/config/${_c}"
		fi
		return 0
		;;
	batch)
		while IFS= read -r _line; do
			# Trim leading tabs/spaces.
			_line=$(printf '%s' "$_line" | sed 's/^[[:space:]]*//')
			[ -z "$_line" ] && continue
			_bcmd="${_line%% *}"
			case "$_line" in
			*" "*) _barg="${_line#* }" ;;
			*) _barg="" ;;
			esac
			if [ -n "$_barg" ]; then
				_dispatch "$_bcmd" "$_barg" || return 1
			else
				_dispatch "$_bcmd" || return 1
			fi
		done
		;;
	*) return 1 ;;
	esac
}

_dispatch "$@"
EOF_UCI
	chmod 0755 "${_bin}/uci"

	cat > "${_bin}/sysctl" <<'EOF_SYSCTL'
#!/bin/sh
printf 'sysctl %s\n' "$*" >> "${MOCK_LOG}"
exit 0
EOF_SYSCTL
	chmod 0755 "${_bin}/sysctl"

	cat > "${_bin}/ip" <<'EOF_IP'
#!/bin/sh
printf 'ip %s\n' "$*" >> "${MOCK_LOG}"
exit 0
EOF_IP
	chmod 0755 "${_bin}/ip"

	cat > "${_bin}/logger" <<'EOF_LOG'
#!/bin/sh
printf 'logger %s\n' "$*" >> "${MOCK_LOG}"
exit 0
EOF_LOG
	chmod 0755 "${_bin}/logger"
}

# Prepare an isolated sandbox root mimicking OpenWrt first boot.
setup_sandbox() {
	_name="$1"
	_edition="$2"
	SB="${WORK_DIR}/${_name}"
	rm -rf "$SB"
	mkdir -p "${SB}/lib/functions" "${SB}/etc/config" "${SB}/etc/sysctl.d" \
		"${SB}/sys/class/net/lan1" "${SB}/sys/class/net/br-lan" \
		"${SB}/sys/class/net/pon0" "${SB}/uci"
	: > "${SB}/calls.log"

	cat > "${SB}/lib/functions.sh" <<'EOF_FN'
board_name() {
	printf 'digisol,dg-gr6011'
}
EOF_FN

	cat > "${SB}/lib/functions/system.sh" <<'EOF_SYS'
macaddr_add() {
	_m="$1"
	_n="${2:-1}"
	_prefix="${_m%:*}"
	_last="0x${_m##*:}"
	printf '%s:%02x' "$_prefix" $(((_last + _n) & 255))
}
macaddr_setbit_la() {
	_m="$1"
	_first="0x${_m%%:*}"
	_rest="${_m#*:}"
	printf '%02x:%s' $((_first | 2)) "$_rest"
}
EOF_SYS

	# Synthetic locally-administered test MACs (no real hardware MACs).
	printf '02:11:22:33:44:55\n' > "${SB}/sys/class/net/lan1/address"
	printf '02:11:22:33:44:55\n' > "${SB}/sys/class/net/br-lan/address"
	printf '02:11:22:33:44:99\n' > "${SB}/sys/class/net/pon0/address"

	if [ "$_edition" != "__MISSING__" ]; then
		printf '%s\n' "$_edition" > "${SB}/etc/gr6011-edition"
	fi

	touch "${SB}/etc/config/network" "${SB}/etc/config/dropbear" "${SB}/etc/config/system"

	cat > "${SB}/uci/network" <<'EOF_NET'
S	loopback	interface
O	loopback	device	lo
O	loopback	proto	static
O	loopback	ipaddr	127.0.0.1/8
S	cfg020f15	globals
O	cfg020f15	ula_prefix	fd00:1234::/48
S	cfg030f15	device
O	cfg030f15	name	br-lan
O	cfg030f15	type	bridge
L	cfg030f15	ports	lan1
S	cfg040f15	device
O	cfg040f15	name	lan1
O	cfg040f15	macaddr	02:11:22:33:44:55
S	lan	interface
O	lan	device	br-lan
O	lan	proto	static
O	lan	ipaddr	192.168.1.1
O	lan	netmask	255.255.255.0
O	lan	ip6assign	60
EOF_NET

	cat > "${SB}/uci/dropbear" <<'EOF_DB'
S	cfg014dd4	dropbear
O	cfg014dd4	PasswordAuth	on
EOF_DB

	cat > "${SB}/uci/system" <<'EOF_SYSUCI'
S	cfg01e48a	system
O	cfg01e48a	hostname	OpenWrt
S	ntp	timeserver
O	ntp	enabled	1
O	ntp	enable_server	0
EOF_SYSUCI
}

run_defaults() {
	PATH="${WORK_DIR}/bin:${PATH}" \
	GR6011_ROOT="$SB" \
	MOCK_UCI_DIR="${SB}/uci" \
	MOCK_LOG="${SB}/calls.log" \
	sh "$UCI_DEFAULTS"
}

run_tune() {
	PATH="${WORK_DIR}/bin:${PATH}" \
	GR6011_ROOT="$SB" \
	MOCK_UCI_DIR="${SB}/uci" \
	MOCK_LOG="${SB}/calls.log" \
	sh -c '. "$1"; start' _ "$TUNE_SCRIPT"
}

mock_uci() {
	PATH="${WORK_DIR}/bin:${PATH}" \
	GR6011_ROOT="$SB" \
	MOCK_UCI_DIR="${SB}/uci" \
	MOCK_LOG="${SB}/calls.log" \
	uci "$@"
}

count_dev_name() {
	mock_uci -q show network | awk -v tgt="$1" '
		/^network\.[^.=]+\.name=/ {
			v = $0; sub(/^[^=]*=/, "", v); gsub(/^'\''|'\''$/, "", v)
			if (v == tgt) c++
		}
		END { print c + 0 }
	'
}

count_vlan_vid() {
	mock_uci -q show network | awk -v vid="$1" '
		/^network\.[^.=]+=bridge-vlan$/ {
			s = $0; sub(/^network\./, "", s); sub(/=bridge-vlan$/, "", s); is_v[s] = 1
		}
		/^network\.[^.=]+\.vlan=/ {
			l = $0; sub(/^network\./, "", l); s = l; sub(/\.vlan=.*/, "", s)
			v = l; sub(/^[^=]*=/, "", v); gsub(/^'\''|'\''$/, "", v)
			if (v == vid) mv[s] = 1
		}
		END {
			for (s in is_v) if (mv[s]) c++
			print c + 0
		}
	'
}

make_mocks

# --- Test 1: hl-mc initial apply + idempotency ---
setup_sandbox "mc_init" "media-converter"
run_defaults

assert_eq "mc: single br-lan device section" "1" "$(count_dev_name br-lan)"
assert_eq "mc: single lan1 device section" "1" "$(count_dev_name lan1)"
assert_eq "mc: single pon0 device section" "1" "$(count_dev_name pon0)"
assert_eq "mc: single vlan_mgmt (VID 1) section" "1" "$(count_vlan_vid 1)"
assert_eq "mc: br-lan vlan_filtering=1" "1" "$(mock_uci -q get network.cfg030f15.vlan_filtering)"
assert_eq "mc: br-lan stp=0" "0" "$(mock_uci -q get network.cfg030f15.stp)"
assert_eq "mc: br-lan igmp_snooping=0" "0" "$(mock_uci -q get network.cfg030f15.igmp_snooping)"
assert_eq "mc: br-lan mtu=1508" "1508" "$(mock_uci -q get network.cfg030f15.mtu)"
assert_eq "mc: br-lan ports=lan1 pon0" "lan1 pon0" "$(mock_uci -q get network.cfg030f15.ports)"
assert_eq "mc: lan1 mtu=1508" "1508" "$(mock_uci -q get network.cfg040f15.mtu)"
assert_eq "mc: lan1 macaddr preserved" "02:11:22:33:44:55" "$(mock_uci -q get network.cfg040f15.macaddr)"
assert_eq "mc: pon0 mtu=1508" "1508" "$(mock_uci -q get network.pon0_dev.mtu)"
assert_eq "mc: vlan_mgmt device=br-lan" "br-lan" "$(mock_uci -q get network.vlan_mgmt.device)"
assert_eq "mc: vlan_mgmt vlan=1" "1" "$(mock_uci -q get network.vlan_mgmt.vlan)"
assert_eq "mc: vlan_mgmt local=1" "1" "$(mock_uci -q get network.vlan_mgmt.local)"
assert_eq "mc: vlan_mgmt ports=lan1:u* (no pon0)" "lan1:u*" "$(mock_uci -q get network.vlan_mgmt.ports)"
assert_eq "mc: network.lan.device=br-lan.1" "br-lan.1" "$(mock_uci -q get network.lan.device)"
assert_eq "mc: network.lan.ipaddr=192.168.3.1/24" "192.168.3.1/24" "$(mock_uci -q get network.lan.ipaddr)"
assert_eq "mc: network.lan.ip6assign removed" "" "$(mock_uci -q get network.lan.ip6assign || true)"
assert_eq "mc: network.lan.netmask removed" "" "$(mock_uci -q get network.lan.netmask || true)"
assert_eq "mc: network.pon removed" "" "$(mock_uci -q get network.pon || true)"
assert_eq "mc: dropbear Interface=lan" "lan" "$(mock_uci -q get dropbear.@dropbear[0].Interface)"
assert_eq "mc: system log_size=32" "32" "$(mock_uci -q get system.@system[0].log_size)"
assert_eq "mc: gr6011 laser=0 default" "0" "$(mock_uci -q get gr6011.pon.laser)"
assert_eq "mc: gr6011 topology=bridge" "bridge" "$(mock_uci -q get gr6011.pon.topology)"
assert_eq "mc: gr6011 pon_mtu=1508" "1508" "$(mock_uci -q get gr6011.pon.pon_mtu)"
assert_eq "mc: gr6011 epon_mac from lan1" "02:11:22:33:44:55" "$(mock_uci -q get gr6011.pon.epon_mac)"
assert_eq "mc: gr6011 mc.vlan_list unset by default" "" "$(mock_uci -q get gr6011.mc.vlan_list || true)"
assert_contains "mc: sysctl.d ip_forward=0" "${SB}/etc/sysctl.d/99-gr6011-mc.conf" "net.ipv4.ip_forward = 0"
assert_contains "mc: sysctl.d ipv6 all forwarding=0" "${SB}/etc/sysctl.d/99-gr6011-mc.conf" "net.ipv6.conf.all.forwarding = 0"
assert_contains "mc: sysctl.d ipv6 default forwarding=0" "${SB}/etc/sysctl.d/99-gr6011-mc.conf" "net.ipv6.conf.default.forwarding = 0"
assert_contains "mc: sysctl.d pon0 disable_ipv6=1" "${SB}/etc/sysctl.d/99-gr6011-mc.conf" "net.ipv6.conf.pon0.disable_ipv6 = 1"
assert_contains "mc: sysctl -w ip_forward=0 called" "${SB}/calls.log" "sysctl -w net.ipv4.ip_forward=0"
assert_contains "mc: sysctl -w pon0 disable_ipv6=1 called" "${SB}/calls.log" "sysctl -w net.ipv6.conf.pon0.disable_ipv6=1"

# Re-run 99-gr6011 (idempotency check) + seed duplicate sections first.
mock_uci set network.br_lan_dup=device
mock_uci set network.br_lan_dup.name='br-lan'
mock_uci set network.lan1_dup=device
mock_uci set network.lan1_dup.name='lan1'
mock_uci set network.vlan_dup1=bridge-vlan
mock_uci set network.vlan_dup1.device='br-lan'
mock_uci set network.vlan_dup1.vlan='1'
run_defaults

assert_eq "mc rerun: single br-lan after dedup" "1" "$(count_dev_name br-lan)"
assert_eq "mc rerun: single lan1 after dedup" "1" "$(count_dev_name lan1)"
assert_eq "mc rerun: single pon0 after rerun" "1" "$(count_dev_name pon0)"
assert_eq "mc rerun: single VID 1 after dedup" "1" "$(count_vlan_vid 1)"
assert_eq "mc rerun: br-lan ports no duplicates" "lan1 pon0" "$(mock_uci -q get network.cfg030f15.ports)"
assert_eq "mc rerun: vlan_mgmt ports no duplicates" "lan1:u*" "$(mock_uci -q get network.vlan_mgmt.ports)"
assert_eq "mc rerun: lan ipaddr no duplicates" "192.168.3.1/24" "$(mock_uci -q get network.lan.ipaddr)"
assert_eq "mc rerun: laser=0 preserved" "0" "$(mock_uci -q get gr6011.pon.laser)"

# --- Test 2: wildcard *media-converter* match ---
setup_sandbox "mc_wild" "gr6011-media-converter"
run_defaults
assert_eq "mc wildcard: vlan_filtering=1 applied" "1" "$(mock_uci -q get network.cfg030f15.vlan_filtering)"
assert_eq "mc wildcard: lan device=br-lan.1" "br-lan.1" "$(mock_uci -q get network.lan.device)"

# --- Test 3: non-hl-mc editions untouched ---
for ed in gui-rb-voip-nofxs gui-rb-aio-fxs gui-rb-bare gui-bridge headless-bridge-bare __MISSING__; do
	setup_sandbox "other_${ed}" "$ed"
	run_defaults
	assert_eq "${ed}: network.pon kept" "pon0" "$(mock_uci -q get network.pon.device)"
	assert_eq "${ed}: lan.device stays br-lan" "br-lan" "$(mock_uci -q get network.lan.device)"
	assert_eq "${ed}: lan.ip6assign stays 60" "60" "$(mock_uci -q get network.lan.ip6assign)"
	assert_eq "${ed}: br-lan vlan_filtering unset" "" "$(mock_uci -q get network.cfg030f15.vlan_filtering || true)"
	assert_eq "${ed}: no vlan_mgmt created" "0" "$(count_vlan_vid 1)"
	assert_eq "${ed}: dropbear Interface untouched" "" "$(mock_uci -q get dropbear.@dropbear[0].Interface || true)"
	assert_eq "${ed}: no pon_mtu forced" "" "$(mock_uci -q get gr6011.pon.pon_mtu || true)"
	assert_eq "${ed}: laser=0 default" "0" "$(mock_uci -q get gr6011.pon.laser)"
	if [ ! -e "${SB}/etc/sysctl.d/99-gr6011-mc.conf" ]; then
		pass "${ed}: no 99-gr6011-mc.conf created"
	else
		fail "${ed}: unexpected 99-gr6011-mc.conf created"
	fi
	# gr6011-tune must not touch lan1/br-lan MTU or sysctl on non-hl-mc.
	mock_uci set gr6011.pon.pon_mtu='1508'
	mock_uci set gr6011.mc=mc
	mock_uci set gr6011.mc.vlan_list='202'
	: > "${SB}/calls.log"
	run_tune
	assert_contains "${ed} tune: pon0 mtu applied" "${SB}/calls.log" "ip link set dev pon0 mtu 1508"
	assert_not_contains "${ed} tune: lan1 mtu untouched" "${SB}/calls.log" "ip link set dev lan1 mtu"
	assert_not_contains "${ed} tune: br-lan mtu untouched" "${SB}/calls.log" "ip link set dev br-lan mtu"
	assert_not_contains "${ed} tune: sysctl untouched" "${SB}/calls.log" "sysctl -w"
	assert_eq "${ed} tune: mc.vlan_list ignored" "0" "$(count_vlan_vid 202)"
done

# --- Test 4: gr6011-tune hl-mc MAC, MTU fan-out, sysctl, default empty vlan_list ---
setup_sandbox "mc_tune" "media-converter"
run_defaults
: > "${SB}/calls.log"
run_tune

assert_contains "tune hl-mc: non-colliding pon0 MAC derived" "${SB}/calls.log" "ip link set dev pon0 address 02:11:22:33:44:56"
assert_contains "tune hl-mc: pon0 mtu=1508" "${SB}/calls.log" "ip link set dev pon0 mtu 1508"
assert_contains "tune hl-mc: lan1 mtu=1508" "${SB}/calls.log" "ip link set dev lan1 mtu 1508"
assert_contains "tune hl-mc: br-lan mtu=1508" "${SB}/calls.log" "ip link set dev br-lan mtu 1508"
assert_contains "tune hl-mc: pon0 brought up" "${SB}/calls.log" "ip link set dev pon0 up"
assert_contains "tune hl-mc: sysctl ip_forward=0" "${SB}/calls.log" "sysctl -w net.ipv4.ip_forward=0"
assert_contains "tune hl-mc: sysctl ipv6 all forwarding=0" "${SB}/calls.log" "sysctl -w net.ipv6.conf.all.forwarding=0"
assert_contains "tune hl-mc: sysctl ipv6 default forwarding=0" "${SB}/calls.log" "sysctl -w net.ipv6.conf.default.forwarding=0"
assert_contains "tune hl-mc: sysctl pon0 disable_ipv6=1" "${SB}/calls.log" "sysctl -w net.ipv6.conf.pon0.disable_ipv6=1"
assert_eq "tune hl-mc: no extra ISP VLANs by default" "0" "$(count_vlan_vid 202)"

# Test valid boundary MTUs (1500, 1572) and explicit wan_mac.
mock_uci set gr6011.pon.wan_mac='02:aa:bb:cc:dd:ee'
for ok_mtu in 1500 1572; do
	mock_uci set "gr6011.pon.pon_mtu=${ok_mtu}"
	: > "${SB}/calls.log"
	run_tune
	assert_contains "tune hl-mc: valid pon_mtu=${ok_mtu} on pon0" "${SB}/calls.log" "ip link set dev pon0 mtu ${ok_mtu}"
	assert_contains "tune hl-mc: valid pon_mtu=${ok_mtu} on lan1" "${SB}/calls.log" "ip link set dev lan1 mtu ${ok_mtu}"
	assert_contains "tune hl-mc: valid pon_mtu=${ok_mtu} on br-lan" "${SB}/calls.log" "ip link set dev br-lan mtu ${ok_mtu}"
done
assert_contains "tune hl-mc: explicit wan_mac applied" "${SB}/calls.log" "ip link set dev pon0 address 02:aa:bb:cc:dd:ee"

# Test invalid pon_mtu values rejected.
for bad_mtu in 1499 1573 0 abc -1508 01508 99999; do
	mock_uci set "gr6011.pon.pon_mtu=${bad_mtu}"
	: > "${SB}/calls.log"
	run_tune
	assert_not_contains "tune hl-mc: invalid pon_mtu=${bad_mtu} rejected" "${SB}/calls.log" "mtu "
	assert_contains "tune hl-mc: invalid pon_mtu=${bad_mtu} warned" "${SB}/calls.log" "ignoring invalid pon_mtu"
done

# --- Test 5: optional gr6011.mc.vlan_list valid, idempotent, reuse, and invalid VIDs ---
# Pre-seed a user-named VID 202 section to confirm reuse without duplication.
mock_uci set network.vlan_wan202=bridge-vlan
mock_uci set network.vlan_wan202.device='br-lan'
mock_uci set network.vlan_wan202.vlan='202'
mock_uci set network.vlan_wan202.local='1'
mock_uci set network.vlan_wan202.ports='lan1:t'
mock_uci set gr6011.pon.pon_mtu='1508'
mock_uci set gr6011.mc=mc
mock_uci set gr6011.mc.vlan_list='0 1 202 4095 abc -5 0202 202x 1831,2 4094 202 99999999999999999999'
: > "${SB}/calls.log"
run_tune

assert_eq "vlan_list: VID 0 rejected" "0" "$(count_vlan_vid 0)"
assert_eq "vlan_list: VID 1 untouched (count=1)" "1" "$(count_vlan_vid 1)"
assert_eq "vlan_list: vlan_mgmt still local=1" "1" "$(mock_uci -q get network.vlan_mgmt.local)"
assert_eq "vlan_list: vlan_mgmt still lan1:u*" "lan1:u*" "$(mock_uci -q get network.vlan_mgmt.ports)"
assert_eq "vlan_list: VID 202 single section (reused)" "1" "$(count_vlan_vid 202)"
assert_eq "vlan_list: VID 202 local=0" "0" "$(mock_uci -q get network.vlan_wan202.local)"
assert_eq "vlan_list: VID 202 ports=lan1:t pon0:t" "lan1:t pon0:t" "$(mock_uci -q get network.vlan_wan202.ports)"
assert_eq "vlan_list: VID 1831 single section" "1" "$(count_vlan_vid 1831)"
assert_eq "vlan_list: VID 1831 local=0" "0" "$(mock_uci -q get network.vlan_mc_1831.local)"
assert_eq "vlan_list: VID 1831 ports=lan1:t pon0:t" "lan1:t pon0:t" "$(mock_uci -q get network.vlan_mc_1831.ports)"
assert_eq "vlan_list: VID 2 boundary accepted" "1" "$(count_vlan_vid 2)"
assert_eq "vlan_list: VID 4094 boundary accepted" "1" "$(count_vlan_vid 4094)"
assert_eq "vlan_list: VID 4095 rejected" "0" "$(count_vlan_vid 4095)"
assert_eq "vlan_list: VID 0202 rejected" "0" "$(count_vlan_vid 0202)"
assert_contains "vlan_list: invalid VID 0 warned" "${SB}/calls.log" "ignoring invalid mc VLAN ID: 0"
assert_contains "vlan_list: invalid VID 1 warned" "${SB}/calls.log" "ignoring invalid mc VLAN ID: 1"
assert_contains "vlan_list: invalid VID 4095 warned" "${SB}/calls.log" "ignoring invalid mc VLAN ID: 4095"
assert_contains "vlan_list: invalid VID abc warned" "${SB}/calls.log" "ignoring invalid mc VLAN ID: abc"
assert_contains "vlan_list: invalid VID -5 warned" "${SB}/calls.log" "ignoring invalid mc VLAN ID: -5"

# Re-run tune for vlan_list idempotency.
run_tune
assert_eq "vlan_list rerun: VID 202 still single" "1" "$(count_vlan_vid 202)"
assert_eq "vlan_list rerun: VID 1831 still single" "1" "$(count_vlan_vid 1831)"
assert_eq "vlan_list rerun: VID 1831 ports unchanged" "lan1:t pon0:t" "$(mock_uci -q get network.vlan_mc_1831.ports)"

printf '\nSummary: %d passed, %d failed\n' "$PASSES" "$FAILS"
[ "$FAILS" -eq 0 ]
