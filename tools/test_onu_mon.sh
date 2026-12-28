#!/bin/sh
set -eu
cd "$(dirname "$0")/onu-mon/www"
cgi="cgi-bin/onu-mon"
page=onu-mon.html
for file in "$cgi" ../../test_onu_mon.sh; do
    test -x "$file"
    sh -n "$file"
    if command -v shellcheck >/dev/null; then shellcheck -s sh "$file"; fi
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/empty"
sed "s|^config=.*|config=$tmp/conf|" "$cgi" > "$tmp/cgi"
for tool in timeout awk; do ln -s "$(command -v "$tool")" "$tmp/$tool"; done
cat > "$tmp/dbclient" <<'MOCK'
#!/bin/sh
test "$*" = '-T -i /etc/dropbear/onu_mon_ed25519 root@192.168.3.1 pon-track --jsonl' || exit 2
printf '%s\n' "$sample"
exit "$rc"
MOCK
chmod +x "$tmp/dbclient"
export sample rc
rc=0
sample='{"schema":1,"sys":{"load1":"0.10"},"net":{"pon0":{"speed":null}},"pon":{"laser":0},"optics":{"has_ddm":true}}'
run() {
    result=$(cd "$tmp/empty" && TMPDIR=$PWD QUERY_STRING='host=-oProxyCommand=bad;touch injected' PATH="$tmp" /bin/sh "$tmp/cgi")
    for h in 'Content-Type: application/json' 'Cache-Control: no-store' 'X-Content-Type-Options: nosniff'; do
        printf '%s\n' "$result" | grep -Fqx "$h$(printf '\r')"
    done
    body=$(printf '%s\n' "$result" | tail -1)
    if [ "$1" = 200 ]; then
        test "$body" = "$sample" || { echo "$result"; exit 1; }
    else
        printf '%s\n' "$result" | grep -q "^Status: $1 "
        printf '%s\n' "$body" | grep -Eq '^\{"ok":false,"error":"[^"]+"\}$'
    fi
}
run 200
# shellcheck disable=SC2016
for entry in 'ONU_HOST=-x' 'ONU_USER=x;touch injected' 'ONU_HOST=$(touch injected)' 'ONU_TIMEOUT=0'; do
    echo "$entry" > "$tmp/conf"
    run 503
done
rm "$tmp/conf"
rc=1
run 502
rc=0
for sample in 'garbage' '{"schema":1,}' '{"schema":1,"a":bad}' '{"schema":10}' '{"schema":2}' '{"schema":1}
{}' '{"schema":1}
'; do run 502; done
rm -f "$tmp/dbclient"
run 503
# HTTP fast-path (ONU_URL) checks
cat > "$tmp/curl" <<'MOCK'
#!/bin/sh
test "$*" = '-fsS --max-time 3 http://192.168.3.1:9100/metrics' || exit 2
printf '%s\n' "$sample"
exit "$rc"
MOCK
chmod +x "$tmp/curl"
rc=0
sample='{"schema":1,"sys":{"load1":"0.10"},"net":{"pon0":{"speed":null}},"pon":{"laser":0},"optics":{"has_ddm":true}}'
printf 'ONU_URL=http://192.168.3.1:9100/metrics\n' > "$tmp/conf"
run 200
rc=1
run 502
rc=0
sample='{"schema":2}'
run 502
for badurl in 'ONU_URL=https://192.168.3.1/metrics' 'ONU_URL=http://192.168.3.1:9100/metrics;id' 'ONU_URL=http://user@192.168.3.1/metrics' 'ONU_URL=http://192.168.3.1/metrics?x=1'; do
    echo "$badurl" > "$tmp/conf"
    run 503
done
rm -f "$tmp/conf" "$tmp/curl"
test -z "$(ls -A "$tmp/empty")"
if grep -Ei 'localStorage|sessionStorage|indexedDB|document\.cookie|https?://|innerHTML' "$page"; then exit 1; fi
sed -n '/^<script>$/,/^<\/script>$/p' "$page" | sed '1d;$d' > "$tmp/page.js"
test -s "$tmp/page.js"
if command -v node >/dev/null; then node --check "$tmp/page.js"; fi
if command -v lizard >/dev/null; then lizard -C 10 -w "$tmp/page.js"; fi
if command -v node >/dev/null; then
    node - "$tmp/page.js" <<'JS'
