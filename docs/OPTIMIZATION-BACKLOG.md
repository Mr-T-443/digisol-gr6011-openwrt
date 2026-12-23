# DG-GR6011 OpenWrt Optimization & Profiling Plan (`v32` Baseline)

Grounded, prioritized optimization plan for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, dual-VPE MIPS interAptiv V2.0 @ `1050 MHz`, `128 KiB` L2, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR, OpenWrt `Linux 6.18.68`, `mips_24kc_musl` BE).

> **Discipline:** Change one variable at a time, capture baselines before editing, verify `ERR: 0`, zero packet drops, zero EPON deregs, and cool thermals after every change. Impact figures are realistic estimates pending live profiling rather than guarantees.

Status tags used below:
- **`measured`** — directly observed on live GR6011 silicon (`v15`–`v31`).
- **`target`** — actionable pre-release or post-merge tuning item ready to measure.
- **`deferred-until-FXS-done`** — wait until Phase 3 handset + `baresip` calling is live before altering runtime behavior.

---

## 1. Current Verified Baseline (`v15`–`v32`)

| Metric | Value | Status | Source / Notes |
|---|---|---|---|
| Physical / usable RAM | `64 MiB` DDR2 SiP / `~51 MiB` `MemTotal` | `measured` | `2 x 1 MiB` PBO `no-map` DMA carveouts + kernel/DTB |
| Free RAM (EPON + PPPoE idle) | `~22.9 MiB` free (`~14 MiB` est. avail) | `measured` | With `oamd` + `pppd` + `dnsmasq` + `dropbear` (`v27`) |
| SPI NOR / free `/overlay` | `16 MiB` / `~8.5 MiB` free JFFS2 | `measured` | `v27` squashfs image: `5,775,631 B` (`~5.51 MiB` in `14.5 MiB` `firmware`) |
| CPU / SMP | Dual-VPE `mips_24kc` (`697.95 BogoMIPS` x 2) | `measured` | `128 KiB` L2 enabled (`v15`, `Config2 80001307 -> 80000347`) |
| LAN `lan1` `iperf3` peak | `645` RX / `468` TX / `591` Bidir Mbps | `measured` | `eth0` IRQ 26 pinned to `CPU1`, `0` drops (`v15`) |
| Live FTTH PPPoE (4-stream) | `101 Mbps` (`101.5 MB / 8 s`) | `measured` | `ping`: `5.43 ms` (`v30`), `5.69–7.19 ms` (`v27`), `2.5 h` soak `0` deregs / `0` FEC / `ERR: 0` |
| PCM DMA (`0x18008000`) | `100/100 Hz` NB lin / A-law / u-law | `measured` | `0` UA, `isr_after_stop=0x00000000` (`v31`, laser OFF) |
| Idle die temperature | `~40 °C` | `measured` | Steady across soak |
| `CONFIG_DEVMEM` on squashfs | Off (`gr6011-squashfs.config`) | `measured` | Enabled only in `gr6011-initramfs.config` |
| `/dev/rtkfxs0` permissions | `0600` (root-only, single-open) | `measured` | `RTKFXS_DEV_MODE 0600U` in `rtl9603d_rtkfxs.c` |

---

## 2. Prioritized Optimization Plan (Ranked by Impact / Risk / Effort)

### 2.1 RAM Budget (`~1–3 MiB` Target Reclaim Before `baresip` `~1.5–2.5 MiB` RSS)

