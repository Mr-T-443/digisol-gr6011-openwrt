# GPON Porting & Contributor Guide (`DIGISOL DG-GR6011`)

This repository is currently **EPON-only** in production builds. The maintainer only has access to an EPON FTTH line, so **GPON (`O1 -> O5` + OMCI) is untested** and will not register on a GPON OLT today.

All low-level board bring-up, register mapping, optical calibration, and kernel PON class plumbing are already in place. This guide gives developers — or anyone working with an LLM coding agent — the exact repo map, safety rules, implementation steps, and a copy-paste prompt to finish GPON support cleanly.

> **Safety rules (read first):**
> - Keep your full `16 MiB` SPI NOR backup safe. **Never** write to `boot`, `env`, `env2`, `config` (`mtd3`), or `opt3`, and never run `saveenv`.
> - Keep `gr6011.pon.laser='0'` (optical TX disabled) until an optical fiber or suitable attenuator is connected.
> - Preserve `gpio0-2` (`tx-disable-gpios`, active-high = laser OFF, `IO_GPIO_EN` at `0x1b00003c`), `gpio1-3` (`green:power`), `gpio1-5` (`btn,reset`), and `IO_MODE_EN` `BIT(12)` (`i2c_mst1` / `GN25L95`).
> - **Never** commit vendor firmware blobs, real GPON serial numbers, PLOAM passwords/SLIDs, MACs, public IPs, or personal identifiers to git or GitHub issues.

---

## 1. What Already Works vs. What Is Missing

If a GPON user flashes the current release, the router boots cleanly and non-PON hardware works (dual-VPE SMP, 128 KiB L2, `lan1` GbE, `gn25l95` DDM, FXS/VoIP, LEDs, reset button, IPv4/IPv6, `fw4`, LuCI), but the fiber link will not activate.

| Layer | Current Status | Repo Location & Verified State |
|---|---|---|
| **BOSA & DDM (`GN25L95`)** | **Done** | `drivers/net/pon/gn25l95.c`, `pon_optics.c`, `etc/init.d/gr6011-bosa` (reads `mtd3:rtkbosa_k.bin` read-only on cold boot; `0xc7=0x03`, `hwmon0`). |
| **GPON register map** | **Mapped** | `docs/analysis/05-phase2-pon-map.md` & `rtl9603d-pon-regs.h`: `0x700000–0x706c00` GPON MAC (`149/150` vs `RTL9607C`, `63/63` vs `RTL9602C`), shifted `RTL9603CVD` PBO US/DS (`0xf02xxx`/`0xf0axxx`), SerDes `+0x1e000` (`0x040000..0x040e7c`). |
| **GPON MAC wake & PBO init** | **Partial (`v16`/`v18`, laser OFF)** | `SDS_CFG` (`0x1b000200`) = `0x08` (`RTL9603D_SERDES_PON_CTRL_MODE_GPON`) wakes GPON MAC (`GPON_REVISION = 0x11110320`, `MEM_SELFTEST = 0x07`, `ONU_CTRL = 0x0000ff01` / `O1_INITIAL`). PBO US/DS reach `INIT_DONE = 1` (`0x02f00000`/`0x03f00000`). |
| **Kernel PON class & OMCI pipe** | **Plumbed** | `pon_core.c`, `pon_gem.c`, `pon_netlink.c`, `pon_nl.c`, `include/linux/pon.h`, `include/uapi/linux/pon.h`: exposes `/sys/class/pon/pon0`, `/dev/pon0omci0`, `gem` netdevs, and `pon` generic netlink T-CONT API (`PON_CMD_TCONT_GET`/`SET`). |
| **GPON `dev_status`** | **Basic** | `rtl9603d_dev_status()` already reads `RTL9603D_ONU_CTRL` (`0x1010`) and `RTL9603D_GTC_DS_LOS` (`0x1040`) when `!p->epon_mode && p->gpon_awake`. |
| **GPON SerDes & TX gate** | **Missing** | Only `EPON` has the full stock SerDes init (`rtl9603d_epon_hw_init()`). `rtl9603d_pon.c` line `~2229` gates TX power/laser on `if (!p->epon_mode || !p->laser_on)`. |
| **PLOAM & `O1 -> O5` FSM** | **Missing** | No GPON `2.488/1.244 Gbps` ranging, Serial Number / PLOAM password / SLID submission, encryption key exchange, or `O1..O7` state handling. |
| **GEM / T-CONT / PBO callbacks** | **Stubbed** | `rtl9603d_owns_netdev()` returns `false`; `rtl9603d_gem_add()` returns `-EOPNOTSUPP`; `rtl9603d_gem_del()` is a no-op; `rtl9603d_gem_xmit()` drops packets (`NET_XMIT_DROP`). |
| **Userspace OMCI daemon** | **Missing** | Only EPON `oamd` (`openwrt-port/package/oamd/`) is bundled, and `oamd.init` exits immediately unless `gr6011.pon.mode='epon'`. |
| **CLI wizard & telemetry** | **EPON-only** | `gr6011-setup` hardcodes `mode=epon` (no SN/PLOAM prompts); `pon-track` parses EPON fields from `/sys/kernel/debug/rtl9603d-pon/epon_status`. |

