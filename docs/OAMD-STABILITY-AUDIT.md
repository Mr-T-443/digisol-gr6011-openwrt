# oamd Deep Stability & Regression Audit (`6a08e5a`)

## Executive Summary

Source-only deep audit of `openwrt-port/package/oamd/src/` at commit `6a08e5a`
(strictly read-only; no daemon source was modified), paired with a deterministic
host regression and fuzz harness at `tools/test_oamd_keepalive.c` linked directly
against `disc.c` and `pdu.c`.

- **No P0 crashes, memory corruption, or buffer overflows** were found on the
  production `main.c` code path under normal `/dev/pon0epon` inputs, and
  100,000 deterministic `xorshift64*` PDU/TLV fuzz iterations (49,466 parsed
  OAMPDUs) passed cleanly under both GCC and Clang ASan+UBSan.
- **6 P1 robustness/availability findings** were identified (primarily around
  error backoff, `POLLERR`/`POLLHUP` busy-looping, transient `drv_status()`
  link teardown, partial writes/reads in `main.c` and `drv.c`, and an unchecked
  `local.pdu_size` lower bound in `link.c`).
- **Hard regression invariant:** `disc.c` **must** keep fixed-period
  `period_ms` + `sent_in_period` pacing (`6a08e5a`). **Never reintroduce
  `last_info_tx_ms`** (commit `9346ec9` caused 2.13x OAM TX and 7–9 s BSNL OLT
  `OAM link down` loops). The older `docs/OAMD-KEEPALIVE-AUDIT.md` proposal is
  **superseded** by this invariant.

---

## Hard Regression Invariant: `disc.c` 1:1 Reply Pacing

At `6a08e5a`, `disc.h:54–55` and `disc.c:106–107,152–158,176–179` track:

- `uint32_t period_ms`: start of the current `OAM_PDU_PERIOD_MS` (1000 ms) window.
- `uint8_t sent_in_period`: saturating count (`< 0xff`) of **any** OAMPDU sent
  during the current window.

When the OLT polls every 1000 ms:

1. `link.c:278–279` immediately replies to each Information OAMPDU containing
   a Local Information TLV (`l_send_info()`), calling `oam_disc_sent()`
   (`link.c:98`) which increments `sent_in_period`.
2. When `oam_disc_tick()` rolls the window (`now_ms - d->period_ms >= OAM_PDU_PERIOD_MS`,
   `disc.c:152`), `sent_in_period` is non-zero, so `d->info_due` stays `0`.
3. Result: **exact 1:1 reply pacing** (30 RX -> 30 TX, 0 unsolicited Info TX
   over 30 s, verified at both `base = 0` and `base = UINT32_MAX - 500u`).
4. Only when a full 1000 ms period elapses with **zero** TX of any PDU code
   does `disc.c:154–155` set `d->info_due = 1` to emit one keepalive.

> **DO NOT reintroduce `last_info_tx_ms`.**
> Commit `9346ec9` replaced `period_ms`/`sent_in_period` with
> `last_info_tx_ms`, causing `oam_disc_tick()` to fire an unsolicited
> Information OAMPDU 1000 ms after the previous TX regardless of other traffic
> or upcoming OLT polls. On the live BSNL OLT line this produced **2.13x OAM TX**
> and **7–9 s `OAM link down` loops**. Commit `6a08e5a` reverted it;
> `tools/test_oamd_keepalive.c` enforces 1:1 pacing as a hard CI/host gate.
> Note: `docs/OAMD-KEEPALIVE-AUDIT.md` predates `6a08e5a` and still describes
> the reverted `last_info_tx_ms` patch — do **not** apply it.

---

## Prioritized Findings (`6a08e5a`)

### P0 — Critical

None identified.

### P1 — High (Reliability / Availability / Edge Safety)