| Rank | ID | Action | Impact (est.) | Risk | Effort | Status |
|---:|---|---|---|---|---|---|
| 1 | **RAM-01** | Keep `baresip` stripped to `g711`, `rtkfxs`, `account`, `stdio`, `menu` (no TLS, SRTP, video, ALSA, X11); confirm `RSS <= 2.5 MiB` under active call and `MemFree >= 18 MiB`. | Saves `~4–8 MiB` vs full `baresip` / Asterisk | Low | Low | `target` |
| 2 | **RAM-02** | Produce a release kernel profile with `CONFIG_DEBUG_FS=n` (once debugfs-based PON/FXS tuning finishes; keep debugfs enabled on bench images). Also strip `CONFIG_FTRACE` / `CONFIG_KALLSYMS_ALL` if enabled. | `~0.5–1.5 MiB` RAM + smaller kernel text | Low–Med | Low | `deferred-until-FXS-done` |
| 3 | **RAM-03** | Audit `/proc/slabinfo`, `vm.min_free_kbytes`, and page-cache pressure (`vm.vfs_cache_pressure=100..150`, keep `min_free_kbytes` conservative around `1024–2048 KiB` so 10 ms PCM + PPPoE bursts avoid OOM stalls). | `~0.5–1.0 MiB` headroom & steadier tail alloc latency | Low | Low | `target` |
| 4 | **RAM-04** | Audit unused netfilter / IPv6 helper / conntrack modules in `gr6011-squashfs.config` (when used purely as a transparent VLAN bridge, omit unused ALG/helpers; if routing with `firewall4`, load only required `nft` sets). | `~0.3–1.0 MiB` RAM | Low | Low | `target` |
| 5 | **RAM-05** | Prune unused built-in kernel drivers in `config-6.18` (PCIe Wi-Fi, USB host, SPI-NAND/ECC — DG-GR6011 uses SPI NOR only, no PCIe/USB). Test one subsystem at a time against cold boot and `gr6011-pon-check`. | `~0.5–1.5 MiB` RAM + better L2 locality | Med | Med | `deferred-until-FXS-done` |
| 6 | **RAM-06** | Evaluate `CONFIG_SLUB_TINY` vs standard `SLUB` on MIPS interAptiv (benchmark `iperf3` + PPPoE CPU first, as `SLUB_TINY` trades allocation throughput for RAM). | `~0.3–0.8 MiB` RAM | Med | Low | `deferred-until-FXS-done` |

### 2.2 CPU Isolation, IRQ Pinning & VoIP Jitter (`10 ms` PCM Budget)

| Rank | ID | Action | Impact (est.) | Risk | Effort | Status |
|---:|---|---|---|---|---|---|
| 1 | **CPU-01** | Keep strict dual-VPE split: **`eth0` (GISR `26`, carrying LAN + PON data)** pinned to **`CPU1`** (`smp_affinity = 2`, already done by `gr6011-tune`), and **`pcm0` (GISR `17`, `100 Hz` `10 ms` DMA)** pinned to **`CPU0`** (`smp_affinity = 1`). | Prevents GbE/PPPoE softirq bursts from stalling `10 ms` PCM audio | Low | Low | `measured` (LAN/EPON), `target` (verify under live FXS load) |
| 2 | **CPU-02** | Run `baresip` audio loop (and RTP tx/rx if separate) with bounded `SCHED_FIFO` priority (e.g. `chrt -f 50`, well below kernel IRQ threads) while leaving `oamd` (`200 ms`/`1000 ms` poll) and `dnsmasq` at `SCHED_OTHER`. | Cuts scheduling tail jitter during PPPoE/HTTP load (`< 1–2 ms` target) | Low–Med | Low | `deferred-until-FXS-done` |
| 3 | **CPU-03** | Measure actual `10 ms` PCM tick jitter (min / avg / max / p99 interval delta + `tx_ua`/`rx_ua` delta) under simultaneous `iperf3` + PPPoE 100 Mbps download before and after `CPU-02`. | Quantifies real jitter budget instead of guessing | Low | Low | `target` |
| 4 | **CPU-04** | Profile `RX_INT_12PKTS` coalescing (`8`/`12`/`16`/`24` pkts) and `net.core.netdev_budget` / GRO on `eth0` and `pon0`; avoid bouncing non-coherent MIPS DMA skbs across VPEs (recall `v8` `napi_alloc_skb` collision). | Typically `+2–8%` throughput or lower IRQ/s on `CPU1` | Low–Med | Med | `target` |
| 5 | **CPU-05** | Evaluate `fq_codel` (or `cake` if WAN-shaped) vs `pfifo_fast` and tune `txqueuelen` on `eth0`/`pon0`/`pppoe-wan` for loaded ping stability alongside voice. | Lower loaded p99 latency under saturation | Low | Low | `deferred-until-FXS-done` |
| 6 | **CPU-06** | Investigate software flow offloading (`nf_flow_table`, if `firewall4` is enabled) or `RTL9603CVD` HW L2/NAT offload for routed PPPoE VLAN traffic. | Potential reduction in WAN NAT CPU overhead | Med–High | High | `deferred-until-FXS-done` |

