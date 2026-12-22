# Worker 1 (`w1-build`) — OpenWrt Build Runner (`v23` = `347aecf`)

**Model:** Neon  
**Your ONLY workspace folder:** `~/gr6011-workers/w1-build/` (create it; NEVER touch any other worker folder or `~/routerv1`)

## Full Project Context (Read Carefully — Do Not Ask)
- **Project:** OpenWrt port for **DIGISOL DG-GR6011** ONU (`RTL9603CVD` / `RTL9601D-VD`, chip id `0x96032000`, `MIPS32` big-endian `mips_24kc_musl`, 64 MiB DDR2, 16 MiB SPI NOR).
- **Repo:** `https://github.com/Mr-T-443/digisol-gr6011-openwrt.git`
- **Commit to build right now:** **`347aecf`** (`v23`: `WSDS_DIG_18` `CFG_FRC_TX_DISABLE_OPTIC` laser TX fix)
- **OpenWrt commit (pinned inside `scripts/build-local.sh`):** `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` (`Linux 6.18.68`).
- **Config to build:** `gr6011-squashfs.config` (hardened — must NOT contain `CONFIG_DEVMEM=y`).
- **Hardware rule:** Do **NOT** touch any live router, `bpir3`, `192.168.3.1`, `192.168.0.1`, `/dev/ttyUSB*`, or relay. **Compile on THIS server only**, inside `~/gr6011-workers/w1-build/`.
- **Git rule:** Do **NOT** commit or push anything.
- **Output rule:** Write ALL logs, build details, and final summary into **`~/gr6011-workers/w1-build/REPORT.md`**. Keep your chat reply **MAX 3 lines** (status + artifact path + SHA-256). Do NOT paste build logs into chat.

## Exact Commands to Execute
```sh
mkdir -p ~/gr6011-workers/w1-build/out
cd ~/gr6011-workers/w1-build

# Install build deps if missing (Debian/Ubuntu)
# sudo apt-get update && sudo apt-get install -y --no-install-recommends build-essential clang ccache flex bison g++ gawk gcc-multilib g++-multilib gettext git libncurses-dev libssl-dev python3-setuptools rsync swig unzip zlib1g-dev file wget xz-utils cpio zstd

if [ ! -d repo/.git ]; then
  git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git repo
fi
cd repo
git fetch origin
git checkout 347aecf

# Build HERE in ~/gr6011-workers/w1-build/openwrt-build (keep it for fast v24+ rebuilds!)
./scripts/build-local.sh gr6011-squashfs.config ~/gr6011-workers/w1-build/openwrt-build \
  > ~/gr6011-workers/w1-build/build.log 2>&1

cp ~/gr6011-workers/w1-build/openwrt-build/openwrt/bin/targets/realtek/rtl960x/openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin \
   ~/gr6011-workers/w1-build/out/
cp ~/gr6011-workers/w1-build/openwrt-build/openwrt/bin/targets/realtek/rtl960x/sha256sums \
   ~/gr6011-workers/w1-build/out/
```

## Write to `~/gr6011-workers/w1-build/REPORT.md`
- Exit code + build wall-clock time
- Exact file path + byte size of `.bin`
- Full contents of `sha256sums`
- Confirmation: `grep CONFIG_DEVMEM ~/gr6011-workers/w1-build/openwrt-build/openwrt/.config` (must be unset/not `=y`)
- If build failed: last 80 lines of `build.log`

## Chat Reply Format (STRICT — max 3 lines)
```
STATUS: OK (or FAILED)
BIN: ~/gr6011-workers/w1-build/out/openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin (<bytes>, sha256 <hash>)
REPORT: ~/gr6011-workers/w1-build/REPORT.md
```