*(All driver paths above live under `openwrt-port/target/linux/realtek/files-6.18/`.)*

---

## 2. Existing Code & Debugfs Hooks

- **Main PON driver:** `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c` (`2,776` lines)
  - Module param: `pon_mode` (`epon` default, or `gpon`).
  - Registers `pon_omci_port_create(dev, &rtl9603d_omci_ops, p)` and `pon_device_register(dev, &rtl9603d_pon_ops, 64, 8, 8, p)`.
  - Key helper functions already present: `rtl9603d_apply_mode(p, epon, start_work)`, `rtl9603d_pbo_mode_apply(p)`, `rtl9603d_pbo_sidvalid_set()`, `rtl9603d_pbo_sid2qid_set()`, `rtl9603d_pbo_qmap_set()`, `rtl9603d_pbo_tcont_en_set()`, `rtl9603d_pbo_wfq_weight_set()`, `rtl9603d_pbo_queue_drain()`, `sds_keep_laser_off()`, `sds_enable_laser()`.
- **Registers:** `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h`
  - `RTL9603D_SERDES_PON_CTRL` (`0x000200`), `RTL9603D_SERDES_PON_CTRL_MODE_GPON` (`0x08`), `RTL9603D_GPON_*` (`0x000c`, `0x0010`, `0x0040`, `0x0044`, `0x0280`, `0x1000..0x1048`, `0x5014..0x5018`), `RTL9603D_PBO_US_*`, `RTL9603D_PBO_CTL_EPON_MODE` (`BIT(2)`).
- **Class API:** `openwrt-port/target/linux/realtek/files-6.18/include/linux/pon.h` (`struct pon_gem_config`, `struct pon_dev_status`, `struct pon_dev_stats`, `PON_SERIAL_NUMBER_LEN = 8`, `PON_MAX_ALLOC_IDS = 32`).
- **Debugfs nodes (`/sys/kernel/debug/rtl9603d-pon/`):** `status`, `mode` (`0600`, accepts `epon`/`gpon`), `laser` (`0600`), `tx_dis` (`0200`), `serdes` (`0444`), plus EPON-specific nodes (`epon`, `epon_status`, `epon_mac`, `epon_cdr_reset`, `epon_init`, `epon_reg_req`, `oam_dump`, `oam_tx_cfg`).
- **RAM-boot diagnostic image:** `openwrt-port/config/gr6011-initramfs.config` keeps `CONFIG_DEVMEM` enabled for safe read-only register inspection without touching flash.

---

## 3. Step-by-Step Implementation Plan

Work **one stage at a time**, keeping changes minimal and preserving existing EPON behavior (`mode=epon` default, zero regressions when testing EPON).

### Step 1 — Capture Read-Only Baseline from Your Stock GPON Firmware
Before changing code, capture your own DG-GR6011 running stock firmware connected to your GPON line (keep credentials/serials strictly local, outside git):
- Confirm hardware revision (`chip Id 0x00009603, 0x96032000`, `GN25L95`, `FM25Q128A`).
- Dump `PON_MODE`, GPON SN format (4 ASCII vendor bytes + 4 hex bytes), PLOAM password/SLID usage, and VLAN/PPPoE/IPoE/VoIP WAN layout from `config_hs.xml` / stock web UI.
- Record stock register values (read-only) while in `O5` if reachable: `0x1b000200` (`SDS_CFG`), SerDes `0x1b040000..0x1b040a74`, GPON MAC `0x1b700000..0x1b705xxx`, and PBO US/DS `0x1bf02xxx` / `0x1bf0axxx`.
- Disassemble stock `dal_rtl9603cvd_ponmac_mode_set(GPON)` and GPON init/PLOAM/T-CONT/GEM handlers from your local stock kernel backup to verify exact register write sequences (same approach used for EPON in `v22` and `v27`).

*Verify:* You have a local register diff comparing stock `O5` vs. OpenWrt `mode=gpon` (`O1_INITIAL`, `laser=0`) with zero edits made to flash.