### 2.3 Boot Time & Flash Footprint (`16 MiB` SPI NOR)

| Rank | ID | Action | Impact (est.) | Risk | Effort | Status |
|---:|---|---|---|---|---|---|
| 1 | **FLS-01** | Keep `rtkfxs-selftest` optional (`CONFIG_PACKAGE_rtkfxs-selftest=y` on bench builds) and exclude `iperf3` / `i2c-tools` from a lean prod config if extra `/overlay` space is needed. | Reclaims `~0.1–0.4 MiB` flash | Low | Low | `target` |
| 2 | **FLS-02** | Benchmark SquashFS **`xz`** (`256 KiB` current vs `512 KiB` block) against **`zstd`**: `xz` shrinks flash best (critical in `14.5 MiB`), whereas `zstd` decompresses faster on MIPS 24Kc at the cost of a larger image and slightly higher page-cache churn during cold boot. Measure both image size and RAM/boot time. | Trade-off: `~0.2–0.7 MiB` size vs `~1–3 s` cold-start read latency | Low–Med | Med | `target` |
| 3 | **FLS-03** | Strip unused kernel symbols/debug info (`CONFIG_DEBUG_INFO=n`, `CONFIG_KALLSYMS_ALL=n`) and keep `CONFIG_DEBUG_FS=n` in a production profile (separate from bench images). | `~0.3–1.0 MiB` smaller kernel / faster SPI NOR load | Low | Low | `deferred-until-FXS-done` |
| 4 | **FLS-04** | Profile init timing around `gr6011-bosa` (`START=98`, mounts read-only `mtd3` JFFS2 transiently), `gr6011-tune` (`START=99`), and `oamd` (`START=99`): skip redundant reads/restarts and consider parallelizing non-dependent user init steps after `gr6011-bosa` finishes. | `~1–4 s` faster cold boot | Low | Low | `target` |
| 5 | **FLS-05** | Test `CONFIG_JFFS2_SUMMARY` vs default JFFS2 scan time on `/overlay` (`~8.5 MiB` free) after repeated reboots. | Potentially faster `/overlay` mount | Low | Low | `target` |

### 2.4 Security Hardening & Reproducibility

| Rank | ID | Action | Impact | Risk | Effort | Status |
|---:|---|---|---|---|---|---|
| 1 | **SEC-01** | Keep `CONFIG_KERNEL_DEVMEM` and `CONFIG_BUSYBOX_CONFIG_DEVMEM` disabled in `gr6011-squashfs.config` (allow only in RAM-boot `gr6011-initramfs.config`). | Removes raw physical memory write surface | Low | Low | `measured` |
| 2 | **SEC-02** | Keep `/dev/rtkfxs0` root-only (`mode 0600`, single-open) and enforce `chmod 0600` on `/etc/baresip/accounts` + `/etc/config/gr6011` if credentials are stored on-device. | Prevents unprivileged audio/linefeed/credential access | Low | Low | `measured` (`/dev/rtkfxs0`), `target` (configs) |
| 3 | **SEC-03** | Configure `dropbear` SSH key-only login (`PasswordAuth='0'`, `RootPasswordAuth='0'`) once owner SSH key is installed via UCI; keep default LAN isolated on `192.168.3.1/24`. | Eliminates password brute-force exposure on LAN | Low | Low | `target` |
| 4 | **SEC-04** | Enforce `firewall4` (`nftables`, `input='REJECT'`, zero legacy `fw3`) on all router/standalone editions (`aio-gui-*` with `luci-app-firewall`, `headless-rb-*`, `gr6011-squashfs.config`); omit `firewall4` only on `headless-bridge-*` bridge-only editions. Enforced by CI post-`defconfig` guard and `99-gr6011`. | Prevents accidental WAN exposure | Low | Low | `done` (`c50b74b`) |
| 5 | **SEC-05** | Pin OpenWrt commit, publish `sha256sums` for every `.bin` artifact, verify `cmp -s` sync for `rtl9603d_epon.h` and `rtkfxs.h`/`rtkfxs_selftest.c` in CI/build script, and run privacy scan before every release tag. | Supply-chain & public-repo hygiene | Low | Low | `measured` (`build-local.sh`), `target` (CI tag flow) |

