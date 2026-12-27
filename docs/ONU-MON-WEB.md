# ONU monitor & `onu-sync` on OpenWrt

Standalone, zero-dependency, browser-RAM-only dashboard (**OpenWrt LuCI Bootstrap UI**, `18.6 KB`) served directly from any OpenWrt router (`uhttpd` `/www/onu-mon.html` + `/www/cgi-bin/onu-mon`). No LuCI packages, no persistent browser storage (`localStorage`/`sessionStorage`/`indexedDB`/cookies), no external URLs, and **zero historical data stored on the ONU or router**.

Since `master@7809812` (`hl-mc` CI `52070294784`), telemetry polling uses **`pon-track --serve 192.168.3.1:9100`** — a tiny (`35 KB` `-Os`) single-threaded read-only HTTP/1.0 server bound strictly to the isolated management IP — delivering **`~13 ms` direct / `~86 ms` CGI** responses with **zero Dropbear SSH handshakes or log spam**.

## Architecture

| Component | Runs On | Purpose |
| --- | --- | --- |
| `pon-track --serve 192.168.3.1:9100` (`pon-track.init`) | **DG-GR6011 (`hl-mc`)** | Read-only HTTP/1.0 JSON (`GET /metrics` or `GET /`, `200 OK`, `404`/`405` elsewhere, zero fork/crypto, bound strictly to `network.lan.ipaddr`) |
| `tools/onu-mon/www/onu-mon.html` | **Router** (`/www/`) | Standalone LuCI-style UI (`Overview` / `Optics & PON` / `Graphs` / `Interfaces` tabs, DPR-scaled Canvas charts, light/dark themes, strict `textContent`-only DOM) |
| `tools/onu-mon/www/cgi-bin/onu-mon` | **Router** (`/www/cgi-bin/`) | Validates `schema:1` JSON and proxies `ONU_URL` (HTTP fast path via `curl`/`uclient-fetch`/`wget`) with automatic SSH fallback when `ONU_URL` is unset |
| `tools/onu-mon/usr/sbin/onu-sync` | **Router** (`/usr/sbin/`) | Pushes active WAN LED state (`green:wan` -> `pon0 tx rx 150 ms` when UP, OFF when down) and valid UTC epoch (`date -u -s @<epoch>`, skipped if local clock `< 1700000000`) |
| `tools/onu-mon/etc/hotplug.d/iface/99-onu-wan-led` | **Router** (`/etc/hotplug.d/iface/`) | Non-blocking background trigger running `onu-sync` on `wan` `ifup`/`ifdown` |

## Install (Recommended HTTP Fast Path)

1. Copy all files from the repository root to your router:

```sh
router=root@192.168.1.1
ssh "$router" 'mkdir -p /www/cgi-bin /usr/sbin /etc/hotplug.d/iface'
scp -O tools/onu-mon/www/onu-mon.html "$router:/www/"
scp -O tools/onu-mon/www/cgi-bin/onu-mon "$router:/www/cgi-bin/"
scp -O tools/onu-mon/usr/sbin/onu-sync "$router:/usr/sbin/"
scp -O tools/onu-mon/etc/hotplug.d/iface/99-onu-wan-led "$router:/etc/hotplug.d/iface/"
ssh "$router" 'chmod 0644 /www/onu-mon.html && chmod 0755 /www/cgi-bin/onu-mon /usr/sbin/onu-sync /etc/hotplug.d/iface/99-onu-wan-led'
```

2. On the **DG-GR6011 (`hl-mc`)**, verify `pon-track --serve` is listening on `192.168.3.1:9100` (enabled automatically on `*media-converter*` editions):

```sh
netstat -lnt | grep ':9100 '
# If upgrading an existing config without the init symlink:
# /etc/init.d/pon-track enable && /etc/init.d/pon-track start
```

3. On the **router**, create `/etc/onu-mon.conf` (`chmod 0600`) with `ONU_URL` set so polling never touches SSH:

