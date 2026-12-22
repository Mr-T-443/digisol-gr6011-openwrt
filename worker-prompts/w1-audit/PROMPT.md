# Worker 1 (`w1-audit`) — Repo, Patch & Build-Script Audit (NO Compile!)

**Model:** Neon  
**IMPORTANT:** You are an API worker — you do **NOT** have a build server. Do **NOT** clone OpenWrt or run `make` / `build-local.sh`!  
**Your ONLY folder:** `~/gr6011-workers/w1-audit/`

## Full Project Context
- Repo: `https://github.com/Mr-T-443/digisol-gr6011-openwrt.git` (latest code commit `347aecf` = `v23`).
- Target: DIGISOL DG-GR6011 (`RTL9603CVD`, chip id `0x96032000`, `mips_24kc_musl` BE, OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, `Linux 6.18.68`).
- Compilation happens on a **separate** friend's server later — **NOT** by you.
- Do **NOT** touch live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay), `~/routerv1`, or `master`.
- Write ALL details to **`~/gr6011-workers/w1-audit/REPORT.md`**. Keep chat reply **MAX 3 lines**.

## Tasks (Static Audit Only — Zero Compilation)
1. Clone `digisol-gr6011-openwrt` into `~/gr6011-workers/w1-audit/repo` on branch `chore/v23-audit` off `347aecf`.
2. Audit without compiling:
   - `scripts/build-local.sh` (syntax `bash -n`, edge cases, idempotency on re-run, feed install, artifact paths).
   - `openwrt-port/config/gr6011-squashfs.config` (verify `CONFIG_DEVMEM` absent, `dnsmasq`/`ppp`/`ppp-mod-pppoe`/`libmnl` present, no accidental conflicts).
   - `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c` (`v23` `sds_keep_laser_off()`, `sds_enable_laser()`, `rtl9603d_txdis_write()`, mutex locking, bounds checks, missing headers).
   - `openwrt-port/target/linux/realtek/base-files/` scripts (`sh -n` on all 4 scripts, quoting/boot-order bugs).
3. Check for any accidentally tracked secrets, binaries, or dumps in `git ls-files`.
4. Write findings to `~/gr6011-workers/w1-audit/REPORT.md` (and fix nothing unless a real bug exists — if you fix anything, commit on `chore/v23-audit` ONLY, never `master`).

## Chat Reply Format (STRICT — max 3 lines)
```
STATUS: DONE (issues found: <N>)
BRANCH: chore/v23-audit @ <sha> (or no changes)
REPORT: ~/gr6011-workers/w1-audit/REPORT.md
```
