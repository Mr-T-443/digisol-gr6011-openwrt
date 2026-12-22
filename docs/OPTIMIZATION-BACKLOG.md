# DG-GR6011 OpenWrt Optimization & Profiling Backlog

Measurable performance, memory, flash, latency, and power backlog for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, dual-VPE MIPS interAptiv V2.0 @ `1050 MHz`, `128 KiB` L2, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR).

> **Discipline:** Change one variable at a time, capture baselines before editing, verify `ERR: 0` / `0` packet drops / `0` EPON deregs / thermal headroom after each change, and keep code simple and boring. Estimates below are approximate ranges pending live profiling.

---

## 1. Current Verified Baseline (`v27` / `0132281`)

| Metric | Baseline Value | Notes |
|---|---|---|
| Kernel / OpenWrt | `Linux 6.18.68` / `b4e9ce138397` | `mips_24kc_musl` BE, 2 VPEs (`697.95 BogoMIPS` each) |
| Image size (`squashfs`) | `5,775,631 B` (`~5.51 MiB`) | Fits inside `14.5 MiB` `firmware` (`0x100000..0xf80000`) |
| Free JFFS2 `/overlay` | `~8.5 MiB` | After first-boot format |
| Free RAM (idle w/ EPON + PPPoE) | `~22.9 MiB` / `~64 MiB` | With `oamd` + `pppd` + `dnsmasq` running |
| LAN `lan1` `iperf3` (`v15` peak) | `645` RX / `468` TX / `591` Bidir Mbps | `eth0` IRQ 26 pinned to `CPU1`, `0` drops |
| Live FTTH HTTP (4-stream) | `101 Mbps` (`101.5 MB / 8 s`) | `ping 1.1.1.1`: `7.19 ms`, `cloudflare.com`: `5.69 ms` |
| Soak stability (`2.5 h`) | `0` deregs, `0` FEC, `0` CRC8, `ERR: 0` | Steady `~40 °C` idle |

---

## 2. Prioritized Optimization Backlog

| ID | Area | Hypothesis / Action | Expected Impact (est.) | Risk |
|---|---|---|---|---|
| **OPT-01** | **CPU / IRQ / NAPI** | Profile `eth0` (`CPU1`) vs `oamd` / `pcm0` (`CPU0`) softirq load. Benchmark `RX_INT_12PKTS` vs `8`/`16`/`24` pkts coalescing and `net.core.netdev_budget` / `napi_weight`. | Lower IRQ/s, `+2–8%` LAN/PPPoE throughput or lower jitter under VoIP | Low |
| **OPT-02** | **GRO / RPS / XPS** | Measure software GRO on/off on `eth0` and `pon0`, and test XPS/RPS steering (avoid bouncing non-coherent DMA skbs across VPEs — remember `v8` `napi_alloc_skb` collision!). | Potential throughput/latency improvement on single-flow TCP | Low–Med |
| **OPT-03** | **Flow Offloading / Fastpath** | Evaluate Linux `nf_flow_table` / software flow offloading (if `firewall4` is added) vs minimal bridge/routing path; investigate whether `RTL9603CVD` L2/NAT HW tables can offload PPPoE VLAN `202` safely. | Major CPU drop for high-rate WAN NAT (could push routed PPPoE closer to `~300–600 Mbps`) | Med–High |
| **OPT-04** | **Packet Latency & Bufferbloat** | Benchmark `fq_codel` / `cake` (if bandwidth-limited) vs default `pfifo_fast`, tune `txqueuelen` on `eth0`/`pon0`/`pppoe-wan`, measure loaded ping (`flent` or `iperf3` + `ping`). | Lower p99 latency under load; critical when Phase 3 VoIP (`10 ms` PCM) runs | Low |
| **OPT-05** | **Boot Time & JFFS2 Mount** | Capture `systemd-analyze`-style timestamps via `dmesg -T` / `logread`; trim unnecessary init scripts, measure `jffs2` summary (`CONFIG_JFFS2_SUMMARY`) vs erase/scan time, reduce `gr6011-bosa` temporary mount latency. | Faster cold boot (`~2–6 s` potential reduction) | Low |
| **OPT-06** | **RAM Budget (`64 MiB` SiP)** | Audit `/proc/meminfo`, `slabinfo`, and `ps` RSS; shrink `pon` / `oamd` buffers where safe, check `gr6011-squashfs` vs `CONFIG_DEBUG_FS` / `CONFIG_FTRACE` overhead, verify headroom for `baresip` (`~1.5–2.5 MiB` RSS) + `pcm0` DMA (`< 4 KiB`). | `~2–6 MiB` reclaimed RAM for stability margin | Low–Med |
| **OPT-07** | **Flash Footprint** | Measure `bloatcheck` / kernel symbol sizes, check SquashFS block size (`256 KiB` vs `512 KiB` vs `1 MiB` XZ) and `CONFIG_CC_OPTIMIZE_FOR_SIZE` (`-Os`) vs `-O2` (benchmark throughput trade-off on interAptiv!). | `~0.3–1.2 MiB` smaller image / more `/overlay` space | Low–Med |
| **OPT-08** | **`oamd` & `baresip` RSS / CPU** | Audit `oamd` polling interval (`200 ms` unregistered / `1000 ms` registered) and stack size; build `baresip` with only `g711`, `rtkfxs`, `account`, `stdio`, `menu` (no TLS/video/X11). | Minimal idle wakeups, lower jitter, `~1.5–2.5 MiB` VoIP RSS | Low |
| **OPT-09** | **Kernel Config Pruning** | Audit unused drivers in `config-6.18` (e.g., unused PCIe/USB/PHY/NAND drivers when DG-GR6011 has no PCIe Wi-Fi, no USB, and no SPI-NAND), keep `CONFIG_DEVMEM` off in squashfs, evaluate `CONFIG_SLUB_TINY` vs standard `SLUB` (measure slab alloc speed first). | Smaller kernel text + better I-cache/L2 locality | Med |
| **OPT-10** | **Power & Thermals** | Check idle wattage (wall meter) with `TX_DISABLE` OFF vs ON, unused internal PHYs (`port 0..2`) powered down via MDIO/switch regs, unused USB/PCIe clocks gated in `0x18000600`/`0x1800063c`, and `DUSLIC XS` idle `STANDBY` draw. | Lower idle power & die temp (`< 40 °C` target) | Med |