const assert=require('assert').strict;
const vm=require('vm');
const noop=()=>{};
const ctx=new Proxy({}, {get:()=>noop});
const element=()=>({append:noop,replaceChildren:noop,setAttribute:noop,style:{},
  clientWidth:300,getContext:()=>ctx});
const elements={cap:{value:'60'},poll:{value:'2'}};
let response, time=0;
const sandbox={document:{getElementById:id=>elements[id]??=element(),createElement:element},
  devicePixelRatio:1,getComputedStyle:()=>({getPropertyValue:noop}),
  matchMedia:()=>({addEventListener:noop}),window:{addEventListener:noop},
  setTimeout:noop,clearTimeout:noop,AbortController,performance:{now:()=>time},
  fetch:async()=>response};
const run=source=>vm.runInNewContext(source,sandbox);
run(require('fs').readFileSync(process.argv[2],'utf8'));
function reading(i,antiflap){
  const port={rx_bytes:i*1000000,tx_bytes:0,rx_packets:i*100,tx_packets:0};
  const body={schema:1,thermal:{soc_mc:null},
    sys:{cpu_user:i,cpu_idle:3*i,cpu_sys:0,cpu_iowait:0,cpu_irq:0,cpu_softirq:0},
    net:{pon0:port,eth0:{...port,rx_packets:i}}};
  if(antiflap!==undefined) body.antiflap=antiflap;
  return {ok:true,json:async()=>body};
}
(async()=>{
  response=reading(0);
  await run('refresh()');
  assert.equal(run('fmt(previous.soc)'),'--');
  assert.equal(elements.antiflap.hidden,true);
  for(response of [{ok:false,status:502},{ok:false,status:503},{ok:true,json:()=>JSON.parse('{')}]){
    await run('refresh()');
    assert.equal(elements.error.hidden,false);
    assert.equal(run('points.length'),1);
  }
  time=1000;
  response=reading(1);
  await run('refresh()');
  assert.equal(elements.error.hidden,true);
  assert.equal(run('previous.cpu'),25);
  assert.equal(run('previous.pon0'),8);
  assert.equal(run('previous.bypass'),99);
  /* Antiflap malformed, monitoring, cooldown-parked, and latched-parked states */
  for(const bad of [null,{mode:123,latched:'bad',trips:'x'},{present:false,mode:null}]){
    time+=1000;
    response=reading(2,bad);
    await run('refresh()');
    assert.equal(elements.antiflap.hidden,true);
  }
  time+=1000;
  response=reading(3,{present:true,mode:'monitoring',latched:false,trips:0,max_trips:3,
    flaps_short:1,flaps_long:2,retry_in_s:null,reason:'none'});
  await run('refresh()');
  assert.equal(elements.antiflap.hidden,true);
  time+=1000;
  response=reading(4,{present:true,mode:'parked',latched:false,trips:1,max_trips:3,
    flaps_short:5,flaps_long:5,retry_in_s:185,reason:'short_window_5_in_120s'});
  await run('refresh()');
  assert.equal(elements.antiflap.hidden,false);
  assert.equal(elements.antiflap.className,'warn');
  assert.ok(elements.antiflap.textContent.includes('COOLDOWN'));
  assert.ok(elements.antiflap.textContent.includes('3m 5s'));
  assert.ok(elements.antiflap.textContent.includes('short_window_5_in_120s'));
  assert.equal(elements.status.textContent,'PARKED');
  assert.equal(elements.status.className,'badge warn');
  time+=1000;
  response=reading(5,{present:true,mode:'parked',latched:true,trips:3,max_trips:3,
    flaps_short:5,flaps_long:12,retry_in_s:null,reason:'short_window_5_in_120s'});
  await run('refresh()');
  assert.equal(elements.antiflap.hidden,false);
  assert.equal(elements.antiflap.className,'bad');
  assert.ok(elements.antiflap.textContent.includes('LATCHED OFF'));
  assert.ok(elements.antiflap.textContent.includes('unpark'));
  assert.equal(elements.status.textContent,'PARKED (LATCHED)');
  assert.equal(elements.status.className,'badge bad');
  run('points.push(...Array(70).fill(previous)); render()');
  assert.equal(run('points.length'),60);
  elements.clear.onclick();
  assert.equal(run('points.length'),0);
  assert.equal(run('previous'),null);
  assert.equal(elements.antiflap.hidden,true);
})().catch(err=>{console.error(err);process.exitCode=1;});
JS
fi
echo 'ONU monitor checks passed'
