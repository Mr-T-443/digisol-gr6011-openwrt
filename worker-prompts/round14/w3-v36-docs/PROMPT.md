# Worker 3 (Round 14 — Phase 3 `v36`): Record `v35` Live Results & `IBB12` Structural TLV Map

> **Priority rule:** Short, accurate, boring. Zero secrets, zero proprietary coeff bytes.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-v36-docs/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w3-v36-docs/REPORT.md`. Push to branch **`feat/phase3-v36-docs`** (branched from `origin/feat/phase3-fxs-pcm @ 2058719`). Never push to `master`.
> **File ownership:** ONLY `docs/PHASE3-LIVE-BENCH.md`, `docs/CHANGELOG-AND-NEXT-STEPS.md`, and `docs/analysis/10-phase3-dxs-spi-protocol.md` (append structural TLV map ONLY — zero coeff bytes!). Do NOT touch any `.c`, `.h`, `.patch`, `Makefile`, or `scripts/`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, SIP creds, passwords, hostnames, usernames, or firmware bytes.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Verified Live `v35` (`2058719`) Facts (Offline, `laser=0`)
- `echo_test=OK` (`wr=0x0006 -> skip1_rd=0x0006 pass=1`)
- `fw_dl=OK` (`pram-loaded`, `fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768`, `fw_chunks=942`, `boot_ready=1`, `sdd=0x05`, `ev(cap_resp)=09 00 e2 08 00 00 00 01 80 81 00 00`)
- `bbd_cal_safe=OK` (validated `514 B`, stopped at `off=16` because of the 4-byte format header between `!bbdDXS!` and first TLV `0x1001` at `0x14`)
- `pcm_cfg=OK` (`ch0 ts=0 linear16 dcl=2048 kHz`)
- `dxs_loop=OK` (`digital PCM loop ON`, line stays `power_down`, zero fault/wedge)
- `1khz_nb_lin (2s)`: `tx_hz=100 rx_hz=100`, `raw_peak=0`, `rx_sample_hex=0000...` (next: align `PCMTSR03` / BBD / `dxs_loop` slots for `pass=1`)
- `IBB12_R600.BIN` structural TLV offsets (no coeff bytes!): `0x008` `!bbdDXS!`, `0x010` 4 B header, `0x014` `0x1001` (`w1=1, len=0x174`), `0x190` `0x1020` (`w1=1, len=0x00a`), `0x1a2` `0x1003` (`w1=2, len=0x014`), `0x1be` `0x1005` (`w1=4, len=0x014`), `0x1da` `0x1009` (`w1=1, len=0x008`), `0x1ea` `0x1008` (`w1=2, len=0x008`), `0x1f2` end marker `0x55553333`.

## Tasks
1. Update `docs/PHASE3-LIVE-BENCH.md` and `docs/CHANGELOG-AND-NEXT-STEPS.md` with `v35` live results + concise `v36` next steps.
2. Append the structural (tag/offset/length ONLY) `IBB12` TLV table to `docs/analysis/10-phase3-dxs-spi-protocol.md` (no coeff bytes!).
3. Verify markdown links and privacy scan (0 leaks).
4. Push **`feat/phase3-v36-docs`** and write `~/gr6011-workers/w3-v36-docs/REPORT.md`.
