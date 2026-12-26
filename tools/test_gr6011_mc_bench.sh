#!/bin/sh
set -eu
cd "$(dirname "$0")"
bench=./gr6011_mc_bench.sh
tmp=$(mktemp -d "$PWD/.mc-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM
mkdir "$tmp/bin" "$tmp/scratch"
ln -s "$(command -v awk)" "$tmp/bin/awk"
export LOG="$tmp/log" TMPDIR="$tmp/scratch"
cat > "$tmp/bin/ssh" <<'MOCK'
#!/bin/sh
printf 'ssh %s\n' "$*" >> "$LOG"
case ${MODE-good} in
    fail) exit 255;;
    bad) printf '%s\n' "$BAD";;
    empty) echo '{}'; echo @audit; exit;;
    *) echo '{"sys":{"mem_total_kb":42,"irq_err":0},"thermal":{"soc_mc":123},"optics":{"rx_dbm_x10":-150},"pon":{"oam_up":1,"fec_corr":18446744073709551615},"net":{"pon0":{"rx_errors":5},"lan1":{"rx_errors":8},"eth0":{"rx_errors":99}},"extra":[true,false,null,1.2e3,"a\"b"]}';;
esac
printf '%s\n' @audit 'processes 20' 'overlay 99 5 94' 'ipv4 0' 'ipv6 1' 'modules 11' 'bind router:22'
MOCK
cat > "$tmp/bin/ping" <<'MOCK'
#!/bin/sh
echo "ping $*" >> "$LOG"
printf '%s\n' 'time=2 ms' 'time=5 ms' '0% packet loss' 'rtt min/avg/max/mdev = 2/3.5/5/1 ms'
MOCK
cat > "$tmp/bin/iperf3" <<'MOCK'
#!/bin/sh
echo "iperf3 $*" >> "$LOG"
MOCK
cat > "$tmp/bin/sleep" <<'MOCK'
#!/bin/sh
kill -"$SIGNAL" "$PPID"
MOCK
chmod 755 "$tmp/bin/ssh" "$tmp/bin/ping" "$tmp/bin/iperf3" "$tmp/bin/sleep"
expect() {
    expected=$1
    shift
    status=0
    PATH="$tmp/bin" "$bench" "$@" >"$tmp/out" 2>"$tmp/err" || status=$?
    if [ "$status" != "$expected" ]; then
        cat "$tmp/err" >&2
        echo "Expected $expected, got $status for $*" >&2
        exit 1
    fi
}
expect 0 --help
expect 0 --dry-run --samples 10000 --interval 86400 --output "$tmp/data"
grep -q 'pon-track --jsonl' "$tmp/out"
for arg in --unknown --samples --host --output --interval --target-ip --ping-host --iperf-host --ssh-opts; do
    expect 2 "$arg"
done
for n in 0 01 -1 +2 1.1 10001 999999999999999999999; do expect 2 --samples "$n"; done
expect 2 --interval 86401
expect 2 --host -V
expect 2 --ping-host 'bad host'
[ ! -e "$LOG" ] && [ ! -e "$tmp/data" ] || exit 1
expect 0 --samples 2 --interval 0 --host router --ssh-opts '-p 2222' \
    --target-ip wan --ping-host target --iperf-host server --output "$tmp/data"
[ ! -s "$tmp/out" ]
[ "$(grep -c '^ssh -p 2222 router pon-track --jsonl' "$LOG")" = 2 ]
grep -q '^ping -c 5 wan$' "$LOG"
grep -q '^iperf3 -c server$' "$LOG"
grep -q 'avg_ms=3.5 jitter_ms=3.000 loss=0%' "$tmp/err"
awk -F '\t' '
NF!=32 {exit 1}
NR==1 {if ($18!="pon0_rx_errors" || $22!="lan1_rx_errors") exit 1; next}
$1!=NR-1 || $2!=42 || $3!="NA" || $6!=123 || $8!=-150 || $12!=1 ||
$13 !~ /^18446744073709551615$/ || $18!=5 || $22!=8 || $24!="0" ||
$25!=20 || $26!=99 || $27!=5 || $28!=94 || $29!="0" || $30!=1 ||
$31!=11 || $32!="router:22" {exit 1}
END {if(NR!=3) exit 1}' "$tmp/data"
MODE=fail expect 255
export BAD
for BAD in '' '[]' '{bad}' '{"a":01}' '{"x":true,}' '{"a":"\q"}' '{} junk' '{}
{}'; do
    MODE=bad expect 3
    [ ! -s "$tmp/out" ]
done
rm "$tmp/bin/iperf3" "$tmp/bin/ping"
MODE=empty expect 0 --iperf-host server --ping-host wan
grep -q 'iperf3 unavailable' "$tmp/err"
grep -q 'ping unavailable' "$tmp/err"
grep -q 'NA' "$tmp/out"
SIGNAL=TERM expect 143 --samples 2
SIGNAL=INT expect 130 --samples 2
[ -z "$(ls -A "$TMPDIR")" ]
echo 'PASS: CLI, TSV, optional probes, SSH failure, JSONL validation and signal cleanup'