### Step 2 — Port GPON SerDes & Burst-Mode TX Gate (`rtl9603d_pon.c`)
- Add `rtl9603d_gpon_hw_init(p)` mirroring the verified stock `RTL9603CVD` GPON SerDes init (`2.488 Gbps` DS / `1.244 Gbps` US) without altering `rtl9603d_epon_hw_init()`.
- Ensure `rtl9603d_pbo_mode_apply(p)` clears `RTL9603D_PBO_CTL_EPON_MODE` cleanly when `!p->epon_mode` and sets `PON_OMCI_CFG` (`0xf021a4`).
- Audit the `if (!p->epon_mode || !p->laser_on)` TX/burst gate (around line `2229`) and `rtl9603d_tx_power_fn()` so `laser=1` stays strictly opt-in for GPON **after** optical RX lock (`O1 -> O2/O3`), never forcing burst TX continuously (continuous TX disrupts neighboring subscribers on the splitter!).
- Expose a read-only `gpon_status` debugfs file (state `O1..O7`, `ONU-ID`, `EqD`, `GTC_DS_LOS`, BIP/FEC/PLOAM counters, `OMCC` Port-ID) so bring-up is easy to inspect.

*Verify:* Boot `initramfs` (or SquashFS with `gr6011.pon.mode='gpon'`, `laser='0'`) with fiber connected: `dmesg` shows `awake=1 pbo=1 omci=1`, `GTC_DS_LOS` clears (`OPTIC_LOS = 0`), and `pon0` sees downstream GTC superframe ticks (`0x1b701048` advances) with TX still safely OFF.

### Step 3 — Implement GPON PLOAM / `O1 -> O5` State Machine
- Reference the `RTL9602C` GPON driver design in `open-dfp-34x-2c` (note `63/63` GPON MAC regs match `RTL9603CVD` per `docs/analysis/05-phase2-pon-map.md`, while SerDes shifts `+0x1e000` and `PORT_PON=4`).
- Support runtime-configurable GPON identity via debugfs/UCI (never hardcoded):
  - `gpon_sn` (`4` ASCII vendor bytes + `4` hex bytes, e.g. `ABCD12345678`)
  - `gpon_ploam_pw` (up to `10` ASCII/hex bytes, optional)
- Wire `RTL9603D_CHIP_IRQ_GPON` (`BIT(10)`) or a bounded poll worker (similar to `rtl9603d_epon_work_fn()`) to handle downstream PLOAM messages, `Serial_Number_ONU`, `Ranging_Time` / `EqD`, `Assign_ONU-ID`, `Assign_Alloc-ID`, `Configure_Port-ID` (OMCC), `Encrypted_Port-ID` / AES key exchange, and `Deactivate_ONU-ID` / LOS recovery.
- Implement `rtl9603d_omci_ops` to pipe OMCI frames between the GPON MAC / PBO OMCC queue and `/dev/pon0omci0`.

*Verify:* With fiber attached and `laser='1'`, `status`/`gpon_status` progresses `O1 -> O2/O3 -> O4 -> O5`, assigns a valid `ONU-ID` (`0..253`), stays locked without flapping, and `/dev/pon0omci0` receives OMCI messages from the OLT.

### Step 4 — Wire `pon_device_ops` (GEM, T-CONT & PBO US/DS)
- Replace the stub callbacks in `rtl9603d_pon_ops` (`rtl9603d_pon.c` lines `1729–1806`):
  - `owns_netdev`, `gem_add`, `gem_del`, `gem_xmit` (reusing the existing `rtl9603d_pbo_*` helpers and `RTL9603D_PBO_US_*` / `DS_*` offsets documented in `docs/analysis/05-phase2-pon-map.md`).
  - Implement T-CONT mapping (`pon_device_tcont` / `pon_device_tcont_set` hooks if exposed in `pon_device_ops`) using `PON_CMD_TCONT_SET`.
  - Verify DSA/switch tagging on `PORT_PON=4`, `PORT_CPU=5` (`tag_rtl8_4ap.c`) handles GEM/OMCI frames cleanly without interfering with EPON `OAM`/`PSEL=1` paths.
- Populate `st->omcc_port_id`, `st->alloc_id[]`, `st->eqd`, `st->stats` in `rtl9603d_dev_status()`.

*Verify:* Creating a `gem` netdev and mapping T-CONT/Alloc-ID succeeds without kernel warnings or packet drops, and OMCI read/write on `/dev/pon0omci0` works bi-directionally.

