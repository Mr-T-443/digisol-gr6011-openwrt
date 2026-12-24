#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
setup=$root/openwrt-port/target/linux/realtek/base-files/usr/sbin/gr6011-setup
u99=$root/openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011
cfg=$root/openwrt-port/config
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

sh -n "$setup"
sh -n "$u99"
sh -n "$root/openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-dxs-cal"
sh -n "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"

printf '00:11:22:33:44:56\n\n202\n3\nn\n' | "$setup" --dry-run --out-dir "$tmp/t1" 2>/dev/null
[ "$(stat -c %a "$tmp/t1/summary.conf")" = 600 ]
grep -qx 'topology=bridge' "$tmp/t1/summary.conf"
grep -qx 'wan_vid=202' "$tmp/t1/summary.conf"
grep -qx 'wan_pri=3' "$tmp/t1/summary.conf"
grep -qx 'laser=0' "$tmp/t1/summary.conf"

dummy_pw="S3cr3tTestVal!"
printf '00:11:22:33:44:56\ndummyuser\n%s\nmyisp\n202\n0\ny\n' "$dummy_pw" | "$setup" --dry-run --out-dir "$tmp/t2" 2>/dev/null
grep -qx 'topology=pppoe' "$tmp/t2/summary.conf"
grep -qx 'pppoe_configured=yes' "$tmp/t2/summary.conf"
grep -qx 'pppoe_service=myisp' "$tmp/t2/summary.conf"
grep -qx 'laser=1' "$tmp/t2/summary.conf"
if grep -Fq "$dummy_pw" "$tmp/t2/summary.conf"; then echo "FAIL: secret leaked" >&2; exit 1; fi

if printf '01:11:22:33:44:56\n\n202\n0\nn\n' | "$setup" --dry-run --out-dir "$tmp/t3" 2>/dev/null; then exit 1; fi
if printf '\n\n9999\n0\nn\n' | "$setup" --dry-run --out-dir "$tmp/t4" 2>/dev/null; then exit 1; fi
if printf '\n\n202\n9\nn\n' | "$setup" --dry-run --out-dir "$tmp/t5" 2>/dev/null; then exit 1; fi

grep -q 'gui-rb-voip-nofxs|gui-rb-aio-fxs' "$setup"
grep -q "network.wan.mtu='1480'" "$setup"
grep -q 'gr6011.pon.voip_mac=' "$setup"
grep -q 'network.pon0_${voip_vid}.macaddr=' "$setup"
grep -q 'https-dns-proxy' "$setup"
grep -q 'gr6011-tidy' "$u99"
grep -q 'layer_cake.qos' "$u99"
grep -q "download='90000'" "$u99"
grep -q "upload='90000'" "$u99"
grep -q "noresolv='1'" "$u99"
grep -q "notrack_dns='0'" "$u99"
grep -q 'bindaddress 0.0.0.0' "$u99"
grep -q 'deny ::/0' "$u99"
grep -q 'sysntpd disable' "$u99"
if grep -q 'SIP_OUTBOUND=' "$setup"; then exit 1; fi
if grep -q 'gr6011.pon.epon_mac="\$wan_mac"' "$setup"; then exit 1; fi
grep -q '\[ -c /dev/rtkfxs0 \] && \[ -x /etc/init.d/gr6011-dxs-cal \]' "$setup"
grep -q '\[ -c /dev/rtkfxs0 \] && \[ -x /etc/init.d/gr6011-dxs-cal \]' "$u99"
grep -q 'voip_svc="/etc/init.d/baresip"' "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"
grep -q '/etc/init.d/siproxd restart' "$root/openwrt-port/target/linux/realtek/base-files/etc/hotplug.d/iface/95-gr6011-voip-routes"

rel_cnt=$(ls "$cfg"/gr6011-*.config | grep -v 'initramfs' | wc -l)
[ "$rel_cnt" -eq 5 ] || { echo "FAIL: expected 5 release configs, got $rel_cnt" >&2; exit 1; }

for ed in gui-rb-voip-nofxs gui-rb-aio-fxs gui-rb-bare gui-bridge headless-bridge-bare; do
	grep -q '^CONFIG_PACKAGE_gr6011-tidy=y' "$cfg/gr6011-$ed.config"
	grep -q '^CONFIG_PACKAGE_pon-track=y' "$cfg/gr6011-$ed.config"
	grep -q '^CONFIG_PACKAGE_oamd=y' "$cfg/gr6011-$ed.config"
	if grep -q '^CONFIG_PACKAGE_firewall=y' "$cfg/gr6011-$ed.config"; then exit 1; fi
	if grep -q '^CONFIG_PACKAGE_chrony-nts=y' "$cfg/gr6011-$ed.config"; then exit 1; fi
	if grep -q '^CONFIG_PACKAGE_luci-app-chrony=y' "$cfg/gr6011-$ed.config"; then exit 1; fi
done

for pkg in firewall4 luci-app-firewall luci-app-onu sqm-scripts kmod-sched-cake luci-app-sqm https-dns-proxy luci-app-https-dns-proxy chrony siproxd; do
	grep -q "^CONFIG_PACKAGE_${pkg}=y" "$cfg/gr6011-gui-rb-voip-nofxs.config"
done
grep -q '^CONFIG_SIPROXD_MAX_CLIENTS=32' "$cfg/gr6011-gui-rb-voip-nofxs.config"
if grep -qE '^CONFIG_PACKAGE_(baresip|rtkfxs-selftest)=y' "$cfg/gr6011-gui-rb-voip-nofxs.config"; then exit 1; fi

for pkg in firewall4 luci-app-firewall luci-app-onu sqm-scripts kmod-sched-cake luci-app-sqm https-dns-proxy luci-app-https-dns-proxy chrony baresip baresip-mod-rtkfxs rtkfxs-selftest; do
	grep -q "^CONFIG_PACKAGE_${pkg}=y" "$cfg/gr6011-gui-rb-aio-fxs.config"
done
if grep -q '^CONFIG_PACKAGE_siproxd=y' "$cfg/gr6011-gui-rb-aio-fxs.config"; then exit 1; fi

for pkg in firewall4 luci-app-firewall luci-app-onu ppp ppp-mod-pppoe dnsmasq; do
	grep -q "^CONFIG_PACKAGE_${pkg}=y" "$cfg/gr6011-gui-rb-bare.config"
done
if grep -qE '^CONFIG_PACKAGE_(sqm-scripts|https-dns-proxy|chrony|siproxd|baresip|rtkfxs-selftest)=y' "$cfg/gr6011-gui-rb-bare.config"; then exit 1; fi

grep -q '^CONFIG_PACKAGE_luci-app-onu=y' "$cfg/gr6011-gui-bridge.config"
if grep -qE '^CONFIG_PACKAGE_(firewall4|luci-app-firewall|luci-proto-ppp|ppp|dnsmasq|sqm-scripts|https-dns-proxy|chrony|siproxd|baresip|rtkfxs-selftest)=y' "$cfg/gr6011-gui-bridge.config"; then exit 1; fi

if grep -qE '^CONFIG_PACKAGE_(luci-|uhttpd|rpcd|firewall4|ppp|dnsmasq|sqm-scripts|https-dns-proxy|chrony|siproxd|baresip|rtkfxs-selftest)=y' "$cfg/gr6011-headless-bridge-bare.config"; then exit 1; fi

echo "gr6011-setup & 5-edition config tests passed"
