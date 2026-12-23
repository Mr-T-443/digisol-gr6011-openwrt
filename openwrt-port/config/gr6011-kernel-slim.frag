# GR6011-only kernel config pruning (64 MiB DDR2 SiP, dual-VPE, 16 MiB SPI NOR only, no PCIe/NAND/fan).
# Applied safely after phase1.patch without modifying shared rtl960x defaults for other boards.
# Intentionally kept: CONFIG_DEBUG_FS=y (gr6011-bosa/gr6011-tune/luci-app-onu) and CONFIG_REALTEK_THERMAL=y (40 C die sensor).
CONFIG_NR_CPUS=2
CONFIG_LOG_BUF_SHIFT=16
# CONFIG_HIGHMEM is not set
# CONFIG_PCI is not set
# CONFIG_PCIE_REALTEK is not set
# CONFIG_PHY_RTK_PCIEPHY is not set
# CONFIG_MTD_SPI_NAND is not set
# CONFIG_SPI_REALTEK_SNAND is not set
# CONFIG_MTD_NAND_CORE is not set
# CONFIG_MTD_NAND_ECC is not set
# CONFIG_MTD_NAND_ECC_REALTEK is not set
# CONFIG_MTD_UBI is not set
# CONFIG_UBIFS_FS is not set
# CONFIG_MTD_CFI_ADV_OPTIONS is not set
# CONFIG_MTD_JEDECPROBE is not set
# CONFIG_MTD_SPLIT_BRNIMAGE_FW is not set
# CONFIG_MTD_SPLIT_EVA_FW is not set
# CONFIG_MTD_SPLIT_TPLINK_FW is not set
# CONFIG_SENSORS_GPIO_FAN is not set
# CONFIG_SENSORS_LM75 is not set
# CONFIG_MARVELL_PHY is not set
# CONFIG_BLK_DEV_RAM is not set
# CONFIG_NET_SELFTESTS is not set
# CONFIG_CRYPTO_LZO is not set
# CONFIG_LZO_COMPRESS is not set
# CONFIG_LZO_DECOMPRESS is not set
# CONFIG_CRYPTO_ZSTD is not set
# CONFIG_ZSTD_COMMON is not set
# CONFIG_ZSTD_COMPRESS is not set
# CONFIG_ZSTD_DECOMPRESS is not set
# CONFIG_EXTCON is not set
# CONFIG_HARDWARE_WATCHPOINTS is not set
# CONFIG_HZ_PERIODIC is not set
CONFIG_NO_HZ_IDLE=y
# CONFIG_SLUB_CPU_PARTIAL is not set
CONFIG_SLUB_TINY=y
