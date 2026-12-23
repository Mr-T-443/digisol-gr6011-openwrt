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
# Ensure epon_mac is NOT overwritten by wan_mac, nofxs configures UCI baresip,
# gr6011-dxs-cal requires /dev/rtkfxs0, and hotplug supports upstream baresip.
sh -n "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
sh -n "$root/openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-dxs-cal"
sh -n "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"
if grep -q 'gr6011.pon.epon_mac="\$wan_mac"' "$setup"; then
	echo "FAIL: gr6011-setup must not overwrite epon_mac with wan_mac" >&2
	exit 1
fi
grep -q 'set baresip.voip=account' "$setup"
grep -q 'chmod 600 /etc/config/baresip' "$setup"
grep -q 'chown baresip:baresip /etc/baresip/config /etc/baresip/accounts' "$setup"
grep -q '\[ -c /dev/rtkfxs0 \] && \[ -x /etc/init.d/gr6011-dxs-cal \]' "$setup"
grep -q '\[ -c /dev/rtkfxs0 \] && \[ -x /etc/init.d/gr6011-dxs-cal \]' "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q 'voip_svc="/etc/init.d/baresip"' "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"
grep -q 'CONFIG_PACKAGE_siproxd=y' "$root/openwrt-port/config/gr6011-aio-gui-nofxs.config"
grep -q 'CONFIG_SIPROXD_MAX_CLIENTS=32' "$root/openwrt-port/config/gr6011-aio-gui-nofxs.config"
grep -q 'CONFIG_PACKAGE_siproxd=y' "$root/openwrt-port/config/gr6011-headless-rb-voip.config"
grep -q 'CONFIG_SIPROXD_MAX_CLIENTS=32' "$root/openwrt-port/config/gr6011-headless-rb-voip.config"
grep -q 'set siproxd.general.interface_outbound=' "$setup"
grep -q 'rtp_port_low' "$setup"
grep -q 'rtp_port_high' "$setup"
grep -q 'chmod 600 /etc/config/siproxd' "$setup"
grep -q 'siproxd' "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q '/etc/init.d/siproxd restart' "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"
if grep -q '^CONFIG_PACKAGE_baresip=y' "$root/openwrt-port/config/gr6011-aio-gui-nofxs.config"; then
	echo "FAIL: aio-gui-nofxs should use siproxd, not baresip" >&2; exit 1
fi
if grep -q '^CONFIG_PACKAGE_baresip=y' "$root/openwrt-port/config/gr6011-headless-rb-voip.config"; then
	echo "FAIL: headless-rb-voip should use siproxd, not baresip" >&2; exit 1
fi
# Verify Phase 6.2 additions: gr6011-tidy, PMTU 1480, SQM 90/90, DoH IPv4+IPv6 no-ISP-DNS, Chrony non-NTS IPv4-only LAN
grep -q "network.wan.mtu='1480'" "$setup"
grep -q "https-dns-proxy" "$setup"
grep -q "gr6011-tidy" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "layer_cake.qos" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "download='90000'" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "upload='90000'" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "noresolv='1'" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "notrack_dns='0'" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "bindaddress 0.0.0.0" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "deny ::/0" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "sysntpd disable" "$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011"
grep -q "CONFIG_PACKAGE_gr6011-tidy=y" "$root/openwrt-port/config/gr6011-aio-gui-nofxs.config"
grep -q "CONFIG_PACKAGE_luci-app-sqm=y" "$root/openwrt-port/config/gr6011-aio-gui-nofxs-sq.config"
grep -q "CONFIG_PACKAGE_luci-app-https-dns-proxy=y" "$root/openwrt-port/config/gr6011-aio-gui-nofxs-doh.config"
if grep -q "^CONFIG_PACKAGE_luci-app-sqm=y" "$root/openwrt-port/config/gr6011-headless-rb-voip-sq.config"; then echo "FAIL: headless sq"; exit 1; fi
if grep -q "^CONFIG_PACKAGE_luci-app-https-dns-proxy=y" "$root/openwrt-port/config/gr6011-headless-rb-voip-doh.config"; then echo "FAIL: headless doh"; exit 1; fi
if grep -q "^CONFIG_PACKAGE_luci-app-chrony=y" "$root/openwrt-port/config/gr6011-aio-gui-nofxs-chr.config"; then echo "FAIL: chr luci"; exit 1; fi
if grep -q "^CONFIG_PACKAGE_chrony-nts=y" "$root/openwrt-port/config/gr6011-aio-gui-nofxs-chr.config"; then echo "FAIL: chr nts"; exit 1; fi
echo "gr6011-setup tests passed"
