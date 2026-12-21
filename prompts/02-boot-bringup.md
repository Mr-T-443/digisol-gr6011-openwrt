# Research task: boot chain, flash layout, and Phase-1 OpenWrt bring-up plan for DIGISOL DG-GR6011 (Realtek RTL9607C, SPI NOR)

You are helping with an OpenWrt port to a DIGISOL DG-GR6011 ONU (rebranded VSOL HG322G). Target SoC: Realtek RTL9607C (MIPS interAptiv, big-endian, 128 MB RAM, 16 MB SPI NOR flash, 1x GE LAN, 1x FXS, XPON). Stock firmware is Realtek "Luna" SDK Linux 4.4.140. Stock firmware tar is unpacked (read-only for you) at `/home/shuhaib/routerv1/firmware/240813/` (rootfs_tree/, uImage, uImage.kernel, dtb.dts, fwu.sh, custconf_tree/).

An OpenWrt checkout with the `realtek/rtl960x` subtarget (RTL9607C/RTL8198D, kernel 6.18, DSA switch + GMAC working, NO PON) is at `/home/shuhaib/rtl9602c-openwrt/build/openwrt` (read-only for you: do NOT modify it). Look at `target/linux/realtek/` there (dts/rtl960x.dtsi, dts/rtl9607c-v*.dtsi, dts/rtl9607_bt-pon_bt-g711ax.dts, dts/rtl9607_alphion_asee-1447.dts, image/rtl960x.mk, image/Makefile, rtl960x/, files-6.18/, patches-6.18/).

Another agent is researching PON stacks only. DO NOT research PON drivers/OMCI; focus on boot + flash + Phase-1 bring-up.

## Constraints
- You may clone repos into `/home/shuhaib/routerv1/research2/` (use `--depth 1`, and for huge repos use sparse checkout / `--filter=blob:none`; the Cudy GP3000 repo `jameywine/GPL-for-GP3000` is ~700 MB so use sparse checkout for `bootloader/`, `linux-5.10.x/arch/mips/rtl9607c/`, `linux-5.10.x/arch/mips/boot/dts/realtek/`, `linux-5.10.x/drivers/mtd/`, `linux-5.10.x/drivers/spi/`, `linux-5.10.x/drivers/net/ethernet/realtek/rtl86900/sdk/src/dal/rtl9607c/`, `linux-5.10.x/drivers/net/ethernet/realtek/rtl86900/sdk/include/dal/rtl9607c/` etc.).
- `gh` CLI is authenticated (use `gh api` / `gh search` instead of unauthenticated curl to avoid rate limits).
- Write ONLY to `/home/shuhaib/routerv1/docs/research/02-boot-bringup.md` and `/home/shuhaib/routerv1/research2/`. Do not touch other files or tmux sessions.

## Questions to answer (with exact URLs, file paths, commit hashes, and quotes as evidence; mark [verified] vs [unverified])

1. **Stock boot chain of the GR6011 / HG322G**:
   - What bootloader do these RTL9607C ONUs use (U-Boot version, Realtek bootloader)? Look at `jameywine/GPL-for-GP3000` `bootloader/u-boot-2020.01/` (configs `rtl960xcvd_spi_nor_demo_defconfig`, `rtl960xcvd_spi_nand_demo_defconfig`), the `rtl9607c_engboard.dts`, arch/mips/rtl9607c Platform/Makefile, bootargs, default env (`CONFIG_ENV_*`, `CONFIG_BOOTCOMMAND`, `CONFIG_BOOTARGS`, default load addresses like 0x81000000, `bootm` vs `booti`), and how kernel + rootfs are loaded (legacy uImage expected? FIT? load address?). Check also `fwu.sh` in the stock rootfs for kernel slot names.
   - From the stock DTB (`/home/shuhaib/routerv1/firmware/240813/dtb.dts`): bootargs `console=ttyS0,115200 init=/init rd_start=0x83000000 rd_size=0x01000000` — explain what rd_start/rd_size mean here (initramfs? recovery ramdisk? unused?) and whether stock kernel uses initramfs.
   - Flash layout: stock `fwu.sh` implies partitions `k0`, `r0`, `r1`, `framework1/framework2` or `opt3`; gist says boot 160K, env 8K, env2 8K, config 848K, kernel 2560K, rootfs 6M, rootfs2 6M, custconf 512K (total 16M). Verify against any HG322G/GR6011/GPL source partition tables in the Cudy GP3000 SDK or u-boot configs (`mtdparts`, `rtk_spi_nor_mtd`), and explain likely U-Boot env variables (`sw_active`, `sw_commit`, `sw_tryactive`, `sw_version0/1`, `bootcmd`). Confirm whether only ONE kernel partition exists (k0) while rootfs is A/B (r0/r1).
   - What SPI NOR driver does vendor Linux use (`rtk_spi_nor_mtd`) and how does it compare with Linux 6.18 `drivers/spi/spi-rtl838x.c` / `spi-nor` (is `realtek,rtl8380-spi` compatible with RTL9607C SPI NOR controller)? Any needed quirks (4-byte addressing for 16MB? QIO? dummy cycles? partitions parser?).

