#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
setup=$root/openwrt-port/target/linux/realtek/base-files/usr/sbin/gr6011-setup
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

sh -n "$setup"

# Test 1: bridge mode dry-run (blank PPPoE user)
printf '00:11:22:33:44:56\n\n202\n3\nn\n' | "$setup" --dry-run --out-dir "$tmp/t1" 2>/dev/null
[ "$(stat -c %a "$tmp/t1/summary.conf")" = 600 ]
grep -qx 'topology=bridge' "$tmp/t1/summary.conf"
grep -qx 'wan_vid=202' "$tmp/t1/summary.conf"
grep -qx 'wan_pri=3' "$tmp/t1/summary.conf"
grep -qx 'laser=0' "$tmp/t1/summary.conf"

# Test 2: PPPoE dry-run with dummy password (must NOT leak secret into summary.conf)
dummy_pw="S3cr3tTestVal!"
printf '00:11:22:33:44:56\ndummyuser\n%s\nmyisp\n202\n0\ny\n' "$dummy_pw" | "$setup" --dry-run --out-dir "$tmp/t2" 2>/dev/null
grep -qx 'topology=pppoe' "$tmp/t2/summary.conf"
grep -qx 'pppoe_configured=yes' "$tmp/t2/summary.conf"
grep -qx 'pppoe_service=myisp' "$tmp/t2/summary.conf"
grep -qx 'laser=1' "$tmp/t2/summary.conf"
if grep -Fq "$dummy_pw" "$tmp/t2/summary.conf"; then
	echo "FAIL: secret leaked into summary.conf" >&2
	exit 1
fi

# Test 3: reject invalid multicast MAC & out-of-range VLAN
if printf '01:11:22:33:44:56\n\n202\n0\nn\n' | "$setup" --dry-run --out-dir "$tmp/t3" 2>/dev/null; then
	echo "FAIL: accepted multicast MAC" >&2; exit 1
fi
if printf '\n\n9999\n0\nn\n' | "$setup" --dry-run --out-dir "$tmp/t4" 2>/dev/null; then
	echo "FAIL: accepted invalid VLAN" >&2; exit 1
fi

# Test 4: invalid VoIP/VLAN priority rejection & syntax check on rb/fw4 snippet
if printf '\n\n202\n9\nn\n' | "$setup" --dry-run --out-dir "$tmp/t5" 2>/dev/null; then
	echo "FAIL: accepted invalid VLAN priority" >&2; exit 1
fi
grep -q 'headless-rb-fxs|headless-rb-voip' "$setup"
grep -q 'Configured SIP-only /etc/baresip/accounts' "$setup"
grep -q 'firewall.${wan_sec}.masq' "$setup"
grep -q 'Allow-VoIP-SIP-RTP' "$setup"
grep -q '#module stdio.so' "$setup"

if grep -q 'SIP_OUTBOUND=' "$setup"; then
	echo "FAIL: default SIP_OUTBOUND should be omitted for C-DOT SBC compat" >&2
	exit 1
fi
grep -q "gr6011.voip.bind_sip='1'" "$setup"
echo "gr6011-setup tests passed"
