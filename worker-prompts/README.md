# Multi-Agent Worker Prompts (`DIGISOL DG-GR6011` OpenWrt)

Hand one prompt per worker instance on the build server. Never let two workers push to the same branch.

| Worker | Recommended Model | Prompt | Branch / Output |
|---|---|---|---|
| **Worker 1 — Build Runner** | **Neon** (fast, mechanical) | [01-worker-build-v23.md](01-worker-build-v23.md) | Builds `347aecf` (`v23`), keeps OpenWrt cache warm, returns `.bin` + `sha256sums` |
| **Worker 2 — EPON `oamd` + Switch** | **Helium** (deep C/kernel) | [02-worker-epon-v24-oamd-dsa.md](02-worker-epon-v24-oamd-dsa.md) | Branch `feat/v24-epon-oamd-dsa` (do NOT touch `master`) |
| **Worker 3 — Phase 3 FXS/PCM** | **Helium** (deep driver/RE) | [03-worker-fxs-pcm-research.md](03-worker-fxs-pcm-research.md) | Branch `feat/phase3-fxs-pcm` (do NOT touch `master` or EPON files) |

## Hard Safety Rules for ALL Workers
- Never commit calibration blobs (`rtkbosa_k.bin`), vendor firmware (`fw_dxs-2.1.3.bin`), flash dumps, passwords, tokens, or `photos/` to this public repo.
- Never modify `boot`, `env`, `env2`, `config`, or `opt3` partitions.
- Never auto-enable the optical laser at boot (must stay strictly OFF until explicitly enabled).
- Always report: branch name, commit SHA, files changed, build verification output, and (for builds) exact `.bin` size + `sha256sums`.
