#!/bin/sh
set -efu
export LC_ALL=C

usage() {
    printf '%s\n' 'Usage: gr6011_mc_bench.sh [--host [user@]host] [--ssh-opts "options"]' \
        '  [--samples 1..10000] [--interval 0..86400] [--output FILE] [--dry-run]' \
        '  [--target-ip ADDRESS] [--ping-host HOST] [--iperf-host HOST]' \
        'Use "target" as either probe host to select --target-ip. Probes run locally.' \
        'SSH options are trusted whitespace-separated words. TSV defaults to stdout.'
}
fail() { printf '%s\n' "$*" >&2; exit 2; }
number() {
    case $1 in ''|*[!0-9]*|0?*|??????*) fail "Invalid integer: $1";; esac
    [ "$1" -ge "$2" ] && [ "$1" -le "$3" ] || fail "Outside $2..$3: $1"
}
# Factory management subnet, gateway at host 1.
subnet=192.168.3
host=root@$subnet.1
opts='' target='' ping_host='' iperf_host='' output=''
samples=1 interval=1 dry=0
while [ "$#" -gt 0 ]; do
    case $1 in
        --help|-h) usage; exit 0;;
        --dry-run) dry=1; shift; continue;;
        --host|--ssh-opts|--target-ip|--samples|--interval|--output|--ping-host|--iperf-host)
            case ${2-} in ''|--*) fail "Missing value for $1";; esac;;
        *) fail "Unknown option: $1";;
    esac
    case $1 in
        --host) host=$2;;
        --ssh-opts) opts=$2;;
        --target-ip) target=$2;;
        --ping-host) ping_host=$2;;
        --iperf-host) iperf_host=$2;;
        --output) output=$2;;
        --samples) number "$2" 1 10000; samples=$2;;
        --interval) number "$2" 0 86400; interval=$2;;
    esac
    shift 2
done
for addr in "$host" "$target" "$ping_host" "$iperf_host"; do
    case $addr in -*|*[!a-zA-Z0-9_.:@%-]*) fail "Invalid host: $addr";; esac
done
if [ "$ping_host" = target ]; then ping_host=${target:?--target-ip required}; fi
if [ "$iperf_host" = target ]; then iperf_host=${target:?--target-ip required}; fi

# Frame system data separately so extra JSON records cannot pass unnoticed.
remote=''
while IFS= read -r line; do remote="$remote$line
"; done <<'REMOTE'
pon-track --jsonl || exit 1
echo @audit
ps w | grep -v '\[' | awk 'END {if (NR) print "processes", NR-1}'
df -k /overlay | awk 'END {if (NR>1) print "overlay", $(NF-4), $(NF-3), $(NF-2)}'
awk '{print "ipv4", $1}' /proc/sys/net/ipv4/ip_forward 2>/dev/null
awk '{print "ipv6", $1}' /proc/sys/net/ipv6/conf/all/forwarding 2>/dev/null
lsmod | awk '!/^Module[[:space:]]/ && NF {n++} END {print "modules", n+0}'
(netstat -lntp 2>/dev/null || netstat -lnt 2>/dev/null) | awk '$1 ~ /^tcp/ && ($0 ~ /dropbear/ || ($4 ~ /:22$/ && ($7=="-" || NF==6))) {print "bind", $4}'
REMOTE
if [ "$dry" = 1 ]; then
    printf 'Would sample %s via SSH %s times, interval %ss, ping=%s iperf3=%s\n%s' \
        "$host" "$samples" "$interval" "${ping_host:-off}" "${iperf_host:-off}" "$remote"
    exit 0
fi

# No temporary files. Keep completed rows if interrupted.
child=''
stop() {
    trap - INT TERM
    if [ -n "$child" ]; then kill "$child" 2>/dev/null || :; fi
    exit "$1"
}
trap 'stop 130' INT
trap 'stop 143' TERM
if [ -n "$output" ]; then exec 3>"$output"; else exec 3>&1; fi

