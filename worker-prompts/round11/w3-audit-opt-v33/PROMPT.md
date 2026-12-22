# Worker 3 (Round 11 — Phase 3 `v33`): Full Repo Privacy/Quality Audit + `v32` Optimization Plan

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-audit-opt-v33/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Audit + prioritized optimization plan in `~/gr6011-workers/w3-audit-opt-v33/REPORT.md` and `docs/OPTIMIZATION-BACKLOG.md` updates. Push to branch **`chore/v33-audit-opt-plan`** (branched from `origin/feat/phase3-fxs-pcm @ 83f57d4`). Never push to `master`.
> **File ownership:** ONLY `docs/OPTIMIZATION-BACKLOG.md` and `docs/PUBLIC-RELEASE-CHECKLIST.md` (NEW) — do NOT touch ANY `.c`, `.h`, `.patch`, `Makefile`, or `scripts/` files!
> **Privacy rule:** ZERO real MACs, public IPs, LLIDs, hostnames, usernames, passwords, SIP creds, or firmware blobs in any committed file (describe findings by file:line and category only, NEVER echo a secret value!).
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Your Tasks
1. **Fresh `HEAD` privacy & hygiene audit on `feat/phase3-fxs-pcm @ 83f57d4`:**
   - Scan all tracked files at `HEAD` (including `worker-prompts/`, `docs/`, `openwrt-port/`, `tools/`, `scripts/`) for:
     - MAC addresses (non-example), public IPv4/IPv6 addresses, LLIDs, passwords/tokens/SIP creds, local hostnames/usernames/absolute home paths.
     - Proprietary firmware blobs (`fw_dxs`, `IBB12`, `rtkbosa_k`, `.bin`, `.tar.gz`).
   - Run `lizard -C 10` summary across all `openwrt-port/.../drivers/misc/*.c` and `tools/*.c` (report any function with CC > 10, read-only — do NOT edit `.c` files).
2. **Deep `v32` Optimization Backlog (`docs/OPTIMIZATION-BACKLOG.md`):**
   - Ground every item in real measured GR6011 numbers (`64 MiB` DDR2 SiP / `~51 MiB` `MemTotal`, `22.9 MiB` free after EPON+PPPoE, `16 MiB` SPI NOR / `8.5 MiB` free `/overlay`, dual-core `mips_24kc` SMP, `101 Mbps` PPPoE, `645/468/591 Mbps` GbE, `5.4 ms` ping, `100/100 Hz` PCM DMA):
     - **RAM:** exact candidates to reclaim `1–3 MiB` before adding `baresip` (kernel config trims, `CONFIG_DEBUG_FS` off for release, slab/page-cache tuning, unused netfilter/IPv6 helpers).
     - **CPU / VoIP Jitter:** IRQ pinning (`eth0`/PON on CPU1, `pcm0` IRQ 17 on CPU0!), `SCHED_FIFO` priority for `baresip` audio thread vs `oamd`, `10 ms` tick jitter measurement method.
     - **Boot time & Flash footprint:** SquashFS compression (`xz` vs `zstd` trade-off on MIPS 24Kc RAM), strip unused kernel symbols/debugfs for prod profile, `gr6011-tune` parallel init.
     - **Security hardening:** `CONFIG_DEVMEM` off (verified), root-only `0600` `/dev/rtkfxs0`, `dropbear` key-only option, firewall defaults, reproducible build checksums.
   - Rank every item by **Impact / Risk / Effort** and mark clearly as `measured`, `target`, or `deferred-until-FXS-done`.
3. **Public Release Checklist (`docs/PUBLIC-RELEASE-CHECKLIST.md`):**
   - Concise, actionable checklist for merging `feat/phase3-fxs-pcm` → `master` after handset verification, optional `git-filter-repo` mirror dry-run (gated on explicit user approval!), GitHub Release asset tagging (`sysupgrade.bin`, `initramfs`, `sha256sums`), and private backup sync.
4. **Verification:** privacy scan of both docs (0 leaks), markdown internal link check, `git diff --stat` confirming ONLY `docs/OPTIMIZATION-BACKLOG.md` and `docs/PUBLIC-RELEASE-CHECKLIST.md` changed.
5. Push **`chore/v33-audit-opt-plan`** and write `~/gr6011-workers/w3-audit-opt-v33/REPORT.md`.
