# Phase 3 `v30` Integration Contract: `rtl9603d_pcm` ↔ `rtl9603d_dxs` ↔ `fxs_fsm` ↔ `/dev/rtkfxs0`

Design contract linking the independent Phase 3 modules on `feat/phase3-fxs-pcm` for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR, OpenWrt `Linux 6.18.68`, `mips_24kc_musl` BE).

> **Scope & Privacy:** Zero proprietary firmware bytes, zero SIP credentials, zero device-specific identifiers (MACs, LLIDs, public IPs, or hostnames). `rtl9603d_pcm.c` and `rtl9603d_dxs.c` are intentionally left untouched by this document.

---

## 1. Module Boundaries & Responsibilities

| Layer / File | Owner | Role | Must Never Do |
|---|---|---|---|
| `drivers/misc/rtl9603d_pcm.c` | `w1` | Owns `0x18008000..0x180080e0`, `GISR` IRQ `17` (CPU0), coherent `160 B` × 2-page ping-pong TX/RX DMA (`CH0TXBSA`/`CH0RXBSA` `OWN` bits `[1:0]`), `ip_en_rst` (`0x18000600`) `BIT(26) \| 0x1805`, `IO_MODE_EN` (`0x1b023014`) `[14:13] -> BIT(14)` RMW, and internal `PCMCR BIT(13)` loopback. | Never touch `SDS_CFG` (`0x1b000200`), `IO_MODE_EN BIT(12)` (`i2c_mst1`), `gpio0-2`, `gpio1-3`, or `gpio1-5`; never call SPI `0x18009000`. |
| `drivers/misc/rtl9603d_dxs.c` | `w2` | Owns dedicated VoIP HW SPI master `0x18009000..0x1800901c` (CS0 polling, `nIrqNum = -1`), optional `gpio0-5` `RST#` (once PCB-verified), `dxs_proto` mailbox/calibration/linefeed calls, and `request_firmware()` loading of user-supplied `/lib/firmware/dxs/*`. | Never write `0x18009000` while `ip_en_rst` lacks `BIT(26) \| 0x1805`; never embed firmware bytes; never issue SPI calls from hard/soft IRQ context. |
| `drivers/misc/fxs_fsm.{h,c}` | shared | Pure table-driven safety FSM (`RTKFXS_ST_DISABLED..RTKFXS_ST_FAULT`). Single source of truth for linefeed mapping, `5000 ms` cal timeout, `10000 ms` ring burst cap, off-hook ring rejection, and instant mid-ring ring-trip. | Zero syscalls, zero sleeping, zero HW I/O, zero locks of its own (protected by glue `fsm_lock`). |
| `include/uapi/linux/rtkfxs.h` + `/dev/rtkfxs0` glue | `w3` / `v30` | Single-open misc char device exposing `read()`/`write()` (`160 B`, `10 ms` @ `8 kHz` S16 linear mono), `poll()` (`POLLIN`/`POLLOUT`/`POLLPRI`), and the 6 fixed-size ioctls (`'F'` `0x01..0x06`). | Never call `copy_from_user()`/`copy_to_user()` or `request_firmware()` under any spinlock; never bypass `fxs_fsm_step()`. |
| `tools/rtkfxs_selftest.c` | `w3` | Dependency-free C11 userspace diagnostic CLI (`--status`, `--loopback`, `--watch`, `--ring-test` capped `<= 3000 ms`). | Zero hardcoded SIP credentials; zero blobs; always sends `enable=0` stop on exit/signal. |

---

## 2. Glue Interfaces (Exported Hooks Between `pcm`, `dxs`, and `rtkfxs0`)

Keep coupling minimal via two small callback structs registered at glue bind time (zero cross-driver symbol cycles):