| # | Location | Finding | Impact / Recommendation |
| --- | --- | --- | --- |
| P1-1 | `drv.c:56–62`, `main.c:598–615` | `drv_recv()` does not inspect `pfd.revents` (`POLLERR`/`POLLHUP`/`POLLNVAL`) and `main.c` ignores negative return values from `drv_recv()`. | If `/dev/pon0epon` signals `POLLERR`/`POLLHUP` or returns EOF (`read() == 0`), `poll()` returns immediately without sleeping, causing a **100% CPU busy loop** with zero backoff. Check `revents` and sleep/back off on persistent `-EIO`/`-EBADF`. |
| P1-2 | `main.c:382–392` | `line_poll()` treats any `drv_status()` failure (`rc < 0`, e.g. transient `-EINTR`/`-EAGAIN`) identically to `s.active == 0`. | A single transient ioctl error calls `oam_link_los(&g_link, 1, g_now)` and tears down an active OAM session/registration. Only transition `g_active` when `rc == 0`, or require consecutive failures. |
| P1-3 | `link.c:89–98`, `link.c:414–415`, `main.c:616–620` | Zero TX error backoff: when `l->hw->send()` returns `< 0`, `oam_disc_sent()` is skipped so `d->info_due` remains `1`. | During sustained driver TX failure, `oam_link_tick()` retries `l_send_info()` every **50 ms** (20 failed `write()` syscalls/s). Add retry backoff in `link.c` or `main.c` while keeping `oam_disc_sent()` gated on success. |
| P1-4 | `main.c:350–360` | `status_write()` uses write-to-temp + `rename()` (good atomicity), but issues a single `write()` without looping for partial writes or retrying `EINTR`, and ignores `close()` return status. | A short write or `EINTR` silently unlinks `/var/run/oamd.status.tmp` and drops the status update. Loop `write()` on partial progress/`EINTR` and check `close()`. |
| P1-5 | `drv.c:89–91`, `drv.c:95–102` | `drv_send_oam()` does not retry `EINTR` or partial `write()`; `drv_ioc()` does not retry `EINTR`. | Transient signal delivery can abort TX frames or ioctl calls needlessly. Retry on `EINTR` (bounded loop). |
| P1-6 | `link.c:66–79` | `oam_link_max_data()` guards `theirs >= 64` (`line 72`), but does **not** guard `mine = l->disc.local.pdu_size & 0x7ffu` against `< OAM_HDR_LEN + 4` (`22`). | Unreachable in `main.c` (`pdu_size = OAM_MAX_PDU_SIZE = 1518`, `main.c:461`), but a library caller passing `pdu_size < 22` triggers `uint32_t` underflow (`mine - 22` wraps to `~UINT32_MAX`), defeating bounds checks in `l_rx_var()` and `oam_link_send_org()`. |

### P2 — Medium / Low (Defensive Hardening & Hygiene)

