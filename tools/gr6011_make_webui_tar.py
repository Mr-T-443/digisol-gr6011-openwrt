#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a zero-UART stock-WebUI installer .tar for DIGISOL DG-GR6011.

Stock Luna firmware (V1.0.00-231212 / V1.0.00-240813 / V1.1.00-250121) runs
`/etc/scripts/fwu_starter.sh <slot> <tar>` as root after checking `fwu.sh`
against the uploaded archive's own `md5.txt` and matching `fwu_ver` hardware
tags. No cryptographic signature verification exists in `fwu_starter.sh`.

Safety model:
  1. Verifies chip ID (`0x96032000` in `dmesg`), required tools and `/dev/mtd4` /
     `/dev/mtd5` char devices, exact `mtd4/5/6` layout (`00280000` / `00600000` /
     `00600000`, erasesize `00001000`), `img0_kernel=b4100000`, `sw_valid1=1`, and
     free RAM (`>= 10240 KiB`, `MemAvailable` with `MemFree` fallback) before erasing.
  2. If currently booted from slot 0 (`r0`, `root=31:5`), refuses to overwrite
     mounted `r0` — instead cleanly switches `sw_commit=1`, `sw_active=1`,
     `sw_tryactive=2` and exits `0` so stock `fwu_starter.sh` reboots into slot 1
     (`r1`). Re-upload the exact same `.tar` once booted on `r1`.
  3. On slot 1 (`r1`, `root=31:6`), stream-verifies MD5 of BOTH embedded images
     BEFORE erasing a single byte.
  4. Flashes `mtd5` (`r0`) FIRST while stock `r1` stays intact, retrying up to 3x
     until full 0xff-padded 6 MiB readback MD5 matches.
  5. Only after `mtd5` matches, flashes `mtd4` (`k0`) and verifies full 2.5 MiB
     readback MD5 (retrying up to 3x on mismatch; NEVER exits `0` while mismatched).
  6. Sets `sw_commit=0`, `sw_active=0`, `sw_tryactive=2` (aborting with status `1`
     if any `nv setenv` fails) so stock `fwu_starter.sh` reboots cleanly.

Usage:
  ./tools/gr6011_make_webui_tar.py <openwrt-squashfs-sysupgrade.bin> -o <out.tar>
  ./tools/gr6011_make_webui_tar.py --probe-only -o /tmp/gr6011-probe.tar
"""
import argparse
import hashlib
import io
import pathlib
import sys
import tarfile

K0_SIZE = 0x280000  # 2,621,440 B (mtd4 "k0")
R0_SIZE = 0x600000  # 6,291,456 B (mtd5 "r0")
MAX_BIN_SIZE = K0_SIZE + R0_SIZE  # 8.5 MiB contiguous

DEFAULT_FWU_VER = (
    "V9.9.99-291231 -- 2029-12-31 00:00:00 UTC\n"
    "HW_PRIVATE_HWVER=HG-R14010G\n"
    "3CVD\n"
)

PROBE_FWU_SH = r"""#!/bin/sh
# Non-destructive read-only probe for stock DG-GR6011 WebUI upgrade path.
# Zero flash writes, zero nv writes, zero reboot.
{
	echo "PROBE_OK=1"
	echo "ARGS=$*"
	echo "VERSION=$(cat /etc/version 2>/dev/null)"
	echo "CMDLINE=$(cat /proc/cmdline 2>/dev/null)"
	echo "MTD=$(tr '\n' ';' < /proc/mtd 2>/dev/null)"
	echo "IMG0=$(nv getenv img0_kernel 2>/dev/null)"
	echo "SW_ACTIVE=$(nv getenv sw_active 2>/dev/null)"
	echo "SW_COMMIT=$(nv getenv sw_commit 2>/dev/null)"
	echo "SW_TRY=$(nv getenv sw_tryactive 2>/dev/null)"
	echo "SW_VALID1=$(nv getenv sw_valid1 2>/dev/null)"
	echo "PRI=$(cat /tmp/prihwver 2>/dev/null)"
	echo "PONLOCK=$(cat /tmp/ponlock_ver 2>/dev/null)"
	echo "WEBLOCK=$(cat /tmp/weblock_ver 2>/dev/null)"
	echo "FREE=$(free 2>/dev/null | tr '\n' ';')"
	echo "TOOLS=$(for f in /bin/flash_erase /bin/md5sum /bin/nv /bin/tar /bin/cp /bin/sync; do [ -e "$f" ] && printf '%s ' "$f"; done)"
} > /tmp/gr6011_webui_probe.txt
echo "probe done; aborting cleanly with zero flash writes"
echo "1" > /var/firmware_upgrade_status
exit 1
"""

INSTALL_FWU_SH_TMPL = r"""#!/bin/sh
# Zero-UART OpenWrt installer for DIGISOL DG-GR6011 (RTL9603CVD / 16 MiB SPI NOR).
# Invoked by stock /etc/scripts/fwu_starter.sh as: fwu.sh <slot> <tar_path> [lowmem]

