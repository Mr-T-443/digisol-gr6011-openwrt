/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) PON register offsets.
 *
 * Verified empirically against stock Linux 4.4.140 rtk_reg_t (1391 entries,
 * uImage.kernel @ 0x806a585c..0x806adab0, base 0x80010000), live DG-GR6011
 * hardware reads (v12..v22), and open-dfp-34x-2c / odi-oss PR #578:
 *   - GPON MAC (0x700000..0x706c00): 63/63 exact match vs RTL9602C
 *   - EPON MAC (0x036000..0x0361b4): 69 entries, 67/69 exact match vs RTL9607C
 *   - PBO DMA US/DS (0xf04..0xf05, 0xf0c..0xf0d): 18/18 exact match each
 *   - PON SerDes (0x040000..0x040e7c): +0x1e000 shift from RTL9602C 0x022xxx
 *   - PBO US/DS (0xf02xxx/0xf0axxx): verified +0x04/+0x08/-0x68 deltas
 *   - OAM / RMA / CHIP_IRQ: verified directly from stock rtk_reg_t field defs
 */

#ifndef _RTL9603D_PON_REGS_H
#define _RTL9603D_PON_REGS_H

#ifdef __KERNEL__
#include <linux/bits.h>
#endif

/* Switch port indices on RTL9603CVD (6-port core) */
#define RTL9603D_PORT_UNI			3
#define RTL9603D_PORT_PON			4
#define RTL9603D_PORT_CPU			5

/* SoC GPIO bank 0 registers (base 0x18003300, native BE 32-bit, BIT(pin)) */
#define RTL9603D_GPIO0_PHYS			0x18003300UL
#define RTL9603D_GPIO0_SIZE			0x1cU
#define RTL9603D_GPIO_CNR			0x00
#define RTL9603D_GPIO_RSV			0x04
#define RTL9603D_GPIO_DIR			0x08
#define RTL9603D_GPIO_DAT			0x0c
#define RTL9603D_TX_DIS_GPIO_PIN		2U

/* Switch pinmux/GPIO enable offsets (base 0x1b000000, verified stock REG[18..20]) */
#define RTL9603D_IO_REG_0x38			0x000038
#define RTL9603D_IO_GPIO_EN			0x00003c	/* pins 0..31 (+4/bank) */
#define RTL9603D_IO_MODE_EN			0x023014

/* System controller offsets (base 0x18000000) */
#define RTL9603D_SYSCTL_SOC_STATE		0x044
#define RTL9603D_SYSCTL_SOC_STATE_READY		BIT(0)
#define RTL9603D_SYSCTL_BLOCK_EN		0x63c
#define RTL9603D_SYSCTL_BLOCK_EN_PKTBUF		BIT(5)

/* Switch chip ID & ability registers (base 0x1b000000) */
#define RTL9603D_CHIP_ID_WORD			0x010000
#define RTL9603D_CHIP_INFO			0x010004
#define RTL9603D_CHIP_INFO_REV_SHIFT		16
#define RTL9603D_CHIP_INFO_REV_MASK		0xffU
#define RTL9603D_PORT_ABILITY_BASE		0x0001c0
#define RTL9603D_PORT_ABILITY(p)		(RTL9603D_PORT_ABILITY_BASE + 4U * (p))
#define RTL9603D_PORT_ABILITY_LINK		BIT(4)
#define RTL9603D_CPU_TAG_INSERT_CTRL		0x02303c
#define RTL9603D_CPU_TAG_AWARE_CTRL		0x023040

/* Switch chip interrupt controller (verified 22-field 1:1 vs RTL9607C) */
#define RTL9603D_CHIP_IRQ_EN			0x01d00c
#define RTL9603D_CHIP_IRQ_STS			0x01d010
#define RTL9603D_CHIP_IRQ_GPON			BIT(10)
#define RTL9603D_CHIP_IRQ_EPON			BIT(11)
#define RTL9603D_CHIP_IRQ_DYING_GASP		BIT(13)

