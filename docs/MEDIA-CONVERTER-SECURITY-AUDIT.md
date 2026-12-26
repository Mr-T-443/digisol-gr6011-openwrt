# Zero-Firewall L2 Isolation Security Audit (`DIGISOL DG-GR6011` / `hl-mc`)

Security audit of the ultra-lean **`hl-mc` transparent Layer-2 EPON media converter** (`openwrt-port/config/gr6011-media-converter.config`) on the **DIGISOL DG-GR6011** (`RTL9603CVD`, chip ID `0x96032000`).

`hl-mc` deliberately strips `firewall4`, `nftables`, connection tracking, `uhttpd`, `rpcd`, `dnsmasq`, `odhcpd`, `odhcp6c`, `ppp*`, and `sysntpd` to minimize RAM, flash footprint, and CPU interrupt overhead. Without a host firewall, management-plane protection (`192.168.3.1:22` over untagged `lan1`) rests entirely on **switch-core VLAN isolation, kernel sysctl posture, zero IP bindings on `pon0`, and Dropbear hardening**.

---

## 1. Threat Model & Trust Boundaries

| Switch Port | Linux Netdev | Trust Domain | Permitted Traffic |
|---|---|---|---|
| Port `4` | `pon0` | **Untrusted** (ISP OLT / shared PON optical splitter) | Tagged ISP VLANs (e.g. `202`, `1831`) switched to `lan1`; IEEE 802.3ah OAM (`0x8809/0x03`) & MPCP (`0x8808`) trapped to `rtl9603d_pon` / `oamd` |
| Port `3` | `lan1` | **Point-to-point router WAN link** (`BPi-R3` / `MR90X` WAN port) | Tagged ISP VLANs (`202`, `1831`) to/from `pon0`; untagged management VID `1` (`192.168.3.0/24`) to/from CPU |
| Port `5` | `eth0` (`br-lan.1`) | **ONU Control Plane** (`192.168.3.1/24`) | Dropbear SSH (`192.168.3.1:22`) over VID `1` (`lan1` only); EPON OAM TX/RX via `rtl9603d_pon` |

### Baseline Controls Already Applied by `hl-mc`
- `openwrt-port/config/gr6011-media-converter.config:26-49` omits `firewall4`, `nftables-json`, `uhttpd`, `rpcd`, `dnsmasq`, `odhcpd-ipv6only`, `odhcp6c`, and `ppp*`.
- `openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011:314-332` sets `dropbear.@dropbear[0].Interface='lan'`, removes `network.lan.ip6assign`, disables `sysntpd`, and writes `net.ipv4.ip_forward = 0`, `net.ipv6.conf.all.forwarding = 0`, `net.ipv6.conf.default.forwarding = 0` to `/etc/sysctl.d/99-gr6011-mc.conf`.
- `99-gr6011:350` defaults `gr6011.pon.laser='0'`; `rtl9603d_pon.c:2685-2697` asserts hardware `tx-disable-gpios` (`gpio0-2`, active-high = laser OFF) at probe until explicit UCI opt-in.

### Residual Edge-Case Summary

