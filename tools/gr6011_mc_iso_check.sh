#!/bin/sh
# Read-only zero-firewall L2 isolation verifier for DIGISOL DG-GR6011 (hl-mc).
# Runnable directly on the ONU or remotely via SSH from BPi-R3 / MR90X.
# Exit codes: 0 = pass, 1 = finding / verification failure, 2 = bad arguments.

set -efu
export LC_ALL=C

usage() {
    printf '%s\n' \
        'Usage: gr6011_mc_iso_check.sh [--host [user@]host] [--ssh-opts "options"] [--dry-run] [--help]' \
        '' \
        'Read-only zero-firewall L2 isolation verifier for DIGISOL DG-GR6011 (hl-mc).' \
        'Runs locally on the ONU when --host is omitted, or remotely via SSH when --host is set.' \
        '' \
        'Options:' \
        '  --host [user@]host   Run read-only probe over SSH against target ONU' \
        '  --ssh-opts "opts"    Whitespace-separated options passed to ssh (requires --host)' \
        '  --dry-run            Print planned read-only probe without executing it' \
        '  -h, --help           Show this help text and exit 0' \
        '' \
        'Exit codes:' \
        '  0  All isolation checks passed (informational notes may still be printed)' \
        '  1  One or more security findings, missing tools, malformed output, or SSH failure' \
        '  2  Invalid CLI arguments'
}

fail_args() {
    printf 'ERROR: %s\n' "$*" >&2
    exit 2
}

host=''
ssh_opts=''
dry_run=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --dry-run)
            dry_run=1
            shift
            ;;
        --host)
            case "${2-}" in
                ''|--*) fail_args "Missing value for --host" ;;
            esac
            host=$2
            shift 2
            ;;
        --host=*)
            host=${1#--host=}
            [ -n "$host" ] || fail_args "Missing value for --host"
            shift
            ;;
        --ssh-opts)
            case "${2-}" in
                ''|--*) fail_args "Missing value for --ssh-opts" ;;
            esac
            ssh_opts=$2
            shift 2
            ;;
        --ssh-opts=*)
            ssh_opts=${1#--ssh-opts=}
            [ -n "$ssh_opts" ] || fail_args "Missing value for --ssh-opts"
            shift
            ;;
        *)
            fail_args "Unknown option or argument: $1"
            ;;
    esac
done

if [ -n "$ssh_opts" ] && [ -z "$host" ]; then
    fail_args "--ssh-opts requires --host"
fi

if [ -n "$host" ]; then
    case "$host" in
        -*|*[!a-zA-Z0-9_.:@%-]*) fail_args "Invalid host: $host" ;;
    esac
fi

probe=''
while IFS= read -r line; do
    probe="${probe}${line}
"
done <<'PROBE'
printf '%s\n' '@begin gr6011_mc_iso_v1'

printf '%s\n' '@sec listen'
if command -v ss >/dev/null 2>&1; then
    printf '%s\n' 'TOOL ss'
    ss -lntu 2>&1 || printf '%s\n' 'CMD_ERR ss'
elif command -v netstat >/dev/null 2>&1; then
    printf '%s\n' 'TOOL netstat'
    netstat -lntu 2>&1 || printf '%s\n' 'CMD_ERR netstat'
else
    printf '%s\n' 'MISSING_CMD ss/netstat'
fi

printf '%s\n' '@sec pon0_addr'
if command -v ip >/dev/null 2>&1; then
    if ip addr show dev pon0 2>&1; then
        printf '%s\n' 'RC 0'
    else
        printf '%s\n' 'RC 1'
    fi
else
    printf '%s\n' 'MISSING_CMD ip'
fi

printf '%s\n' '@sec sysctl'
for kv in \
    "ipv4_forward:${R}/proc/sys/net/ipv4/ip_forward" \
    "ipv6_all_forwarding:${R}/proc/sys/net/ipv6/conf/all/forwarding" \
    "ipv6_default_forwarding:${R}/proc/sys/net/ipv6/conf/default/forwarding" \
    "pon0_disable_ipv6:${R}/proc/sys/net/ipv6/conf/pon0/disable_ipv6"