| # | Location | Finding | Notes |
| --- | --- | --- | --- |
| P2-1 | `pdu.c:9–17` | `oam_parse()` checks `len < OAM_HDR_LEN` but not `frame == NULL` (or `p == NULL`). | Verified via ASan: `oam_parse(NULL, 60, &p)` SEGVs at `pdu.c:16`. Safe in `main.c` (`g_rx_buf` is static), worth adding `!frame || !p`. |
| P2-2 | `oui/ctc.c:1590–1595` | In `get_walk()`, `0xc7/0x0081` (and `0x0082`) only consume the 2-byte alarm ID parameter when `len >= 3 && d[0] == 2`. | If a peer sends a malformed parameter length (`d[0] != 2`), `param` stays `NULL` (`R_NONE`), and the unconsumed parameter bytes are parsed as subsequent descriptors (batched Get desync). |
| P2-3 | `oui/ctc.c:1094–1134` | `0xc7/0x0021` (`s_vlan`) checks mode `3` (N:1 aggregation) only with `n >= 7` without validating table entry structure; malformed lengths return `R_NONE` (omitted) instead of `CTC_SET_BAD_PARAM`. | Safe against overflows (`n > CTC_VLAN_MAX` guarded at line 1123; `n >= 5` checked before `n - 5`). `g_vlan()` (`lines 719–727`) intentionally always reports transparent `0x00`. |
| P2-4 | `oui/ctc.c:1309–1322` | `0xc7/0x0081` (`s_alarm_admin`) validates `n == 6`, but returns `CTC_SET_OK` even when `slot < 0` or `cfg` is neither `1` nor `2`. | Intentional stock-firmware compatibility (silent no-op acknowledged as OK). |
| P2-5 | `oui/ctc.c:1613–1616` | In `get_walk()` all-ports loop, `wr_fits(w, 8)` is checked before `inst_echo()`, but `put_value()` later silently drops values exceeding remaining space. | Can emit a trailing instance header with no value container when the response PDU fills up. |
| P2-6 | `oui/ctc.c:1643` | `set_walk()` uses `static uint8_t val[SET_MAX]`. | Non-reentrant; safe because `oamd` is single-threaded. |
| P2-7 | `main.c:373–374` | `status_print()` ignores `read()` errors / `EINTR` and always returns `0`. | `oamd -s` can print truncated output with exit status `0` on read error. |
| P2-8 | `main.c:500–501` | Uses `signal()` rather than `sigaction()` without `SA_RESTART`. | `poll()` timeout bounds shutdown latency to ~50 ms; `sigaction()` is cleaner POSIX practice. |
| P2-9 | `drv.c:31` | `drv_timeout_ms = (int)timeout_ms;` | Safe for `50U`; values `> INT_MAX` turn negative (infinite `poll()` wait). |
| P2-10 | `drv.c:212–229,263,290–294` | `read_sysfs_long()` ignores `strtol()` `endptr`/`errno`; `find_gn25l95_hwmon()` ignores `snprintf()` truncation; `drv_optics()` casts `temp_mc` directly to `int16_t` without clamping (32-bit `long` on MIPS32). | Realistic sensor values stay well within range; all `FILE*`/`DIR*` handles close cleanly on every path (no leaks). |
| P2-11 | `cfg.c:169,215,219` | `USE_UCI=1` ignores `uci_set_confdir()` return; `USE_UCI=0` ignores `snprintf()` truncation and splits lines > 255 bytes across `fgets()` calls. | `USE_UCI=1` properly calls `uci_unload()` and `uci_free_context()` on all paths (no leaks). `cfg_parse_hex()` / `cfg_parse_mac()` strictly reject odd nibbles, stray separators, multicast, and all-zero MACs. |
| P2-12 | `link.c:254–256,350–353` | Trusts `o->info()` and `o->pdu()` return lengths without clamping to `room` / `oam_link_max_data()`. | Current `ctc.c` handlers check `room` (`ctc_info:285,299`, `wr_fits`). Adding clamp/assert protects future extensions. |
| P2-13 | `link.c:374–393` | Non-INFO PDUs (`VAR_REQ`, `LOOPBACK`, `ORG`, `EVENT`, `default`) refresh `rx_ms` and overwrite `remote_flags` even before discovery completes. | Minor state hygiene; does not advance out of `PASSIVE_WAIT`. |
| P2-14 | `main.c:255–269` | `env_random()` falls back to `g_now ^ 0x2545f491U` if `/dev/urandom` fails or short-reads. | File descriptor is always closed on exit (no leak). Predictable fallback only affects non-crypto churning key if urandom is unavailable. |
| P2-15 | `docs/OAMD-KEEPALIVE-AUDIT.md` | Existing audit doc still proposes the reverted `last_info_tx_ms` patch. | Superseded by commit `6a08e5a` and this document. |

---

## Per-File Audit Table