```c
/* Provided by rtl9603d_pcm (called by rtkfxs0 glue; RX callback runs in IRQ). */
struct rtl9603d_pcm_ops {
	int  (*start)(void *ctx, bool int_loopback);
	void (*stop)(void *ctx);
	int  (*tx_enqueue)(void *ctx, const s16 *samples_80); /* non-blocking */
	int  (*rx_dequeue)(void *ctx, s16 *samples_80);       /* non-blocking */
	int  (*set_fmt)(void *ctx, const struct rtkfxs_pcm_fmt *fmt);
	int  (*loopback_1khz)(void *ctx, bool enable, u32 *energy_share_pm);
	void (*get_counters)(void *ctx, u32 *rx_ovr, u32 *tx_udr, u32 *dma_err);
};

/* Provided by rtl9603d_dxs (ALL calls may sleep; process/wq context ONLY). */
struct rtl9603d_dxs_ops {
	int  (*identify)(void *ctx, struct dxs_chip_id *out);
	int  (*load_fw_and_bbd)(void *ctx, const u8 *fw, size_t fw_len,
				const u8 *bbd, size_t bbd_len);
	int  (*cal_start)(void *ctx);
	int  (*cal_poll)(void *ctx, bool *done, bool *fault);
	int  (*set_linefeed)(void *ctx, enum rtkfxs_linefeed lf);
	int  (*set_ring)(void *ctx, const struct rtkfxs_ring_req *req);
	int  (*poll_event)(void *ctx, enum rtkfxs_event_type *ev, u8 *code);
};
```

### Existing UAPI Nuances to Resolve When Freezing `v30`
1. **`RTKFXS_IOC_SELF_TEST` direction bit (`rtkfxs.h:185`):** Currently declared `_IOW(..., 0x06, struct rtkfxs_selftest)` even though `energy_share_pm` is an **output** field. On Linux `unlocked_ioctl`, the driver can still `copy_to_user()` when userspace calls `_IOW`, **or** both sides should switch to `_IOWR` together in a coordinated `v30` ABI bump (same `sizeof == 16`, different encoded cmd number).
2. **`fw_loaded` derivation (`rtkfxs_status`):** Frozen `40 B` struct has no separate `fw_loaded` bool. Until an ABI revision adds a flag in a spare field, `rtkfxs_selftest --status` reports `fw_loaded=1` when `fw_ver != 0` and derives hook hint from `state`.

---

## 3. Strict Locking Hierarchy (Deadlock-Free Total Order)

Every code path acquiring more than one lock **must** follow this exact outer-to-inner order:

```text
Level 1: fxs_dev.ioctl_mutex   (sleeping mutex; serializes open/ioctl/bring-up/teardown)
Level 2: dxs->lock             (sleeping mutex; serializes 0x18009000 SPI & GPIO reset)
Level 3: pcm->lock             (sleeping mutex; serializes ip_en_rst/DMA start/stop/debugfs)
Level 4: fxs_dev.fsm_lock      (spin_lock_irqsave; protects fxs_fsm + event ring)
Level 5: pcm->dma_lock         (spin_lock_irqsave; protects ping-pong PCM rings & counters)
Level 6: wait_queue_head_t.lock (internal to wake_up_interruptible() on fxs_dev.wq)
```

### Hard Rules
1. **No sleeping under Levels 4–6:** `request_firmware()`, `copy_from_user()`, `copy_to_user()`, `msleep()`, `dma_alloc_coherent()`, and SPI `dxs->lock` transfers must **never** be called while holding `fsm_lock` or `dma_lock`.
2. **PCM hard-IRQ (`rtl9603d_pcm_isr` on CPU0):** Acquires **only** Level 5 (`pcm->dma_lock`) and optionally Level 6 (`wake_up_interruptible(&fxs_dev.rx_wq)` **outside** `dma_lock`). Never touches `ioctl_mutex`, `dxs->lock`, `pcm->lock`, or `fsm_lock`.
3. **Polled DXS worker (`delayed_work`, e.g. `20–50 ms` period, no SLIC `INT#`):** Acquires `ioctl_mutex` (or `mutex_trylock`), calls `dxs->lock` to poll mailbox/events, then briefly takes `fsm_lock` to run `fxs_fsm_step(FXS_EVT_TICK / FXS_EVT_OFF_HOOK / FXS_EVT_FAULT)`, releases all locks, and calls `wake_up_interruptible(&fxs_dev.ev_wq)` (`POLLPRI`).
4. **Teardown order (`remove()`):** Set `removing = true`, `cancel_delayed_work_sync()` **outside** `ioctl_mutex`, acquire `ioctl_mutex` → force `LF_DISABLED` via `dxs->lock` → stop DMA & `free_irq()` via `pcm->lock` → unregister misc char device → `release_firmware()` if cached.
5. **User copy rule:** Snapshot `struct rtkfxs_status` / `struct rtkfxs_event` onto the stack under `fsm_lock` (and `dma_lock` for counters), release spinlocks, then call `copy_to_user()`.