set -u
IMG="$2"
LOG="/tmp/gr6011_install.log"
EXP_K0_SIZE=__K0_SIZE__
EXP_K0_MD5="__K0_MD5__"
EXP_R0_SIZE=__R0_SIZE__
EXP_R0_MD5="__R0_MD5__"
EXP_MTD5_PAD_MD5="__MTD5_PAD_MD5__"
MTD4_HEX="00280000"
MTD5_HEX="00600000"
MTD6_HEX="00600000"
MTD5_ERASESIZE="00001000"
MIN_AVAIL_KB=10240

log() {
	echo "[gr6011-install] $*"
	echo "[gr6011-install] $*" >> "$LOG"
}

fail() {
	log "ABORT: $*"
	echo "1" > /var/firmware_upgrade_status
	exit 1
}

check_env_val() {
	key="$1"
	want="$2"
	got="$(nv getenv "$key" 2>/dev/null | sed 's/^[^=]*=//' | tr -d ' \r\n')"
	[ "$got" = "$want" ] || fail "nv $key='$got' (expected '$want')"
}

check_mtd() {
	dev="$1"
	want_sz="$2"
	want_lbl="$3"
	line="$(grep "^${dev}:" /proc/mtd 2>/dev/null)"
	[ -n "$line" ] || fail "missing /proc/mtd entry for $dev ($want_lbl)"
	echo "$line" | grep -q "^${dev}: ${want_sz} ${MTD5_ERASESIZE} \"${want_lbl}\"" || \
		fail "unexpected $dev layout: $line"
}

check_tools() {
	for t in /bin/flash_erase /bin/md5sum /bin/nv /bin/tar; do
		[ -x "$t" ] || fail "missing required tool: $t"
	done
	for d in /dev/mtd4 /dev/mtd5; do
		[ -c "$d" ] || fail "missing MTD char device: $d"
	done
}

check_chip_id() {
	dmesg 2>/dev/null | awk 'tolower($0) ~ /(^|[^0-9a-f])0x96032000([^0-9a-f]|$)/ {found=1; exit} END {exit !found}' || \
		fail "RTL9603CVD chip ID 0x96032000 not found in dmesg"
	log "chip ID ok: 0x96032000"
}

check_ram() {
	avail="$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo 2>/dev/null)"
	if [ -z "$avail" ]; then
		avail="$(awk '/^MemFree:/ {print $2}' /proc/meminfo 2>/dev/null)"
	fi
	[ -n "$avail" ] || fail "unable to determine free RAM"
	[ "$avail" -ge "$MIN_AVAIL_KB" ] || fail "insufficient free RAM: ${avail} KiB < ${MIN_AVAIL_KB} KiB"
	log "RAM ok: ${avail} KiB available"
}

verify_tar_member() {
	member="$1"
	want_md5="$2"
	got_md5="$(tar -xf "$IMG" "$member" -O 2>/dev/null | md5sum | awk '{print $1}')"
	[ "$got_md5" = "$want_md5" ] || fail "corrupt archive member $member: got=$got_md5 want=$want_md5"
	log "stream MD5 OK: $member ($got_md5)"
}

flash_and_verify() {
	dev="$1"
	src="$2"
	want_md5="$3"
	tries=3
	attempt=1
	while [ "$attempt" -le "$tries" ]; do
		log "flashing $dev (attempt $attempt/$tries)..."
		flash_erase "$dev" 0 0 >>"$LOG" 2>&1 || log "flash_erase returned nonzero on $dev"
		cp "$src" "$dev" >>"$LOG" 2>&1 || log "cp returned nonzero on $dev"
		sync
		got="$(md5sum "$dev" 2>/dev/null | awk '{print $1}')"
		if [ "$got" = "$want_md5" ]; then
			log "READBACK MD5 OK: $dev ($got)"
			return 0
		fi
		log "READBACK MD5 MISMATCH on $dev: got=$got want=$want_md5"
		attempt=$((attempt + 1))
	done
	return 1
}

: > "$LOG"
log "starting zero-UART OpenWrt install from $IMG"

[ -f "$IMG" ] || fail "archive not found: $IMG"
check_tools

# Confirm RTL9603CVD chip ID, MTD layout, and boot env BEFORE touching anything.
check_chip_id
check_mtd mtd4 "$MTD4_HEX" "k0"
check_mtd mtd5 "$MTD5_HEX" "r0"
check_mtd mtd6 "$MTD6_HEX" "r1"
check_env_val img0_kernel "b4100000"
check_env_val sw_valid1 "1"
check_ram