| File | Scope / Key Checks | Status | Notes |
| --- | --- | --- | --- |
| `disc.c` / `disc.h` | State machine, 1:1 reply pacing, `5000 ms` lost-link timer, `uint32_t` wraparound, `oam_info` byte-compare padding | **PASS (Hard Invariant)** | All timers are `uint32_t` using unsigned subtraction (`now_ms - rx_ms >= 5000u`, `now_ms - period_ms >= 1000u`), wrapping cleanly across `UINT32_MAX` (49.7 days). `struct oam_info` (`oam.h:126–134`) places `uint16_t` fields first (14 bytes, zero padding). |
| `link.c` / `link.h` | `OAM_TX` pacing, `l_send()`, error backoff, dying gasp, `l_rx_info()`, `l_rx_var()`, `l_rx_loopback()`, `l_rx_org()` | **PASS w/ P1-3, P1-6** | Immediate reply on OLT Info TLV (`link.c:278–279`), `oam_disc_sent()` only after `rc >= 0` (`link.c:93–98`). No TX retry backoff (P1-3). `local.pdu_size` lower bound unchecked in `oam_link_max_data()` (P1-6). `l_start_over()` cleanly drops `up`, ends loopback, and resets extensions. |
| `main.c` | Event loop, `now_ms()` wrap, `status_write()` atomic tmp+rename, `status_print()`, `line_poll()`, `line_event()`, laser safety, FD cleanup | **PASS w/ P1-1, P1-2, P1-4** | Strict laser opt-in (`main.c:504–512`). `now_ms()` wraps modulo `2^32` cleanly with unsigned arithmetic (`main.c:71`). Uses 7/8 `OAM_ORG_MAX` slots. `status_write()` needs partial-write/`EINTR` loop (P1-4); `line_poll()` needs transient-error guard (P1-2); loop needs `drv_recv() < 0` backoff (P1-1). |
| `status.c` | Buffer bounds, formatting, `olt_vlan_mode` / `auth` indexing | **PASS** | Guards `max == 0` (`status.c:58`); `x_c()` (`oui/util.h:43–48`) guarantees NUL termination and zero overflow. Indexes masked/bounds-checked (`auth[in->ctc->auth & 3]`, `vlan[0] < 5`). `olt_vlan_config` emitted only when `vlan_len >= 5`. |
| `cfg.c` | UCI/host config loading, `cfg_parse_hex()`, `cfg_parse_mac()`, resource cleanup | **PASS w/ P2-11** | No hardcoded MAC; rejects zero/multicast MACs; strictly rejects malformed hex. UCI package and context freed on every path. |
| `drv.c` | `poll()`/`read()`/`write()`/`ioctl()`, `drv_optics()` SFF-8472 conversion, sysfs/dir FD cleanup | **PASS w/ P1-1, P1-5, P2-9, P2-10** | `drv_send_oam()` validates `idx`, `len` (`18..1514`). No FD/DIR leaks in `find_gn25l95_hwmon()` or `read_sysfs_long()`. Needs `POLLERR`/`POLLHUP` handling and `EINTR`/partial-write retry. |
| `pdu.c` / `oam.h` | Zero-copy frame parse, header build, padding, Info TLV encode/decode, `oam_tlv_next()` overflow safety | **PASS w/ P2-1** | `oam_tlv_next()` (`pdu.c:84–101`) uses overflow-safe `len - o < 2` and `l < 2 || l > len - o` checks; immune to zero/one/overflow TLV lengths. Missing `frame == NULL` guard in `oam_parse()` (P2-1). |
| `oui/ctc.c` | `0xc7/0x0021` VLAN, `0xc7/0x0081` alarm admin, `get_walk`/`set_walk` chunking, `auth`, `swdl`, `churning`, `dba`, `event`, `s_class`, `s_tx_power` | **PASS w/ P2-2..P2-6** | `s_vlan()` guards `CTC_VLAN_MAX` (200) and underflow; `g_vlan()` stays transparent (`0x00`). `s_alarm_admin()` guards `n == 6`; `get_walk()` leaves malformed `0xc7/0x0081` param bytes unconsumed (P2-2). `swdl` block counter (`uint16_t`) promotes to `int` in `c->swdl_block + 1`, safely halting at 65,535 blocks without wrapping. `class_rule_len()` / `s_class()` / `auth()` / `dba()` / `event()` are all bounds-checked. |

---

## Wraparound & Specific Protocol Notes

