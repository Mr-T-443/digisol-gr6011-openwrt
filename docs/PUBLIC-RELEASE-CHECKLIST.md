# Public Release Checklist (`DIGISOL DG-GR6011` OpenWrt)

Actionable checklist for promoting `feat/phase3-fxs-pcm` to `master`, optionally scrubbing git history, publishing reproducible GitHub Release assets, and keeping private unit backups strictly outside git.

> **Safety rule:** Never push directly to `master` until Phase 3 verification gates pass, and never run `git filter-repo` or `git push --force` without explicit user approval and an offline mirror backup.

---

## 1. Functional Gates (Before Merging `feat/phase3-fxs-pcm` → `master`)

- [x] **Phase 1 & 2 non-regression:** Verify cold boot (no TFTP), `lan1` `~645/468/591 Mbps` (`eth0` IRQ 26 on `CPU1`), `i2cdetect -y -r 0` (`50: UU`, `0` phantoms), EPON `state up`, VLAN PPPoE IPv4+IPv6, `0` deregs / `0` FEC / `ERR: 0`.
- [ ] **Phase 3 FXS handset verification:**
  - [x] `fw_dl` completes cleanly (zero `0xf1f1` SPI wedge) and `bbd_cal` finishes `< 5 s` with `STANDBY` / zero faults.
  - [x] `dxs_loop=0` + `active` `1 kHz` loopback passes (`997–998/1000`) (`energy_share_pm >= 995`, `0` UA, `100/100 Hz`).
  - [x] `/dev/rtkfxs0` bound (`mode 0600`, single-open), `rtkfxs_selftest --status` and `--loopback` pass.
  - [ ] Handset hook/flash, India/BSNL `400 Hz` dial tone + DTMF, `25 Hz` ring + ring-trip (`<= 3 s` burst), and 2-way `baresip` SIP call verified.
  - [x] Confirm `MemFree` / `MemAvailable` headroom and `~40 °C` idle thermal behavior with EPON + PPPoE + `baresip` active.
- [ ] **Code quality & defaults:**
  - [ ] `lizard -C 10` reports `0` functions exceeding CC `10` across `openwrt-port/.../drivers/misc/*.c` and `tools/*.c`.
  - [ ] `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256`, and ASan/UBSan unit tests pass.
  - [x] `CONFIG_KERNEL_DEVMEM` and `CONFIG_BUSYBOX_CONFIG_DEVMEM` stay **off** in `openwrt-port/config/gr6011-squashfs.config`.
  - [x] Default image leaves `gr6011.pon.laser='0'`, `reset-gpios` commented out until PCB-confirmed (or explicitly documented if enabled), and zero SIP/ISP credentials pre-populated.
  - [x] `sysupgrade -n` tested end-to-end with SHA-256 verification and reboot persistence.

---

## 2. Privacy & Hygiene Verification (Before Merge & Before Every Tag)

Fresh audit baseline at `feat/phase3-fxs-pcm @ c49e9ef` (171 tracked files; prompt scrub applied on `chore/v38-prompt-scrub`):
- Binary/archive files in `HEAD`: **`0`** (`tools/squashfs-tools.tar.gz` was removed on `feat/phase3-fxs-pcm` in `ccdbe62`, though it still exists on `origin/master` until merged!).
- Tokens/API keys/private keys, real 6-byte unit MACs, real public IPv4/IPv6, hardcoded SIP/PPPoE creds: **`0`** at `HEAD`.
- Remaining minor cleanup items to check before/during merge (file:line + category only):
  - [x] `worker-prompts/round7/w3-audit-docs/PROMPT.md:4,18` — replaced local router alias, non-`192.168.3.x` RFC1918 IP, and truncated OUI example with `<upstream-router>`, `<upstream-ip>`, `<vendor-oui>`.
  - [x] `worker-prompts/round4/w2-oam-tlv/PROMPT.md:1,8,11,12,16,17,18,19,26,33,34` — replaced vendor OUIs and MAC/tail byte captures with `<vendor-oui>`, `<mac-tail-4b>`, `<olt-mac-bytes>`, `<cloned-epon-mac-bytes>`.
  - [x] `worker-prompts/round3/w1-oam-tx/PROMPT.md:21,31` — replaced vendor OUI prefix with `<vendor-oui>`.
  - [ ] `docs/analysis/{02-serial-login,03-hardware-map-static,04-live-silicon-facts}.md` & `docs/CHANGELOG-AND-NEXT-STEPS.md` — static stock-XML XOR obfuscation format key is documented strictly as a file format constant (not a user secret); confirm phrasing stays neutral.
  - [x] Confirm `tools/squashfs-tools.tar.gz` is deleted on `master` (verified absent) after merging `feat/phase3-fxs-pcm` *(pending coordinator/user approval)*.
  - [ ] Confirm all internal markdown links resolve (`0` broken links, `0` `file:///` URIs).
  - [x] Run `git ls-files | grep -iE '\.(bin|tar|tar\.gz|tgz|uimage|img|ko|so|key|pem)$'` (`0` matches) — must return empty.