/* Switch OAM parser/mux/enable/priority (verified from stock rtk_reg_t!) */
#define RTL9603D_OAM_PARSER			0x0171ac	/* 2b/port, ports 0..5 */
#define RTL9603D_OAM_PARSER_SHIFT(p)		(2U * (p))
#define RTL9603D_OAM_PARSER_MASK(p)		(0x3U << RTL9603D_OAM_PARSER_SHIFT(p))
#define RTL9603D_OAM_PARSER_FWD			0U
#define RTL9603D_OAM_PARSER_LOOPBACK		1U
#define RTL9603D_OAM_PARSER_DISCARD		2U
#define RTL9603D_OAM_MUX			0x0171b0	/* 1b/port, ports 0..5 */
#define RTL9603D_OAM_MUX_PORT(p)		BIT(p)
#define RTL9603D_OAM_EN				0x0171b4	/* 1b/port, ports 0..5 */
#define RTL9603D_OAM_EN_PORT(p)			BIT(p)
#define RTL9603D_OAM_CTRL_0			0x01c254	/* bits 2:0 OAM_PRIORITY */
#define RTL9603D_OAM_CTRL_0_PRIO_MASK		GENMASK(2, 0)

/* Switch Reserved Multicast Address control (19x 6-field regs, 0x01c060..a8) */
#define RTL9603D_RMA_CTRL00			0x01c060
#define RTL9603D_RMA_CTRL01			0x01c064	/* 01:80:c2:00:00:01 (PAUSE/MPCP) */
#define RTL9603D_RMA_CTRL02			0x01c068	/* 01:80:c2:00:00:02 (Slow/OAM) */
#define RTL9603D_RMA_PORTISO_LEAKY		BIT(0)
#define RTL9603D_RMA_VLAN_LEAKY			BIT(1)
#define RTL9603D_RMA_KEEP_FORMAT		BIT(2)
#define RTL9603D_RMA_DISCARD_STORM		BIT(3)
#define RTL9603D_RMA_OP_MASK			GENMASK(5, 4)
#define RTL9603D_RMA_OP_FWD			0U
#define RTL9603D_RMA_OP_TRAP			1U
#define RTL9603D_RMA_OP_DROP			2U
#define RTL9603D_RMA_OP_FWD_EXCL_CPU		3U

/* Switch PON trap priority (verified stock REG[756] = 0x0110ec) */
#define RTL9603D_PON_TRAP_CFG			0x0110ec
#define RTL9603D_PON_TRAP_OMCI_MPCP_PRIO_MASK	GENMASK(2, 0)

/* Switch MIB counter base (0x32000 TX, +0x600 RX, +0xc00 OAM; stride 0x80) */
#define RTL9603D_MIB_PORT_BASE			0x032000
#define RTL9603D_MIB_PORT_STRIDE		0x80U
#define RTL9603D_MIB_MAX_OFFSET			0x7cU
/* STAT_PORT_OAM_MIB (verified stock rtk_reg_t 0x032c00, 64b, ports 0..6) */
#define RTL9603D_STAT_PORT_OAM_MIB(p)		(0x032c00U + 8U * (p))

/*
 * EPON and SDS_REG2 field names and masks reference jameywine/realtek-registers
 * reglist-rtl9607c.csv and regfieldlist-rtl9607c.csv (RTL9607C).
 */