### 2.5 Power & Thermal Headroom (Low Priority)

| Rank | ID | Action | Impact (est.) | Risk | Effort | Status |
|---:|---|---|---|---|---|---|
| 1 | **PWR-01** | Measure wall-meter idle wattage with unused internal PHYs (`port 0..2`) powered down and unused USB/PCIe clocks gated (`0x18000600`/`0x1800063c`), plus `DUSLIC XS` idle `STANDBY` vs `POWER_DOWN` delta. | Lower power & `< 40 °C` idle target | Med | Med | `deferred-until-FXS-done` |

---

## 3. Repeatable Profiling & Measurement Commands

Run on the router (`ssh root@192.168.3.1`) and a wired LAN client (`iperf3 -s`):

```sh
# 1. RAM, slab, overlay & process RSS snapshot (before and after baresip)
free -k
df -h /overlay
cat /proc/slabinfo | sort -k3 -nr | head -n 15
ps w | awk 'NR==1 || /oamd|pppd|dnsmasq|baresip|dropbear/'
grep -E '^(MemTotal|MemFree|MemAvailable|Slab|SReclaimable|SUnreclaim|Cached):' /proc/meminfo

# 2. Boot timeline
dmesg | grep -E "init as init|Freeing unused|jffs2|gr6011|oamd|pon0|rtl9603d" | head -n 40

# 3. CPU / IRQ affinity check (expect eth0 on CPU1, pcm0 IRQ 17 on CPU0)
cat /proc/interrupts | grep -E "CPU|eth0|pcm0|ERR"
cat /proc/softirqs

# 4. 10 ms PCM tick jitter check under concurrent network load
# Capture 2 s idle vs 2 s during iperf3 -c 192.168.3.1 -t 5 -P 4:
cat /sys/kernel/debug/rtl9603d-pcm/status
sleep 2
cat /sys/kernel/debug/rtl9603d-pcm/status
# Check tx_hz/rx_hz stay ~100, tx_ua/rx_ua stay 0, and eth0 stays on CPU1.

# 5. Optional SCHED_FIFO launch example for baresip (once Phase 3 live)
# chrt -f 50 baresip -f /etc/baresip

# 6. Throughput & loaded latency
iperf3 -c 192.168.3.1 -t 10 -P 4
iperf3 -c 192.168.3.1 -t 10 -P 4 -R
iperf3 -c 192.168.3.1 -t 10 -P 2 --bidir
ping -c 30 -i 0.2 1.1.1.1

# 7. Post-test health check
gr6011-pon-check
gr6011-fxs-check
```

---

## 4. Before / After Results Template

| Opt ID | Commit / Build | Metric | Before | After | Delta | Drops / `ERR` / Deregs / UA | Keep? |
|---|---|---|---|---|---|---|---|
| `OPT-__` | `_______` | *(e.g. `MemFree` KiB, `tx_hz`/`rx_hz`, Boot s, p99 ms, `.bin` B)* | `_____` | `_____` | `____%` | `0 / 0 / 0 / 0` | `Y/N` |

---

## 5. Pass 0 Live Measurements & Pass 1 (`feat/opt-pass1`, 2026-12-23)

