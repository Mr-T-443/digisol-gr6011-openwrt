# Multi-Agent Worker Prompts (`DIGISOL DG-GR6011` OpenWrt)

> **API workers do NOT compile OpenWrt.** All compilation happens on the separate build server (`docs/BUILD-SERVER.md` + `scripts/build-local.sh`).

## Round 8 — PHASE 3 `v30` (PCM `rx_ok` Loopback + `DUSLIC XS` ID/FW + `/dev/rtkfxs0` Selftest) (ACTIVE)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-pcm-lb** | **Gemini-Helium** | [round8/w1-pcm-lb/PROMPT.md](round8/w1-pcm-lb/PROMPT.md) | `~/gr6011-workers/w1-pcm-lb/` | `feat/phase3-v30-pcm-lb` (fix `rx_ok=0` / `tx_ua` / `PCMCR` `BIT(13)`) |
| **w2-dxs-fw** | **Gemini-Helium** | [round8/w2-dxs-fw/PROMPT.md](round8/w2-dxs-fw/PROMPT.md) | `~/gr6011-workers/w2-dxs-fw/` | `feat/phase3-v30-dxs-fw` (validate live SPI bytes + opt-in `fw_load`) |
| **w3-rtkfxs-v30** | **Gemini-Helium** | [round8/w3-rtkfxs-v30/PROMPT.md](round8/w3-rtkfxs-v30/PROMPT.md) | `~/gr6011-workers/w3-rtkfxs-v30/` | `feat/phase3-v30-rtkfxs` (`rtkfxs_selftest.c` + integration contract) |

## Round 7 — Public Repo Privacy/Docs Overhaul + Phase 3 `v29` (DONE & MERGED ON `feat/phase3-fxs-pcm`)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-pcm-fix** | **Gemini-Helium** | [round6/w1-pcm-fix/PROMPT.md](round6/w1-pcm-fix/PROMPT.md) | `~/gr6011-workers/w1-pcm-fix/` | `feat/phase3-v29-pcm-fix` (fix `rx_ok=8683`/`tx_ok=0` PCM IRQ storm) |
| **w2-dxs-hwspi** | **Gemini-Helium** | [round6/w2-dxs-hwspi/PROMPT.md](round6/w2-dxs-hwspi/PROMPT.md) | `~/gr6011-workers/w2-dxs-hwspi/` | `feat/phase3-v29-dxs-hwspi` (`0x18009000` VoIP SPI + read-only `DUSLIC XS` ID) |
| **w3-audit-docs** | **Gemini-Helium** | [round7/w3-audit-docs/PROMPT.md](round7/w3-audit-docs/PROMPT.md) | `~/gr6011-workers/w3-audit-docs/` | `chore/public-repo-scrub-and-docs` (full privacy/history audit, generic docs, optimization backlog) |

## Round 6 — PHASE 3 `v29` (`DUSLIC XS` ID + PCM IRQ Fix) (SUPERSEDED BY ROUND 7 TABLE ABOVE — `w1`/`w2` unchanged!)

## Round 5 — PHASE 3 FXS / `DUSLIC XS` (DONE & MERGED ON `feat/phase3-fxs-pcm`)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-pcm-dma** | **Helium** | [round5/w1-pcm-dma/PROMPT.md](round5/w1-pcm-dma/PROMPT.md) | `~/gr6011-workers/w1-pcm-dma/` | `feat/phase3-pcm-dma` (opt-in PCM DMA + `IO_MODE_EN` + `gpio0-5`, NO compile) |
| **w2-dxs-spi** | **Helium** | [round5/w2-dxs-spi/PROMPT.md](round5/w2-dxs-spi/PROMPT.md) | `~/gr6011-workers/w2-dxs-spi/` | `feat/phase3-dxs-spi` (stock `DUSLIC XS` SPI/FW/IBB12 protocol + mock test, NO compile) |
| **w3-voip-pkg** | **Helium / Neon** | [round5/w3-voip-pkg/PROMPT.md](round5/w3-voip-pkg/PROMPT.md) | `~/gr6011-workers/w3-voip-pkg/` | `feat/phase3-fxs-uapi` (`/dev/rtkfxs0` UAPI, safety FSM fuzz, `baresip` guide, NO compile) |

