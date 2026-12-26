#!/bin/sh
# Unit & mock test suite for tools/gr6011_mc_iso_check.sh.
# Strictly offline: zero live hardware, zero real SSH, zero host-user paths.

set -eu
export LC_ALL=C

cd "$(dirname "$0")"
tool=./gr6011_mc_iso_check.sh

tmp=$(mktemp -d "${TMPDIR:-/tmp}/gr6011-iso-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM

mkdir -p "$tmp/bin" "$tmp/localbin"
ln -s "$(command -v awk)" "$tmp/bin/awk"
ln -s "$(command -v cat)" "$tmp/bin/cat"
ln -s "$(command -v tr)" "$tmp/bin/tr"
ln -s "$(command -v ls)" "$tmp/bin/ls"

cat > "$tmp/bin/ssh" <<'MOCK_SSH'
#!/bin/sh
printf 'ssh %s\n' "$*" >> "$SSH_LOG"
cat >/dev/null
if [ "${SSH_RC:-0}" != "0" ]; then
    exit "$SSH_RC"
fi
cat "$SSH_FIXTURE"
MOCK_SSH
chmod 755 "$tmp/bin/ssh"

tests_run=0
pass_case() {
    tests_run=$((tests_run + 1))
    printf '  [OK] %02d %s\n' "$tests_run" "$1"
}

fail_case() {
    printf '  [FAIL] %s\n' "$1" >&2
    if [ -s "$tmp/out" ]; then
        printf '%s\n' '--- stdout ---' >&2
        cat "$tmp/out" >&2
    fi
    if [ -s "$tmp/err" ]; then
        printf '%s\n' '--- stderr ---' >&2
        cat "$tmp/err" >&2
    fi
    exit 1
}

run_ssh_case() {
    expected=$1
    shift
    rc=0
    PATH="$tmp/bin" SSH_LOG="$tmp/ssh.log" SSH_FIXTURE="$tmp/fixture" \
        "$tool" "$@" >"$tmp/out" 2>"$tmp/err" || rc=$?
    if [ "$rc" != "$expected" ]; then
        fail_case "Expected rc=$expected, got rc=$rc for: $*"
    fi
}

write_good_fixture() {
    cat > "$tmp/fixture" <<'EOF'
@begin gr6011_mc_iso_v1
@sec listen
TOOL ss
Netid State  Recv-Q Send-Q Local Address:Port Peer Address:Port
tcp   LISTEN 0      128    192.168.3.1:22     0.0.0.0:*
@sec pon0_addr
3: pon0@eth0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1508 qdisc noqueue master br-lan state UP qlen 1000
    link/ether 02:00:00:00:00:02 brd ff:ff:ff:ff:ff:ff
RC 0
@sec sysctl
ipv4_forward=0
ipv6_all_forwarding=0
ipv6_default_forwarding=0
pon0_disable_ipv6=1
@sec bridge_vf
vlan_filtering=1
@sec bridge_ports
lan1
pon0
@sec bridge_vlan
port              vlan-id
lan1              1 PVID Egress Untagged
                  202
                  1831
pon0              202
                  1831
br-lan            1
@sec procs
  PID USER       VSZ STAT COMMAND
    1 root      1420 S    /sbin/procd
  210 root      1180 S    /usr/sbin/dropbear -F -p 192.168.3.1:22
  240 root       980 S    /usr/sbin/oamd
  300 root         0 SW   [kworker/0:1]
@sec pkgs
TOOL opkg
base-files - 1560-r1
dropbear - 2024.86-r1
oamd - 1.0-r1
pon-track - 1.0-r1
@sec dropbear
uci_available=1
uci_interface=lan
uci_password_auth=off
uci_root_password_auth=off
uci_root_login=on
uci_port=22
authorized_keys_count=1
root_shadow=locked
@sec laser
uci_laser=0
dbg_laser=0
epon_laser_line=laser 0 (auth=0 tx_dis_optic=1 burst_oe=0 dig18=0x00000000 force_ben=0x00000000)
gpio_regs_line=gpio_regs cnr=0x00000000 r04=0x00000000 dir=0x00000004 dat=0x00000004 io_gpio_en0=0x00000004 r38=0x00000000 io_mode_en=0x00001000 tx_dis_gpio=1
@end
EOF
}

# 01. --help / -h
run_ssh_case 0 --help
grep -q 'gr6011_mc_iso_check.sh' "$tmp/out" || fail_case "--help missing usage"
run_ssh_case 0 -h
pass_case "--help and -h return 0"

# 02. Bad arguments -> exit 2
for bad in --unknown --host --ssh-opts '--host=' '--ssh-opts=' extra-arg; do
    run_ssh_case 2 "$bad"
done
run_ssh_case 2 --ssh-opts '-p 2222'
run_ssh_case 2 --host -V
run_ssh_case 2 --host 'bad host'
[ ! -e "$tmp/ssh.log" ] || fail_case "bad args should never invoke ssh"
pass_case "bad CLI arguments strictly return exit 2"

# 03. --dry-run (local and SSH)
run_ssh_case 0 --dry-run
grep -q 'DRY-RUN:.*locally' "$tmp/out" || fail_case "local --dry-run banner missing"
grep -q '@begin gr6011_mc_iso_v1' "$tmp/out" || fail_case "local --dry-run payload missing"
run_ssh_case 0 --dry-run --host root@192.168.3.1 --ssh-opts '-p 2222'
grep -q 'DRY-RUN:.*SSH on root@192.168.3.1' "$tmp/out" || fail_case "ssh --dry-run banner missing"
[ ! -e "$tmp/ssh.log" ] || fail_case "--dry-run must not invoke ssh"
pass_case "--dry-run works for local and SSH without executing probe"

# 04. Baseline PASS (SSH, ss, laser OFF, key-only Dropbear)
write_good_fixture
run_ssh_case 0 --host root@192.168.3.1 --ssh-opts '-p 2222 -o BatchMode=yes'
grep -q 'RESULT: PASS (0 findings,' "$tmp/out" || fail_case "baseline PASS missing summary"
grep -q 'key-only SSH hardened' "$tmp/out" || fail_case "baseline PASS missing dropbear status"
grep -q 'laser=OFF, tx-disable asserted' "$tmp/out" || fail_case "baseline PASS missing laser status"
grep -q '^ssh -p 2222 -o BatchMode=yes root@192.168.3.1 sh -s$' "$tmp/ssh.log" || fail_case "ssh invocation mismatch"
pass_case "baseline SSH PASS (ss, laser OFF, key-only Dropbear)"

# 05. Baseline PASS with netstat, apk, authorized laser ON, and password-auth NOTE
cat > "$tmp/fixture" <<'EOF'
@begin gr6011_mc_iso_v1
@sec listen
TOOL netstat
Active Internet connections (only servers)
Proto Recv-Q Send-Q Local Address           Foreign Address         State
tcp        0      0 192.168.3.1:22          0.0.0.0:*               LISTEN
@sec pon0_addr
3: pon0@eth0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1508 state UP
    link/ether 02:00:00:00:00:02 brd ff:ff:ff:ff:ff:ff
RC 0
@sec sysctl
ipv4_forward=0
ipv6_all_forwarding=0
ipv6_default_forwarding=0
pon0_disable_ipv6=1
@sec bridge_vf
vlan_filtering=1
@sec bridge_ports
lan1
pon0
@sec bridge_vlan
port              vlan ids
lan1              1 PVID Egress Untagged
                  202
pon0              202
br-lan            1
@sec procs
  PID USER       VSZ STAT COMMAND
    1 root      1420 S    /sbin/procd
  210 root      1180 S    dropbear
@sec pkgs
TOOL apk
base-files
dropbear
oamd
@sec dropbear
uci_available=1
uci_interface=lan
uci_password_auth=on
uci_root_password_auth=on
uci_root_login=on
uci_port=22
authorized_keys_count=0
root_shadow=set
@sec laser
uci_laser=1
dbg_laser=1
epon_laser_line=laser 1 (auth=1 tx_dis_optic=0 burst_oe=1 dig18=0x00000001 force_ben=0x00000000)
gpio_regs_line=gpio_regs cnr=0x00000000 r04=0x00000000 dir=0x00000004 dat=0x00000000 io_gpio_en0=0x00000004 r38=0x00000000 io_mode_en=0x00001000 tx_dis_gpio=0
@end
EOF
run_ssh_case 0 --host root@192.168.3.1
grep -q 'RESULT: PASS' "$tmp/out" || fail_case "netstat/apk/laser-ON should pass"
grep -q 'NOTE: add SSH key' "$tmp/out" || fail_case "dropbear hardening note missing"
grep -q 'laser=ON via explicit UCI opt-in' "$tmp/out" || fail_case "laser ON status missing"
pass_case "PASS with netstat, apk, laser ON opt-in, and Dropbear hardening NOTE"

# 06. Local direct-on-ONU mode PASS (using fake GR6011_ROOT + mock tools)
fake="$tmp/fakeroot"
mkdir -p \
    "$fake/proc/sys/net/ipv4" \
    "$fake/proc/sys/net/ipv6/conf/all" \
    "$fake/proc/sys/net/ipv6/conf/default" \
    "$fake/proc/sys/net/ipv6/conf/pon0" \
    "$fake/sys/class/net/br-lan/bridge" \
    "$fake/sys/class/net/br-lan/brif/lan1" \
    "$fake/sys/class/net/br-lan/brif/pon0" \
    "$fake/etc/dropbear" \
    "$fake/sys/kernel/debug/rtl9603d-pon"
printf '0\n' > "$fake/proc/sys/net/ipv4/ip_forward"
printf '0\n' > "$fake/proc/sys/net/ipv6/conf/all/forwarding"
printf '0\n' > "$fake/proc/sys/net/ipv6/conf/default/forwarding"
printf '1\n' > "$fake/proc/sys/net/ipv6/conf/pon0/disable_ipv6"
printf '1\n' > "$fake/sys/class/net/br-lan/bridge/vlan_filtering"
printf 'ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIMOCKKEYONLYTEST mock@host\n' > "$fake/etc/dropbear/authorized_keys"
printf 'root:!:19000:0:99999:7:::\n' > "$fake/etc/shadow"
printf '0\n' > "$fake/sys/kernel/debug/rtl9603d-pon/laser"
printf 'laser 0 (auth=0 tx_dis_optic=1 burst_oe=0 dig18=0x0 force_ben=0x0)\n' > "$fake/sys/kernel/debug/rtl9603d-pon/epon_status"
printf 'gpio_regs cnr=0x0 r04=0x0 dir=0x4 dat=0x4 io_gpio_en0=0x4 r38=0x0 io_mode_en=0x1000 tx_dis_gpio=1\n' > "$fake/sys/kernel/debug/rtl9603d-pon/status"

for cmd in awk cat tr ls; do
    ln -s "$(command -v "$cmd")" "$tmp/localbin/$cmd"
done
cat > "$tmp/localbin/ss" <<'EOF'
#!/bin/sh
printf '%s\n' \
    'Netid State Recv-Q Send-Q Local Address:Port Peer Address:Port' \
    'tcp LISTEN 0 128 192.168.3.1%br-lan.1:22 0.0.0.0:*'
EOF
cat > "$tmp/localbin/ip" <<'EOF'
#!/bin/sh
printf '%s\n' \
    '3: pon0@eth0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1508 state UP' \
    '    link/ether 02:00:00:00:00:02 brd ff:ff:ff:ff:ff:ff'
EOF
cat > "$tmp/localbin/bridge" <<'EOF'
#!/bin/sh
printf '%s\n' \
    'port              vlan-id' \
    'lan1              1 PVID Egress Untagged' \
    '                  202' \
    'pon0              202' \
    'br-lan            1'
EOF
cat > "$tmp/localbin/ps" <<'EOF'
#!/bin/sh
printf '%s\n' \
    '  PID USER VSZ STAT COMMAND' \
    '    1 root 1200 S /sbin/procd' \
    '  120 root 1100 S /usr/sbin/dropbear'
EOF
cat > "$tmp/localbin/opkg" <<'EOF'
#!/bin/sh
printf '%s\n' 'base-files - 1.0' 'dropbear - 1.0' 'oamd - 1.0'
EOF
cat > "$tmp/localbin/uci" <<'EOF'
#!/bin/sh
case "$3" in
    dropbear.@dropbear\[0\].Interface) printf 'lan\n' ;;
    dropbear.@dropbear\[0\].PasswordAuth) printf 'off\n' ;;
    dropbear.@dropbear\[0\].RootPasswordAuth) printf 'off\n' ;;
    dropbear.@dropbear\[0\].RootLogin) printf 'on\n' ;;
    dropbear.@dropbear\[0\].Port) printf '22\n' ;;
    gr6011.pon.laser) printf '0\n' ;;
