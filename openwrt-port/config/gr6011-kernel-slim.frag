# GR6011-only kernel config pruning (64 MiB DDR2 SiP, dual-VPE, 16 MiB SPI NOR only, no PCIe/NAND/fan).
# Applied safely after phase1.patch without modifying shared rtl960x defaults for other boards.
CONFIG_NR_CPUS=2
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
# CONFIG_SENSORS_GPIO_FAN is not set
# CONFIG_SENSORS_LM75 is not set
# CONFIG_MARVELL_PHY is not set
# CONFIG_HZ_PERIODIC is not set
CONFIG_NO_HZ_IDLE=y