- **Branch policy:** Stay on OpenWrt snapshot `b4e9ce1` (`Linux 6.18.68`) until stable releases include `realtek/rtl960x`.
- **Live Pass 0 findings (`full-fxs` `51329324418`):**
  - `luci-light` dragged in `+luci-app-firewall` -> legacy `firewall3` + `25` netfilter modules (`424 KiB` RAM) + `libip*tc2`/`libxtables12` (without `iptables` binary!). Replaced `luci-light` with its exact components minus `luci-app-firewall` and unset `firewall`/`firewall4`/`ustp`.
  - Stopping `ustpd` with `br-lan stp='1'` dropped `lan1` (`failed to stop/start userspace STP (1024)`). Setting `stp='0'` + disabling `ustpd` restored `lan1` cleanly (`0.499 ms` avg `rps_cpus=1` vs `0.513 ms` `rps_cpus=0`, `10/10` on `100M` test cable).
  - `vm.min_free_kbytes=2048` + `stp='0'` (`ustpd` off) lifted **`MemAvailable` `7,232 -> 19,552–21,592 kB`** (`MemFree` `16.9–19.1 MiB`).
  - Idle `pcm0` IRQ `17` fired `~200 IRQ/s` continuously on `CPU0` even when `/dev/rtkfxs0` was closed because `pcm_off` cleared `PCMCR` (`v37` `0xf1f1` wedge). Added `pcm_idle` (`stop_hw(pcm, false)`) keeping `PCMCR` clocked with `0` idle IRQs/s.
  - Populated `rtkfxs_status.{io_mode_en,sds_cfg}` via `pcm_ops->get_hw_info` and committed `async_cap0` immediately on arrival so `hw_rev`/`cap0`/`cap1` populate even when PRAM `fw_dl` is skipped on ROM `mode=2`.
  - Accepted `"1"` alongside `"enable"` in `debugfs/rtl9603d-pon/laser` (default stays `'0'`).
  - Persisted `vm.min_free_kbytes=2048` (`/etc/sysctl.d/99-gr6011.conf`), `stp='0'`, `packet_steering='0'`, `eth0 rps_cpus=0`, and disabled `i2c_poe`, `hwmon_fancontrol`, `ubihealthd`, `ustpd`, `packet_steering`, and native-mode `onud` in `99-gr6011`.
  - Added `openwrt-port/config/gr6011-kernel-slim.frag` (`NR_CPUS=2`, drop `HIGHMEM`, `PCI`/`PCIE_REALTEK`, `SPI_NAND`/`SNAND`/`UBI`/`UBIFS`, `SENSORS_GPIO_FAN`/`LM75`, `MARVELL_PHY`, enable `NO_HZ_IDLE`) applied on `full-fxs` / `pon-only` only (leaves `initramfs` and shared `rtl960x` board defaults untouched).
- **Deferred to Pass 2 (after `1G` cable swap):** `rtl960x_gmac.c` ring sizing (`RX_RING_SIZE=1024`/`TX_RING_SIZE=2048` vs `256/512` & `512/1024`), `rx_int` coalescing, `tx_lock`, `MIPS_CM/CPC/CPS/GIC` pruning audit, `xz` vs `zstd` SquashFS size-vs-boot benchmark, and `SLUB_TINY` A/B.

### Pass 1 Live Silicon Results (`abadc67`, GH `51340800452`, 2026-12-23)
- **Image size:** `6,451,471 B` -> **`6,058,255 B` (`-384 KiB`, `-6.1%`)**. Zero `firewall`/`firewall4`/`ustp`/`kmod-nf*`/`kmod-ipt*`/`libip*tc`/`libxtables`/`python`.
- **Kernel memory:** `available` `48,684K -> 49,468K` (`+784 KiB`); `kernel code` `8973K -> 8413K`, `rodata` `1968K -> 1788K`, `rwdata` `660K -> 635K`, `bss` `245K -> 214K`, `reserved` `16,024K -> 15,224K`.
- **Userspace RAM:** `MemTotal` `50,828 -> 51,628 kB`; `MemFree` `12,784` (stock) -> **`26,232 kB` clean / `23,872–25,820 kB` warm**; `MemAvailable` `7,232` (stock) -> **`28,724 kB` clean / `27,292–28,512 kB` warm**; `Slab` `12,288 -> 8,276–9,148 kB`.
- **Modules / IRQs:** `33 (584 KiB) / 25 netfilter (424 KiB)` -> **`7 (136 KiB) / 0 netfilter`**; `pcm_idle` freed `pcm0` IRQ `17` (`200 -> 0 IRQ/s`, `PCMCR=0x0000380d` clocked, zero `0xf1f1` wedge); `NO_HZ_IDLE` cut idle `timer@3200` to `~28.5 Hz`.
- **Functional:** `oamd state up` (`6 s`, `dereg=0`, `ERR: 0`), `laser` `"1"`/`"0"` write OK, VLAN `202` PPPoE `ping 1.1.1.1` `5/5` (`7.15 ms` avg), `io_mode_en=0x000050d0`, `sds_cfg=0x0000000c`, `fw_ver=0x02010300`, `1khz_nb_lin` **`pass=1` (`997/1000`, `raw_peak=5120`, `byteswap_rec=0`)**, `rtkfxs_selftest --loopback` **`PASS` (`997/1000`)**.
- **Follow-up fixes in this commit:** keep `PCM_CH` enabled when disabling `dxs_loop` (`pcm_configured`), add `/etc/hotplug.d/net/10-gr6011-irq` to keep `eth0` IRQ `26` on `CPU1` (`2`/`2`) + `rps_cpus=0`, and scope CI cache pruning to `--ref "${GITHUB_REF}"`.