2. **What exactly does the current OpenWrt `realtek/rtl960x` target support** (as of the local checkout at commit 3bff3809f0dfe21d480188157b0b9213ff0799, Dec 2026):
   - Which drivers exist for RTL9607C (clock, pinctrl, GPIO, I2C, PCIe, thermal, watchdog, serdes-mdio, DSA switch, GMAC), and which DTS nodes are required.
   - How board DTS should look for an SPI-NOR device: is there any existing rtl960x device using `spi0` + `jedec,spi-nor` + fixed partitions? Check `target/linux/realtek/dts/`, `files-6.18/`, patches, and upstream OpenWrt git log/PRs (search GitHub for `rtl960x spi`, `rtl9607 spi-nor`, `realtek rtl960x`). Check how `rtl838x`/`rtl839x` targets do SPI NOR partitions + `sysupgrade` on `spi0` (image recipe, `IMAGE/sysupgrade.bin`), and what U-Boot needs (uImage lzma vs gzip, load address, `mkimage`).
   - What `Device/kernel-lzma` produces for realtek targets (`target/linux/realtek/image/Makefile`), and whether it produces a U-Boot legacy uImage (compare stock uImage header: load 0x80010000, entry 0x8055fcc0). Does stock U-Boot boot with `bootm` from 0x81000000? Check Cudy u-boot env and OpenWrt image makefile.

3. **Hardware mapping for DG-GR6011 / VSOL HG322G from any public source**:
   - Search GPL drops, GitHub, forums, the gist `https://gist.github.com/ankurpandeyvns/7b457fd238ee40c073e982de5e4fca6e`, Anime4000/RTL960x issues, OpenWrt forum, Chinese sites for: U-Boot bootlog (`dmesg`/`printenv`/`/proc/mtd`), GPIO/LED map (PON/LOS/LAN/LAN LEDs, reset button), switch port mapping (which switch port is the LAN port, MDIO/PHY addresses), SERDES setup, SPI flash chip part number.
   - Compare with the BT-PON BT-G711AX / Alphion ASEE-1447 / Cudy GP3000 / other RTL9607C boards to see how their DTS map switch ports (`SWITCH_PORT(...)`), `mdio_ctrl`, `i2c_mst1`, and GMACs.
   - Look at RG6011-specific userspace in stock rootfs: `mpctl_led_label_trigger.sh`, `board_init.sh`, `diag`, `config_default.xml` for LED/GPIO/MIB definitions and `ETH`/`LAN` port configs (grep rootfs_tree for GPIO numbers, LED names, port mappings).

4. **Recovery and safety before first flash**:
   - How to get U-Boot prompt / recover on RTL9607C SPI NOR devices (serial pads, tftp recovery, bootloader `rtk` commands, `httpd` recovery in U-Boot? Cudy GP3000 u-boot recovery code?), how to dump partitions from stock Linux (`/dev/mtd*`, `nv`, `flash get`, `mtd-utils` availability?), and how stock firmware update works (A/B rootfs slots via `fwu.sh`).
   - Whether flashing only `r0`/`k0` via stock Linux `mtd`/`flash` (or U-Boot tftp) is safer, and how to build an initramfs-only first test image that never writes flash (OpenWrt initramfs-kernel.bin booted via U-Boot `bootm` from RAM).

5. **Concrete Phase-1 bring-up checklist** for this board:
   - Proposed `rtl9607c` board DTS skeleton (based on stock DTB + upstream dtsi + gpio/led/button mapping), required kernel config symbols (CONFIG_MTD_SPI_NOR, SPI_RTL838X?, etc.), image build recipe (initramfs first then flashable), and a list of unknowns that MUST be answered from the user's physical unit (commands to run on stock shell, e.g. `cat /proc/mtd`, `cat /proc/cpuinfo`, `dmesg`, `nv getenv`, `printenv` in U-Boot, PCB photos).

## Deliverable
Write a thorough Markdown document to `/home/shuhaib/routerv1/docs/research/02-boot-bringup.md` with:
- Executive summary (top 5 findings + recommended safe first-flash strategy).
- Sections per topic with URLs, repo paths, commits, quotes.
- A proposed Phase-1 DTS skeleton and build steps.
- "Unknowns to verify on real hardware" list with exact commands.

When finished, reply with a concise summary (<= 30 lines) and the path of the document.