---

## 3. Optional Git History Rewrite (`git-filter-repo` Mirror Dry-Run)

> **Gated on explicit user approval.** History rewriting changes every commit SHA and requires force-pushing all branches plus re-cloning on every workstation. Pause all worker pushes first and keep a timestamped offline bundle backup.

1. Save a local offline recovery bundle outside the repo:
   ```sh
   git clone --mirror https://github.com/Mr-T-443/digisol-gr6011-openwrt.git /tmp/gr6011-backup.git
   git -C /tmp/gr6011-backup.git bundle create /tmp/gr6011-pre-rewrite.bundle --all
   ```
2. Install `git-filter-repo` locally, prepare an external `replace-text.txt` (kept **outside** git, never committed — see Round 7 `REPORT.md` manifest), and run **dry-run only** on a scratch mirror clone:
   ```sh
   git clone --mirror /tmp/gr6011-backup.git /tmp/gr6011-dryrun.git
   cd /tmp/gr6011-dryrun.git
   git filter-repo --dry-run \
     --path tools/squashfs-tools.tar.gz --invert-paths \
     --replace-text /path/to/private/replace-text.txt
   ```
3. Review `/tmp/gr6011-dryrun.git/filter-repo/` reports and `commit-map`.
4. **Stop and obtain explicit user approval** before running without `--dry-run`, optionally applying `--mailmap` to normalize historical author metadata, verifying zero leaks across `--all`, and performing a coordinated force-push.
5. Note: if rewriting is skipped, historical commits prior to `ccdbe62` still retain `tools/squashfs-tools.tar.gz` and redacted identifiers in git history even though `HEAD` is clean.

---

## 4. Merge, Tag & GitHub Release Assets

1. Open PR / fast-forward merge `feat/phase3-fxs-pcm` → `master` after all Phase 3 + hygiene checks pass.
2. Build clean reproducible images from the exact merge commit on the build host:
   ```sh
   ./scripts/build-local.sh gr6011-squashfs.config /path/to/warm-build-openwrt
   ./scripts/build-local.sh gr6011-initramfs.config /path/to/warm-build-openwrt
   ```
3. Verify artifacts in `<workdir>/openwrt/bin/targets/realtek/rtl960x/`:
   - [ ] `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin` (`< 14.5 MiB`)
   - [ ] `openwrt-realtek-rtl960x-digisol_dg-gr6011-initramfs-kernel.bin`
   - [ ] `sha256sums` (verify with `sha256sum -c sha256sums`)
   - [ ] Confirm `grep '^CONFIG_DEVMEM=y\|^CONFIG_KERNEL_DEVMEM=y' <workdir>/openwrt/.config` is empty for the squashfs build.
4. Create annotated tag (e.g. `v1.0.0-gr6011` or `v33-<shortsha>`) and attach ONLY:
   - `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin`
   - `openwrt-realtek-rtl960x-digisol_dg-gr6011-initramfs-kernel.bin`
   - `sha256sums`
5. Include release notes linking `README.md`, `docs/CHANGELOG-AND-NEXT-STEPS.md`, `docs/PHASE3-LIVE-BENCH.md`, `docs/BSNL-EPON-PPPOE.md`, `docs/BSNL-FXS-BARESIP.md`, and an explicit notice that proprietary blobs (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, `rtkbosa_k.bin`) are **not** bundled and must be extracted locally by each user.

---

## 5. Private Unit Backup Sync (Strictly Offline / Never in Git)

Keep an encrypted offline backup (2 copies recommended: primary host + external media) containing:
- [ ] Full `16 MiB` SPI NOR dump + individual `mtd0..mtd7` stock partitions and SHA-256 manifest.
- [ ] Stock `mtd3:config` contents (`config_hs.xml`, `rtkbosa_k.bin`).
- [ ] Locally extracted `/lib/firmware/dxs/{fw_dxs-2.1.3.bin,IBB12_R600.BIN}` + verified SHA-256 checksums.
- [ ] Device-specific UCI export (`/etc/config/gr6011`, `/etc/config/network`) and `/etc/baresip/accounts` (contains ISP/SIP credentials — keep `0600` encrypted).
- [ ] Confirm none of these files appear under `git status` or any release asset folder.