| # | Edge Case | Code / Register Anchor | Residual Risk Without Firewall | Severity | Primary Mitigation |
|---|---|---|---|---|---|
| 1 | `RMA_CTRL02=0x1f` | `phase1.patch:262`, `0x1c068`, `rtl9603d_pon.c:665-728` | Global `VLAN_LEAKY` + `PORTISO_LEAKY` + `DISCARD_STORM` CPU punt for any DA `01:80:c2:00:00:02` frame | **Medium** | Fail-closed drop in `rtl9603d_epon_rx_cb()` for non-OAM frames on `01:80:c2:00:00:02`; audit `RMA_CTRL*`; keep `pon0` L3-less |
| 2 | `VLAN_PB_VID(4)` | `0x1300c + 4*(p/2)` (`0x13014`), `04-live-silicon-facts.md:117` | Untagged PON ingress classified to silicon-default VID `1` can reach `br-lan.1` / `lan1` | **High** | Verify/assign non-`1` drop PVID on port `4`; enforce `VLAN_INGRESS` bit `4`; verify VID `1` omits `pon0` |
| 3 | `VLAN_INGRESS` & `BIT(5)` | `0x13004`, `0x13008`, `phase1.patch:118-123,587-728` | Disabled ingress filter lets tagged VID `1` frames enter from `pon0`; stray `BIT(5)` leaks ISP VLANs to CPU | **High** | Confirm `VLAN_INGRESS` bits `3,4` set live; confirm `TBL_VLAN[vid].member` omits `BIT(4)` on VID `1` and `BIT(5)` on ISP VIDs |
| 4 | QinQ `0x88a8` | `phase1.patch:121,609,633` (`vlan_svlan_chk_msk=BIT(14)`) | `0x88a8` outer tag parsed as untagged by C-VLAN engine -> PVID fallback / VLAN hopping | **Medium-High** | Pair `VLAN_INGRESS` + isolated PVID on port `4`; enable tagged-only acceptable-frame-type (`0x8100`) on `pon0`; test crafted `0x88a8` frames |
| 5 | IPv6 RA & Link-Local | `99-gr6011:320-331`, `gr6011-media-converter.config:26-28` | Kernel still auto-assigns `fe80::/64` and honors `accept_ra=1` on UP netdevs without `odhcp6c` | **Medium** | Persist `disable_ipv6=1` on `pon0`/`br-lan` (or `all`) and `accept_ra=0`, `autoconf=0` in `99-gr6011-mc.conf` |
| 6 | Stale FDB (`has_l2_flush=false`) | `phase1.patch:117,555-556` (`rtl960x_l2.c`) | Hardware LUT keeps stale `{MAC, VID -> port}` entries until aging (~300 s) across bridge/VLAN changes | **Low-Medium** | Keep `ivl=true`; flush/reboot across topology cutovers; implement verified `RTL9603CVD` L2 flush register support |
| 7 | Dropbear Auth Hardening | `99-gr6011:316-319` | Default blank root password + `PasswordAuth='on'` leaves SSH open to any `192.168.3.0/24` peer | **High** | Install Ed25519 key in `/etc/dropbear/authorized_keys`, set `PasswordAuth='off'` & `RootPasswordAuth='off'`, isolate `onu_mgmt` zone on router |

---

## 2. Detailed Edge-Case Analysis & Concrete Mitigations

### 2.1 Global `RMA_CTRL02 = 0x1f` (and Unconfigured `RMA_CTRL*`)

**Mechanism:**
- `openwrt-port/phase1.patch:262` writes `0x1f` (`0b0001_1111`) to `RTL9603D_RMA_CTRL02` (`0x1c068`, reserved multicast DA `01:80:c2:00:00:02`) during `rtl960x_dsa_setup()`.
- Bitfield decode (`openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h:81-90`):
  - `BIT(0)` `PORTISO_LEAKY = 1` — bypasses port isolation
  - `BIT(1)` `VLAN_LEAKY = 1` — bypasses `vlan_filtering=1` and `TBL_VLAN` membership
  - `BIT(2)` `KEEP_FORMAT = 1` — retains original tag/header
  - `BIT(3)` `DISCARD_STORM = 1` — exempt from switch storm-control rate limiting
  - `GENMASK(5, 4) = 1` (`RTL9603D_RMA_OP_TRAP`) — unconditionally traps to CPU port `5`
- In `rtl9603d_pon.c:665-728`, `rtl9603d_epon_rx_cb()` intercepts **only** `src_port == 4` frames matching EtherType `0x8809`/subtype `0x03` (802.3ah OAM) or `0x8808`/opcode `0x02|0x05` (MPCP GATE/REGISTER). Any other frame using DA `01:80:c2:00:00:02` returns `false` and continues up the DSA RX path into Linux `pon0` (or `lan1`).