---

## 6. Pass 2 (`feat/opt-pass2`, 2026-12-23)

- **Manifest reverse-dep audit (live `apk info -r` on `ecba19d`):**
  - `ubi-utils` (`225 KiB` unpacked): removed cleanly on GR6011 release builds by stripping `nand ` from `rtl960x/target.mk` `FEATURES` at build time (shared `rtl960x` untouched).
  - Kept intentionally (hard upstream deps, `0 B` runtime RAM): `libiwinfo*`/`rpcd-mod-iwinfo` (`85 KiB`, required by `luci-mod-status` & `luci-mod-network`), `luci-lib-uqr` (`13 KiB`, required by `luci-mod-network`), `onud` (`32 KiB`, required by `luci-app-onu`, disabled via `S95onud`).
- **Kernel pruning (`gr6011-kernel-slim.frag`, GR6011 release builds only):**
  - Added `CONFIG_LOG_BUF_SHIFT=16` (`64 KiB` vs `>20 KiB` boot dmesg) and unset `BLK_DEV_RAM`, `NET_SELFTESTS`, `CRYPTO_LZO`/`LZO_*`, `CRYPTO_ZSTD`/`ZSTD_*`, `EXTCON`, `HARDWARE_WATCHPOINTS`, `MTD_CFI_ADV_OPTIONS`, `MTD_JEDECPROBE`, and `MTD_SPLIT_{BRNIMAGE,EVA,TPLINK}_FW`.
  - **Intentionally kept:** `CONFIG_DEBUG_FS=y` (required by `gr6011-bosa`, `gr6011-tune`, `luci-app-onu`), `CONFIG_REALTEK_THERMAL=y` (live `thermal_zone0` reads `40.0 °C`), and `CONFIG_JFFS2_SUMMARY` (already enabled in `dmesg`).
- **GMAC ring sizing (GR6011 release builds only, env-overridable via `GR6011_GMAC_{RX,TX}_RING`):**
  - `RX_RING_SIZE`: `1024 -> 256` (`> 3 ms` @ `1 Gbps` / `1500 B`, estimated `~1.5–1.8 MiB` pinned SKB RAM saved).
  - `TX_RING_SIZE`: `2048 -> 512` (shrinks descriptor rings from `48 KiB -> 12 KiB` for better `128 KiB` L2 locality).
  - *Note:* Live `1 Gbps` throughput ceiling verification (`256/512` vs `512/1024` vs `1024/2048`) and `SLUB_TINY` A/B remain pending swap from the `100M` bench cable to a `1G` cable.
- **Boot & sysctl tightening:**
  - `gr6011-bosa`: probe direct `/sys/kernel/debug/i2c/i2c-0/0-0050/init_from_bin` before falling back to `find`.
  - `99-gr6011`: disable `rtl9607c_sw_commit` (single-bank SPI-NOR, no `fw_env.config` / dual-boot env slots).
  - `99-gr6011.conf`: `vm.vfs_cache_pressure=120`, `net.core.{r,w}mem_default=131072`, `net.core.{r,w}mem_max=524288` (down from `4 MiB`).
- **SquashFS compression note:** `include/image.mk` in pinned OpenWrt `b4e9ce1` supports `gzip` and `xz` (not `zstd`); keeping `xz` `256 KiB` block size in Pass 2 for clean apples-to-apples byte comparison against `ecba19d` (`6,058,255 B` `full-fxs`, `5,988,623 B` `pon-only`).