---

## 3. Repeatable Benchmark Commands

Run from the router (`ssh root@192.168.3.1`) and a wired LAN peer (`iperf3 -s`):

```sh
# 1. Boot time & kernel/overlay/RAM snapshot
dmesg | grep -E "init as init|Freeing unused|jffs2|oamd|pon0|rtl9603d" | head -n 30
free -k
df -h /overlay
cat /proc/slabinfo | sort -k3 -nr | head -n 15
ps w | awk 'NR==1 || /oamd|pppd|dnsmasq|baresip|dropbear/'

# 2. Interrupt balance & softirq profile (run before/after load)
cat /proc/interrupts
cat /proc/softirqs
mpstat -P ALL 1 5 2>/dev/null || cat /proc/stat

# 3. LAN throughput & zero-drop verification (from LAN client)
iperf3 -c 192.168.3.1 -t 10 -P 1
iperf3 -c 192.168.3.1 -t 10 -P 4
iperf3 -c 192.168.3.1 -t 10 -P 4 -R
iperf3 -c 192.168.3.1 -t 10 -P 2 --bidir

# 4. Loaded latency / bufferbloat (run ping during iperf3 / HTTP download)
ping -c 30 -i 0.2 1.1.1.1

# 5. Image & kernel size (on build host)
ls -lh build-openwrt/openwrt/bin/targets/realtek/rtl960x/*.bin
# mips-openwrt-linux-size build-openwrt/openwrt/build_dir/target-*/linux-realtek_rtl960x/linux-6.18.68/vmlinux

# 6. Post-test health check
gr6011-pon-check
ethtool -S eth0 2>/dev/null | head -n 30 || ip -s link show eth0
```

---

## 4. Before / After Results Template

| Opt ID | Commit / Build | Metric | Before | After | Delta | Drops / `ERR` / Deregs | Keep? |
|---|---|---|---|---|---|---|---|
| `OPT-__` | `_______` | *(e.g. `iperf3` RX 4s, Free RAM, Boot s, p99 ms)* | `_____` | `_____` | `____%` | `0 / 0 / 0` | `Y/N` |