**Residual Risk:**
1. **Unfiltered CPU punt / DoS vector:** Because `VLAN_LEAKY=1` and `DISCARD_STORM=1` apply globally across all switch ports, an OLT or peer on `pon0` can flood frames with DA `01:80:c2:00:00:02` and arbitrary EtherTypes (e.g., `0x8809` non-OAM subtypes, `0x0800`, `0x86dd`) directly to the 64 MiB MIPS CPU, bypassing VLAN filtering and storm control.
2. **Other `RMA_CTRL*` entries (`0x1c060`, `0x1c064`, `0x1c06c..`):** Reserved multicast entries outside `RMA_CTRL02` (STP `01:80:c2:00:00:00`, LLDP `01:80:c2:00:00:0e`, EAPOL `01:80:c2:00:00:03`, etc.) remain at silicon reset defaults and are not audited by `phase1.patch`.

**Concrete Mitigations:**
- **Driver fail-closed filter (recommended kernel patch):** In `rtl9603d_epon_rx_cb()`, when `src_port == RTL9603D_PORT_PON` and `ether_addr_equal(mac_hdr, slow_proto_mac)` (`01:80:c2:00:00:02`), return `true` (consume and drop with a dedicated counter) for any EtherType/subtype other than `0x8809/0x03` so spoofed slow-protocol frames never reach the Linux network stack.
- **Keep `pon0` strictly L3-free:** Zero IPv4/IPv6 addresses and zero packet/raw sockets bound to `pon0`, ensuring any non-OAM frame punted to `pon0` cannot reach Dropbear (`192.168.3.1:22`).
- **Rate-limit / audit RMA registers:** Verify whether `DISCARD_STORM` (`BIT(3)`) can be cleared (`0x17` instead of `0x1f`) without dropping legitimate 1 pps OAM keepalives, and inspect `RMA_CTRL00`..`RMA_CTRL2F` on live silicon so unused `01:80:c2:00:00:xx` entries are set to `DROP` rather than `TRAP`.

---

### 2.2 `VLAN_PB_VID(4)` (Port-Based Default VID on `pon0`)

**Mechanism:**
- `docs/analysis/04-live-silicon-facts.md:117` confirms `VLAN_PB_VID(p)` resides at `0x1300c + 4 * (p / 2)` (`port 4` = `0x13014`).
- `openwrt-port/phase1.patch:587-728` patches `rtl960x_vlan_4k_read/write/sync` and bridge join loops for 6 ports, but the unpatched upstream `port_vlan_add`/`port_vlan_del` hunks are not visible in the patch.

**Residual Risk:**
- If `RTL9603CVD` leaves `VLAN_PB_VID(4)` at silicon default **`1`** (even when UCI omits `pon0` from `bridge-vlan` VID `1`), any **untagged** frame arriving from the OLT or optical splitter is classified into VID `1` at ingress. If `VLAN_INGRESS` bit `4` is also `0` (Section 2.3), that untagged PON frame enters the management broadcast domain (`lan1` + CPU `br-lan.1`, `192.168.3.1`).

**Concrete Mitigations:**
- **Confirm runtime VLAN table:** Run `tools/gr6011_mc_iso_check.sh` and `bridge vlan show`; `pon0` MUST list **only** tagged ISP VLANs (`202`, `1831`) and MUST NOT list `1` or `PVID`.
- **Confirm hardware register live:** Inspect `VLAN_PB_VID(4)` (`0x13014`) on live hardware after bringing up `br-lan` (`vlan_filtering=1`). It must **not** equal `1` (or if silicon requires a numeric PVID, assign a reserved dead VID such as `4094` whose `TBL_VLAN[4094].member == 0` so untagged frames are dropped in hardware).
- **Mandatory pairing:** Never rely on `VLAN_PB_VID(4)` alone; pair it with `VLAN_INGRESS` bit `4` = `1` (Section 2.3).