# Verify BOTH embedded images by streaming before any state or flash change.
verify_tar_member openwrt_r0.bin "$EXP_R0_MD5"
verify_tar_member openwrt_k0.bin "$EXP_K0_MD5"

CMDLINE="$(cat /proc/cmdline 2>/dev/null)"
case "$CMDLINE" in
	*root=31:5*)
		log "currently booted on slot 0 (r0); switching to slot 1 (r1) safely..."
		nv setenv sw_commit 1 || fail "nv setenv sw_commit 1 failed"
		nv setenv sw_active 1 || fail "nv setenv sw_active 1 failed"
		nv setenv sw_tryactive 2 || fail "nv setenv sw_tryactive 2 failed"
		sync
		log "STAGE 1 COMPLETE: rebooting into stock slot 1 (r1); re-upload same .tar afterwards."
		echo "0" > /var/firmware_upgrade_status
		exit 0
		;;
	*root=31:6*)
		log "confirmed booted on slot 1 (r1); mtd4 and mtd5 are writable"
		;;
	*)
		fail "unexpected root device in /proc/cmdline: $CMDLINE"
		;;
esac

WORKDIR="/tmp/fwu_owrt"
rm -rf "$WORKDIR"
mkdir -p "$WORKDIR" || fail "cannot create $WORKDIR"

# Phase 1: write mtd5 (r0) FIRST while stock r1 stays intact.
tar -xf "$IMG" openwrt_r0.bin -O > "$WORKDIR/openwrt_r0.bin" || fail "extract r0 failed"
got_r0_sz="$(wc -c < "$WORKDIR/openwrt_r0.bin" | tr -d ' ')"
[ "$got_r0_sz" = "$EXP_R0_SIZE" ] || fail "r0 size mismatch: $got_r0_sz != $EXP_R0_SIZE"
got_r0_md5="$(md5sum "$WORKDIR/openwrt_r0.bin" | awk '{print $1}')"
[ "$got_r0_md5" = "$EXP_R0_MD5" ] || fail "r0 file MD5 mismatch"

if ! flash_and_verify /dev/mtd5 "$WORKDIR/openwrt_r0.bin" "$EXP_MTD5_PAD_MD5"; then
	rm -rf "$WORKDIR"
	fail "mtd5 readback verification failed after 3 attempts; stock r1 and k0 are UNTOUCHED"
fi
rm -f "$WORKDIR/openwrt_r0.bin"

# Phase 2: write mtd4 (k0) SECOND; never exit 0 or reboot if readback mismatches.
tar -xf "$IMG" openwrt_k0.bin -O > "$WORKDIR/openwrt_k0.bin" || fail "extract k0 failed"
got_k0_sz="$(wc -c < "$WORKDIR/openwrt_k0.bin" | tr -d ' ')"
[ "$got_k0_sz" = "$EXP_K0_SIZE" ] || fail "k0 size mismatch: $got_k0_sz != $EXP_K0_SIZE"
got_k0_md5="$(md5sum "$WORKDIR/openwrt_k0.bin" | awk '{print $1}')"
[ "$got_k0_md5" = "$EXP_K0_MD5" ] || fail "k0 file MD5 mismatch"

if ! flash_and_verify /dev/mtd4 "$WORKDIR/openwrt_k0.bin" "$EXP_K0_MD5"; then
	# Hold system up (kernel is still running in RAM); DO NOT reboot!
	rm -rf "$WORKDIR"
	log "CRITICAL: mtd4 readback failed 3x. DO NOT POWER OFF - retry flashing via Telnet/UART."
	echo "1" > /var/firmware_upgrade_status
	exit 1
fi
rm -rf "$WORKDIR"

