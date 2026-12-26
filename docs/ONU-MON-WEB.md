# ONU monitor on stock OpenWrt

The MR90X (or another OpenWrt router) serves the page and runs one read-only SSH command per poll. The GR6011 running `hl-mc` must be reachable from the router and have `/usr/sbin/pon-track --jsonl` with schema 1. No LuCI package is required.

## Install

1. From the repository root on your workstation, set the router address and copy both files. These commands assume the usual uhttpd document root and CGI prefix.

```sh
router=root@192.168.1.1
ssh "$router" 'mkdir -p /www/cgi-bin'
scp -O tools/onu-mon/www/onu-mon.html "$router:/www/"
scp -O tools/onu-mon/www/cgi-bin/onu-mon "$router:/www/cgi-bin/"
ssh "$router"
```

2. On the router, generate a dedicated passwordless Dropbear key once. Keep the private file on the router. Copy the printed public line including its command restrictions.

```sh
chmod +x /www/cgi-bin/onu-mon
umask 077
key=/etc/dropbear/onu_mon_ed25519
test -f "$key" || dropbearkey -t ed25519 -f "$key" >/dev/null
chmod 600 "$key"
dropbearkey -y -f "$key" | sed -n 's|^ssh-ed25519 |command="/usr/sbin/pon-track --jsonl",no-port-forwarding,no-agent-forwarding,no-X11-forwarding,no-pty ssh-ed25519 |p'
```

3. In an existing administrative shell on the **GR6011**, replace the placeholder with the entire printed line before running this block.

```sh
umask 077
public_line='PASTE THE RESTRICTED PUBLIC LINE HERE'
printf '%s\n' "$public_line" >> /etc/dropbear/authorized_keys
chmod 600 /etc/dropbear/authorized_keys
```

4. Back on the **router**, verify the ONU host fingerprint against a trusted record before accepting it interactively. Check that the command returns one JSON line without a password prompt.

```sh
dbclient -T -i /etc/dropbear/onu_mon_ed25519 root@192.168.3.1 'pon-track --jsonl'
/www/cgi-bin/onu-mon
```

Open `http://<mr90x-lan-ip>/onu-mon.html`. Allow two successful samples for CPU and throughput. Poll intervals start after each request completes. Pausing stops new requests. Refreshing or closing clears the tab's samples. Min, max and average use only available values in the selected window. Estimated bypass is 100 × (1 − eth0 / pon0) using RX + TX packet deltas. Management traffic can skew it. Missing counters, zero denominator or a share above one give `--`.

## Configuration and access

Optional `/etc/onu-mon.conf` defaults follow. Use literal unquoted assignments, one per line, with no spaces. Timeout accepts 1–20 seconds. Use an IPv4 address or DNS name. Keep the file writable only by root.

```ini
ONU_HOST=192.168.3.1
ONU_USER=root
ONU_KEY=/etc/dropbear/onu_mon_ed25519
ONU_TIMEOUT=3
```

The page and CGI are independent of LuCI login. Anyone with CGI access can read telemetry and trigger SSH requests. Limit uhttpd to a trusted management LAN with firewall rules for both IPv4 and IPv6. Keep WAN and guest access blocked. Prefer HTTPS. For optional uhttpd Basic authentication, protect both paths in the server's auth configuration over HTTPS. The supplied fetch omits credentials, so change `credentials:'omit'` to `credentials:'same-origin'` for Basic auth on a dedicated cookie-free origin.

## Troubleshooting

- **404 or script source displayed** — verify uhttpd uses `/www` and CGI prefix `/cgi-bin`, and check execute permission.
- **502** — run the dbclient check as the CGI user. Verify routing, known hosts, key permissions, timeout and a single schema 1 object without login banners.
- **503** — check configuration syntax, BusyBox `timeout` and client availability. The CGI prefers dbclient. For OpenSSH fallback use a compatible dedicated private key and pre-verified known hosts.
- **Missing readings** — check the raw CGI response. Some builds omit eth0 or lack optical diagnostics. Counter resets need a fresh baseline.
