# Task: Command-level U-Boot recovery & RAM-boot runbook for DIGISOL DG-GR6011 (RTL9607C, 16 MB SPI NOR)

Working directory: `/home/shuhaib/routerv1`.

## Context
- Target: DIGISOL DG-GR6011 (VSOL HG322G), Realtek RTL9607C, MIPS32 big-endian interAptiv, 128 MB RAM, 16 MB SPI NOR. Stock firmware unpacked read-only at `firmware/240813/` (`rootfs_tree/`, `uImage`, `uImage.kernel`, `dtb.dts`, `fwu.sh`).
- Read first: `docs/research/02-boot-bringup.md` (another agent's boot/bringup research — verify and deepen it, don't blindly trust), `docs/analysis/01-stock-firmware-240813.md`.
- GPL SDK source is cloned (sparse) at `research2/GPL-for-GP3000/` (`bootloader/u-boot-2020.01/`, `linux-5.10.x/`, etc.). Commit `5090fbcb6ba743dd7b1314811ef557bad0460147`. You may sparse-add more paths from that repo (e.g. `bootloader/`, `linux-5.10.x/arch/mips/`, `linux-5.10.x/drivers/mtd/`, `linux-5.10.x/drivers/net/ethernet/realtek/`) if needed; clone other repos only into `research2/`.
- Fresh OpenWrt main checkout at `/home/shuhaib/routerv1/build/openwrt` (commit b4e9ce1383970bbc50b59e082eefb453ff5f34e3) — **READ-ONLY for you** (the main agent is editing/building it).
- Live unit: UART connected (`/dev/ttyUSB0`, 115200 8N1) and Ethernet (currently link-down, being debugged); main agent will run U-Boot/console commands. DO NOT touch `/dev/ttyUSB0`.

## Questions to answer
1. **U-Boot flavor & config for RTL9607C SPI NOR**: In `research2/GPL-for-GP3000/bootloader/u-boot-2020.01/`, inspect `configs/rtl960xcvd_spi_nor_demo_defconfig`, `include/configs/rtl9603cvd.h`, `board/realtek/rtl9603cvd_spi_nor_demo/*` (especially `UBOOT-2020-DEFAULT_ENV_FILE`), `board/realtek/common/*` (`cmd_upimgtar.c`, `multicast_upgrade.c`, etc.), `arch/mips/` Realtek code, and env config (`CONFIG_ENV_IS_IN_SPI_FLASH`, offsets/sizes, redundant env). List exact U-Boot version, prompt, env variables + defaults, and what a GR6011-specific env most likely looks like (given stock `fwu.sh`/`nv` uses `sw_active`, `sw_commit`, `sw_tryactive`, `sw_version0/1`, `k0/r0/r1`, `opt3`/`framework`, `mtdparts`).
2. **Flash layout constraints**: Stock `fwu.sh`/`nv`/`rc2` imply mtd0..mtd7: boot 160K, env 8K, env2 8K, config 848K, k0 2560K, r0 6M, r1 6M, opt3/custconf 512K (gist + inference; verify with SDK `swp_flash_layout.c` / U-Boot `mtdparts` / `swp_flash_layout` for a similar single-kernel dual-rootfs layout if present). Explain how U-Boot locates the kernel (`img0_kernel=0x94080000`? `sf read`? `bootm` from XIP/MMIO flash address?), how `sw_active`/`sw_commit`/`sw_tryactive` select boot slot (b0/b1), which env variable holds the kernel offset/size, whether `bootm` verifies uImage CRC or `sw_crc0/1`, and how OpenWrt would need to lay out its images (kernel at 0x100000 in k0? rootfs in r0? combined `k0+r0`?) to boot with the stock U-Boot without changing U-Boot.
3. **`bootm` + legacy uImage details**: Does this U-Boot support legacy uImage (LZMA) with raw appended DTB? What load/entry address is expected? Is `0x80100000` (OpenWrt `KERNEL_LOADADDR`) safe alongside the appended DTB (which stock/U-Boot passes)? Check `bootm` implementation, `CONFIG_SYS_BOOTM_LEN`, LZMA support, and whether `bootm` sets `bootargs` from env or relies on the DTB `chosen bootargs` (note OpenWrt kernel has `CONFIG_MIPS_CMDLINE_FROM_DTB=y`, i.e. ignores U-Boot bootargs). Compare with observed working logs in `docs/forum-240741.txt` (BT-G711AX booting OpenWrt 6.18 from U-Boot 2020.01 via `bootm`).
4. **RAM boot procedure (zero flash writes)**: exact commands to interrupt U-Boot, configure network (`ipaddr`, `serverip`, `ethaddr`, `gatewayip`, `netmask`), use `tftp` / `loady` (YMODEM via UART) / `loadb` / `loadx`, where to place the image (e.g. `0x83000000`, avoid overlap with decompressed kernel ~0x80100000 + size, DTB, FDT relocation), then `bootm`. Check whether TFTP needs `tftpd` on host and which host IP (`serverip`), and whether U-Boot Ethernet uses gmac0/switch port (needs switch init in U-Boot? Realtek U-Boot has its own switch/PHY init — verify how `tftp` works on these boards from code/forum logs).
5. **Recovery mechanisms & brick recovery**:
   - What happens if `k0` is corrupted/erased (bootcmd loop, `sw_tryactive` fallback, U-Boot prompt, `mupgrade` multicast, TFTP)?
   - Exact U-Boot commands available for SPI NOR (`sf probe/read/erase/write/update`, `mtd`, `upimgtar`, `rtk` commands, `mw`, `md`, `env`, `saveenv`, `setenv`, `printenv`, `bdinfo`). List them from the command tables in the source.
   - External CH341A/flashrom backup procedure for the SOIC-8 chip with 3.3 V, and whether in-circuit clipping is safe (power off, clamp considerations).
   - How to restore stock from the full dump if U-Boot is intact (sf write offsets) vs if boot partition (`boot` 160K) is damaged.
6. **OpenWrt image-side implications**: given stock U-Boot, should OpenWrt use `uImage lzma` (legacy) at 0x80100000? What `IMAGE/sysupgrade.bin` layout and DTS partitions would let `default_do_upgrade` or a custom platform upgrade script work with k0/r0/r1? Is there any U-Boot env handling we should add (e.g., `fw_setenv` compatibility with Realtek's env format/redundancy — check `nv`/U-Boot env CRC/format so OpenWrt tools don't corrupt env).
7. **Risk list**: concrete failure modes to avoid (e.g., don't `saveenv` blindly before reading env; don't `sf erase` boot/env; don't write k0 without backup; don't pass huge images to `loady`; don't TFTP to overlapping address).

## Constraints
- Write ONLY to `/home/shuhaib/routerv1/docs/research/03-uboot-recovery.md` (create it). You may clone/extract into `research2/` and use `/tmp`.
- Do NOT modify anything in `build/openwrt/`, `firmware/`, `docs/` other than the deliverable, do NOT touch `/dev/ttyUSB0`, do NOT connect to the device, do NOT spawn tmux sessions.
- Cite exact source file paths + line numbers/snippets, and mark `[verified]` vs `[inferred]` vs `[unverified on GR6011]`.

## Deliverable
`/home/shuhaib/routerv1/docs/research/03-uboot-recovery.md` with an actionable runbook at the top (numbered steps/commands for: capture bootlog/printenv, backup via Linux + U-Boot, TFTP/loady RAM boot of OpenWrt initramfs, persistent flash plan, recovery from brick). Print a short summary when done.