---

### 2.3 `VLAN_INGRESS` (`0x13004`) & CPU Port `5` (`BIT(5)`) Exclusion

**Mechanism:**
- `docs/analysis/04-live-silicon-facts.md:116` maps `VLAN_INGRESS` at `0x13004` (per-port ingress membership filter enable) and `VLAN_CTRL` at `0x13008` (global VLAN enable).
- On `RTL9603CVD`, `TBL_VLAN[vid]` word 0 uses compact 6-port masks (`phase1.patch:118-119`): `member = bits[5:0]` (`BIT(3)=lan1`, `BIT(4)=pon0`, `BIT(5)=CPU`).

**Residual Risk:**
1. **Ingress filter bypass (`VLAN_INGRESS` bit `4` == `0`):** If port `4` ingress filtering is off, a frame arriving on `pon0` with an explicit 802.1Q tag of **VID `1`** is NOT dropped at port `4` ingress; it matches `TBL_VLAN[1]` and forwards directly to `{port 3, port 5}` (`192.168.3.1:22`).
2. **Silent CPU copy (`BIT(5) == 1` on ISP VLANs):** If upstream `rtl960x_vlan.c` always ORs `BIT(5)` into `TBL_VLAN[vid].member` regardless of Linux `bridge-vlan` `local='0'`, all broadcast/multicast/unknown-unicast traffic on ISP VLANs `202`/`1831` still hits `eth0` CPU RX (eroding both performance and attack-surface isolation).
3. **Config-reload hazard:** Clearing `vlan_filtering='1'` on `br-lan` while `pon0` remains enslaved immediately bridges raw `pon0` directly to `192.168.3.1/24` with zero firewall protection.

**Concrete Mitigations:**
- **Verify `vlan_filtering=1` and `local=0` continuously:** Run `tools/gr6011_mc_iso_check.sh` after every network reload or upgrade; it fails closed if `vlan_filtering != 1`, if `pon0` appears in VID `1`, or if any ISP VLAN appears on `br-lan` (local/CPU).
- **Live register & counter sign-off (before cutover):** Confirm `VLAN_INGRESS` (`0x13004`) has bits `3` and `4` set (`0x18` minimum), `TBL_VLAN[1].member == 0x28` (`BIT(3)|BIT(5)`, `BIT(4)==0`), `TBL_VLAN[202].member == 0x18` (`BIT(3)|BIT(4)`, `BIT(5)==0`), and `eth0` RX packets do not climb during `lan1.202 <-> pon0.202` traffic.
- **Safer structural fallback:** If live hardware testing fails either `VLAN_INGRESS` isolation or `PBO_US` upstream classification (`docs/MEDIA-CONVERTER-L2-BYPASS.md` Q2), keep `pon0` out of `br-lan` completely and use separate `br-wan<VID>` software bridges (`pon0.<VID>` + `lan1.<VID>`, `proto='none'`, `disable_ipv6=1`). In that topology, raw `pon0` never shares a bridge with `192.168.3.1`.

---

### 2.4 Double-Tagged QinQ (`0x88a8` / `0x8100` Stacked Tags)

**Mechanism:**
- `rtl9603d_switch_info` defines `.vlan_svlan_chk_msk = BIT(14)` (`phase1.patch:121`), wired into `rtl960x_vlan_4k_read/write()` (`phase1.patch:609,633`).
- However, `phase1.patch` programs **no** SVLAN TPID (`0x88a8`) parser rules, no SVLAN unmatch action, and no per-port acceptable-frame-type (`tagged-only` vs `all`) restriction.