esac
EOF
chmod 755 "$tmp/localbin/ss" "$tmp/localbin/ip" "$tmp/localbin/bridge" \
    "$tmp/localbin/ps" "$tmp/localbin/opkg" "$tmp/localbin/uci"
rc=0
PATH="$tmp/localbin" GR6011_ROOT="$fake" "$tool" >"$tmp/out" 2>"$tmp/err" || rc=$?
[ "$rc" = 0 ] || fail_case "local mode expected rc=0, got $rc"
grep -q 'RESULT: PASS' "$tmp/out" || fail_case "local mode missing PASS summary"
pass_case "local direct-on-ONU execution PASS"

# 07. FAIL: Wildcard IPv4 listener 0.0.0.0:22
write_good_fixture
awk '{gsub(/192\.168\.3\.1:22/, "0.0.0.0:22"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[listen\]: unexpected listener.*0\.0\.0\.0:22' "$tmp/out" || fail_case "0.0.0.0:22 not flagged"
pass_case "FAIL on wildcard IPv4 listener (0.0.0.0:22)"

# 08. FAIL: Wildcard IPv6 listener [::]:22
write_good_fixture
awk '{gsub(/192\.168\.3\.1:22/, "[::]:22"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[listen\]: unexpected listener.*\[::\]:22' "$tmp/out" || fail_case "[::]:22 not flagged"
pass_case "FAIL on wildcard IPv6 listener ([::]:22)"

