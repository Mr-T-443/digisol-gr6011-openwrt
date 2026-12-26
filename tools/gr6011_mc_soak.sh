#!/bin/sh
# One foreground connection per observation. No remote temporary files.
set -uf
export LC_ALL=C
usage() {
 cat <<'HELP'
Usage: gr6011_mc_soak.sh --host [user@]host [options]
 --samples N (1..86400, default 2) --interval S (0..86400, default 60)
 --ssh-opts "..." (space-separated -p PORT, -i PATH, -q, -T,
                   -o BatchMode=yes or -o ConnectTimeout=N)
 --max-oam-lost-delta N --max-dereg-delta N (default 0)
 --max-fec-uncorr-delta N --max-crc8-delta N (default 0)
 --max-soc-mc N (85000) --max-bosa-mc N (75000)
 --min-mem-avail-kb N (20480) --max-eth0-ratio-pct N (optional)
 --output FILE (local TSV, overwrite) --dry-run --help
Deltas since first available value. Ratio uses RX+TX bytes on each interface.
SKIP indicates missing data or no denominator. RESET starts a new baseline.
Exit 0 pass, 1 breach or collection error, 2 invalid arguments.
HELP
}
bad() { echo "Invalid arguments. See --help" >&2; exit 2; }
number() {
 case $1 in ''|*[!0-9]*|0?*) bad;; esac
 [ "${#1}" -le 9 ] && [ "$1" -le "$2" ] || bad
}
host="" opts="" output="" dry=0 samples=2 interval=60
lost=0 dereg=0 fec=0 crc=0 soc=85000 bosa=75000 mem=20480 ratio=off
while [ "$#" -gt 0 ]; do
 case $1 in
 --help) usage; exit 0;;
 --dry-run) dry=1; shift; continue;;
 esac
 [ "$#" -ge 2 ] || bad
 case $1 in
 --host)
  case $2 in ''|-*|@*|*@|*@-*|*@*@*|*[!a-zA-Z0-9_.@:-]*) bad;; esac
  host=$2;;
 --ssh-opts) opts=$2;;
 --output) case $2 in ''|-*) bad;; esac; output=$2;;
 --samples) number "$2" 86400; [ "$2" -gt 0 ] || bad; samples=$2;;
 --interval) number "$2" 86400; interval=$2;;
 *)
  number "$2" 999999999
  case $1 in
  --max-oam-lost-delta) lost=$2;;
  --max-dereg-delta) dereg=$2;;
  --max-fec-uncorr-delta) fec=$2;;
  --max-crc8-delta) crc=$2;;
  --max-soc-mc) soc=$2;;
  --max-bosa-mc) bosa=$2;;
  --min-mem-avail-kb) mem=$2;;
  --max-eth0-ratio-pct) ratio=$2;;
  *) bad;;
  esac;;
 esac
 shift 2
done
[ -n "$host" ] || bad
# Intentional splitting with globbing disabled. Validate complete argument pairs.
# shellcheck disable=SC2086
set -- $opts
validate_opts() {
 while [ "$#" -gt 0 ]; do
  case $1 in
  -q|-T) shift; continue;;
  -p) number "${2-}" 65535; [ "$2" -gt 0 ] || bad;;
  -i) case ${2-} in ''|-*|*[!a-zA-Z0-9_./-]*) bad;; esac;;
  -o) case ${2-} in
      BatchMode=yes) ;;
      ConnectTimeout=*) number "${2#*=}" 86400;;
      *) bad;;
      esac;;
  *) bad;;
  esac
  shift 2
 done
}
validate_opts "$@"
# Variables in the fixed command expand only on the ONU.
# shellcheck disable=SC2016
remote='set -e
pon-track --jsonl
for dev in eth0 lan1 pon0; do
 for dir in rx tx; do
  read -r n < "/sys/class/net/$dev/statistics/${dir}_bytes"
  echo "$n"
 done
done
head -n 1 /proc/stat
status=$(oamd -s)
echo "$status" | grep -E "^(oam_lost|deregistered)[[:space:]]+[0-9]+$" || :'
if [ "$dry" = 1 ]; then
 printf 'dry-run ssh %s %s (%s samples, interval %ss)\n%s\n' "$opts" "$host" "$samples" "$interval" "$remote"
 exit 0
