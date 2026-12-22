# Worker 2 (Round 3): `v26` `pon0` Up + BSNL VLAN `202` PPPoE Readiness

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-pppoe/`. Never touch `~/routerv1`, other worker folders, or live hardware (`bpir3`, `192.168.3.1`, `192.168.0.1`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w2-pppoe/REPORT.md`. Push changes to branch **`feat/v26-pon0-pppoe`** (branched from `origin/master @ 7eb33e2`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- `v25` (`7eb33e2`) booted cleanly, fired the laser (`+2.11 dBm`), registered **`LLID 0x0033`**, and is receiving live BSNL downstream frames on `pon0@eth0` (`rx_packets=219`, `tx_packets=122`).
- Note `pon0` was `DOWN` at boot (`rx_dropped=133` until `ip link set pon0 up`).
- On the user's working `bpir3` setup, BSNL uses **PPPoE on VLAN `202`** (`sfp1.202` on `bpir3`, so `pon0.202` on GR6011 once bridged/routed), and `192.168.3.1/24` on `lan1` (`br-lan`) MUST remain completely isolated from `pon0`!

## Your Tasks
1. **Audit `pon0` bring-up & `lan1` isolation (`99-gr6011`, `gr6011-tune`, `02_network`, `rtl960x_dsa.c`):**
   - Ensure `pon0` comes up cleanly (`proto 'none'`, `device 'pon0'`, NEVER added to `br-lan`) so downstream frames aren't silently dropped at `pon0`!
   - Check `pon0` MTU / switch `MAX_FRAME_LEN` for `1500` + VLAN `4B` + PPPoE `8B` (and optional `1508` baby-jumbo for RFC 4638!).
   - Check `pon0` MAC address: right now `pon0` got a random MAC (`ea:97:f6:5f:9a:75`). Should `pon0` (or `pon0.202`) be able to clone `gr6011.pon.epon_mac` (`00:17:7c:cd:4c:5a`) or a separate `wan_mac` UCI option safely without colliding with `lan1` (`00:17:7c:cd:56:ea`)?
   - Check `pon0` RX/TX **data path** (`PBO_US_SIDVALID`, `LLID 0` data flow `0..7` vs OAM flow `8`, `rtl960x_dsa.c` port 4 forwarding, `tag_rtl8_4ap.c` CPU tag XMIT for normal Ethernet frames from `pon0` -> `port 4`!).
     - **CRITICAL:** Does `tag_rtl8_4ap.c`'s `rtl8_4ap_tag_xmit()` properly tag normal data frames (PPPoE PADI / VLAN `202`) leaving `pon0` with `PON_STREAM_ID` (flow `0`) or does it leave `stream_id=0`? Audit and document/fix!
2. **Add a clean, DISABLED-BY-DEFAULT BSNL PPPoE template (`docs/BSNL-EPON-PPPOE.md` + optional commented/disabled UCI helper or `/usr/sbin/gr6011-pon-check` extension):**
   - Show the exact 5 UCI commands to bring up `pon0.202` PPPoE (or transparent VLAN `202` bridge test to `bpir3`) once `oamd` reaches `operational` — **NO hardcoded ISP passwords/usernames**!
   - Extend `/usr/sbin/gr6011-pon-check` (if clean & tiny) to print `oamd -s` summary + `pon0` `rx/tx/dropped` + `gpio_regs` + `oam_dump` hint.
3. **Verify** with `sh -n` on all touched shell scripts, check `phase1.patch` applies cleanly if touched, and keep `CONFIG_DEVMEM` unset in squashfs.
4. **Do NOT** commit dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