**Residual Risk:**
1. **Outer `0x88a8` parsed as untagged (VLAN hopping):** When SVLAN parsing is inactive on port `4`, a frame carrying outer EtherType `0x88a8` (with inner `0x8100` VID `1` or arbitrary payload) is not recognized as an `0x8100` C-tag and falls back to `VLAN_PB_VID(4)`. If `VLAN_PB_VID(4) == 1` or `VLAN_INGRESS` bit `4 == 0`, the frame leaks into the management domain.
2. **Outer `0x8100` VID `202` + inner `0x8100` VID `1`:** Forwarded transparently to `lan1` on VID `202` (harmless to the ONU CPU if `BIT(5) == 0`, but passes double-tagged frames to the main router's `wan.202` interface).
3. **MTU boundary note:** At `1508` B user MTU (`ACCEPT_MAX_LEN = 1534` B), a full-size QinQ frame (`+4` B = `1538` B) is dropped by MAC length check, but small crafted QinQ attack frames (`64..1500` B) still pass length checks.

**Concrete Mitigations:**
- **Drop untagged / non-`0x8100` frames at port `4` ingress:** Enforce `VLAN_INGRESS` bit `4 = 1` together with a dead/unmembered `VLAN_PB_VID(4)` (Section 2.2) so any `0x88a8` frame treated as untagged is immediately dropped in silicon.
- **Driver hardening (future patch):** Program port `4`'s `VLAN_ACCEPT_FRAME_TYPE` register to **tagged-only (`0x8100`)** whenever `pon0` has no untagged/PVID VLAN, and explicitly disable SVLAN leaky/unmatch forwarding on port `4`.
- **Bench verification test:** Inject crafted `0x88a8` (outer VID `202` + inner VID `1`, and outer VID `1` + inner VID `202`) frames into `pon0` during BPi-R3 bench testing and confirm `0` frames reach `eth0` / `br-lan.1` (`tcpdump -ni br-lan.1`).

---

### 2.5 IPv6 Router Advertisements (RA) & Link-Local (`fe80::/10`)

**Mechanism:**
- `gr6011-media-converter.config:26-28` strips `odhcp6c` and `odhcpd-ipv6only`, and `99-gr6011:320` deletes `network.lan.ip6assign`.
- `99-gr6011:327-331` writes only forwarding sysctls (`ip_forward`, `ipv6.conf.{all,default}.forwarding`), leaving Linux's in-kernel IPv6 stack enabled on every netdev (`disable_ipv6=0`, `accept_ra=1`, `autoconf=1`).

**Residual Risk:**
- Whenever `pon0`, `eth0`, `br-lan`, or fallback `br-wan*` is brought `UP`, the kernel automatically generates an **`fe80::/64` link-local address** and joins `ff02::1` / solicited-node multicast groups.
- If any IPv6 frame leaks to CPU (via misconfigured bridge, `RMA_CTRL02`, or fallback bridge without `disable_ipv6=1`), the kernel can process ICMPv6 Neighbor Discovery / Router Advertisements, install default IPv6 routes or SLAAC global addresses, and expose IPv6 sockets if Dropbear is ever misbound to `::`.

**Concrete Mitigations:**
- **Harden `/etc/sysctl.d/99-gr6011-mc.conf` on the ONU:**
  ```ini
  net.ipv4.ip_forward = 0
  net.ipv6.conf.all.forwarding = 0
  net.ipv6.conf.default.forwarding = 0
  net.ipv6.conf.all.accept_ra = 0
  net.ipv6.conf.default.accept_ra = 0
  net.ipv6.conf.all.autoconf = 0
  net.ipv6.conf.default.autoconf = 0
  net.ipv6.conf.pon0.disable_ipv6 = 1
  net.ipv6.conf.br-lan.disable_ipv6 = 1
  ```
  - If management is strictly IPv4 (`192.168.3.1/24`), set `net.ipv6.conf.all.disable_ipv6 = 1` and `net.ipv6.conf.default.disable_ipv6 = 1` as well (remember `pon0` and `lan1` switch ISP IPv6 traffic at Layer 2 unaffected by the ONU's host IPv6 stack).
  - In fallback software-bridge mode (`docs/MEDIA-CONVERTER-L2-BYPASS.md` Section 4(b)), also add `net.ipv6.conf.br-wan<VID>.disable_ipv6 = 1` for every ISP bridge.
- **Apply & verify:** Run `sysctl -p /etc/sysctl.d/99-gr6011-mc.conf` and verify with `tools/gr6011_mc_iso_check.sh` that `pon0` reports zero IPv4 and zero IPv6 addresses.

---

### 2.6 Stale Hardware FDB Entries (`has_l2_flush = false`)

**Mechanism:**
- `openwrt-port/phase1.patch:117` sets `.has_l2_flush = false` in `rtl9603d_switch_info`.
- `openwrt-port/phase1.patch:555-556` causes `rtl960x_l2_flush()` in `rtl960x_l2.c` to return `0` immediately without writing `RTL960X_L2_FLUSH_CTRL_REG`.

**Residual Risk:**
- On bridge reconfiguration, port removal, link-down, or router cutover (e.g., unplugging `BPi-R3` and plugging in `MR90X` with a cloned MAC), Linux flushes its software bridge FDB, but the `RTL9603CVD` hardware LUT retains stale `{MAC, VID -> SPA}` entries until hardware aging expires (~300 s).
- Security / operational impact:
  1. Unicast traffic for a moved or removed MAC can continue steering to the old port until aging completes.
  2. Transient bridge-reconfiguration windows leave prior hardware FDB state active even after `netifd` believes ports were flushed.
- **Mitigating property already present:** `rtl960x_vlan_4k_sync()` sets `vlan.ivl = true` (`phase1.patch:640`), so hardware LUT lookups use Independent VLAN Learning (keyed by `{MAC, VID}`). A stale entry in ISP VID `202` therefore cannot match management VID `1`.

**Concrete Mitigations:**
- **Operational cutover discipline:** After modifying bridge/VLAN topology or migrating between routers (`BPi-R3` -> `MR90X`), either reboot the DG-GR6011 (clears hardware LUT deterministically) or wait > 300 s and confirm `bridge fdb show` matches expected port mappings.
- **Driver fix (recommended):** Locate the verified `RTL9603CVD` L2 flush control register from stock `rtk_reg_t` (avoid assuming the `RTL9607C` offset), implement per-port / per-VID hardware flush in `rtl960x_l2.c`, and flip `.has_l2_flush = true`.
- **Keep IVL enabled:** Never switch `vlan.ivl` to `false` (SVL), as shared-VLAN learning would allow a PON-side MAC learned on VID `202` to shadow a management MAC on VID `1`.

---

### 2.7 Dropbear SSH Authentication & Management-Link Hardening

**Mechanism:**
- `99-gr6011:316-319` pins `dropbear.@dropbear[0].Interface='lan'`, binding TCP/22 to `192.168.3.1:22`.
- OpenWrt's default image still ships with an empty `root` password in `/etc/shadow` and Dropbear defaults `PasswordAuth='on'`, `RootPasswordAuth='on'`.

**Residual Risk:**
1. **Unauthenticated SSH before first password/key setup:** Without `firewall4`, any host able to reach `192.168.3.1:22` on the `lan1` segment can log in as `root` immediately if the blank root password has not been replaced/locked.
2. **Router-side lateral reachability:** If the upstream router (`BPi-R3` / `MR90X`) puts `onu_mgmt` (`192.168.3.2/24`) into a permissive zone or forwards WAN/guest traffic to `192.168.3.0/24`, LAN/IoT/guest clients can reach the firewalled-less ONU directly.
3. **Wildcard bind regression:** If `Interface='lan'` is removed or misconfigured in UCI, Dropbear falls back to listening on `0.0.0.0:22` and `[::]:22`.

**Concrete Mitigations:**
1. **Enforce key-only SSH on the ONU:**
   ```sh
   # From your management workstation / router:
   # scp ~/.ssh/id_ed25519.pub root@192.168.3.1:/etc/dropbear/authorized_keys
   chmod 0600 /etc/dropbear/authorized_keys
   passwd -l root   # or set a strong fallback password for UART console recovery

   uci set dropbear.@dropbear[0].Interface='lan'
   uci set dropbear.@dropbear[0].Port='22'
   uci set dropbear.@dropbear[0].PasswordAuth='off'
   uci set dropbear.@dropbear[0].RootPasswordAuth='off'
   uci set dropbear.@dropbear[0].GatewayPorts='off'
   uci commit dropbear && /etc/init.d/dropbear restart
   ```
2. **Firewall `onu_mgmt` strictly on the main router (`BPi-R3` / `MR90X`):**
   - Keep `onu_mgmt` (`192.168.3.2/24`, `defaultroute='0'`) in a dedicated `onu_mgmt` firewall zone (`input='REJECT'`, `output='ACCEPT'`, `forward='REJECT'`, `masq='0'`).
   - Do **not** allow `wan -> onu_mgmt` or `guest/iot -> onu_mgmt` forwarding. Prefer polling `pon-track --jsonl` directly from the router itself (`root@192.168.3.1`) or allow SSH only from one explicit admin IP.
3. **Audit Dropbear binding & shadow status:** `tools/gr6011_mc_iso_check.sh` fails on blank root password with password auth enabled, fails if `Interface != 'lan'`, fails if anything other than `192.168.3.1:22` listens, and emits a hardening note if password auth remains enabled.

---

### 2.8 Optical Laser Safety Consistency (`tx-disable` / `gr6011.pon.laser`)

While optical TX is primarily a physical eye-safety and OLT-rogue-ONU control, verifying it alongside network isolation prevents silent hardware/config drift:
- `rtl9603d_pon.c:2685-2697` asserts `tx-disable` (`gpio0-2`, active-high = laser OFF) and keeps `WSDS_ANA_00_TX_DIS_OPTIC = 1` until `oamd` receives explicit `gr6011.pon.laser='1'`.
- `tools/gr6011_mc_iso_check.sh` cross-checks UCI (`gr6011.pon.laser`), `/sys/kernel/debug/rtl9603d-pon/laser`, `epon_status` (`tx_dis_optic`), and `status` (`tx_dis_gpio`), failing immediately if the laser is ON without UCI opt-in or if hardware `tx-disable` disagrees with driver state.

---

## 3. Automated Verification (`tools/gr6011_mc_iso_check.sh`)

`tools/gr6011_mc_iso_check.sh` is a strictly read-only POSIX `sh` verifier with zero external dependencies beyond standard OpenWrt utilities (`ss`/`netstat`, `ip`, `bridge`, `ps`, `opkg`/`apk`, `awk`).

```sh
# 1. Dry-run (prints exact read-only probe without executing):
sh tools/gr6011_mc_iso_check.sh --dry-run
sh tools/gr6011_mc_iso_check.sh --dry-run --host root@192.168.3.1

# 2. Run remotely from Banana Pi R3 or Mercusys MR90X over onu_mgmt:
sh tools/gr6011_mc_iso_check.sh --host root@192.168.3.1 --ssh-opts '-o BatchMode=yes -o ConnectTimeout=5'

# 3. Run directly on the DG-GR6011 ONU:
sh /tmp/gr6011_mc_iso_check.sh
```

| Exit Code | Meaning |
|---|---|
| `0` | All isolation checks passed (review any `NOTE:` lines such as Dropbear password-auth hardening or live laser ON state) |
| `1` | One or more security findings, missing inspection commands, malformed/truncated probe output, or SSH transport error |
| `2` | Invalid CLI options or arguments |