fi
monitor() {
i=1
while [ "$i" -le "$samples" ]; do
 # Only the constant remote script is passed as a command.
 # shellcheck disable=SC2029
 if snapshot=$(ssh "$@" "$host" "$remote" </dev/null); then
  printf '%s\n' "$snapshot"
 else
  echo SSH_ERROR
 fi
 echo END_SAMPLE
 i=$((i+1))
 if [ "$i" -le "$samples" ]; then sleep "$interval" || break; fi
done | awk -v count="$samples" -v ratio="$ratio" \
 -v limits="$lost $dereg $fec $crc $soc $bosa $mem" '
BEGIN {
 OFS="\t"
 split(limits,lim)
 split("oamd.oam_lost oamd.dereg pon.fec_uncorr pon.crc8 thermal.soc_mc thermal.bosa_mc sys.mem_avail_kb",key)
 print "sample","result","oam_lost_delta","dereg_delta","fec_uncorr_delta","crc8_delta","soc_mc","bosa_mc","mem_avail_kb","eth0_ratio_pct","cpu_idle_ticks"
}
# Parse the object/scalar subset emitted by pon-track, including quoted strings.
function take(re,    t) {
 if (!match(s,re)) return ""
 t=substr(s,1,RLENGTH)
 s=substr(s,RLENGTH+1)
 sub(/^[ \t\r]*/,"",s)
 return t
}
function object(prefix,depth,    k,v) {
 if (depth>8 || !take("^[{]")) return 0
 if (take("^[}]")) return 1
 do {
  k=take("^\"[A-Za-z0-9_]+\"")
  if (!k || !take("^:")) return 0
  k=prefix substr(k,2,length(k)-2)
  if (k in data) return 0
  if (substr(s,1,1)=="{") {
   data[k]="object"
   if (!object(k ".",depth+1)) return 0
  } else {
   v=take("^(null|true|false|-?(0|[1-9][0-9]*)([.][0-9]+)?([eE][+-]?[0-9]+)?)")
   if (v=="") {
    if (!match(s,/^"([^"\\[:cntrl:]]|\\(["\\\/bfnrt]|u[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]))*"/)) return 0
    s=substr(s,RLENGTH+1)
    sub(/^[ \t\r]*/,"",s)
    v="string"
   }
   data[k]=v
  }
 } while (take("^,"))
 return take("^[}]")!=""
}
function valid(    i,v,n) {
 s=line[1]
 sub(/^[ \t]*/,"",s)
 if (rows<8 || !object("",0) || length(s)) return 0
 for(i=9;i<=rows;i++) {
  if(line[i] !~ /^(oam_lost|deregistered)[ \t]+[0-9]+$/) return 0
  split(line[i],fields)
  v=key[fields[1]=="oam_lost"?1:2]
  if(data[v]=="" || data[v]=="null") data[v]=fields[2]
 }
 for(i=1;i<=7;i++) {
  v=data[key[i]]
  if (v=="" || v=="null") continue
  if (v !~ /^[0-9]+$/ && !((i==5 || i==6) && v ~ /^-[0-9]+$/)) return 0
  n++
 }
 for(i=2;i<=7;i++) if(line[i] !~ /^[0-9]+$/) return 0
 return n && split(line[8],ticks)>=5 && line[8] ~ /^cpu[ \t]+[0-9]+([ \t]+[0-9]+)+$/
}
# Keep unsigned 64-bit counter strings intact even on double-only awk.
function delta(v,b,    i,j,x,borrow,out) {
 if(length(v)<16) return sprintf("%.0f",v-b)
 j=length(b)
 for(i=length(v);i;i--) {
  x=substr(v,i,1)-borrow
  if(j>0) x-=substr(b,j--,1)
  borrow=(x<0)
  out=(x+10*borrow) out
 }
 sub(/^0+/,"",out)
 return length(out)?out:"0"
}
function reset(k,v,    old) {
 old=prev[k]
 if (length(v)<length(old) || (length(v)==length(old) && ("x" v)<("x" old))) {
  print "WARN counter reset",k > "/dev/stderr"
  prev[k]=base[k]=v
  return 1
 }
 prev[k]=v
 return 0
}
function checkval(v,bad) {
 if(bad) failed=1
 return (bad?"FAIL":"PASS") "=" v
}
function report(    i,k,v,r,a,b,d,cpu) {
 failed=0
 for(i=1;i<=7;i++) {
  k=key[i]
  v=data[k]
  result[i]="SKIP"
  if(v=="" || v=="null") continue
  if(i<=4) {
   if(reset(k,v)) { result[i]="RESET"; continue }
   if(!(k in base)) base[k]=v
   v=delta(v,base[k])
  }
  result[i]=checkval(v,i==7?v+0<lim[i]+0:v+0>lim[i]+0)
 }
 r="SKIP"
 if(ratio!="off") {
  for(i=2;i<=7;i++) if(reset("bytes" i,line[i])) d=1
  for(i=2;i<=7;i++) {
   k="bytes" i
   if(d || !(k in base)) base[k]=line[i]
   if(i<=3) a+=delta(line[i],base[k])
   else b+=delta(line[i],base[k])
  }
  if(d) r="RESET"
  else if(b) r=checkval(sprintf("%.4f",100*a/b),100*a>ratio*b)
 }
 split(line[8],cpu)
 print sample,(failed?"FAIL":"PASS"),result[1],result[2],result[3],result[4],result[5],result[6],result[7],r,cpu[5]
 failures+=failed
}
$0=="END_SAMPLE" {
 sample++
 if(valid()) report()
 else {
  failures++
  print sample,"FAIL",(line[1]=="SSH_ERROR"?"SSH_ERROR":"INVALID_SAMPLE"),"-","-","-","-","-","-","-","-"
 }
 fflush()
 for(k in data) delete data[k]
 rows=0
 next
}
{ line[++rows]=$0 }
END {
 if(sample!=count || rows) failures++
 print "ROLLUP",(failures?"FAIL":"PASS"),"samples=" sample,"failed=" failures+0
 exit (failures?1:0)
}'
}
if [ -n "$output" ]; then
 monitor "$@" > "$output" || exit 1
else
 monitor "$@" || exit 1
fi
