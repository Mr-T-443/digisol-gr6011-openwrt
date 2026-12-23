/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Clean-room MaxLinear DUSLIC XS (PEF32001, IBB12) protocol & loader core.
 *
 * Strictly zero proprietary firmware bytes or coefficient payloads.
 * Runtime firmware paths (user-extracted via request_firmware()):
 *   - /lib/firmware/dxs/fw_dxs-2.1.3.bin  (optional PRAM patch, DXSF)
 *   - /lib/firmware/dxs/IBB12_R600.BIN    (required IBB12 BBD, !bbdDXS!)
 *
 * Hardware bus (DG-GR6011 / RTL9603CVD):
 *   - VoIP HW SPI master: 0x18009000..0x1800901c (NOT SPI NOR 0x18001200)
 *   - HW CS0 via SPITCR[31:26], polling mode (nIrqNum = -1, no SLIC INT#)
 *   - Reset candidate: gpio0-5 active-low (never gpio1-3 or gpio0-2)
 *   - Stock 0x80413778 / 0x804134a4 limit every DXS_REG_MBX_DATA (0x14)
 *     SPI transaction to <= 4 payload bytes (tx_len <= 6 including [0x7e, 0x14]).
 */

#ifndef _RTL9603D_DXS_PROTO_H
#define _RTL9603D_DXS_PROTO_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

/* Realtek RTL9603CVD dedicated VoIP SPI master register offsets (0x18009000). */
#define RTL9603D_VOIP_SPI_BASE		0x18009000U
#define RTL9603D_VOIP_SPI_SPAN		0x20U
#define RTL9603D_VOIP_SPICNR		0x00U
#define RTL9603D_VOIP_SPISTR		0x04U
#define RTL9603D_VOIP_SPICKDIV		0x08U
#define RTL9603D_VOIP_SPIRDR		0x0cU
#define RTL9603D_VOIP_SPITDR		0x0cU
#define RTL9603D_VOIP_SPITCR		0x10U
#define RTL9603D_VOIP_SPICDTCR0		0x14U
#define RTL9603D_VOIP_SPICDTCR1		0x18U
#define RTL9603D_VOIP_SPITCALR		0x1cU

#define RTL9603D_VOIP_SPICNR_START	(1U << 4)
#define RTL9603D_VOIP_SPICKDIV_INIT	0x07000000U
#define RTL9603D_VOIP_SPITCR_INIT	0x00201823U
#define RTL9603D_VOIP_SPITCALR_INIT	0x04040000U

/* Direct DUSLIC XS SPI opcodes & verified register map (skip rx[0] mode 3). */
#define DXS_SPI_CMD_READ		0xbeU
#define DXS_SPI_CMD_WRITE		0x7eU
#define DXS_SPI_RX_MODE3_LEN		10U
#define DXS_SPI_MAX_DATA_BYTES		4U	/* stock 0x80413804 / 0x80413518 */

#define DXS_REG_ACCESS			0x06U
#define DXS_REG_IEN0			0x08U	/* stock 0x80415d80: 0x0801 */
#define DXS_REG_IEN1			0x0aU	/* stock 0x80415dc0: 0x0300 */
#define DXS_REG_STAT0			0x10U
#define DXS_REG_STAT1			0x12U
#define DXS_REG_MBX_DATA		0x14U
#define DXS_REG_MBX_STAT		0x18U
#define DXS_REG_FW_CTRL			0x20U	/* stock 0x80415ac0: mode 2->3, 0->0 */
#define DXS_REG_INBOX_FREE		0x24U
#define DXS_REG_SCRATCH			0x48U

/* Stock 0x80415ac0 (movn): mode 2 (PRAM download) -> 0x0003; mode 0 (run) -> 0x0000. */
#define DXS_FW_CTRL_RUN			0x0000U
#define DXS_FW_CTRL_DL			0x0003U
#define DXS_ACCESS_MBX_INIT		0x0084U	/* stock 0x80415cb4 */
#define DXS_IEN0_INIT			0x0801U	/* stock 0x80415d80 */
#define DXS_IEN1_INIT			0x0300U	/* stock 0x80415dc0 */
#define DXS_REG_WEDGED_F1		0xf1f1U
#define DXS_REG_WEDGED_FF		0xffffU

/* Mailbox framing (stock 0x80413cc0 / 0x80413df8 / 0x80413f34 / 0x804141d0). */
#define DXS_MBX_HDR_LEN			4U
#define DXS_MBX_MAX_PAYLOAD		28U
#define DXS_MBX_MAX_FRAME		32U
#define DXS_MBX_CHUNK_ALIGN		4U
#define DXS_MBX_RW_READ			0x80U
#define DXS_MBX_CMD_MASK		0x1fU
#define DXS_MBX_CH_MASK			0x0fU
#define DXS_MBX_MOD_MASK		0x07U
#define DXS_MBX_ECMD_MASK		0x1fU

#define DXS_MBX_CMD_EV			0x00U
#define DXS_MBX_CMD_CH			0x01U
#define DXS_MBX_CMD_SYS			0x06U

/* Verified stock mailbox command headers (BE u32: cmd|ch|mod:ecmd|len_bytes). */
#define DXS_MBX_HDR_CAP0_RD		0x86000204U	/* 0x80415f84: cap/ver 0 */
#define DXS_MBX_HDR_CAP1_RD		0x86000304U	/* 0x80415f94: cap/rev 1 */
#define DXS_MBX_HDR_FW_MODE_RD		0x8600e60cU	/* 0x80415a18 / 0x80416110: 12 B */
#define DXS_MBX_HDR_DEV_CAP_RD		0x8600e704U	/* 0x804152d8 / 0x80416540: 4 B */
#define DXS_MBX_HDR_SYS_CFG_WR		0x0600e804U	/* 0x8041530c / 0x804167c4: 4 B */
#define DXS_MBX_HDR_CH_STATUS_RD	0x81000414U	/* 0x80417820: 1005 RMW */
#define DXS_MBX_HDR_1008_RD		0x81000608U	/* 0x80417c5c: 1008 RMW */
#define DXS_MBX_HDR_1009_RD		0x81000c08U	/* 0x80417a28: 1009 RMW */
#define DXS_MBX_HDR_INIT_WR		0x01000704U	/* 0x80415bd0: ch0 PRAM init */
#define DXS_MBX_HDR_INIT_CH1_WR		0x01010704U	/* 0x80415c24: ch1 PRAM init */
#define DXS_MBX_HDR_LF_WR		0x01000704U	/* 0x8041918c: SDD opmode */
#define DXS_MBX_HDR_TELEM_RD		0x8000091cU	/* 0x8041afe0: 28 B */

/* Stock drv_dxs_pcm.c (0x8041da44 / 0x8041e014 / 0x8041e078) headers. */
#define DXS_MBX_HDR_PCM_IF_CFG		0x06000004U	/* 0x8041da44: PCM IF cfg */
#define DXS_MBX_HDR_PCM_CH_EN		0x06000104U	/* 0x8041d788 / 0x8041e014 */
#define DXS_MBX_HDR_PCM_LOOP		0x06000404U	/* 0x8041e078 / 0x8041e1d0 */

/* Stock SDD linefeed opmodes (0x804196e4..0x80419848 & 0x80419a98). */
#define DXS_OPMODE_POWER_DOWN		0x00U
#define DXS_OPMODE_RING			0x01U
#define DXS_OPMODE_STANDBY		0x02U
#define DXS_OPMODE_ACTIVE		0x03U
#define DXS_OPMODE_CALIBRATE		0x06U

/* Stock GR6011 PCM_IF offsets (0x803f786c..0x803f789c): XOF=7, ROF=1. */
#define DXS_PCM_IF_TX_OFF_STOCK		7U
#define DXS_PCM_IF_RX_OFF_STOCK		1U

/* Stock SDD event codes in 09 00 24 04 (0x80414674..0x804148cc). */
#define DXS_SDD_CODE_OFF_HOOK		0x01U
#define DXS_SDD_CODE_OPMODE		0x05U
#define DXS_SDD_CODE_ON_HOOK		0x09U
#define DXS_SDD_CODE_EVENT_11		0x11U	/* live v41 SDD code 0x11 */
#define DXS_SDD_CODE_FLASH		0x0aU

/* Stock dxs_bbd_BlockHandler (0x805e23cc) TLV block tags. */
#define DXS_BBD_TAG_END_MARKER		0x5555U
#define DXS_BBD_HDR_FMT_LEN		4U	/* 4 B header between !bbdDXS! and TLV[0] */
#define DXS_BBD_TLV_HDR_LEN		8U	/* be16 tag, be16 w1, be32 payload_len */
#define DXS_BBD_TAG_END_MARKER2		0x3333U
#define DXS_BBD_TAG_COEFF		0x1001U
#define DXS_BBD_TAG_COEFF_EXT		0x1020U
#define DXS_BBD_TAG_VER			0x1002U
#define DXS_BBD_TAG_MAGIC		0x1003U
#define DXS_BBD_TAG_BASIC_CFG		0x1005U
#define DXS_BBD_TAG_DCDC_CFG		0x1007U
#define DXS_BBD_TAG_RING_CFG		0x1008U
#define DXS_BBD_TAG_EXT_CFG		0x1009U

/*
 * Provisional v31-v33 sub-opcodes [O: confirm against live response before
 * relying on energizing linefeed].
 */
#define DXS_MBX_ECMD_FW_CHUNK		0x05U
#define DXS_MBX_ECMD_BBD_CHUNK		0x06U
#define DXS_MBX_ECMD_CAL_CTRL		0x08U
#define DXS_MBX_ECMD_PCM_CFG		0x0aU
#define DXS_MBX_ECMD_LF_CTRL		0x04U	/* 0x8041a7bc: cmd=0x06, len=4 */
#define DXS_MBX_MOD_ALM			0x00U
#define DXS_MBX_MOD_PCM			0x01U

/* Event outbox header bytes (stock 0x804143c4..0x80414658 + live v32). */
#define DXS_EV_CLS_MASK_HI		0xe0U
#define DXS_EV_CLS_BOOT_READY		0xe0U	/* live: 09 00 e0 00 (4 B) */
#define DXS_EV_CLS_CAP0_RESP		0xe2U	/* live: 09 00 e2 08 + 8 B payload */
#define DXS_EV_CLS_CAP1_RESP		0xe3U	/* CAP1 response: 09 00 e3 XX */
#define DXS_EV_CLS_SDD			0x24U	/* live: 09 00 24 04 00 00 00 05 */
#define DXS_EV_CLS_SYS			0x00U
#define DXS_EV_CLS_ACK			0x02U
#define DXS_EV_CLS_SIG			0x0bU
#define DXS_EV_SIG_ON_HOOK		0x02U
#define DXS_EV_SIG_OFF_HOOK		0x03U
#define DXS_EV_SIG_FLASH		0x04U
#define DXS_EV_SIG_DTMF			0x05U
#define DXS_EV_SIG_FAULT		0x06U

/* Firmware paths (never committed; loaded from user-extracted copy). */
#define DXS_FW_PATCH_PATH		"dxs/fw_dxs-2.1.3.bin"
#define DXS_FW_BBD_PATH			"dxs/IBB12_R600.BIN"

/* Container bounds & safety guardrails. */
#define DXS_MAX_FW_SIZE			(64U * 1024U)
#define DXS_MAX_BBD_SIZE		(4U * 1024U)
#define DXS_CAL_TIMEOUT_MS		5000U
#define DXS_MAX_RING_BURST_MS		10000U
#define DXS_RING_SAFE_BURST_MS		2500U	/* v42 hard bench cap */
#define DXS_POLL_NO_IRQ			(-1)
#define DXS_INBOX_MIN_BYTES		16U

/* Abstract return codes (avoid errno header coupling in bare C). */
#define DXS_OK				0
#define DXS_ERR_INVAL			(-22)
#define DXS_ERR_IO			(-5)
#define DXS_ERR_TIMEOUT			(-110)
#define DXS_ERR_BADFMT			(-74)
#define DXS_ERR_BUSY			(-16)
#define DXS_ERR_STATE			(-1)
#define DXS_ERR_PERM			(-1)

enum dxs_linefeed {
	DXS_LF_DISABLED = 0,
	DXS_LF_STANDBY = 1,
	DXS_LF_ACTIVE = 2,
	DXS_LF_RINGING = 3,
};

enum dxs_pcm_coding {
	DXS_PCM_LINEAR_16 = 0,
	DXS_PCM_ALAW = 1,
	DXS_PCM_ULAW = 2,
};

enum dxs_event_type {
	DXS_EV_NONE = 0,
	DXS_EV_ON_HOOK = 1,
	DXS_EV_OFF_HOOK = 2,
	DXS_EV_HOOK_FLASH = 3,
	DXS_EV_DTMF = 4,
	DXS_EV_FAULT = 5,
	DXS_EV_BOOT_READY = 6,
	DXS_EV_SDD = 7,
	DXS_EV_CAP_RESP = 8,
};

enum dxs_phase {
	DXS_PH_UNINIT = 0,
	DXS_PH_IDENTIFIED = 1,
	DXS_PH_FW_READY = 2,
	DXS_PH_CALIBRATING = 3,
	DXS_PH_READY = 4,
	DXS_PH_FAULT = 5,
};

struct dxs_fw_info {
	size_t magic_offset;
	size_t payload_offset;
	size_t payload_len;
	uint32_t version;
	uint32_t sec1_off;
	uint32_t sec1_len;
	uint32_t sec2_off;
	uint32_t sec2_len;
	uint32_t sec3_off;
	uint32_t sec3_len;
	bool has_dxs2_trailer;
};

struct dxs_bbd_tlv {
	uint16_t tag;
	uint16_t w1;
	uint32_t len;		/* payload bytes */
	size_t val_offset;	/* offset from start of BBD buffer */
};

struct dxs_bbd_info {
	size_t magic_offset;
	size_t body_offset;
	size_t body_len;
	bool has_end_marker;
};

struct dxs_chip_id {
	uint16_t prod_id;
	uint16_t hw_rev;
	uint32_t fw_ver;
};

struct dxs_pcm_cfg {
	uint32_t dcl_khz;	/* 2048 or 4096 kHz */
	uint8_t rx_slot;
	uint8_t tx_slot;
	enum dxs_pcm_coding coding;
	bool tx_rising;
	bool rx_falling;
};

struct dxs_mbx_hdr {
	bool read;
	uint8_t cmd;
	uint8_t ch;
	uint8_t mod;
	uint8_t ecmd;
	uint8_t len;		/* payload bytes, 0..DXS_MBX_MAX_PAYLOAD */
};

struct dxs_mbx_chunk {
	size_t offset;
	size_t len;		/* multiple of 4 (except final short tail) */
	bool is_last;
};

struct dxs_mbx_caps {
	uint32_t cap0;
	uint32_t cap1;
	uint16_t prod_id;
	uint16_t hw_rev;
	uint32_t fw_ver;
};

struct dxs_telemetry {
	bool fw_downloaded;
	bool cal_done;
	bool fault_latched;
	bool dcdc_ok;
	bool dcdc_fault;
	bool off_hook;
	bool boot_ready;
	uint8_t last_dtmf;
	uint8_t last_fault_code;
	uint8_t last_sdd_code;
	uint16_t inbox_free_bytes;
	uint16_t outbox_bytes;
	uint32_t hook_events;
	uint32_t dtmf_events;
	uint32_t fault_events;
	uint32_t sdd_events;
	uint32_t mbx_cap0;
	uint32_t mbx_cap1;
	uint32_t mbx_fw_ver;
};

struct dxs_ops {
	void *ctx;
	int (*probe_id)(void *ctx, struct dxs_chip_id *out);
	int (*load_fw)(void *ctx, const uint8_t *data, size_t len);
	int (*load_bbd)(void *ctx, const uint8_t *data, size_t len);
	int (*cal_start)(void *ctx);
	int (*cal_poll)(void *ctx, bool *done, bool *fault);
	int (*set_linefeed)(void *ctx, enum dxs_linefeed lf);
	int (*set_pcm)(void *ctx, const struct dxs_pcm_cfg *cfg);
	int (*poll_event)(void *ctx, enum dxs_event_type *ev, uint8_t *code);
	uint32_t (*now_ms)(void *ctx);
};

struct dxs_dev {
	const struct dxs_ops *ops;
	struct dxs_chip_id id;
	enum dxs_phase phase;
	enum dxs_linefeed linefeed;
	bool off_hook;
	bool ring_active;
	uint32_t cal_start_ms;
	uint32_t ring_start_ms;
	uint32_t ring_limit_ms;
};

/* Container & lifecycle helpers. */
int dxs_parse_fw_header(const uint8_t *buf, size_t len,
			struct dxs_fw_info *out);
int dxs_select_fw_section(const struct dxs_fw_info *info, size_t total_len,
			  uint8_t boot_mode, bool ext_flag,
			  size_t *off_out, size_t *len_out);
int dxs_bbd_coeff_next(const uint8_t *payload, size_t plen, bool is_ext,
		       uint16_t *hw_cursor, uint8_t out[DXS_MBX_MAX_FRAME],
		       size_t *out_len);
int dxs_bbd_build_1003(const uint8_t *p, size_t plen, uint8_t out[24]);
int dxs_bbd_build_1005(const uint8_t *p, size_t plen, uint8_t out[24]);
int dxs_bbd_merge_1005(const uint8_t *p, size_t plen, uint16_t w1,
		       const uint8_t cur[24], uint8_t out[24]);
int dxs_bbd_build_1008(const uint8_t *p, size_t plen, uint8_t out[12]);
int dxs_bbd_build_1009(const uint8_t *p, size_t plen, uint8_t out[12]);
int dxs_bbd_merge_1009(const uint8_t *p, size_t plen,
		       const uint8_t cur[12], uint8_t out[12]);
int dxs_bbd_iter_next(const uint8_t *buf, size_t len, size_t cursor,
		      struct dxs_bbd_tlv *out, size_t *next_cursor);
int dxs_build_pcm_ch_frame(uint8_t ch, bool enable, uint8_t out[8]);
int dxs_parse_bbd_header(const uint8_t *buf, size_t len,
			 struct dxs_bbd_info *out);
int dxs_init(struct dxs_dev *dev, const struct dxs_ops *ops);
int dxs_identify(struct dxs_dev *dev);
int dxs_boot_and_calibrate(struct dxs_dev *dev,
			   const uint8_t *fw, size_t fw_len,
			   const uint8_t *bbd, size_t bbd_len);
int dxs_poll_cal(struct dxs_dev *dev);
int dxs_configure_pcm(struct dxs_dev *dev, const struct dxs_pcm_cfg *cfg);
int dxs_set_linefeed(struct dxs_dev *dev, enum dxs_linefeed lf,
		     uint32_t ring_duration_ms);
int dxs_recover(struct dxs_dev *dev);
int dxs_tick(struct dxs_dev *dev, enum dxs_event_type *ev_out,
	     uint8_t *code_out);

/* Wire-level mailbox framing helpers (endian-safe BE on any host/target). */
bool dxs_word_is_wedged(uint16_t val);
const char *dxs_sdd_code_name(uint8_t code);
uint16_t dxs_mbx_inbox_free_bytes(uint16_t reg18_val);
uint16_t dxs_mbx_outbox_bytes(uint16_t reg18_val);
uint32_t dxs_mbx_build_hdr(const struct dxs_mbx_hdr *h);
int dxs_mbx_pack_frame(const struct dxs_mbx_hdr *h, const uint8_t *payload,
		       uint8_t *out, size_t out_cap, size_t *out_len);
int dxs_mbx_chunk_next(size_t total_len, size_t cursor, size_t max_payload,
		       struct dxs_mbx_chunk *out);
int dxs_mbx_decode_caps(const uint8_t *cap0_be4, const uint8_t *cap1_be4,
			struct dxs_mbx_caps *out);
size_t dxs_mbx_event_len(const uint8_t *frame, size_t avail);
int dxs_mbx_decode_event(const uint8_t *frame, size_t len,
			 enum dxs_event_type *ev_out, uint8_t *code_out);
int dxs_build_sys_cfg_frame(bool dcdc_en, uint8_t step, uint8_t out[8]);
int dxs_build_pcm_if_frame(const struct dxs_pcm_cfg *cfg, uint8_t tx_off,
			   uint8_t rx_off, uint8_t out[8]);
uint8_t dxs_lf_to_opmode(enum dxs_linefeed lf);
int dxs_build_pcm_frame(uint8_t ch, const struct dxs_pcm_cfg *cfg,
			uint8_t out[8]);
int dxs_build_pcm_loop_frame(uint8_t tx_slot, uint8_t rx_slot, bool enable,
			     uint8_t out[8]);
int dxs_build_lf_frame(uint8_t ch, enum dxs_linefeed lf, bool allow_ring,
		       uint8_t out[8]);
int dxs_build_cal_frame(uint8_t ch, bool start, uint8_t out[8]);

#endif /* _RTL9603D_DXS_PROTO_H */