# 09. FAIL: Extra unexpected listener (HTTP/UDP)
write_good_fixture
awk '/192\.168\.3\.1:22/{print; print "udp   UNCONN 0      0      192.168.3.1:53     0.0.0.0:*"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[listen\]: unexpected listener.*udp:192\.168\.3\.1:53' "$tmp/out" || fail_case "extra UDP listener not flagged"
pass_case "FAIL on unexpected extra listener (UDP :53)"

# 10. FAIL: pon0 has IPv6 link-local or IPv4 address
write_good_fixture
awk '/link\/ether/{print; print "    inet6 fe80::200:ff:fe00:2/64 scope link"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[pon0_addr\]: pon0 has IP address.*fe80::' "$tmp/out" || fail_case "pon0 fe80 not flagged"
pass_case "FAIL when pon0 holds IPv6 link-local address"

# 11. FAIL: ipv4 ip_forward=1
write_good_fixture
awk '{gsub(/^ipv4_forward=0$/, "ipv4_forward=1"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[ip_forward\]:' "$tmp/out" || fail_case "ip_forward=1 not flagged"
pass_case "FAIL when net.ipv4.ip_forward=1"

# 12. FAIL: ipv6.conf.{all,default}.forwarding=1
write_good_fixture
awk '{gsub(/^ipv6_default_forwarding=0$/, "ipv6_default_forwarding=1"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[ipv6_forwarding\]:' "$tmp/out" || fail_case "ipv6 forwarding=1 not flagged"
pass_case "FAIL when ipv6.conf.default.forwarding=1"