/* EPON MAC offset inside switch syscon (base 0x1b000000, verified 1:1) */
#define RTL9603D_EPON_CTRL			0x036000	/* EPON_FEC_CONFIG */
#define RTL9603D_EPON_FEC_DS_EN			BIT(0)
#define RTL9603D_EPON_FEC_US_EN			BIT(1)
#define RTL9603D_EPON_FEC_BYPASS		BIT(15)
#define RTL9603D_EPON_ASIC_TIMING_ADJUST1		0x036004
#define RTL9603D_EPON_ASIC_TIMING_ADJUST1_CFG_EP_IPG	GENMASK(31, 24)
#define RTL9603D_EPON_ASIC_TIMING_ADJUST1_RPT_TMG	GENMASK(23, 16)
#define RTL9603D_EPON_ASIC_TIMING_ADJUST1_REG_TMG	GENMASK(15, 8)
#define RTL9603D_EPON_ASIC_TIMING_ADJUST1_QU_TMG	GENMASK(7, 0)
#define RTL9603D_EPON_RGSTR1			0x03600c	/* REG_LLID_IDX [2:0] */
#define RTL9603D_EPON_RGSTR1_IDX_MASK		GENMASK(2, 0)
#define RTL9603D_EPON_RGSTR2			0x036010	/* PENDING[8:1], REQ[0] */
#define RTL9603D_EPON_RGSTR2_REQ		BIT(0)
#define RTL9603D_EPON_RGSTR2_PENDING		GENMASK(8, 1)
#define RTL9603D_EPON_DEBUG1			0x036014
#define RTL9603D_EPON_DEBUG1_MODE0_7FFF_HANDLE		BIT(16)
#define RTL9603D_EPON_DEBUG1_CHURN_MODE			BIT(15)
#define RTL9603D_EPON_DEBUG1_IGNORE_MPCP_CRC		BIT(14)
#define RTL9603D_EPON_DEBUG1_DIS_RANDOM_DELAY_EN	BIT(13)
#define RTL9603D_EPON_DEBUG1_MODE0_INVALID_HDL		BIT(12)
#define RTL9603D_EPON_DEBUG1_MODE1_INVALID_HDL		BIT(11)
#define RTL9603D_EPON_DEBUG1_BIT13		RTL9603D_EPON_DEBUG1_DIS_RANDOM_DELAY_EN
#define RTL9603D_EPON_TIMER_CONFIG1			0x03601c
#define RTL9603D_EPON_TIMER_CONFIG1_MPCP_TIMEOUT_VALUE	GENMASK(6, 0)
#define RTL9603D_EPON_INTR			0x036020	/* active-low IMS, 1=IMR */
#define RTL9603D_EPON_INTR_MPCP_TO_IMS		BIT(0)
#define RTL9603D_EPON_INTR_DRIFT_IMS		BIT(1)
#define RTL9603D_EPON_INTR_REG_IMS		BIT(2)
#define RTL9603D_EPON_INTR_LOS_IMS		BIT(3)
#define RTL9603D_EPON_INTR_MPCP_TO_IMR		BIT(4)
#define RTL9603D_EPON_INTR_DRIFT_IMR		BIT(5)
#define RTL9603D_EPON_INTR_REG_IMR		BIT(6)
#define RTL9603D_EPON_INTR_LOS_IMR		BIT(7)
#define RTL9603D_EPON_INTR_REG_RESULT		BIT(8)
#define RTL9603D_EPON_INTR_MPCP_TIMEOUT_LLIDIDX		GENMASK(16, 9)
#define RTL9603D_EPON_INTR_MPCP_TO_LLID		RTL9603D_EPON_INTR_MPCP_TIMEOUT_LLIDIDX
#define RTL9603D_EPON_INTR_RCOV_RXFEC_IMS	BIT(17)
#define RTL9603D_EPON_INTR_RCOV_RXFEC_IMR	BIT(18)
#define RTL9603D_EPON_INTR_1PPS_IMS		BIT(19)
#define RTL9603D_EPON_INTR_1PPS_IMR		BIT(20)
#define RTL9603D_EPON_INTR_ROUGE_ONT_TOO_LONG_IMS	BIT(24)
#define RTL9603D_EPON_INTR_ROUGE_ONT_TOO_LONG_IMR	BIT(23)
#define RTL9603D_EPON_INTR_ROUGE_ONT_MISMATCH_IMS	BIT(22)
#define RTL9603D_EPON_INTR_ROUGE_ONT_MISMATCH_IMR	BIT(21)
#define RTL9603D_EPON_SYNC_TIME			0x036024
#define RTL9603D_EPON_LASER_TIME		0x036028
#define RTL9603D_EPON_TIME_CTRL			0x036034
#define RTL9603D_EPON_FEC_DS_OVERHEAD_MASK	GENMASK(15, 0)
#define RTL9603D_EPON_FEC_DS_OVERHEAD_ON	0x050eU
#define RTL9603D_EPON_LLID_TABLE		0x03603c	/* 8 x 96-bit (3 words) */
#define RTL9603D_EPON_LLID_ENTRY(n)		(RTL9603D_EPON_LLID_TABLE + 12U * (n))
#define RTL9603D_EPON_LLID_W0_MAC_HI		GENMASK(15, 0)
#define RTL9603D_EPON_LLID_W2_LLID		GENMASK(14, 0)
#define RTL9603D_EPON_LLID_W2_VALID		BIT(15)
#define RTL9603D_EPON_LLID_W2_RPT_TIMER		GENMASK(21, 16)
#define RTL9603D_EPON_LLID_W2_RPT_TIMEOUT	BIT(22)
#define RTL9603D_EPON_MPCP_CTR			0x03609c
#define RTL9603D_EPON_MPCP_CTR_GATE_TRAP_TYPE		GENMASK(4, 3)
#define RTL9603D_EPON_MPCP_CTR_INVALID_LEN_HANDLE	BIT(0)
#define RTL9603D_EPON_MPCP_GATE_HANDLE		BIT(1)
#define RTL9603D_EPON_MPCP_OTHER_HANDLE		BIT(2)
#define RTL9603D_EPON_TX_CTRL			0x0360a0
#define RTL9603D_EPON_DECRYP_CFG		0x0360a4
#define RTL9603D_EPON_CHURN_KEY0(n)		(0x0360a8 + 4U * (n))
#define RTL9603D_EPON_CHURN_KEY1(n)		(0x0360c8 + 4U * (n))
#define RTL9603D_EPON_CHURN_KEY_MASK		GENMASK(23, 0)
#define RTL9603D_EPON_LOCAL_TIME		0x0360f4
#define RTL9603D_EPON_REG_ACK			0x0360f8
#define RTL9603D_EPON_GATE_ANA				0x036100
#define RTL9603D_EPON_GATE_ANA_GRANT_LATCH_TRIGGER	BIT(3)
#define RTL9603D_EPON_GATE_ANA_GRANT_LATCH_LLID		BIT(2)
#define RTL9603D_EPON_GATE_ANA_LATCH_FILTER		GENMASK(1, 0)
#define RTL9603D_EPON_GATE_ANA_CNT			0x036104
#define RTL9603D_EPON_GATE_ANA_CNT_NOT_FORCE_RPT	GENMASK(31, 16)
#define RTL9603D_EPON_GATE_ANA_CNT_HIDDEN_GNT_CNT	GENMASK(15, 8)
#define RTL9603D_EPON_GATE_ANA_CNT_BTB_GNT_CNT		GENMASK(7, 0)
#define RTL9603D_EPON_DRIFT_DBG			0x036138
#define RTL9603D_EPON_ERR2			0x036144
#define RTL9603D_EPON_REG_BAK0			0x03614c
#define RTL9603D_EPON_REG_BAK0_BIT1		BIT(1)
#define RTL9603D_EPON_GRANT_INDACS_DATA2		0x036168
#define RTL9603D_EPON_GRANT_INDACS_DATA2_GN_INDACS_DATA2	GENMASK(6, 0)
#define RTL9603D_EPON_RDM_SEED			0x036180