do
    k=${kv%%:*}
    p=${kv#*:}
    if [ -r "$p" ]; then
        v=$(tr -d '\r\n ' < "$p" 2>/dev/null)
        printf '%s=%s\n' "$k" "$v"
    else
        printf '%s=MISSING\n' "$k"
    fi
done

printf '%s\n' '@sec bridge_vf'
p="${R}/sys/class/net/br-lan/bridge/vlan_filtering"
if [ -r "$p" ]; then
    v=$(tr -d '\r\n ' < "$p" 2>/dev/null)
    printf 'vlan_filtering=%s\n' "$v"
else
    printf '%s\n' 'vlan_filtering=MISSING'
fi

printf '%s\n' '@sec bridge_ports'
d="${R}/sys/class/net/br-lan/brif"
if [ -d "$d" ]; then
    ls -1 "$d" 2>/dev/null || printf '%s\n' 'CMD_ERR ls'
else
    printf '%s\n' 'MISSING_DIR br-lan/brif'
fi

printf '%s\n' '@sec bridge_vlan'
if command -v bridge >/dev/null 2>&1; then
    bridge vlan show 2>&1 || printf '%s\n' 'CMD_ERR bridge'
else
    printf '%s\n' 'MISSING_CMD bridge'
fi

printf '%s\n' '@sec procs'
if command -v ps >/dev/null 2>&1; then
    ps w 2>/dev/null || ps 2>/dev/null || printf '%s\n' 'CMD_ERR ps'
else
    printf '%s\n' 'MISSING_CMD ps'
fi

printf '%s\n' '@sec pkgs'
if command -v opkg >/dev/null 2>&1; then
    printf '%s\n' 'TOOL opkg'
    opkg list-installed 2>/dev/null || printf '%s\n' 'CMD_ERR opkg'
elif command -v apk >/dev/null 2>&1; then
    printf '%s\n' 'TOOL apk'
    apk info 2>/dev/null || printf '%s\n' 'CMD_ERR apk'
elif [ -r "${R}/usr/lib/opkg/status" ]; then
    printf '%s\n' 'TOOL opkg-status'
    awk '/^Package: /{print $2}' "${R}/usr/lib/opkg/status" 2>/dev/null
elif [ -r "${R}/lib/apk/db/installed" ]; then
    printf '%s\n' 'TOOL apk-db'
    awk '/^P:/{print substr($0,3)}' "${R}/lib/apk/db/installed" 2>/dev/null
else
    printf '%s\n' 'MISSING_CMD opkg/apk'
fi

printf '%s\n' '@sec dropbear'
if command -v uci >/dev/null 2>&1; then
    printf '%s\n' 'uci_available=1'
    printf 'uci_interface=%s\n' "$(uci -q get dropbear.@dropbear[0].Interface 2>/dev/null || true)"
    printf 'uci_password_auth=%s\n' "$(uci -q get dropbear.@dropbear[0].PasswordAuth 2>/dev/null || true)"
    printf 'uci_root_password_auth=%s\n' "$(uci -q get dropbear.@dropbear[0].RootPasswordAuth 2>/dev/null || true)"
    printf 'uci_root_login=%s\n' "$(uci -q get dropbear.@dropbear[0].RootLogin 2>/dev/null || true)"
    printf 'uci_port=%s\n' "$(uci -q get dropbear.@dropbear[0].Port 2>/dev/null || true)"
else
    printf '%s\n' 'uci_available=0'
fi
ak="${R}/etc/dropbear/authorized_keys"
if [ -r "$ak" ]; then
    ak_cnt=$(awk '/^[[:space:]]*($|#)/{next} {n++} END{print n+0}' "$ak" 2>/dev/null)
    printf 'authorized_keys_count=%s\n' "${ak_cnt:-0}"
else
    printf '%s\n' 'authorized_keys_count=0'
fi
shf="${R}/etc/shadow"
if [ -r "$shf" ]; then
    rs=$(awk -F: '$1=="root"{if($2=="") print "empty"; else if($2 ~ /^(!|\*)/) print "locked"; else print "set"; f=1; exit} END{if(!f) print "missing"}' "$shf" 2>/dev/null)
    printf 'root_shadow=%s\n' "${rs:-unreadable}"
else
    printf '%s\n' 'root_shadow=unreadable'
fi

printf '%s\n' '@sec laser'
if command -v uci >/dev/null 2>&1; then
    ul=$(uci -q get gr6011.pon.laser 2>/dev/null || true)
    printf 'uci_laser=%s\n' "${ul:-unset}"
else
    printf '%s\n' 'uci_laser=no_uci'
fi
dbg="${R}/sys/kernel/debug/rtl9603d-pon"
if [ -r "$dbg/laser" ]; then
    printf 'dbg_laser=%s\n' "$(tr -d '\r\n ' < "$dbg/laser" 2>/dev/null)"
else
    printf '%s\n' 'dbg_laser=MISSING'
fi
if [ -r "$dbg/epon_status" ]; then
    awk '$1=="laser"{print "epon_laser_line=" $0; f=1; exit} END{if(!f) print "epon_laser_line=MISSING"}' "$dbg/epon_status" 2>/dev/null
else
    printf '%s\n' 'epon_laser_line=MISSING'
fi
if [ -r "$dbg/status" ]; then
    awk '$1=="gpio_regs"{print "gpio_regs_line=" $0; f=1; exit} END{if(!f) print "gpio_regs_line=MISSING"}' "$dbg/status" 2>/dev/null
else
    printf '%s\n' 'gpio_regs_line=MISSING'
fi

printf '%s\n' '@end'
PROBE

if [ "$dry_run" = 1 ]; then
    if [ -n "$host" ]; then
        printf 'DRY-RUN: would run read-only isolation probe via SSH on %s (ssh_opts=%s)\n' \
            "$host" "${ssh_opts:-<none>}"
    else
        printf '%s\n' 'DRY-RUN: would run read-only isolation probe locally on this host'
    fi
    printf '%s\n' '--- read-only probe payload ---'
    printf '%s' "$probe"
    exit 0
fi

if [ -n "$host" ]; then
    if ! command -v ssh >/dev/null 2>&1; then
        printf '%s\n' 'FAIL [ssh]: ssh command not found in PATH'
        exit 1
    fi
    ssh_rc=0
    # Globbing is disabled via set -f; ssh_opts is intentionally word-split.
    # shellcheck disable=SC2086
    raw=$(printf 'R=\n%s' "$probe" | ssh $ssh_opts "$host" 'sh -s') || ssh_rc=$?
    if [ "$ssh_rc" -ne 0 ]; then
        printf 'FAIL [ssh]: SSH probe to %s failed (exit %s)\n' "$host" "$ssh_rc"
        exit 1
    fi
else
    local_rc=0
    raw=$(
        set +efu
        R=${GR6011_ROOT:-}
        export R
        eval "$probe"
    ) || local_rc=$?
    if [ "$local_rc" -ne 0 ]; then
        printf 'FAIL [local]: local probe execution failed (exit %s)\n' "$local_rc"
        exit 1
    fi
fi

if ! command -v awk >/dev/null 2>&1; then
    printf '%s\n' 'FAIL [env]: awk command not found in PATH'
    exit 1
fi

printf '%s\n' "$raw" | awk '
function add_pass(name, msg) {
    checks++
    printf "PASS [%s]: %s\n", name, msg
}
function add_fail(name, msg) {
    checks++
    findings++
    printf "FAIL [%s]: %s\n", name, msg
}
function trim(s) {
    gsub(/^[ \t\r\n]+|[ \t\r\n]+$/, "", s)
    return s
}
function add_vlan_range(dev, tok,    n, p, a, b, v) {
    if (tok ~ /^[0-9]+$/) {
        a = tok + 0
        b = a
    } else if (tok ~ /^[0-9]+-[0-9]+$/) {
        n = split(tok, p, "-")
        if (n != 2) return 0
        a = p[1] + 0
        b = p[2] + 0
    } else {
        return 0
    }
    if (a < 1 || b > 4094 || a > b) return 0
    if (b - a > 128) {
        if (a <= 1 && 1 <= b) vlan_has[dev, 1] = 1
        vlan_wide[dev] = (vlan_wide[dev] ? vlan_wide[dev] "," : "") tok
        return 1
    }
    for (v = a; v <= b; v++) {
        vlan_has[dev, v] = 1
        vlan_seen[v] = 1
    }
    return 1
}

BEGIN {
    sec = ""
    saw_begin = 0
    saw_end = 0
    framing_err = ""
    findings = 0
    checks = 0
    listen_tool = ""
    listen_err = ""
    listen_malformed = 0
    ssh_ok = 0
    unexp_listen = ""
    pon0_err = ""
    pon0_rc = -1
    pon0_hdr = 0
    pon0_ips = ""
    vf_val = "MISSING"
    bports_err = ""
    bports_cnt = 0
    bports_extra = ""
    bvlan_err = ""
    bvlan_hdr = 0
    bvlan_malformed = 0
    cur_vdev = ""
    procs_err = ""
    procs_cnt = 0
    procs_malformed = 0
    bad_procs = ""
    pkgs_err = ""
    pkgs_tool = ""
    pkgs_cnt = 0
    pkgs_malformed = 0
    bad_pkgs = ""
}

{
    sub(/\r$/, "", $0)
}

!saw_begin {
    if (trim($0) == "") next
    if ($0 == "@begin gr6011_mc_iso_v1") {
        saw_begin = 1
        next
    }
    framing_err = "missing or invalid @begin header"
    exit
}

saw_end {
    if (trim($0) != "") framing_err = "trailing data after @end"
    next
}

$0 == "@end" {
    saw_end = 1
    next
}

$0 ~ /^@sec [a-z0-9_]+$/ {
    sec = $2
    sec_seen[sec] = 1
    next
}

sec == "listen" {
    if (trim($0) == "") next
    if ($1 == "MISSING_CMD" || $1 == "CMD_ERR") {
        listen_err = $0
        next
    }
    if ($1 == "TOOL" && NF == 2) {
        listen_tool = $2
        next
    }
    if (listen_tool == "ss") {
        if ($1 == "Netid" || $1 == "State") next
        if (NF < 5 || $1 !~ /^(tcp|udp|raw|tcp6|udp6)$/) {
            listen_malformed = 1
            next
        }
        proto = $1
        state = $2
        loc = $5
        if (proto ~ /^tcp/ && state != "LISTEN") next
        if (proto ~ /^udp/ && state != "UNCONN" && state != "LISTEN") next
    } else if (listen_tool == "netstat") {
        if ($1 == "Active" || $1 == "Proto") next
        if (NF < 4 || $1 !~ /^(tcp|tcp6|udp|udp6|raw|raw6)$/) {
            listen_malformed = 1
            next
        }
        proto = $1
        loc = $4
    } else {
        listen_malformed = 1
        next
    }
    norm = loc
    if (norm ~ /^192\.168\.3\.1%[^:]+:22$/) norm = "192.168.3.1:22"
    if (proto ~ /^tcp/ && norm == "192.168.3.1:22") {
        ssh_ok++
    } else {
        unexp_listen = (unexp_listen ? unexp_listen ", " : "") proto ":" loc
    }
    next
}

sec == "pon0_addr" {
    if (trim($0) == "") next
    if ($1 == "MISSING_CMD") {
        pon0_err = $0
        next
    }
    if ($1 == "RC" && NF == 2 && $2 ~ /^[0-9]+$/) {
        pon0_rc = $2 + 0
        next
    }
    if ($0 ~ /^[0-9]+:[ \t]+pon0([:@]|$)/) {
        pon0_hdr = 1
        if ($0 ~ /[ \t]inet6?[ \t]+/) {
            for (i = 1; i <= NF; i++) {
                if (($i == "inet" || $i == "inet6") && i < NF) {
                    pon0_ips = (pon0_ips ? pon0_ips ", " : "") $i ":" $(i+1)
                }
            }
        }
        next
    }
    if ($1 == "inet" || $1 == "inet6") {
        pon0_ips = (pon0_ips ? pon0_ips ", " : "") $1 ":" $2
        next
    }
    next
}

sec == "sysctl" {
    if (trim($0) == "") next
    eq = index($0, "=")
    if (eq > 1) {
        sysctl[substr($0, 1, eq - 1)] = substr($0, eq + 1)
    }
    next
}

sec == "bridge_vf" {
    if ($0 ~ /^vlan_filtering=/) {
        vf_val = substr($0, 16)
    }
    next
}

sec == "bridge_ports" {
    if (trim($0) == "") next
    if ($1 == "MISSING_DIR" || $1 == "CMD_ERR") {
        bports_err = $0
        next
    }
    if (NF != 1 || $1 !~ /^[A-Za-z0-9_.:-]+$/) {
        bports_err = "malformed port entry: " $0
        next
    }
    bport[$1] = 1
    bports_cnt++
    if ($1 != "lan1" && $1 != "pon0") {
        bports_extra = (bports_extra ? bports_extra ", " : "") $1
    }
    next
}

sec == "bridge_vlan" {
    if (trim($0) == "") next
    if ($1 == "MISSING_CMD" || $1 == "CMD_ERR") {
        bvlan_err = $0
        next
    }
    if ($1 == "port" && ($2 ~ /^vlan/ || $2 == "vlan-id")) {
        bvlan_hdr = 1
        next
    }
    if (!bvlan_hdr) {
        bvlan_malformed = 1
        next
    }
    if ($0 ~ /^[ \t]/) {
        if (cur_vdev == "") {
            bvlan_malformed = 1
            next
        }
        vtok = $1
    } else {
        cur_vdev = $1
        vdev_seen[cur_vdev] = 1
        if (NF < 2) {
            bvlan_malformed = 1
            next
        }
        vtok = $2
    }
    if (!add_vlan_range(cur_vdev, vtok)) {
        bvlan_malformed = 1
    }
    next
}

sec == "procs" {
    if (trim($0) == "") next
    if ($1 == "MISSING_CMD" || $1 == "CMD_ERR") {
        procs_err = $0
        next
    }
    if ($1 == "PID") next
    if ($1 !~ /^[0-9]+$/ || NF < 4) {
        procs_malformed = 1
        next
    }
    procs_cnt++
    if ($0 ~ /gr6011_mc_iso_check/) next
    cmd = (NF >= 5 ? $5 : $4)
    if (cmd ~ /^\[/) next
    sub(/^.*\//, "", cmd)
    sub(/:$/, "", cmd)
    sub(/^-/, "", cmd)
    cand = cmd
    if ((cmd == "sh" || cmd == "ash") && NF >= 6) {
        cand2 = $6
        sub(/^.*\//, "", cand2)
        if (cand2 ~ /^(firewall4|fw4|nft|uhttpd|rpcd|dnsmasq|odhcpd|odhcp6c|pppd|ppp|telnetd)$/) {
            cand = cand2
        }
    }
    if (cand ~ /^(firewall4|fw4|nft|uhttpd|rpcd|dnsmasq|odhcpd|odhcp6c|pppd|ppp|telnetd)$/) {
        if (!seen_bad_proc[cand]++) {
            bad_procs = (bad_procs ? bad_procs ", " : "") cand
        }
    }
    next
}

sec == "pkgs" {
    if (trim($0) == "") next
    if ($1 == "MISSING_CMD" || $1 == "CMD_ERR") {
        pkgs_err = $0
        next
    }
    if ($1 == "TOOL" && NF == 2) {
        pkgs_tool = $2
        next
    }
    if (pkgs_tool == "" || $1 !~ /^[A-Za-z0-9_.+-]+$/) {
        pkgs_malformed = 1
        next
    }
    pkgs_cnt++
    pkg = $1
    if (pkg ~ /^(firewall|firewall4|nftables(-.*)?|luci-.*|uhttpd(-.*)?|rpcd(-.*)?|dnsmasq(-.*)?|odhcpd(-.*)?|odhcp6c|ppp|ppp-.*|kmod-ppp.*)$/) {
        if (!seen_bad_pkg[pkg]++) {
            bad_pkgs = (bad_pkgs ? bad_pkgs ", " : "") pkg
        }
    }
    next
}

sec == "dropbear" {
    if (trim($0) == "") next
    eq = index($0, "=")
    if (eq > 1) {
        db[substr($0, 1, eq - 1)] = substr($0, eq + 1)
    }
    next
}

sec == "laser" {
    if (trim($0) == "") next
    eq = index($0, "=")
    if (eq > 1) {
        las[substr($0, 1, eq - 1)] = substr($0, eq + 1)
    }
    next
}

END {
    if (!saw_begin) framing_err = (framing_err ? framing_err : "empty or unframed output")
    if (saw_begin && !saw_end) framing_err = (framing_err ? framing_err : "truncated output (missing @end)")
    req_secs = "listen pon0_addr sysctl bridge_vf bridge_ports bridge_vlan procs pkgs dropbear laser"
    nreq = split(req_secs, rlist, " ")
    missing_secs = ""
    for (i = 1; i <= nreq; i++) {
        if (!sec_seen[rlist[i]]) {
            missing_secs = (missing_secs ? missing_secs "," : "") rlist[i]
        }
    }
    if (framing_err != "" || missing_secs != "") {
        msg = framing_err
        if (missing_secs != "") msg = (msg ? msg "; " : "") "missing section(s): " missing_secs
        add_fail("framing", msg)
        printf "RESULT: FAIL (%d finding(s), %d check(s))\n", findings, checks
        exit 1
    }

    # 1. Listening sockets
    if (listen_err != "") {
        add_fail("listen", listen_err)
    } else if (listen_malformed || listen_tool == "") {
        add_fail("listen", "malformed socket output")
    } else if (unexp_listen != "") {
        add_fail("listen", "unexpected listener(s): " unexp_listen)
    } else if (ssh_ok == 0) {
        add_fail("listen", "expected 192.168.3.1:22 listener not found")
    } else {
        add_pass("listen", "only 192.168.3.1:22 listening (no 0.0.0.0/::)")
    }

    # 2. pon0 IPv4/IPv6 addresses
    if (pon0_err != "") {
        add_fail("pon0_addr", pon0_err)
    } else if (pon0_rc != 0 || !pon0_hdr) {
        add_fail("pon0_addr", "pon0 interface missing or malformed ip addr output")
    } else if (pon0_ips != "") {
        add_fail("pon0_addr", "pon0 has IP address(es): " pon0_ips)
    } else {
        dis6 = (sysctl["pon0_disable_ipv6"] != "" ? sysctl["pon0_disable_ipv6"] : "MISSING")
        note6 = (dis6 == "1" ? "disable_ipv6=1" : "NOTE: set net.ipv6.conf.pon0.disable_ipv6=1")
        add_pass("pon0_addr", "pon0 has zero IPv4/IPv6 addresses (" note6 ")")
    }

    # 3. IPv4 forwarding
    if (sysctl["ipv4_forward"] == "0") {
        add_pass("ip_forward", "net.ipv4.ip_forward=0")
    } else {
        add_fail("ip_forward", "net.ipv4.ip_forward=" sysctl["ipv4_forward"] " (expected 0)")
    }

    # 4. IPv6 forwarding
    if (sysctl["ipv6_all_forwarding"] == "0" && sysctl["ipv6_default_forwarding"] == "0") {
        add_pass("ipv6_forwarding", "ipv6.conf.{all,default}.forwarding=0")
    } else {
        add_fail("ipv6_forwarding", "all=" sysctl["ipv6_all_forwarding"] " default=" sysctl["ipv6_default_forwarding"] " (expected 0)")
    }

    # 5. Bridge vlan_filtering
    if (vf_val == "1") {
        add_pass("vlan_filtering", "br-lan vlan_filtering=1")
    } else {
        add_fail("vlan_filtering", "br-lan vlan_filtering=" vf_val " (expected 1)")
    }

    # 6. Bridge membership + VLAN isolation
    b_err = ""
    if (bports_err != "") {
        b_err = bports_err
    } else {
        if (!bport["lan1"]) b_err = (b_err ? b_err "; " : "") "lan1 missing from br-lan"
        if (!bport["pon0"]) b_err = (b_err ? b_err "; " : "") "pon0 missing from br-lan"
        if (bports_extra != "") b_err = (b_err ? b_err "; " : "") "unexpected br-lan port(s): " bports_extra
    }
    if (bvlan_err != "") {
        b_err = (b_err ? b_err "; " : "") bvlan_err
    } else if (!bvlan_hdr || bvlan_malformed) {
        b_err = (b_err ? b_err "; " : "") "malformed bridge vlan show output"
    } else {
        if (vlan_has["pon0", 1]) {
            b_err = (b_err ? b_err "; " : "") "VID 1 present on pon0 (management leak)"
        }
        if (!vlan_has["lan1", 1]) {
            b_err = (b_err ? b_err "; " : "") "VID 1 missing on lan1"
        }
        if (!vlan_has["br-lan", 1]) {
            b_err = (b_err ? b_err "; " : "") "VID 1 missing on br-lan"
        }
        isp_list = ""
        isp_cnt = 0
        for (v in vlan_seen) {
            vn = v + 0
            if (vn == 1) continue
            if (vlan_has["br-lan", vn]) {
                b_err = (b_err ? b_err "; " : "") "VID " vn " present on br-lan (local!=0 / CPU exposed)"
            }
            if (vlan_has["pon0", vn]) {
                if (!vlan_has["lan1", vn]) {
                    b_err = (b_err ? b_err "; " : "") "ISP VID " vn " on pon0 missing on lan1"
                } else {
                    isp_cnt++
                    isp_list = (isp_list ? isp_list "," : "") vn
                }
            }
        }
        if (vlan_wide["br-lan"] != "") {
            b_err = (b_err ? b_err "; " : "") "wide VID range on br-lan: " vlan_wide["br-lan"]
        }
        if (vlan_wide["pon0"] != "") {
            b_err = (b_err ? b_err "; " : "") "wide VID range on pon0: " vlan_wide["pon0"]
        }
        if (isp_cnt == 0) {
            b_err = (b_err ? b_err "; " : "") "no shared ISP VLAN configured on lan1+pon0"
        }
    }
    if (b_err != "") {
        add_fail("bridge_isolation", b_err)
    } else {
        add_pass("bridge_isolation", "br-lan has lan1+pon0, VID 1 omits pon0, ISP VLAN(s) " isp_list " local=0")
    }

    # 7a. Unexpected daemons
    if (procs_err != "") {
        add_fail("daemons", procs_err)
    } else if (procs_malformed || procs_cnt == 0) {
        add_fail("daemons", "malformed or empty process list")
    } else if (bad_procs != "") {
        add_fail("daemons", "unexpected daemon(s) running: " bad_procs)
    } else {
        add_pass("daemons", "zero unexpected daemons running")
    }

    # 7b. Unexpected packages
    if (pkgs_err != "") {
        add_fail("packages", pkgs_err)
    } else if (pkgs_malformed || pkgs_cnt == 0) {
        add_fail("packages", "malformed or empty package list")
    } else if (bad_pkgs != "") {
        add_fail("packages", "unexpected package(s) installed: " bad_pkgs)
    } else {
        add_pass("packages", "zero unexpected packages installed (" pkgs_tool ")")
    }

    # 8. Dropbear auth & binding note
    uci_avail = (db["uci_available"] == "1")
    db_if = db["uci_interface"]
    db_pw = db["uci_password_auth"]
    db_rpw = db["uci_root_password_auth"]
    ak_cnt = (db["authorized_keys_count"] ~ /^[0-9]+$/ ? db["authorized_keys_count"] + 0 : -1)
    rsh = db["root_shadow"]
    pw_off = (db_pw == "off" || db_pw == "0" || db_rpw == "off" || db_rpw == "0")
    if (ak_cnt < 0 || rsh == "") {
        add_fail("dropbear_auth", "malformed dropbear/shadow metadata")
    } else if (uci_avail && db_if != "lan") {
        add_fail("dropbear_auth", "dropbear UCI Interface=\"" db_if "\" (expected \"lan\")")
    } else if (rsh == "empty" && !pw_off) {
        add_fail("dropbear_auth", "root password is empty while Dropbear password auth is enabled")
    } else if (ak_cnt > 0 && (pw_off || rsh == "locked")) {
        add_pass("dropbear_auth", "key-only SSH hardened (authorized_keys=" ak_cnt ", root_shadow=" rsh ")")
    } else {
        add_pass("dropbear_auth", "root_shadow=" rsh " authorized_keys=" ak_cnt " (NOTE: add SSH key to /etc/dropbear/authorized_keys and set PasswordAuth=off RootPasswordAuth=off)")
    }

    # 9. Optical laser / tx-disable safety status
    u_las = las["uci_laser"]
    d_las = las["dbg_laser"]
    e_line = las["epon_laser_line"]
    g_line = las["gpio_regs_line"]
    tx_dis_optic = "NA"
    epon_las = "MISSING"
    tx_dis_gpio = "NA"
    if (e_line != "" && e_line != "MISSING") {
        if (match(e_line, /^laser [01]( |$)/)) {
            epon_las = substr(e_line, 7, 1)
        } else {
            epon_las = "MALFORMED"
        }
        if (match(e_line, /tx_dis_optic=[01]/)) {
            tx_dis_optic = substr(e_line, RSTART + 13, 1)
        }
    }
    if (g_line != "" && g_line != "MISSING") {
        if (match(g_line, /tx_dis_gpio=(-1|[01])/)) {
            tx_dis_gpio = substr(g_line, RSTART + 12, RLENGTH - 12)
        } else {
            tx_dis_gpio = "MALFORMED"
        }
    }
    hw_las = (d_las != "" && d_las != "MISSING" ? d_las : epon_las)
    if (hw_las == "MISSING" || hw_las == "") {
        add_fail("laser", "rtl9603d-pon laser/tx-disable status unavailable")
    } else if ((hw_las != "0" && hw_las != "1") || tx_dis_gpio == "MALFORMED" || epon_las == "MALFORMED") {
        add_fail("laser", "malformed laser/tx-disable status")
    } else if (hw_las == "1" && u_las != "1") {
        add_fail("laser", "optical laser ON without gr6011.pon.laser=1 opt-in (uci=" u_las ")")
    } else if (hw_las == "0" && tx_dis_gpio == "0") {
        add_fail("laser", "tx-disable GPIO deasserted (0) while laser reported OFF")
    } else if (hw_las == "0" && tx_dis_optic == "0") {
        add_fail("laser", "WSDS tx_dis_optic=0 while laser reported OFF")
    } else if (hw_las == "1" && tx_dis_gpio == "1") {
        add_fail("laser", "laser reported ON while tx-disable GPIO asserted (1)")
    } else if (hw_las == "0") {
        add_pass("laser", "laser=OFF, tx-disable asserted (uci=" u_las ", gpio=" tx_dis_gpio ", optic=" tx_dis_optic ")")
    } else {
        add_pass("laser", "laser=ON via explicit UCI opt-in, tx-disable released (uci=1, gpio=" tx_dis_gpio ", optic=" tx_dis_optic "; NOTE: ensure fiber is seated)")
    }

    if (findings > 0) {
        printf "RESULT: FAIL (%d finding(s), %d check(s))\n", findings, checks
        exit 1
    }
    printf "RESULT: PASS (0 findings, %d check(s))\n", checks
    exit 0
}
'