---

## 4. Runtime Firmware Loading & Validation

No vendor binary is ever stored in git or flashed into published SquashFS images. End users extract both files locally from their own stock `mtd5`/`mtd6` backup into `/lib/firmware/dxs/`:

| File | Size | SHA-256 | Required? | Container Validation Before SPI Transfer |
|---|---:|---|---|---|
| `dxs/fw_dxs-2.1.3.bin` | `20,168 B` | `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824` | Optional PRAM patch (ROM fallback for `identify`) | `len <= 64 KiB`; `dxs_parse_fw_header()` accepts bare offset `0` or Realtek wrapper (`0xd0000001` @ `0`, payload len @ `4`, `"DXSF"` magic @ `8`); check `sec1 + sec2 + sec3 == payload_len` and `"DXS2"` trailer. |
| `dxs/IBB12_R600.BIN` | `514 B` | `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b` | **Required** for DC/DC calibration & linefeed | `len <= 4 KiB`; `dxs_parse_bbd_header()` accepts `"!bbdDXS!"` at offset `0` or `8`; verify `0x55553333` end marker and body bounds before sending. |

Sequence in process context (outside all spinlocks, `ioctl_mutex` held):
1. Verify `ip_en_rst` has `BIT(26) | 0x1805`, `IO_MODE_EN BIT(12) == 1`, and `SDS_CFG` unchanged.
2. Call `request_firmware(&fw, "dxs/fw_dxs-2.1.3.bin", dev)` (optional; log notice and continue with ROM if `-ENOENT`).
3. Call `request_firmware(&bbd, "dxs/IBB12_R600.BIN", dev)` (abort cleanly with `-ENOENT` and stay in `RTKFXS_ST_DISABLED` if missing).
4. Validate headers via `dxs_parse_fw_header()` / `dxs_parse_bbd_header()`, call `dxs->load_fw_and_bbd()`, then always `release_firmware()` immediately so `~21 KiB` is freed back to the slab/page allocator.
5. Call `dxs->cal_start()` and transition `fxs_fsm` → `RTKFXS_ST_CALIBRATING`.

---

## 5. Safety Timeouts & Fault Recovery

| Invariant | Limit / Trigger | Mandatory Action |
|---|---|---|
| **Calibration timeout** | `RTKFXS_CAL_TIMEOUT_MS` = **`5000 ms`** (unsigned wrap-safe monotonic delta) | `fxs_fsm_step(FXS_EVT_TICK)` transitions `CALIBRATING -> FAULT` (`RTKFXS_FLT_CAL_TIMEOUT`, `RTKFXS_LF_DISABLED`), driver forces DXS linefeed OFF immediately, pushes `RTKFXS_EV_FAULT` (`POLLPRI`). |
| **DC/DC / thermal / SPI fault** | Any hardware fault bit or I/O error | `FXS_EVT_FAULT` → `FAULT` (`LF_DISABLED`), cancel any ringing, push `RTKFXS_EV_FAULT`. Recovery requires explicit `FXS_EVT_RECOVER` → `DISABLED` → re-probe. |
| **Ring burst hard cap** | Kernel: `<= 10000 ms` (`RTKFXS_MAX_RING_BURST_MS`); `rtkfxs_selftest --ring-test`: `<= 3000 ms` (`1 s ON / 2 s OFF`, single burst) | Reject `duration_ms == 0` or `> 10000`; reject ring in any state other than `RTKFXS_ST_IDLE`; on expiry auto-transition `RINGING -> IDLE` (`LF_STANDBY`), drive DXS ring OFF, push `RTKFXS_EV_RING_DONE`. |
| **Mid-ring off-hook (ring-trip)** | `FXS_EVT_OFF_HOOK` while `RINGING` | Immediate transition `RINGING -> CONNECTED` (`RTKFXS_LF_ACTIVE`), cut AC ring voltage before audio path opens, push `RTKFXS_EV_OFF_HOOK`. |
| **Signal / process exit** | `SIGINT` / `SIGTERM` in `rtkfxs_selftest` or `close(/dev/rtkfxs0)` | Stop ringing (`enable=0`) and disable loopback (`enable_loopback=0`); kernel `release()` also forces `RINGING -> IDLE` if userspace crashes mid-ring. |

