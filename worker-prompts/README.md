# Multi-Agent Worker Prompts (`DIGISOL DG-GR6011` OpenWrt)

> **API workers do NOT compile OpenWrt.** All compilation happens on the separate build server (`docs/BUILD-SERVER.md` + `scripts/build-local.sh`).

| Worker | Model | Prompt | Isolated Folder | Branch |
|---|---|---|---|---|
| **w1-audit** | **Neon** | [w1-audit/PROMPT.md](w1-audit/PROMPT.md) | `~/gr6011-workers/w1-audit/` | `chore/v23-audit` (static audit, NO compile) |
| **w2-epon** | **Helium** | [w2-epon/PROMPT.md](w2-epon/PROMPT.md) | `~/gr6011-workers/w2-epon/` | `feat/v24-epon-oamd-dsa` (code + docs, NO compile) |
| **w3-fxs** | **Helium** | [w3-fxs/PROMPT.md](w3-fxs/PROMPT.md) | `~/gr6011-workers/w3-fxs/` | `feat/phase3-fxs-pcm` (docs + skeleton driver, NO compile) |

## Separate Friend's Build Server
Use [`docs/BUILD-SERVER.md`](../docs/BUILD-SERVER.md) (`./scripts/build-local.sh gr6011-squashfs.config`).

## Rules for ALL API Workers
- **NO** OpenWrt cloning or compiling on this machine.
- Never touch live hardware (`bpir3`, `192.168.3.1`, `192.168.0.1`, `/dev/ttyUSB*`, relay).
- Never touch `~/routerv1` or another worker's folder.
- Never push to `master`.
- Never commit calibration blobs, `fw_dxs-2.1.3.bin`, dumps, tokens, or `photos/`.
- Write everything to your own `REPORT.md`; keep chat replies to **max 3 lines**.