# 13. FAIL: vlan_filtering=0
write_good_fixture
awk '{gsub(/^vlan_filtering=1$/, "vlan_filtering=0"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[vlan_filtering\]:' "$tmp/out" || fail_case "vlan_filtering=0 not flagged"
pass_case "FAIL when br-lan vlan_filtering=0"

# 14. FAIL: VID 1 present on pon0 (management leak)
write_good_fixture
awk '/^pon0[ ]/{print "pon0              1 PVID Egress Untagged"; print "                  202"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[bridge_isolation\]:.*VID 1 present on pon0' "$tmp/out" || fail_case "VID 1 on pon0 not flagged"
pass_case "FAIL when management VID 1 is present on pon0"

# 15. FAIL: ISP VLAN 202 has local=1 (present on br-lan / CPU)
write_good_fixture
awk '/^br-lan[ ]/{print; print "                  202"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[bridge_isolation\]:.*VID 202 present on br-lan' "$tmp/out" || fail_case "ISP VLAN on br-lan not flagged"
pass_case "FAIL when ISP VLAN 202 is present on br-lan (CPU/local!=0)"

# 16. FAIL: br-lan missing pon0 port
write_good_fixture
awk '/^@sec bridge_ports$/{inbp=1; print; next} /^@sec /{inbp=0} inbp && $0=="pon0"{next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[bridge_isolation\]:.*pon0 missing from br-lan' "$tmp/out" || fail_case "missing pon0 in br-lan not flagged"
pass_case "FAIL when pon0 is missing from br-lan ports"