### Step 5 — Userspace OMCI Daemon & Integration
- Package a lean OpenWrt OMCI daemon (compatible with the `open-dfp-34x-2c` `/dev/pon0omci0` + `pon` generic netlink API, watching the `~52.5 MiB` usable RAM budget on DG-GR6011 — target a few MiB RSS, no Python/OpenSSL bloat).
- Add a UCI-driven init script (e.g., `omcid.init`) that runs **only** when `gr6011.pon.mode='gpon'`, keeping `oamd.init` strictly for `mode='epon'`.
- Keep all credentials/identity (`gpon_sn`, `gpon_ploam_pw`) in `/etc/config/gr6011` (`chmod 600`).
- Extend `gr6011-setup` (add `epon`/`gpon` prompt + optional SN/PLOAM password inputs) and `pon-track` (detect `mode gpon` and parse `gpon_status` instead of `epon_status`).
- Keep EPON as default unless a user explicitly sets `gr6011.pon.mode='gpon'`, and add a dedicated `gr6011-gpon-*` config or build flag until GPON is verified across multiple OLTs.

*Verify:* Cold reboot with `gr6011.pon.mode='gpon'` brings up `O5`, completes OMCI MIB sync, creates VLAN/GEM data path, establishes PPPoE/IPoE IPv4+IPv6 (via `odhcp6c` + `odhcpd-ipv6only`), passes a soak test with `0` unexpected drops/resets, and leaves `mode='epon'` builds passing unchanged.

---

## 4. Copy-Paste Prompt for an LLM Coding Agent

Paste the block below into your coding agent inside a clone of this repository:

```text
You are helping add GPON (O1 -> O5 + OMCI) support to the DIGISOL DG-GR6011 OpenWrt port
(realtek/rtl960x, Linux 6.18.68, mips_24kc_musl BE, ~52.5 MiB usable RAM, 16 MiB SPI NOR).
The repo is currently EPON-only in production. Read these files first before changing anything:
- docs/GPON-PORTING-GUIDE.md
- docs/analysis/05-phase2-pon-map.md
- openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c
- openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h
- openwrt-port/target/linux/realtek/files-6.18/include/linux/pon.h
- openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/Kconfig

Hard safety and privacy invariants (do not violate):
1. Never write to boot/env/env2/config(mtd3)/opt3 or run saveenv.
2. Default gr6011.pon.mode='epon' and gr6011.pon.laser='0' (TX strictly opt-in; never force
   continuous burst TX on GPON). Preserve gpio0-2 tx-disable-gpios, gpio1-3 green:power,
   gpio1-5 btn,reset, and IO_MODE_EN BIT(12) for gn25l95 i2c_mst1.
3. Do NOT regress EPON (oamd, PBO_US EPON scheduler, tag_rtl8_4ap PSEL=1, VLAN PPPoE).
4. Never commit vendor firmware blobs, real GPON serial numbers, PLOAM passwords/SLIDs,
   MACs, IPs, or personal identifiers. Store all identity overrides in 0600 /etc/config/gr6011.
5. Keep changes minimal, readable, and maintainable (avoid rewriting working EPON/switch code).
   Stay within the ~52.5 MiB RAM / 14.5 MiB firmware budget (no Python, no OpenSSL).

Task: Implement Step <1|2|3|4|5> from docs/GPON-PORTING-GUIDE.md on a new branch `feat/gpon-o5-omci`.
- Start by summarizing the exact register/function gaps in the files you read and proposing the
  smallest diff for this step.
- Guard all new GPON behavior behind `!p->epon_mode` (or `gr6011.pon.mode='gpon'`).
- Compile-test cleanly (no new -Werror warnings) and give exact read-only + laser-OFF verification
  commands before asking me to test with laser=1 on live fiber.
```

---

## 5. What to Share When Opening an Issue or PR

To help review and merge GPON support across different OLTs (Huawei, ZTE, Nokia, FiberHome, etc.), attach:
1. OLT vendor/model/software family (if known) and ISP auth style (`SN` only, `SN + PLOAM password`, or `SLID`, plus PPPoE/IPoE VLAN & IPv6 PD details).
2. Redacted `dmesg | grep -E 'rtl9603d-pon|pon0|gn25l95'` and `/sys/kernel/debug/rtl9603d-pon/gpon_status` output showing `O1 -> O5` progression.
3. `pon-track` / `/proc/meminfo` / `df -h /overlay` snapshot under load, plus confirming `mode=epon` build compiles clean.
4. Confirm you removed all real SNs, passwords, MACs, LLIDs, public IPs, and vendor firmware files before posting.