# Clear sw_tryactive (must be 2 so U-Boot does not arm en_wdt).
nv setenv sw_commit 0 || fail "nv setenv sw_commit 0 failed after flashing mtd4/mtd5; DO NOT POWER OFF"
nv setenv sw_active 0 || fail "nv setenv sw_active 0 failed after flashing mtd4/mtd5; DO NOT POWER OFF"
nv setenv sw_tryactive 2 || fail "nv setenv sw_tryactive 2 failed after flashing mtd4/mtd5; DO NOT POWER OFF"
sync
log "SUCCESS: OpenWrt flashed and verified. Rebooting into OpenWrt (wait 60 s on first boot)."
echo "0" > /var/firmware_upgrade_status
exit 0
"""


def _add_bytes(tf: tarfile.TarFile, name: str, data: bytes, mode: int = 0o644) -> None:
    info = tarfile.TarInfo(name=name)
    info.size = len(data)
    info.mode = mode
    info.uid = 0
    info.gid = 0
    info.uname = "root"
    info.gname = "root"
    info.mtime = 0
    tf.addfile(info, io.BytesIO(data))


def build_probe_tar(out_path: pathlib.Path, fwu_ver: str) -> None:
    fwu_bytes = PROBE_FWU_SH.encode("ascii")
    fwu_md5 = hashlib.md5(fwu_bytes).hexdigest()
    md5_txt = f"{fwu_md5}  fwu.sh\n".encode("ascii")
    ver_bytes = fwu_ver.encode("ascii")
    with tarfile.open(out_path, "w", format=tarfile.USTAR_FORMAT) as tf:
        _add_bytes(tf, "fwu.sh", fwu_bytes, mode=0o755)
        _add_bytes(tf, "md5.txt", md5_txt, mode=0o644)
        _add_bytes(tf, "fwu_ver", ver_bytes, mode=0o644)
    print(f"probe tar written: {out_path} ({out_path.stat().st_size} B, fwu.sh md5={fwu_md5})")


def build_install_tar(bin_path: pathlib.Path, out_path: pathlib.Path, fwu_ver: str) -> dict:
    raw = bin_path.read_bytes()
    if len(raw) <= K0_SIZE or len(raw) > MAX_BIN_SIZE:
        raise ValueError(
            f"unexpected image size {len(raw)} B (must be ({K0_SIZE}..{MAX_BIN_SIZE}])"
        )
    k0 = raw[:K0_SIZE]
    r0 = raw[K0_SIZE:]
    r0_pad = r0 + b"\xff" * (R0_SIZE - len(r0))

    k0_md5 = hashlib.md5(k0).hexdigest()
    r0_md5 = hashlib.md5(r0).hexdigest()
    pad_md5 = hashlib.md5(r0_pad).hexdigest()

    fwu_str = (
        INSTALL_FWU_SH_TMPL
        .replace("__K0_SIZE__", str(len(k0)))
        .replace("__K0_MD5__", k0_md5)
        .replace("__R0_SIZE__", str(len(r0)))
        .replace("__R0_MD5__", r0_md5)
        .replace("__MTD5_PAD_MD5__", pad_md5)
    )
    fwu_bytes = fwu_str.encode("ascii")
    fwu_md5 = hashlib.md5(fwu_bytes).hexdigest()
    md5_txt = (
        f"{fwu_md5}  fwu.sh\n"
        f"{k0_md5}  openwrt_k0.bin\n"
        f"{r0_md5}  openwrt_r0.bin\n"
    ).encode("ascii")
    ver_bytes = fwu_ver.encode("ascii")

    with tarfile.open(out_path, "w", format=tarfile.USTAR_FORMAT) as tf:
        _add_bytes(tf, "fwu.sh", fwu_bytes, mode=0o755)
        _add_bytes(tf, "md5.txt", md5_txt, mode=0o644)
        _add_bytes(tf, "fwu_ver", ver_bytes, mode=0o644)
        _add_bytes(tf, "openwrt_k0.bin", k0, mode=0o644)
        _add_bytes(tf, "openwrt_r0.bin", r0, mode=0o644)

    return {
        "tar_size": out_path.stat().st_size,
        "k0_size": len(k0),
        "k0_md5": k0_md5,
        "r0_size": len(r0),
        "r0_md5": r0_md5,
        "mtd5_pad_md5": pad_md5,
        "fwu_md5": fwu_md5,
        "tar_sha256": hashlib.sha256(out_path.read_bytes()).hexdigest(),
    }


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", nargs="?", type=pathlib.Path, help="OpenWrt squashfs-sysupgrade.bin")
    ap.add_argument("-o", "--output", type=pathlib.Path, required=True, help="output .tar path")
    ap.add_argument("--probe-only", action="store_true", help="build read-only zero-write probe tar")
    ap.add_argument("--fwu-ver", default=DEFAULT_FWU_VER, help="override fwu_ver content")
    args = ap.parse_args(argv)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    if args.probe_only:
        build_probe_tar(args.output, args.fwu_ver)
        return 0
    if not args.image:
        ap.error("image path is required unless --probe-only is set")
    info = build_install_tar(args.image, args.output, args.fwu_ver)
    print(
        f"installer tar: {args.output} ({info['tar_size']} B, sha256={info['tar_sha256']})\n"
        f"  k0: {info['k0_size']} B md5={info['k0_md5']}\n"
        f"  r0: {info['r0_size']} B md5={info['r0_md5']} (mtd5 6M 0xff-pad={info['mtd5_pad_md5']})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