/* Upstream LLID flow numbering (even LLID 2k: data 16k..16k+7, OAM 16k+8) */
#define RTL9603D_EPON_LLID_DATA_FLOWS		8U
#define RTL9603D_EPON_DYING_GASP_FLOW		31U

static inline unsigned int rtl9603d_epon_data_flow(unsigned int idx)
{
	return 16U * (idx / 2U);
}

/*
 * Verified verbatim from stock RTL9603CVD rt_epon_oam_tx_impl (0x80233ee8..
 * 0x80233f20, chipId == 0x96030003): LLID 0..7 map to stream IDs
 * 8, 24, 40, 56, 72, 88, 104, 120 (i.e. 16*idx + 8).
 */
static inline unsigned int rtl9603d_epon_oam_flow(unsigned int idx)
{
	return 16U * idx + 8U;
}

/* EPON statistic counters inside switch syscon (verified in stock rtk_reg_t) */
#define RTL9603D_EPON_CNT_MPCP_RX_DISC		0x032e80
#define RTL9603D_EPON_CNT_FEC_CORR		0x032e84
#define RTL9603D_EPON_CNT_FEC_UNCORR		0x032e88
#define RTL9603D_EPON_CNT_FEC_VIO		0x032e8c
#define RTL9603D_EPON_CNT_CRC8_ERR		0x032e9c
#define RTL9603D_EPON_CNT_TX_REG_ACK		0x032ea8
#define RTL9603D_EPON_CNT_TX_REPORT		0x032eac
#define RTL9603D_EPON_CNT_RX_GATE		0x032ecc
#define RTL9603D_EPON_CNT_TX_REG_REQ		0x032f34