### Pass 2 Live Silicon Results (`13b94aa`, GH `51365688072` / `51365696528`, 2026-12-23)
- **Image sizes (`-10.0%` vs initial `6,451,471 B` `full-fxs`):**
  - `full-fxs`: `6,058,255 B` -> **`5,808,399 B` (`-244 KiB`, `-4.1%`)** (`ce19c6e5...`)
  - `pon-only`: `5,988,623 B` -> **`5,804,303 B` (`-180 KiB`, `-3.1%`)** (`5416cf9e...`, no `rtkfxs-selftest`)
  - Manifest confirmed: `ubi-utils` removed from `base-files` & `fstools`; zero `firewall`/`firewall4`/`ustp`/`kmod-nf*`/`kmod-ipt*`/`libip*tc`/`libxtables`/`python`.
- **Kernel & userspace RAM:**
  - `available`: `49,468K -> 50,364K / 65,536K` (**`+896 KiB`**; `+1,680 KiB` vs baseline); `code 7847K`, `rodata 1744K`, `rwdata 436K`, `bss 150K`, `reserved 14,328K`.
  - `MemTotal`: `51,628 -> 52,500 kB`; `MemFree`: **`29,748 kB` clean / `29,140–29,212 kB` warm**; `MemAvailable`: **`32,268 kB` clean / `31,244–31,692 kB` warm**; `Slab`: **`7,336–8,068 kB`** (`SUnreclaim 5,468–6,180 kB`).
  - `/overlay` (`mtdblock7`): `8.3M (7.9M free)` -> **`9.0M (8.5M free)`**; `dmesg_bytes=12408` (`LOG_BUF_SHIFT=16`); `thermal_zone0=40000` (`40.0 °C`); `/dev/mem` absent; `rtl9607c_sw_commit` disabled; `gr6011-bosa` initialized `GN25L95` cleanly via direct path.
- **Warm reboot persistence:** `mount_root` switched to JFFS2 at `25.47s`, `lan1` `1Gbps/Full` at `35.88s`, `pon0` `1Gbps/Full` at `36.33s`, `optical laser ENABLED` at `36.77s`, **`eth0` IRQ `26` auto-pinned `2/2` (`CPU1`)**, `ERR: 0`, `/lib/firmware/dxs/` preserved, `oamd state up` (`registered 1`, `ctc_version 0x30`, `deregistered 0`, `driver_errors 0`).
- **FXS & `1G` link checks:** `datapath up (RX ring 256, TX ring 512)`; `dxs_loop 0` kept `PCM_CH=86 00 01 04 80 00 00 00`; `1khz_nb_lin` **`pass=1` (`997/1000`, `byteswap_rec=0`)**; `rtkfxs_selftest --loopback` **`PASS` (`998/1000`)**; `pcm_idle` freed `pcm0` IRQ (`0` entries, `echo_test` OK, `bus_wedged=0`); `1G` `ping -c 20` **`0%` loss (`0.345 / 0.510 / 1.510 ms`)**; `16 MiB` HTTP TX burst (`uhttpd` single-thread userspace copy) **`~242 Mbps` (`30.2–30.3 MB/s`)** with **`0` `eth0` drops/errors**, `0` OAM deregs, `ERR: 0`. *(Full `1 Gbps` `iperf3` ring A/B `256/512` vs `512/1024` vs `1024/2048` still pending a gigabit `iperf3` peer.)*

---

## 7. Phase 4 UX & Hardening (`feat/phase4-ux-hardening`, 2026-12-23)

- **`SEC-02`:** `/etc/config/gr6011` set to `0600` (`root:root`) in `99-gr6011` (verified `oamd` + `luci.onu` stay healthy); `/etc/baresip/accounts` enforced `0600` in `baresip-rtkfxs.init` and `gr6011-voip-setup`.
- **`CPU-01` / `CPU-02`:** `baresip-rtkfxs.init` wraps `baresip` with `/usr/bin/taskset 1` (pins SIP/audio loop to `CPU0` alongside `pcm0` GISR IRQ `17`, away from `CPU1` `eth0` IRQ `26`). BusyBox on GR6011 omits `chrt`, so `SCHED_FIFO` stays optional.
- **LED UX:** Verified `green:wan` (`gpio1-7`) supports `netdev` trigger; `99-gr6011` now binds `system.led_internet` to `pon0` (`link tx rx`). Candidate front-panel `pon`/`los`/`phone` LEDs (`gpio0-10` `pled4`, `gpio0-21` `pled14`) stay unmapped until visually confirmed on hardware.
- **`SEC-03` (opt-in after installing owner SSH key — do NOT bake into public images):**
  ```sh
  # Paste your public key into /etc/dropbear/authorized_keys (chmod 600), then:
  uci set dropbear.main.PasswordAuth='off'
  uci set dropbear.main.RootPasswordAuth='off'
  uci commit dropbear
  /etc/init.d/dropbear restart
  ```