format_sample() {
    awk -v sample="$1" '
    function take(re,    lexeme) {
        sub(/^[ \t\r]+/, "", s)
        if (!match(s, re) || RSTART != 1) return ""
        lexeme=substr(s,1,RLENGTH)
        s=substr(s,RLENGTH+1)
        return lexeme
    }
    function bad() { invalid=1; exit 3 }
    function stringval(    t) {
        sub(/^[ \t\r]+/, "", s)
        if (!match(s, /^"([^"\\[:cntrl:]]|\\(["\\\/bfnrt]|u[[:xdigit:]][[:xdigit:]][[:xdigit:]][[:xdigit:]]))*"/)) bad()
        t=substr(s,1,RLENGTH)
        s=substr(s,RLENGTH+1)
        return substr(t,2,length(t)-2)
    }
    # Validate even unused fields. Keep integer lexemes intact for 64-bit counters.
    function value(path, depth,    obj,endchar,key,t) {
        if (depth>32) bad()
        obj=take("^[{]")
        if (obj || take("^[[]")) {
            endchar=obj ? "^}" : "^]"
            if (take(endchar)) return
            do {
                if (obj) {
                    key=stringval()
                    if (!take("^:")) bad()
                } else key="[]"
                value(path "/" key,depth+1)
            } while (take("^,"))
            if (!take(endchar)) bad()
        } else if (s ~ /^[ \t\r]*"/) {
            stringval()
        } else {
            sub(/^[ \t\r]+/, "", s)
            if (!match(s, /^(-?(0|[1-9][0-9]*)([.][0-9]+)?([Ee][+-]?[0-9]+)?|true|false|null)/)) bad()
            t=substr(s,1,RLENGTH)
            s=substr(s,RLENGTH+1)
            if (t!="null") data[path]=t
        }
    }
    function fields(group,names,    a,n,i) {
        n=split(names,a," ")
        for(i=1;i<=n;i++) {
            col[++count]=group "/" a[i]
            label[count]=(group ~ /^net/ ? substr(group,5) "_" : "") a[i]
        }
    }
    BEGIN {
        OFS="\t"
        fields("sys","mem_total_kb mem_free_kb mem_avail_kb slab_kb")
        fields("thermal","soc_mc bosa_mc")
        fields("optics","rx_dbm_x10 tx_dbm_x10 bias_ma vcc_mv")
        fields("pon","oam_up fec_corr fec_uncorr crc8")
        fields("net/pon0","rx_dropped tx_dropped rx_errors tx_errors")
        fields("net/lan1","rx_dropped tx_dropped rx_errors tx_errors")
        fields("sys","irq_err")
        fields("audit","processes overlay_kb used_kb free_kb ipv4 ipv6 modules bind")
    }
    NR==1 {
        s=$0
        if (s !~ /^[ \t\r]*{/) bad()
        value("",0)
        if (s !~ /^[ \t\r]*$/) bad()
        next
    }
    NR==2 { if ($0!="@audit") bad(); next }
    $1=="overlay" { data["/audit/overlay_kb"]=$2; data["/audit/used_kb"]=$3; data["/audit/free_kb"]=$4; next }
    $1=="bind" { binds=binds (length(binds)?",":"") $2; data["/audit/bind"]=binds; next }
    $1 ~ /^(processes|ipv4|ipv6|modules)$/ { data["/audit/" $1]=$2; next }
    { bad() }
    END {
        if (invalid || NR<2) exit 3
        if (sample==1) {
            printf "sample"
            for(i=1;i<=count;i++) printf "\t%s",label[i]
            print ""
        }
        printf "%s",sample
        for(i=1;i<=count;i++) {
            v=data["/" col[i]]
            printf "\t%s",length(v)?v:"NA"
        }
        print ""
    }'
}

i=1
while [ "$i" -le "$samples" ]; do
    # Globbing is disabled above. Only the explicitly supplied options split.
    # shellcheck disable=SC2086,SC2029
    raw=$(ssh $opts "$host" "$remote" </dev/null) || {
        rc=$?
        printf 'SSH or remote command failed at sample %s (%s)\n' "$i" "$rc" >&2
        exit "$rc"
    }
    rows=$(printf '%s\n' "$raw" | format_sample "$i") || {
        printf 'Invalid JSONL or audit output at sample %s\n' "$i" >&2
        exit 3
    }
    printf '%s\n' "$rows" >&3
    if [ "$i" -lt "$samples" ] && [ "$interval" -gt 0 ]; then
        sleep "$interval" &
        child=$!
        wait "$child"
        child=''
    fi
    i=$((i+1))
done
printf 'Collected %s sample(s) from %s. Missing readings appear as NA.\n' "$samples" "$host" >&2
printf '%s\n' "$rows" | awk -F '\t' '
    END {printf "Last sample: available=%s KiB, SoC=%s mC, OAM up=%s, uncorrected FEC=%s, IRQ errors=%s\n", $4,$6,$12,$14,$24}
' >&2
if [ -n "$ping_host" ]; then
    if command -v ping >/dev/null 2>&1; then
        replies=$(ping -c 5 "$ping_host" 2>&1) || :
        printf '%s\n' "$replies" | awk '
        BEGIN {loss=avg=jitter="NA"}
        /time[=<]/ {
            sub(/^.*time[=<]/,"")
            if (n++) {d=$1-prev; total+=(d<0?-d:d)}
            prev=$1+0
        }
        /packet loss/ {for(i=1;i<=NF;i++) if ($i ~ /%$/) loss=$i}
        /min\/avg\/max/ {split($4,a,"/"); avg=a[2]}
        END {
            if(n>1) jitter=sprintf("%.3f",total/(n-1))
            print "ping avg_ms=" avg, "jitter_ms=" jitter, "loss=" loss
        }' >&2
    else printf 'ping unavailable, skipped\n' >&2
    fi
fi
if [ -n "$iperf_host" ]; then
    if command -v iperf3 >/dev/null 2>&1; then
        iperf3 -c "$iperf_host" >&2 || printf 'iperf3 failed\n' >&2
    else printf 'iperf3 unavailable, skipped\n' >&2
    fi
fi