/* Switch syscon offsets (base 0x1b000000) */
#define RTL9603D_CHIP_RESET			0x000104
#define RTL9603D_CHIP_RESET_PON_SERDES		BIT(0)
/* Live-verified on RTL9603CVD: SDS_CFG is 0x000200 (default 0x1f = OFF). */
#define RTL9603D_SERDES_PON_CTRL		0x000200
#define RTL9603D_SERDES_PON_CTRL_MODE		GENMASK(4, 0)
#define RTL9603D_SERDES_PON_CTRL_MODE_GPON	0x08
#define RTL9603D_SERDES_PON_CTRL_MODE_EPON	0x0c
#define RTL9603D_SERDES_PON_CTRL_MODE_OFF	0x1f

/* PON SerDes offsets relative to 0x1b040000 (RTL9602C 0x022xxx + 0x1e000) */
#define RTL9603D_WSDS_ANA_00			0x000
#define RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC	BIT(13)
#define RTL9603D_WSDS_DIG_00			0x030
#define RTL9603D_WSDS_DIG_00_RX_RSTB		BIT(9)
#define RTL9603D_WSDS_DIG_01			0x034
#define RTL9603D_WSDS_DIG_02			0x038
#define RTL9603D_WSDS_DIG_03			0x03c
#define RTL9603D_WSDS_DIG_18			0x090
#define RTL9603D_WSDS_DIG_18_BURST_OE		BIT(12)
#define RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE	BIT(11)
#define RTL9603D_WSDS_DIG_1D			0x0a4
#define RTL9603D_WSDS_DIG_1D_CDR_HOLD		BIT(15)
#define RTL9603D_WSDS_FORCE_BEN			0x0e4
#define RTL9603D_WSDS_FORCE_BEN_MODE		BIT(0)
#define RTL9603D_SDS_WDIG_REG16			0x4c0
#define RTL9603D_SDS_REG0			0x800
#define RTL9603D_SDS_REG0_RX_RST_HOLD		BIT(4)
#define RTL9603D_SDS_REG0_EN_RX			BIT(1)
/* RTL9607C 0x040808 relative to SerDes base. SP_SDS_FRC_AN forces autoneg. */
#define RTL9603D_SDS_REG2			0x808
#define RTL9603D_SDS_REG2_SP_FRC_PREAMBLE		GENMASK(15, 14)
#define RTL9603D_SDS_REG2_SP_FRC_IPG			GENMASK(13, 12)
#define RTL9603D_SDS_REG2_SP_FRC_CGGOOD			GENMASK(11, 10)
#define RTL9603D_SDS_REG2_SP_SDS_FRC_AN			GENMASK(9, 8)
#define RTL9603D_SDS_REG2_SP_CFG_INS_IPG_MDY		BIT(7)
#define RTL9603D_SDS_REG2_SP_CFG_RDS_CMA_DET		BIT(6)
#define RTL9603D_SDS_REG2_IPG_MASK		RTL9603D_SDS_REG2_SP_FRC_IPG
#define RTL9603D_SDS_REG2_IPG_DEFAULT		BIT(12)

#define RTL9603D_SDS_EXT_REG29			0xa74
#define RTL9603D_SDS_EXT_REG29_SYNC_FIELD	GENMASK(7, 4)
#define RTL9603D_SDS_EXT_REG29_SYNC_BIT		BIT(4)
#define RTL9603D_SDS_EXT_REG29_SYNC		BIT(9)
#define RTL9603D_SDS_EXT_REG29_SIGNAL		BIT(8)

