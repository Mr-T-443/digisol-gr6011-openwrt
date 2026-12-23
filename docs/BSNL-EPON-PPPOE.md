# BSNL FTTH EPON — VLAN 202 PPPoE & Bridge Setup (`DIGISOL DG-GR6011`)

> **Disabled by default.** The stock OpenWrt image brings `pon0` UP as a standalone,
> unbridged L2 interface (`proto 'none'`) so `lan1` (`br-lan`, `192.168.3.1/24`)
> stays completely isolated and no PPPoE/WAN traffic is sent until you explicitly
> configure it.

---

## 1. Prerequisites (Verify Before Enabling WAN)

1. Optical fiber attached, `gr6011.pon.epon_mac` set to your authorized BSNL ONU MAC,
   and `gr6011.pon.laser='1'` explicitly enabled.
2. Run `gr6011-pon-check` and confirm:
   - `pon0 state=up` (MAC matches `wan_mac` or cloned `epon_mac`, distinct from `lan1`)
   - `oamd -s` shows **`state operational`**, **`registered 1`**, **`oam_complete 1`**
   - `pbo_sidvalid0` has `0x000001ff` (LLID 0 data flows `0..7` + OAM flow `8` open)
   - `rx power` healthy (typically `-8` to `-26 dBm`) and `tx power` active (`~+1` to `+3 dBm`)

---

## 2. Option A — Direct PPPoE on `pon0.202` (5 UCI Commands)

Replace `<BSNL_USERNAME>` and `<BSNL_PASSWORD>` with your own ISP credentials
(never commit credentials to git):

```sh
uci set network.wan=interface
uci set network.wan.device='pon0.202'
uci set network.wan.proto='pppoe'
uci set network.wan.username='<BSNL_USERNAME>'
uci set network.wan.password='<BSNL_PASSWORD>'
uci set network.wan.service='<SERVICE_NAME>'   # optional (e.g. ISP service name)
uci commit network && /etc/init.d/network reload
```

*(Note: `br-lan` / `lan1` at `192.168.3.1/24` is untouched. All router/standalone editions
— `aio-gui-*`, `headless-rb-*`, and `gr6011-squashfs.config` — include `firewall4`
with `input='REJECT'` default; only `headless-bridge-*` omits `firewall4`.)*

### Verify PPPoE Bring-Up

```sh
ifstatus wan
ip addr show pppoe-wan
logread -e pppd | tail -n 20
```

### Optional: RFC 4638 Baby-Jumbo PPPoE (MTU `1500` over PPPoE)

The `RTL9603CVD` datapath supports up to `1572` B user-port MTU (`eth0` `RX_MAX_FRAME_LEN = 1598` B,
`max_mtu = 1580` B minus `8` B DSA tag; switch `ACCEPT_MAX_LEN` at `0x1100c` auto-scales to `1534` B
for `1508` B MTU + `26` B overhead):

```sh
uci set gr6011.pon.pon_mtu='1508'
uci set network.pon0_dev=device
uci set network.pon0_dev.name='pon0'
uci set network.pon0_dev.mtu='1508'
uci set network.pon0_202=device
uci set network.pon0_202.type='8021q'
uci set network.pon0_202.ifname='pon0'
uci set network.pon0_202.vid='202'
uci set network.pon0_202.mtu='1508'
uci set network.wan.mtu='1500'
uci commit gr6011 && uci commit network
/etc/init.d/gr6011-tune start && /etc/init.d/network reload
```

---

## 3. Option B — Transparent VLAN `202` Bridge to Downstream Router (Downstream Router)

To keep BSNL PPPoE terminating on your downstream router (for example, your main OpenWrt router on VLAN `202`)
while keeping GR6011 management (`br-lan`, `192.168.3.1/24`) completely isolated on
untagged `lan1`:

```sh
uci set network.br_wan202=device
uci set network.br_wan202.name='br-wan202'
uci set network.br_wan202.type='bridge'
uci add_list network.br_wan202.ports='pon0.202'
uci add_list network.br_wan202.ports='lan1.202'
uci set network.wan202=interface
uci set network.wan202.device='br-wan202'
uci set network.wan202.proto='none'
uci commit network && /etc/init.d/network reload
```

- Untagged traffic on `lan1` stays on `br-lan` (`192.168.3.1/24`) for SSH/management.
- Tagged VLAN `202` frames bridge strictly between `pon0.202` and `lan1.202` without
  mixing with `br-lan`.
- For full ISP-agnostic bridge topologies (tagged and untagged handoff, MAC cloning placement,
  MTU `1508`, FXS coexistence, performance caveats, and verification), see
  [`BRIDGE-MODE.md`](BRIDGE-MODE.md).

---

## 4. Optional Separate WAN MAC (`gr6011.pon.wan_mac`)

By default, `gr6011-tune` sets `pon0`'s MAC to:
1. `gr6011.pon.wan_mac` if configured (and distinct from `lan1`), else
2. `gr6011.pon.epon_mac` if distinct from `lan1` (automatic when cloning a BSNL ONU MAC), else
3. A deterministic locally-administered MAC derived from `lan1` (`macaddr_setbit_la(lan1 + 1)`)
   so `pon0` never collides with `lan1` / `br-lan`.

To override `pon0`'s L2 MAC independently of the EPON LLID0 MAC:

```sh
uci set gr6011.pon.wan_mac='02:xx:xx:xx:xx:xx'
uci commit gr6011 && /etc/init.d/gr6011-tune start
```

---

## 5. Disable / Roll Back

```sh
uci -q delete network.wan
uci -q delete network.wan202
uci -q delete network.br_wan202
uci -q delete network.pon0_202
uci -q delete network.pon0_dev
uci commit network && /etc/init.d/network reload
```