- **Remaining optional items:** `libopenssl3` removal check in `libre` (if upstream allows), `1 Gbps` `iperf3` ring A/B (`256/512` vs `512/1024` vs `1024/2048`), `PWR-01` idle wattage measurement, visual `pon`/`los`/`phone` LED check, `btn,reset` (`gpio1-5`) press test, and GPON `O1 -> O5` OMCI.

### Phase 4 Live Silicon Results (`e6cc7a7`, GH `51380328399` / `51380352044`, 2026-12-23)
- **Artifacts:** `full-fxs` **`5,808,399 B` (`5.54 MiB`, `26912a7b...`)** · `full-fxs-voip` **`7,983,375 B` (`7.61 MiB`, `bf0cae70...`)**; zero `firewall`/`firewall4`/`ustp`/netfilter/`python`/`ubi-utils`.
- **Live verified (`full-fxs-voip`):** `/etc/config/gr6011` `-rw-------` (`0600`), `/etc/config/dropbear` `-rw-------`, `/dev/rtkfxs0` `crw-------`, `system.led_internet` bound to `green:wan` / `netdev` / `pon0` (`link tx rx`), `/usr/bin/taskset 1 /usr/bin/baresip` pinned to mask `1` (`CPU0`), `MemTotal 52,500 kB`, **`MemFree 29,488–30,096 kB`**, **`MemAvailable 32,264–32,488 kB`**, `Slab 7,644 kB`, `7` modules / `0` netfilter, `ERR: 0`.

---

## 8. Phase 5 & Phase 6 Slimming Results (2026-12-23)

- **Phase 5 (`be3ec8b`, OpenSSL-free MbedTLS `libre 4.9.0`):** Replaced `libopenssl3` (`~4.4 MiB` unpacked) with existing `libmbedtls21` (`libmbedcrypto.so.16`). `baresip VmRSS` fell **`5,376 -> 1,924 kB` (`-64.2%`)** on `aio-gui-fxs` (`1,892 kB` on `aio-gui-nofxs`); `headless-bridge-bare` hit `4,985,103 B` (`55` pkgs, `MemAvailable 34,048 kB`, `/overlay 9.3M free`).
- **Phase 6 pre-IPv6 (`59bc0fa`, GH `51402765859` — `-Os` + `CONFIG_SLUB_TINY=y` + drop `uboot-envtools`):**
  - `aio-gui-fxs`: `6,668,559 -> 6,258,959 B` (`-409,600 B`, `-6.14%`)
  - `aio-gui-nofxs`: `6,660,367 -> 6,250,767 B` (`-409,600 B`, `-6.15%`)
  - `headless-bridge-fxs`: `5,849,359 -> 5,415,183 B` (`-434,176 B`, `-7.42%`)
  - `headless-bridge-bare`: `4,985,103 -> 4,550,927 B` (`-434,176 B`, `-8.71%`)
- **Phase 6 dual-stack IPv4/IPv6 (`7de4179`, GH `51412710629` — `odhcp6c` + `odhcpd-ipv6only` on all 7):**
  - Incremental flash cost: **`+48–52 KiB`** (`odhcpd-ipv6only`), **`+80 KiB`** on `headless-bridge-*` (adds `odhcp6c` + `odhcpd-ipv6only`).
  - Live `headless-rb-fxs` (`fw4` + `dnsmasq` + jailed `odhcpd` + `oamd` `laser=0`): `MemTotal 53,776 kB`, `MemFree 29,268 kB`, **`MemAvailable 32,556 kB`**, `/overlay 8.1M free`, `lsmod=37`, `rtkfxs_selftest --loopback` `PASS` (`997/1000`).
- **Remaining optional benchmarks:** `1 Gbps` `iperf3` GMAC ring A/B (`256/512` vs `512/1024` vs `1024/2048`), idle `PWR-01` wattage, visual `pon`/`los`/`phone` LED confirmation, `btn,reset` press test, and GPON `O1 -> O5` OMCI.
