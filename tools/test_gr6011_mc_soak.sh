#!/bin/sh
set -eu
cd "$(dirname "$0")"
work=$(mktemp -d "$PWD/.soak.XXXXXX")
trap 'rm -rf "$work"' EXIT
export work PATH="$work:$PATH"
cat > "$work/ssh" <<'MOCK'
#!/bin/sh
set -eu
n=$(cat "$work/n")
echo $((n+1)) > "$work/n"
case $* in *"root@onu.test"*"pon-track --jsonl"*"/sys/class/net/"*"/proc/stat"*"oamd -s"*) ;; *) exit 9;; esac
lost=10 dereg=3 fec=4 crc=5 soc=50000 bosa=40000 mem=30000
eth=$((100+n*2))
case $scenario in
 ssh) exit 255;;
 malformed) echo '{"sys":{"mem_avail_kb":30000},}';;
 truncated) echo '{"sys":{"mem_avail_kb":30000}';;
 empty) echo '{}';;
 *)
 case $scenario in
 large) lost="1844674407370955161$n";;
 fallback) lost=null;;
 lost) lost=$((10+n));;
 dereg) dereg=$((3+n));;
 fec) fec=$((4+n));;
 crc) crc=$((5+n));;
 hot) soc=85001;;
 optics) bosa=75001;;
 memory) mem=20479;;
 wrap) lost=$((10-n)); eth=$((100-n));;
 restart) lost=$((10+n)); if [ "$n" = 2 ]; then lost=10; fi;;
 null) bosa=null; fec=null;;
 type) crc='"5"';;
 esac
 printf ' { "sys": {"mem_avail_kb":%s,"load1":"0.1"}, "thermal":{"soc_mc":%s,"bosa_mc":%s},"pon":{"fec_uncorr":%s,"crc8":%s},"oamd":{"present":true,"dereg":%s,"oam_lost":%s}}\n' "$mem" "$soc" "$bosa" "$fec" "$crc" "$dereg" "$lost"
 ;;
esac
printf '%s\n' "$eth" 0 "$((n*100))" 0 0 "$((n*100))"
echo 'cpu  1 2 3 4 5 6'
if [ "$scenario" = fallback ]; then echo "oam_lost $n"; fi
MOCK
chmod 755 "$work/ssh"
tests=0
run() {
 scenario=$1 expected=$2 pattern=$3
 export scenario
 shift 3
 echo 0 > "$work/n"
 rc=0
 ./gr6011_mc_soak.sh --host root@onu.test --interval 0 "$@" >"$work/log" 2>&1 || rc=$?
 if [ "$rc" != "$expected" ] || { [ -n "$pattern" ] && ! grep -Fq "$pattern" "$work/log"; }; then
  cat "$work/log"
  echo "FAIL $scenario $* (exit $rc)" >&2
  exit 1
 fi
 tests=$((tests+1))
}
run steady 0 failed=0 --ssh-opts '-p 22 -o BatchMode=yes'
run large 1 FAIL=1
run fallback 1 FAIL=1
run lost 1 FAIL=1
run dereg 1 FAIL=1
run fec 1 FAIL=1
run crc 1 FAIL=1
run lost 1 FAIL=2 --samples 3 --max-oam-lost-delta 1
run dereg 0 PASS=1 --max-dereg-delta 1
run fec 0 PASS=1 --max-fec-uncorr-delta 1
run crc 0 PASS=1 --max-crc8-delta 1
run hot 1 FAIL=85001
run optics 1 FAIL=75001
run memory 1 FAIL=20479
run steady 0 PASS=1.0000 --max-eth0-ratio-pct 1
run steady 1 FAIL=1.0000 --max-eth0-ratio-pct 0
run wrap 0 RESET --max-eth0-ratio-pct 0
run restart 0 RESET --samples 3 --max-oam-lost-delta 1
run null 0 SKIP
for mode in malformed truncated empty type; do run "$mode" 1 INVALID_SAMPLE; done
run ssh 1 SSH_ERROR
run steady 0 dry-run --dry-run --output "$work/file"
[ "$(cat "$work/n")" = 0 ] && [ ! -e "$work/file" ] || exit 1
run steady 0 Usage --help
run steady 0 '' --output "$work/file" --samples 1  || exit 1
awk -F '\t' 'NR==2 && NF==11 && $2=="PASS" {ok=1} END{exit !(ok && NR==3 && $1=="ROLLUP")}' "$work/file"
for value in 0 86401 -1 1.5 1a ''; do run bad 2 Invalid --samples "$value"; done
run bad 2 Invalid --interval 86401
run bad 2 Invalid --host -V
run bad 2 Invalid --ssh-opts '-o ProxyCommand=false'
run bad 2 Invalid --ssh-opts '-p'
run bad 2 Invalid --max-soc-mc -1
run bad 2 Invalid --unknown 1
run bad 2 Invalid --output
echo "PASS $tests mock cases"