/* GPON MAC offsets relative to 0x1b700000 (100% match vs RTL9602C) */
#define RTL9603D_GPON_RESET_CTRL		0x000c
#define RTL9603D_GPON_RESET_CTRL_DONE		BIT(8)
#define RTL9603D_GPON_RESET_CTRL_TRIGGER	BIT(0)
#define RTL9603D_GPON_REVISION			0x0010
#define RTL9603D_GPON_IRQ_EN			0x0040
#define RTL9603D_GPON_IRQ_STAT			0x0044
#define RTL9603D_GPON_MEM_SELFTEST		0x0280
#define RTL9603D_GPON_MEM_SELFTEST_DONE		BIT(0)
#define RTL9603D_GPON_MEM_SELFTEST_RETAIN_DONE	BIT(1)
#define RTL9603D_GPON_MEM_SELFTEST_FAIL		BIT(3)
#define RTL9603D_GPON_MEM_SELFTEST_RETAIN_FAIL	BIT(4)
#define RTL9603D_GTC_DS_IRQ_LATCH		0x1000
#define RTL9603D_GTC_DS_IRQ_EN			0x1004
#define RTL9603D_GTC_DS_IRQ_STAT		0x1008
#define RTL9603D_ONU_CTRL			0x1010
#define RTL9603D_GTC_DS_CTRL			0x1014
#define RTL9603D_GTC_DS_LOS			0x1040
#define RTL9603D_GTC_DS_SUPERFRAME		0x1048
#define RTL9603D_GTC_US_CTRL			0x5014
#define RTL9603D_GTC_US_WRITE_KEY		0x5018
#define RTL9603D_GPON_NO_RESPONSE		0xca0eca0fu

/* PBO offsets relative to 0x1bf02000 (verified +0x04/+0x08/-0x68 deltas) */
#define RTL9603D_PBO_US_CTRL			0x00ec	/* PONIP_CTL_US */
#define RTL9603D_PBO_CTL_PBUF_EN		BIT(0)
#define RTL9603D_PBO_CTL_STOP_RXC_EN		BIT(1)
#define RTL9603D_PBO_CTL_EPON_MODE		BIT(2)
#define RTL9603D_PBO_CTL_US_FEC_ON		BIT(3)
#define RTL9603D_PBO_CTL_US_EPON_DG_EN		BIT(4)
#define RTL9603D_PBO_US_LIMIT			0x00f4
#define RTL9603D_PBO_US_DRN_CMD			0x00f8
#define RTL9603D_PBO_DRN_FLG			BIT(0)
#define RTL9603D_PBO_DRN_PS			BIT(1)
#define RTL9603D_PBO_DRN_QUEUE_MODE		BIT(2)
#define RTL9603D_PBO_DRN_IDX_SHIFT		3U
#define RTL9603D_PBO_US_DRAM_BASE		0x00fc
#define RTL9603D_PBO_US_POOL_USED		0x0100	/* PON_DSC_USAGE_US */
#define RTL9603D_PBO_POOL_SRAM_MASK		GENMASK(12, 0)
#define RTL9603D_PBO_POOL_DRAM_MASK		GENMASK(28, 16)
#define RTL9603D_PBO_POOL_PIPE_VLD		BIT(31)
#define RTL9603D_PBO_US_FIFO_CFG		0x0104	/* PON_US_FIFO_CTL */
#define RTL9603D_PBO_US_STAT			0x0108	/* PON_IPSTS_US */
#define RTL9603D_PBO_US_SID2QID			0x010c	/* 7b/flow, 4 flows/word */
#define RTL9603D_PBO_US_SIDVALID		0x018c	/* 4 words, 1b/flow (0..127) */
#define RTL9603D_PBO_US_BW_THRES		0x01a0	/* REG[812]: LAST[29:16], RUNT[13:0] */
#define RTL9603D_PBO_US_BW_THRES_VAL		0x00050005U
#define RTL9603D_PBO_US_POOL_CFG		0x01ac
#define RTL9603D_PBO_US_DBA_IFG			0x01b8	/* REG[818]: bit0=1 in EPON init */
#define RTL9603D_PBO_DBA_IFG_EN			BIT(0)
#define RTL9603D_PBO_US_TOKEN_CLK		0x01e0
#define RTL9603D_PBO_US_SCH_CTRL		0x01e4	/* REG[827]: PON_SCH_CTRL */
#define RTL9603D_PBO_SCH_GEN_PIR_DROP		BIT(18)
#define RTL9603D_PBO_SCH_WFQ_IFG		BIT(16)
/* Verified stock rtk_reg_t PBO US scheduler (RTL9603CVD +0x04 / -0x68) */
#define RTL9603D_PBO_US_CIR_RATE(q)		(0x01e8U + 4U * (q))
#define RTL9603D_PBO_US_PIR_RATE(q)		(0x03e8U + 4U * (q))
#define RTL9603D_PBO_RATE_MAX			0x3ffffU
/* 8 bits per T-CONT (4 T-CONTs/word, array 0..16), NOT 32 bits! */
#define RTL9603D_PBO_US_SCH_QMAP(t)		(0x05e8U + 4U * ((t) / 4U))
#define RTL9603D_PBO_US_TCONT_EN		0x05fc
#define RTL9603D_PBO_US_WFQ_TYPE(q)		(0x0600U + 4U * ((q) / 32U))
#define RTL9603D_PBO_US_WFQ_WEIGHT(q)		(0x0614U + 4U * ((q) / 3U))
#define RTL9603D_PBO_US_SID_STOP_TH		0x06c0
#define RTL9603D_PBO_US_SID_GLB_TH		0x06c4
#define RTL9603D_PBO_US_SID_RPV_TH(s)		(0x06c8U + 4U * (s))
#define RTL9603D_PBO_US_DBG_CTRL		0x06e8	/* REG[838]: PONIP_DBG_CTRL_US */
#define RTL9603D_PBO_DBG_US_EP_IPG_MASK		GENMASK(18, 11)
#define RTL9603D_PBO_DBG_US_EP_IPG_VAL		(0x0dU << 11)
#define RTL9603D_PBO_NUM_TCONTS			16U
#define RTL9603D_PBO_NUM_QUEUES			128U
#define RTL9603D_PBO_TCONT_QUEUES		8U
#define RTL9603D_EPON_OAM_QUEUE			7U
#define RTL9603D_PBO_US_MAC_CFG			0x204c
#define RTL9603D_PBO_US_DMA_CTRL		0x3434
#define RTL9603D_PBO_US_DMA_PAGE_CFG		0x3438