- **Timer type & wraparound:** All timers in `disc.h` (`rx_ms`, `period_ms`),
  `link.h` (`light_ms`, `try_ms`, `silent_ms`, `up_ms`), `ctc.c` (`reboot_at_ms`),
  and `main.c` (`g_now`, `last_tick`, `last_poll`, `last_status`) are `uint32_t`
  milliseconds. Elapsed checks consistently use unsigned subtraction
  (`now_ms - start_ms >= threshold`), which is well-defined modulo $2^{32}$ in
  C11 (~49.7-day monotonic rollover). Verified in `tools/test_oamd_keepalive.c`
  starting at `UINT32_MAX - 500u` (`0xfffffe0b`).
- **`0xc7/0x0021` (CTC VLAN Mode):** Handled at `oui/ctc.c:719–727` (`g_vlan`)
  and `oui/ctc.c:1094–1134` (`s_vlan`, registered at `line 1470`). Stores up to
  `CTC_VLAN_MAX` (200) bytes for status reporting (`status.c:89–95`) while
  intentionally keeping the port transparent (`g_vlan` always returns `0x00`).
  Not cleared on `ctc_reset()` (intentional, `ctc.c:185–186`).
- **`0xc7/0x0081` (CTC Alarm Admin State):** Handled at `oui/ctc.c:834–846`
  (`g_alarm_admin`), `oui/ctc.c:1309–1322` (`s_alarm_admin`, registered at
  `line 1480`), and parameter extraction at `oui/ctc.c:1590–1595`. (Note:
  `oui/tk.c:637` also has a separate leaf `0x0081` returning the chip ID.)
- **Keepalive / `OAM_TX` pacing & `sent_in_period`:** `disc.c` does not cap
  reactive responses to OLT requests (comment at `disc.h:83–86`: OLTs may send
  >10 provisioning requests/s), replies 1:1 to every Information OAMPDU with a
  Local Information TLV (`link.c:278–279`), and suppresses unsolicited Info TX
  whenever any PDU was transmitted in the current 1000 ms period.

---

## Host Regression & Fuzz Harness (`tools/test_oamd_keepalive.c`)

Compiles cleanly from the repository root with zero stubs (links only
`disc.c` and `pdu.c`):

```sh
# GCC (ASan + UBSan)
gcc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iopenwrt-port/package/oamd/src \
    tools/test_oamd_keepalive.c \
    openwrt-port/package/oamd/src/disc.c \
    openwrt-port/package/oamd/src/pdu.c \
    -o /tmp/test_oamd_keepalive_gcc && /tmp/test_oamd_keepalive_gcc

# Clang (ASan + UBSan)
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iopenwrt-port/package/oamd/src \
    tools/test_oamd_keepalive.c \
    openwrt-port/package/oamd/src/disc.c \
    openwrt-port/package/oamd/src/pdu.c \
    -o /tmp/test_oamd_keepalive_clang && /tmp/test_oamd_keepalive_clang

# Complexity check
lizard -C 10 -w tools/test_oamd_keepalive.c
```

### Verified Results (`6a08e5a`)

- **GCC 16.2.1 (ASan+UBSan):** `PASS`
  - `timer suite (zero, base=0x00000000): ok` (1:1 30 s polling, non-INFO TX suppression, 5 s lost-link timeout from `SEND_ANY` and `SEND_LOCAL_REMOTE`, link flap reset, `local_changed` revision bump)
  - `timer suite (wrap, base=0xfffffe0b): ok` (same suite across `UINT32_MAX - 500u` rollover)
  - `pdu/tlv edge cases: ok` (header parse/reject, Info round-trip, padding, `l=0`/`l=1`/overflow/truncated TLVs, synthetic CTC `0xc7/0x0021` & `0xc7/0x0081` Org TLV)
  - `fuzz: 100000 iters (49466 parsed OAMPDUs) ok` (deterministic `xorshift64*`, seed `0x9e3779b97f4a7c15`)
- **Clang 23.1.7 (ASan+UBSan):** `PASS` (identical results)
- **`lizard -C 10 -w tools/test_oamd_keepalive.c`:** exit `0`, zero warnings