```ini
ONU_HOST=192.168.3.1
ONU_USER=root
ONU_KEY=/etc/dropbear/onu_mon_ed25519
ONU_TIMEOUT=3
ONU_URL=http://192.168.3.1:9100/metrics
```

4. Generate a dedicated passwordless SSH key on the **router** solely for **`onu-sync`** (runs only on `wan` `ifup`/`ifdown` + once/hour — never during dashboard polling):

```sh
umask 077
key=/etc/dropbear/onu_mon_ed25519
test -f "$key" || dropbearkey -t ed25519 -f "$key" >/dev/null
chmod 600 "$key"
dropbearkey -y -f "$key" | grep '^ssh-ed25519 '
```

   *(Append the printed public key to `/etc/dropbear/authorized_keys` on the DG-GR6011 with `chmod 600`, verify the ONU host key on the router once, and ensure the router's `cron` has:)*

```cron
0 * * * * /usr/sbin/onu-sync auto
```

5. Test and open the dashboard:

```sh
# Direct HTTP check from router (~13 ms):
curl -fsS http://192.168.3.1:9100/metrics
# CGI proxy check (~86 ms):
curl -fsS http://127.0.0.1/cgi-bin/onu-mon
# Trigger WAN LED + UTC clock sync manually:
/usr/sbin/onu-sync auto
```

Open `http://<router-lan-ip>/onu-mon.html`. Allow two samples for CPU and throughput rates. All history lives strictly in the open browser tab and disappears on refresh/close.

## Legacy SSH-Only Polling Fallback

If running an older `hl-mc` build without `pon-track --serve`, omit `ONU_URL` from `/etc/onu-mon.conf` and restrict the SSH key on the GR6011 with `command="/usr/sbin/pon-track --jsonl",no-port-forwarding,no-agent-forwarding,no-X11-forwarding,no-pty`. Note that full Dropbear SSH key-exchanges every 2–3 s add noticeable CPU load and `logread` noise on the single-core MIPS ONU; upgrading to `pon-track --serve` is strongly recommended.

## Configuration & Security Notes

- Keep `/etc/onu-mon.conf` writable only by root (`0600`), literal unquoted `KEY=VALUE` lines, no spaces, `ONU_TIMEOUT` in `1..20`, and `ONU_URL` strictly `http://<host>[:<port>]/<path>` (no credentials, query strings, or shell metacharacters).
- Optional `/etc/onu-sync.conf` overrides: `ONU_WAN_IFACE` (default `wan`), `ONU_WAN_INTERVAL` (`50..1000`, default `150`), `ONU_SYNC_TIME` (`0|1`, default `1`), `ONU_MIN_EPOCH` (default `1700000000`).
- **Keep `192.168.3.1:9100` isolated:** `hl-mc` binds `pon-track --serve` strictly to `network.lan.ipaddr` (`br-lan.1`, untagged `lan1`). Never bridge VLAN `1` onto `pon0` or expose port `9100` to WAN/guests.
- Restrict router `uhttpd` access to the trusted LAN; the CGI endpoint is independent of LuCI login.

## Troubleshooting

- **404 or script source displayed** — verify `uhttpd` serves `/www` with CGI prefix `/cgi-bin` and `chmod +x /www/cgi-bin/onu-mon`.
- **502** — check `curl -fsS http://192.168.3.1:9100/metrics` from the router; confirm `pon-track` is listening on `192.168.3.1:9100` and returns a single valid `schema:1` JSON object.
- **503** — check `/etc/onu-mon.conf` syntax (no unknown keys, valid `http://` `ONU_URL`) and confirm `curl`, `uclient-fetch`, or `wget` is installed.
- **`onu-sync` logs `local_clock_unsynced`** — router epoch is below `ONU_MIN_EPOCH` (`1700000000`), so the ONU clock is left untouched until the router finishes NTP/Chrony sync.
- **Offline tests** — run `sh tools/test_onu_mon.sh` and `sh tools/test_onu_sync.sh`.