# 17. FAIL: Unexpected daemons (uhttpd, dnsmasq, pppd)
write_good_fixture
awk '/oamd/{print; print "  401 root 1500 S /usr/sbin/uhttpd -f"; print "  402 root 1200 S /usr/sbin/dnsmasq"; print "  403 root 1100 S /usr/sbin/pppd"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[daemons\]:.*uhttpd.*dnsmasq.*pppd' "$tmp/out" || fail_case "unexpected daemons not flagged"
pass_case "FAIL when unexpected daemons (uhttpd/dnsmasq/pppd) run"

# 18. FAIL: Unexpected packages (firewall4, ppp-mod-pppoe)
write_good_fixture
awk '/oamd - 1\.0-r1/{print; print "firewall4 - 2024.12.18"; print "ppp-mod-pppoe - 2.5.1"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[packages\]:.*firewall4.*ppp-mod-pppoe' "$tmp/out" || fail_case "unexpected packages not flagged"
pass_case "FAIL when unexpected packages (firewall4/ppp) are installed"

# 19. FAIL: Dropbear blank root password with password auth enabled
write_good_fixture
awk '{gsub(/^uci_password_auth=off$/, "uci_password_auth=on"); gsub(/^uci_root_password_auth=off$/, "uci_root_password_auth=on"); gsub(/^root_shadow=locked$/, "root_shadow=empty"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[dropbear_auth\]: root password is empty' "$tmp/out" || fail_case "empty root password not flagged"
pass_case "FAIL when Dropbear allows blank root password login"

# 20. FAIL: Optical laser / tx-disable safety mismatch
write_good_fixture
awk '{gsub(/^dbg_laser=0$/, "dbg_laser=1"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[laser\]: optical laser ON without gr6011\.pon\.laser=1' "$tmp/out" || fail_case "unauthorized laser ON not flagged"

write_good_fixture
awk '{gsub(/tx_dis_gpio=1/, "tx_dis_gpio=0"); print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[laser\]: tx-disable GPIO deasserted' "$tmp/out" || fail_case "tx_dis_gpio mismatch not flagged"
pass_case "FAIL on unauthorized laser ON and tx-disable GPIO mismatch"

# 21. FAIL: Malformed / truncated / garbage output & SSH error
printf '' > "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[framing\]:' "$tmp/out" || fail_case "empty output not flagged"

printf 'garbage without header\n' > "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[framing\]:' "$tmp/out" || fail_case "garbage output not flagged"

write_good_fixture
awk '/^@end$/{next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[framing\]:.*missing @end' "$tmp/out" || fail_case "truncated output not flagged"

write_good_fixture
awk '/^lan1[ ]/{print "lan1              NOTAVID"; next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[bridge_isolation\]:.*malformed bridge vlan' "$tmp/out" || fail_case "malformed bridge vlan not flagged"

write_good_fixture
SSH_RC=255 run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[ssh\]:' "$tmp/out" || fail_case "SSH failure not flagged"
pass_case "FAIL on empty, garbage, truncated, malformed VLAN, and SSH errors"

# 22. FAIL: Missing commands (both remote MISSING_CMD and local missing bridge)
write_good_fixture
awk '/^TOOL ss$/{print "MISSING_CMD ss/netstat"; next} /^Netid|^tcp /{next} {print}' "$tmp/fixture" > "$tmp/fixture.new"
mv "$tmp/fixture.new" "$tmp/fixture"
run_ssh_case 1 --host root@192.168.3.1
grep -q 'FAIL \[listen\]: MISSING_CMD ss/netstat' "$tmp/out" || fail_case "missing ss/netstat not flagged"

rm "$tmp/localbin/bridge"
rc=0
PATH="$tmp/localbin" GR6011_ROOT="$fake" "$tool" >"$tmp/out" 2>"$tmp/err" || rc=$?
[ "$rc" = 1 ] || fail_case "local missing bridge expected rc=1, got $rc"
grep -q 'FAIL \[bridge_isolation\]:.*MISSING_CMD bridge' "$tmp/out" || fail_case "local missing bridge not flagged"
pass_case "FAIL on missing inspection commands (remote and local)"

printf 'PASS: %d/%d test cases passed\n' "$tests_run" "$tests_run"