## Round 4 (DONE & MERGED)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-pbo-tx** | **Helium** | [round4/w1-pbo-tx/PROMPT.md](round4/w1-pbo-tx/PROMPT.md) | `~/gr6011-workers/w1-pbo-tx/` | `fix/v27-pbo-us-sched` (stock `PBO_US` `tcont_en`/`qmap`/`sid2qid`/`cir`/`pir`, NO compile) |
| **w2-oam-tlv** | **Helium** | [round4/w2-oam-tlv/PROMPT.md](round4/w2-oam-tlv/PROMPT.md) | `~/gr6011-workers/w2-oam-tlv/` | `fix/v27-oam-tlv` (verify OAM wire bytes/`flags`/`rsn=229`/`sid=16`, NO compile) |

*(Note: `w3` Phase 3 is already complete & parked on `feat/phase3-fxs-pcm @ cebf39c` until Phase 2 PPPoE connects.)*

## Round 3 (DONE & MERGED)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-oam-tx** | **Helium** | [round3/w1-oam-tx/PROMPT.md](round3/w1-oam-tx/PROMPT.md) | `~/gr6011-workers/w1-oam-tx/` | `fix/v26-epon-oam-tx` (fix `oam_tx`/24s `dereg`, add `oam_dump`, NO compile) |
| **w2-pppoe** | **Neon / Helium** | [round3/w2-pppoe/PROMPT.md](round3/w2-pppoe/PROMPT.md) | `~/gr6011-workers/w2-pppoe/` | `feat/v26-pon0-pppoe` (`pon0` up, data TX tag audit, PPPoE docs, NO compile) |
| **w3-fxs-next** | **Helium** | [round3/w3-fxs-next/PROMPT.md](round3/w3-fxs-next/PROMPT.md) | `~/gr6011-workers/w3-fxs-next/` | `feat/phase3-fxs-pcm` (read-only `phase3-fxs.patch` + Stage 0–7 runbook, NO compile) |

## Round 2 (DONE & MERGED)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-txdis** | **Helium** | [round2/w1-txdis/PROMPT.md](round2/w1-txdis/PROMPT.md) | `~/gr6011-workers/w1-txdis/` | `fix/v24-tx-disable` (root cause `gpio0-2` / `A2h[0x6e]=0x82`, NO compile) |
| **w2-epon-check** | **Neon / Helium** | [round2/w2-epon-check/PROMPT.md](round2/w2-epon-check/PROMPT.md) | `~/gr6011-workers/w2-epon-check/` | `feat/v24-epon-oamd-dsa-fixes` (static audit of `v24`, NO compile) |
| **w3-fxs-dxs** | **Helium** | [round2/w3-fxs-dxs/PROMPT.md](round2/w3-fxs-dxs/PROMPT.md) | `~/gr6011-workers/w3-fxs-dxs/` | `feat/phase3-fxs-pcm` (resolve 3 FXS blockers, NO compile) |

## Round 1 (DONE)

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-audit** | **Neon** | [w1-audit/PROMPT.md](w1-audit/PROMPT.md) | `~/gr6011-workers/w1-audit/` | `chore/v23-audit` (superseded by friend's server `v23` build) |
| **w2-epon** | **Helium** | [w2-epon/PROMPT.md](w2-epon/PROMPT.md) | `~/gr6011-workers/w2-epon/` | `feat/v24-epon-oamd-dsa` @ `b2c498f` (DONE) |
| **w3-fxs** | **Helium** | [w3-fxs/PROMPT.md](w3-fxs/PROMPT.md) | `~/gr6011-workers/w3-fxs/` | `feat/phase3-fxs-pcm` @ `f517e9c` (DONE) |

## Separate Friend's Build Server
Use [`docs/BUILD-SERVER.md`](../docs/BUILD-SERVER.md) (`./scripts/build-local.sh gr6011-squashfs.config`).

## Rules for ALL API Workers
- **NO** OpenWrt cloning or compiling on this machine.
- Never touch live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
- Never touch `~/routerv1` or another worker's folder.
- Never push to `master`.
- Never commit calibration blobs, `fw_dxs-2.1.3.bin`, dumps, tokens, or `photos/`.
- Write everything to your own `REPORT.md`; keep chat replies to **max 3 lines**.