---

## 6. OpenWrt `64 MiB` DDR2 RAM Budget

On `RTL9603CVD` (`64 MiB` physical DDR2 SiP, `2 × 1 MiB` reserved `no-map` PBO DMA windows + kernel text/data/memmap):

| Component | Estimated Footprint | Notes |
|---|---:|---|
| Physical DDR2 SiP | `64.0 MiB` | Integrated SiP (`0x4000000`) |
| Usable Linux RAM (`MemTotal`) | **`~51 MiB`** | After `2 MiB` PBO DMA + kernel image/DTB/early allocs (stock Linux 4.4 reported `52,932 KiB`) |
| Base OpenWrt + EPON (`oamd` + `pppd` + `dnsmasq` + `dropbear`) | **`~29 MiB` used** (`~22 MiB` `MemFree` / `~14 MiB` `MemAvailable` after page cache/buffers per live `v27`–`v29` headroom) | Keep `CONFIG_DEVMEM` off in squashfs |
| `rtl9603d_pcm` + `rtl9603d_dxs` + `/dev/rtkfxs0` glue | **`~0.1 MiB`** | `640 B` coherent DMA (`2 × 160 B` TX + `2 × 160 B` RX) + small ring/structs (`~21 KiB` transient firmware released right after upload) |
| Minimal `baresip` (`g711`, `rtkfxs`, `account`, `stdio`, `menu`) | **`~1.5–2.5 MiB` RSS** | No TLS/SRTP/video/ALSA/X11 |
| **Projected post-VoIP headroom** | **`~19–20 MiB` free / `~11–12 MiB` available** | Adequate for PPPoE/NAT bursts and `10 ms` PCM jitter budget (`ERR: 0`) |

---

## 7. Concise Generic `baresip` Build / Install Snippet

Build `baresip` stripped to minimal modules (no video, no ALSA, no TLS/SRTP bloat) using OpenWrt feeds on the build server:

```sh
# On build server inside pinned OpenWrt tree:
./scripts/feeds update packages
./scripts/feeds install baresip

# Add to openwrt-port/config/gr6011-squashfs.config (keep defaults minimal):
#   CONFIG_PACKAGE_baresip=y
#   CONFIG_PACKAGE_baresip-mod-g711=y
#   CONFIG_PACKAGE_baresip-mod-account=y
#   CONFIG_PACKAGE_baresip-mod-menu=y
#   CONFIG_PACKAGE_baresip-mod-stdio=y
# (Plus out-of-tree baresip-mod-rtkfxs referencing uapi/linux/rtkfxs.h)
```

Deploy generic config locally on the router (replace placeholders on-device only, **never** commit real values):

```sh
mkdir -p /etc/baresip
chmod 0700 /etc/baresip
# Populate /etc/baresip/config (audio_source/player/alert = rtkfxs,/dev/rtkfxs0)
# Populate /etc/baresip/accounts with <SIP_USER>, <SIP_PASSWORD>, <SIP_REGISTRAR>
chmod 0600 /etc/baresip/accounts
gr6011-fxs-check
rtkfxs_selftest --status
rtkfxs_selftest --loopback
```