#define RTL9603D_PBO_DS_CTRL			0x80c0	/* PONIP_CTL_DS */
#define RTL9603D_PBO_DS_LIMIT			0x80cc
#define RTL9603D_PBO_DS_DRAM_BASE		0x80d0
#define RTL9603D_PBO_DS_POOL_USED		0x80d4
#define RTL9603D_PBO_DS_STAT			0x80d8
#define RTL9603D_PBO_DS_POOL_CFG		0x80e4
#define RTL9603D_PBO_DS_THR			0x8110
#define RTL9603D_PBO_DS_MAC_CFG			0xa04c
#define RTL9603D_PBO_DS_DMA_CTRL		0xb434
#define RTL9603D_PBO_DS_DMA_PAGE_CFG		0xb438

#define RTL9603D_PBO_STAT_INIT_DONE		BIT(0)
#define RTL9603D_PBO_DRAM_SIZE			0x100000

/* Realtek 8-byte protocol-4 CPU tag constants (matches tag_rtl8_4ap.c) */
#define RTL9603D_CPUTAG_LEN			8U
#define RTL9603D_CPUTAG_PROTO_4			0x04U
#define RTL9603D_CPUTAG_W2_PRI_EN		BIT(11)
#define RTL9603D_CPUTAG_W2_PRI_SHIFT		8U
#define RTL9603D_CPUTAG_W2_KEEP			BIT(7)
#define RTL9603D_CPUTAG_W2_LEARN_DIS		BIT(5)
#define RTL9603D_CPUTAG_W2_PSEL			BIT(4)
#define RTL9603D_CPUTAG_W2_DIRTX		BIT(1)
#define RTL9603D_CPUTAG_W3_PSID_MASK		GENMASK(6, 0)
/*
 * Match stock RTL9603CVD rt_epon_oam_tx_impl (0x80233dc8..0x80233de4):
 * aspri=1, pri=7, keep=1, psel=1 (0x0f90). Stock omits DISLRN and DIRTX.
 */
#define RTL9603D_CPUTAG_W2_OAM_DEFAULT		(RTL9603D_CPUTAG_W2_PRI_EN | \
						 (7U << RTL9603D_CPUTAG_W2_PRI_SHIFT) | \
						 RTL9603D_CPUTAG_W2_KEEP | \
						 RTL9603D_CPUTAG_W2_PSEL)

/* Shared with the C11 host tests. Interrupt status is active low. */
static inline u32 epon_intr_ack(int err, u32 raw)
{
	u32 mask = RTL9603D_EPON_INTR_REG_IMS | RTL9603D_EPON_INTR_LOS_IMS |
		   RTL9603D_EPON_INTR_DRIFT_IMS | RTL9603D_EPON_INTR_MPCP_TO_IMS;

	return err ? 0 : ~raw & mask;
}

static inline bool epon_parse_register(const u8 *data, unsigned int len,
				       u16 *assigned, u8 *flag)
{
	/* Opcode, four-byte timestamp, big-endian assigned port, flag. */
	if (len < 9 || data[0] || data[1] != 5)
		return false;
	*assigned = ((u16)data[6] << 8) | data[7];
	*flag = data[8];
	return *flag == 2 || *flag == 4;
}

static inline u16 epon_active_llid(u32 w2)
{
	return w2 & RTL9603D_EPON_LLID_W2_VALID ?
		w2 & RTL9603D_EPON_LLID_W2_LLID : RTL9603D_EPON_LLID_NONE;
}

static inline u32 epon_register_flags(u8 flag, u8 stream, bool group,
				      u16 assigned, u16 active)
{
	bool match = active != RTL9603D_EPON_LLID_NONE && assigned == active;

	return flag | ((u32)stream << 8) | (group << 16) | (match << 17);
}

static inline bool epon_register_applies(u16 assigned, u16 active)
{
	/* Both local unicast and MAC-control group can carry the all-ONU
	 * wildcard. Group DA alone does not override a specific LLID.
	 * Before assignment keep refusals visible to discovery.
	 */
	return active == RTL9603D_EPON_LLID_NONE || assigned == 0xffff ||
	       assigned == active;
}

static inline bool epon_oam_allowed(bool laser, u16 active)
{
	return laser && active != RTL9603D_EPON_LLID_NONE;
}

static inline u32 epon_gate_ana_not_force_rpt(u32 v)
{
	return (v & RTL9603D_EPON_GATE_ANA_CNT_NOT_FORCE_RPT) >> 16;
}

static inline u32 epon_gate_ana_hidden_cnt(u32 v)
{
	return (v & RTL9603D_EPON_GATE_ANA_CNT_HIDDEN_GNT_CNT) >> 8;
}

static inline u32 epon_gate_ana_btb_cnt(u32 v)
{
	return v & RTL9603D_EPON_GATE_ANA_CNT_BTB_GNT_CNT;
}

enum epon_trace_code {
	EPON_TRACE_INTR_RAW, EPON_TRACE_MPCP_REG_RX, EPON_TRACE_MAC_VALID_CLR,
	EPON_TRACE_OAM_UP, EPON_TRACE_OAM_DOWN,
	EPON_TRACE_RETRY_REQ, EPON_TRACE_LASER_OFF,
	EPON_TRACE_DATA_HOLD, EPON_TRACE_DATA_OPEN,
	EPON_TRACE_GATE_ANA,
};

#define EPON_TRACE_SIZE 64U

struct epon_trace_entry {
	u32 ktime_ms, event_code, llid, flags, detail;
};

struct epon_trace_ring {
	struct epon_trace_entry entries[EPON_TRACE_SIZE];
	u32 next, count;
};

static inline void epon_trace_append(struct epon_trace_ring *ring,
				     struct epon_trace_entry entry)
{
	ring->entries[ring->next] = entry;
	ring->next = (ring->next + 1) % EPON_TRACE_SIZE;
	if (ring->count < EPON_TRACE_SIZE)
		ring->count++;
}

static inline unsigned int epon_trace_index(const struct epon_trace_ring *ring,
					     unsigned int i)
{
	return (ring->next + EPON_TRACE_SIZE - ring->count + i) % EPON_TRACE_SIZE;
}

#endif /* _RTL9603D_PON_REGS_H */
