// SPDX-License-Identifier: GPL-2.0-only
/*
 * Clean-room MaxLinear DUSLIC XS (PEF32001, IBB12) container validation,
 * mailbox framing helpers, and safe bring-up controller.
 */

#include "dxs_proto.h"

#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#define DXS_FW_HDR_MIN_SIZE	0x24U
#define DXS_FW_WRAP_OFFSET	0x08U
#define DXS_FW_WRAP_HDR_END	0x2cU
#define DXS_FW_MAGIC_LEN	4U
#define DXS_FW_TRAILER_SIZE	12U
#define DXS_FW_SEC_TRIM_BYTES	24U	/* stock 0x8041c50c: len - 24 */

#define DXS_BBD_WRAP_OFFSET	0x08U
#define DXS_BBD_MAGIC_LEN	8U
#define DXS_BBD_END_LEN		4U

static uint16_t dxs_be16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t dxs_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) |
	       ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) |
	       (uint32_t)p[3];
}

static void dxs_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static bool dxs_elapsed_ge(uint32_t now_ms, uint32_t start_ms, uint32_t limit)
{
	return (uint32_t)(now_ms - start_ms) >= limit;
}

static int dxs_enter_fault(struct dxs_dev *dev)
{
	dev->phase = DXS_PH_FAULT;
	dev->linefeed = DXS_LF_DISABLED;
	dev->ring_active = false;
	if (dev->ops && dev->ops->set_linefeed)
		(void)dev->ops->set_linefeed(dev->ops->ctx, DXS_LF_DISABLED);
	return DXS_ERR_TIMEOUT;
}

static int dxs_find_fw_base(const uint8_t *buf, size_t len, size_t *base_out)
{
	static const uint8_t dxsf[DXS_FW_MAGIC_LEN] = { 'D', 'X', 'S', 'F' };

	if (memcmp(buf, dxsf, DXS_FW_MAGIC_LEN) == 0) {
		*base_out = 0U;
		return DXS_OK;
	}
	if (len >= DXS_FW_WRAP_HDR_END &&
	    memcmp(buf + DXS_FW_WRAP_OFFSET, dxsf, DXS_FW_MAGIC_LEN) == 0) {
		uint32_t wrap_len = dxs_be32(buf + 4U);

		if (wrap_len != (uint32_t)(len - DXS_FW_WRAP_HDR_END))
			return DXS_ERR_BADFMT;
		*base_out = DXS_FW_WRAP_OFFSET;
		return DXS_OK;
	}
	return DXS_ERR_BADFMT;
}

static bool dxs_sections_fit(size_t total_len, uint32_t s1, uint32_t s2,
			     uint32_t s3)
{
	if (s1 > total_len || s2 > total_len - s1)
		return false;
	return s3 <= total_len - (s1 + s2);
}

int dxs_parse_fw_header(const uint8_t *buf, size_t len,
			struct dxs_fw_info *out)
{
	static const uint8_t dxs2[DXS_FW_MAGIC_LEN] = { 'D', 'X', 'S', '2' };
	size_t base = 0U;

	if (!buf || !out || len < DXS_FW_HDR_MIN_SIZE || len > DXS_MAX_FW_SIZE)
		return DXS_ERR_BADFMT;

	memset(out, 0, sizeof(*out));
	if (dxs_find_fw_base(buf, len, &base) != DXS_OK)
		return DXS_ERR_BADFMT;

	out->magic_offset = base;
	out->payload_offset = base + DXS_FW_HDR_MIN_SIZE;
	out->version = dxs_be32(buf + base + 0x04U);
	out->sec1_off = dxs_be32(buf + base + 0x0cU);
	out->sec1_len = dxs_be32(buf + base + 0x10U);
	out->sec2_off = dxs_be32(buf + base + 0x14U);
	out->sec2_len = dxs_be32(buf + base + 0x18U);
	out->sec3_off = dxs_be32(buf + base + 0x1cU);
	out->sec3_len = dxs_be32(buf + base + 0x20U);

	if (!dxs_sections_fit(len, out->sec1_len, out->sec2_len, out->sec3_len))
		return DXS_ERR_BADFMT;

	out->payload_len = len - out->payload_offset;
	out->has_dxs2_trailer =
		(len >= DXS_FW_TRAILER_SIZE) &&
		(memcmp(buf + len - DXS_FW_TRAILER_SIZE, dxs2,
			DXS_FW_MAGIC_LEN) == 0);
	return DXS_OK;
}

static size_t dxs_trimmed_sec_len(uint32_t raw_len)
{
	return (raw_len > DXS_FW_SEC_TRIM_BYTES) ?
	       (size_t)(raw_len - DXS_FW_SEC_TRIM_BYTES) : 0U;
}

static bool dxs_fw_sec_pick(const struct dxs_fw_info *info, uint8_t mode,
			    bool ext_flag, size_t *rel_off, size_t *sec_len)
{
	if (mode == 1U) {
		*rel_off = info->sec1_off;
		*sec_len = info->sec1_len;
		return true;
	}
	if (mode != 2U)
		return false;
	*rel_off = ext_flag ? info->sec2_off : info->sec3_off;
	*sec_len = dxs_trimmed_sec_len(ext_flag ? info->sec2_len :
						  info->sec3_len);
	return true;
}

int dxs_select_fw_section(const struct dxs_fw_info *info, size_t total_len,
			  uint8_t boot_mode, bool ext_flag,
			  size_t *off_out, size_t *len_out)
{
	size_t rel_off = 0U;
	size_t sec_len = 0U;

	if (!info || !off_out || !len_out)
		return DXS_ERR_INVAL;
	/* Stock 0x8041c490..0x8041c510: mode 1 -> sec1, mode 2 -> sec2/sec3. */
	if (!dxs_fw_sec_pick(info, (uint8_t)(boot_mode & 0x7fU), ext_flag,
			     &rel_off, &sec_len))
		return DXS_ERR_BADFMT;
	if (sec_len == 0U || rel_off > total_len ||
	    info->payload_offset > total_len - rel_off ||
	    sec_len > total_len - (info->payload_offset + rel_off))
		return DXS_ERR_BADFMT;

	*off_out = info->payload_offset + rel_off;
	*len_out = sec_len;
	return DXS_OK;
}

static int dxs_find_bbd_base(const uint8_t *buf, size_t len, size_t *base_out)
{
	static const uint8_t magic[DXS_BBD_MAGIC_LEN] = {
		'!', 'b', 'b', 'd', 'D', 'X', 'S', '!'
	};

	if (memcmp(buf, magic, DXS_BBD_MAGIC_LEN) == 0) {
		*base_out = 0U;
		return DXS_OK;
	}
	if (len >= DXS_BBD_WRAP_OFFSET + DXS_BBD_MAGIC_LEN &&
	    memcmp(buf + DXS_BBD_WRAP_OFFSET, magic, DXS_BBD_MAGIC_LEN) == 0) {
		*base_out = DXS_BBD_WRAP_OFFSET;
		return DXS_OK;
	}
	return DXS_ERR_BADFMT;
}

static bool dxs_has_bbd_end_marker(const uint8_t *buf, size_t start, size_t len)
{
	static const uint8_t end_mk[DXS_BBD_END_LEN] = {
		0x55U, 0x55U, 0x33U, 0x33U
	};
	size_t i;

	for (i = start; i + DXS_BBD_END_LEN <= len; i++) {
		if (memcmp(buf + i, end_mk, DXS_BBD_END_LEN) == 0)
			return true;
	}
	return false;
}

int dxs_parse_bbd_header(const uint8_t *buf, size_t len,
			 struct dxs_bbd_info *out)
{
	size_t base = 0U;

	if (!buf || !out || len < DXS_BBD_MAGIC_LEN + DXS_BBD_END_LEN ||
	    len > DXS_MAX_BBD_SIZE)
		return DXS_ERR_BADFMT;

	memset(out, 0, sizeof(*out));
	if (dxs_find_bbd_base(buf, len, &base) != DXS_OK)
		return DXS_ERR_BADFMT;

	out->magic_offset = base;
	out->body_offset = base + DXS_BBD_MAGIC_LEN + DXS_BBD_HDR_FMT_LEN;
	out->body_len = (len > out->body_offset) ? (len - out->body_offset) : 0U;
	out->has_end_marker =
		dxs_has_bbd_end_marker(buf, base + DXS_BBD_MAGIC_LEN, len);
	return out->has_end_marker ? DXS_OK : DXS_ERR_BADFMT;
}

int dxs_bbd_iter_next(const uint8_t *buf, size_t len, size_t cursor,
		      struct dxs_bbd_tlv *out, size_t *next_cursor)
{
	uint16_t tag;
	uint16_t w1;
	uint32_t tlen;
	size_t val_off;

	if (!buf || !out || !next_cursor || cursor + 4U > len)
		return DXS_ERR_BADFMT;

	tag = dxs_be16(buf + cursor);
	w1 = dxs_be16(buf + cursor + 2U);
	/* Stock 0x80420ac4 walks TLV headers only; 0x55553333 may appear inside 0x1008 data. */
	if (tag == DXS_BBD_TAG_END_MARKER && w1 == DXS_BBD_TAG_END_MARKER2) {
		*next_cursor = len;
		return DXS_OK;
	}
	if (cursor + DXS_BBD_TLV_HDR_LEN > len)
		return DXS_ERR_BADFMT;

	tlen = dxs_be32(buf + cursor + 4U);
	val_off = cursor + DXS_BBD_TLV_HDR_LEN;
	if ((size_t)tlen > len - val_off)
		return DXS_ERR_BADFMT;

	out->tag = tag;
	out->w1 = w1;
	out->len = tlen;
	out->val_offset = val_off;
	*next_cursor = val_off + (size_t)tlen;
	return DXS_OK;
}

/* Stock 0x80417130: pack 0x1001 (is_ext=0) / 0x1020 (is_ext=1) coeff chunk. */
static bool dxs_bbd_coeff_args_ok(const uint8_t *payload, size_t plen,
				  const uint16_t *hw_cursor,
				  const uint8_t *out, const size_t *out_len)
{
	return payload && hw_cursor && out && out_len && plen >= 6U;
}

int dxs_bbd_coeff_next(const uint8_t *payload, size_t plen, bool is_ext,
		       uint16_t *hw_cursor, uint8_t out[DXS_MBX_MAX_FRAME],
		       size_t *out_len)
{
	uint16_t addr;
	size_t total_hw, rem_hw, chunk_b, hw_cnt;

	if (!dxs_bbd_coeff_args_ok(payload, plen, hw_cursor, out, out_len))
		return DXS_ERR_INVAL;
	total_hw = (plen - 4U) >> 1;
	if ((size_t)(*hw_cursor) >= total_hw) {
		*out_len = 0U;
		return DXS_OK;
	}
	rem_hw = total_hw - (size_t)(*hw_cursor);
	chunk_b = (rem_hw >= 14U) ? 28U : (((rem_hw + 1U) << 1) & ~(size_t)3U);
	hw_cnt = (chunk_b >> 1) - 1U;
	if (hw_cnt == 0U || 2U + ((size_t)(*hw_cursor) + hw_cnt) * 2U > plen)
		return DXS_ERR_BADFMT;

	memset(out, 0, DXS_MBX_MAX_FRAME);
	addr = (uint16_t)(dxs_be16(payload) + *hw_cursor);
	out[0] = 0x01U;
	out[2] = 0x0dU;
	out[3] = (uint8_t)chunk_b;
	out[4] = (uint8_t)((is_ext ? 0x80U : 0x00U) | ((addr >> 3) & 0x7fU));
	out[5] = (uint8_t)((hw_cnt & 0x1fU) | ((addr & 0x07U) << 5));
	memcpy(out + 6U, payload + 2U + (size_t)(*hw_cursor) * 2U, hw_cnt * 2U);
	*hw_cursor = (uint16_t)(*hw_cursor + hw_cnt);
	*out_len = DXS_MBX_HDR_LEN + chunk_b;
	return DXS_OK;
}

/* Stock 0x804173ac..0x80417558: tag 0x1003 -> 0x01000514 (24 B; skips p[16..17]). */
int dxs_bbd_build_1003(const uint8_t *p, size_t plen, uint8_t out[24])
{
	if (!p || !out || plen < 20U)
		return DXS_ERR_BADFMT;
	memset(out, 0, 24U);
	out[0] = 0x01U;
	out[1] = 0x00U;
	out[2] = 0x05U;
	out[3] = 0x14U;
	out[4] = (uint8_t)(p[0] & 0x3fU);
	memcpy(out + 6U, p + 2U, 14U);
	out[22] = p[18];
	out[23] = p[19];
	return DXS_OK;
}

static uint8_t dxs_bbd_1005_b3(uint8_t raw, uint16_t w1)
{
	if (w1 == 3U || w1 == 4U)
		return (uint8_t)(raw & 0x20U);
	return 0U;
}

static uint8_t dxs_bbd_1005_b5(uint8_t raw, uint16_t w1)
{
	return (w1 == 4U) ? (uint8_t)(raw & 0x06U) : 0U;
}

/* Stock 0x80417578..0x80417914: tag 0x1005 RMW 0x81000414 -> 0x01000414 (24 B). */
int dxs_bbd_merge_1005(const uint8_t *p, size_t plen, uint16_t w1,
		       const uint8_t cur[24], uint8_t out[24])
{
	if (!p || !cur || !out || plen < 20U)
		return DXS_ERR_BADFMT;
	memcpy(out, cur, 24U);
	out[0] = 0x01U;
	out[1] = 0x00U;
	out[2] = 0x04U;
	out[3] = 0x14U;
	out[4] = (uint8_t)((cur[4] & 0xf0U) | (p[0] & 0x0fU));
	out[5] = (uint8_t)((cur[5] & 0x0fU) | (p[1] & 0xf0U));
	out[6] = p[2];
	out[7] = (uint8_t)((cur[7] & 0xdfU) | dxs_bbd_1005_b3(p[3], w1));
	out[8] = (uint8_t)((cur[8] & 0xf0U) | (p[4] & 0x0fU));
	out[9] = (uint8_t)((cur[9] & 0xf9U) | dxs_bbd_1005_b5(p[5], w1));
	memcpy(out + 10U, p + 6U, 8U);
	/* out[18..19] preserved from cur[18..19] (stock 0x804178ec..0x804178f8). */
	memcpy(out + 20U, p + 16U, 4U);
	return DXS_OK;
}

int dxs_bbd_build_1005(const uint8_t *p, size_t plen, uint8_t out[24])
{
	static const uint8_t zero24[24] = { 0 };

	return dxs_bbd_merge_1005(p, plen, 4U, zero24, out);
}

/* Stock 0x80417bb8..0x80417cd0: tag 0x1008 RMW 0x81000608 -> 0x01000608 (12 B). */
int dxs_bbd_build_1008(const uint8_t *p, size_t plen, uint8_t out[12])
{
	if (!p || !out || plen < 8U)
		return DXS_ERR_BADFMT;
	out[0] = 0x01U;
	out[1] = 0x00U;
	out[2] = 0x06U;
	out[3] = 0x08U;
	memcpy(out + 4U, p, 8U);
	return DXS_OK;
}

/* Stock 0x80417928..0x80417ab8: tag 0x1009 RMW 0x81000c08 -> 0x01000c08 (12 B). */
int dxs_bbd_merge_1009(const uint8_t *p, size_t plen,
		       const uint8_t cur[12], uint8_t out[12])
{
	if (!p || !cur || !out || plen < 8U)
		return DXS_ERR_BADFMT;
	memcpy(out, cur, 12U);
	out[0] = 0x01U;
	out[1] = 0x00U;
	out[2] = 0x0cU;
	out[3] = 0x08U;
	out[4] = p[0];
	out[5] = (uint8_t)((cur[5] & 0x08U) | (p[1] & 0xf7U));
	memcpy(out + 6U, p + 2U, 6U);
	return DXS_OK;
}

int dxs_bbd_build_1009(const uint8_t *p, size_t plen, uint8_t out[12])
{
	static const uint8_t zero12[12] = { 0 };

	return dxs_bbd_merge_1009(p, plen, zero12, out);
}

int dxs_build_pcm_ch_frame(uint8_t ch, bool enable, uint8_t out[8])
{
	/* Stock 0x8041e014 / 0x8041d820: [06, ch&0f, 01, 04, bit7=EN (NB lin16=0), 0, 0, 0]. */
	if (!out || ch > 15U)
		return DXS_ERR_INVAL;
	out[0] = 0x06U;
	out[1] = (uint8_t)(ch & 0x0fU);
	out[2] = 0x01U;
	out[3] = 0x04U;
	out[4] = enable ? 0x80U : 0x00U;
	out[5] = 0x00U;
	out[6] = 0x00U;
	out[7] = 0x00U;
	return DXS_OK;
}

int dxs_build_sys_cfg_frame(bool dcdc_en, uint8_t step, uint8_t out[8])
{
	/* Stock 0x804167c4 / 0x80417b70: [06, 00, e8, 04, 0, 0, 0, 0x40|(step<<2)|dcdc]. */
	if (!out || step > 7U)
		return DXS_ERR_INVAL;
	out[0] = 0x06U;
	out[1] = 0x00U;
	out[2] = 0xe8U;
	out[3] = 0x04U;
	out[4] = 0x00U;
	out[5] = 0x00U;
	out[6] = 0x00U;
	out[7] = (uint8_t)(0x40U | ((step & 0x07U) << 2) | (dcdc_en ? 0x02U : 0x00U));
	return DXS_OK;
}

uint8_t dxs_lf_to_opmode(enum dxs_linefeed lf)
{
	switch (lf) {
	case DXS_LF_RINGING:
		return DXS_OPMODE_RING;
	case DXS_LF_STANDBY:
		return DXS_OPMODE_STANDBY;
	case DXS_LF_ACTIVE:
		return DXS_OPMODE_ACTIVE;
	default:
		return DXS_OPMODE_POWER_DOWN;
	}
}

int dxs_init(struct dxs_dev *dev, const struct dxs_ops *ops)
{
	if (!dev || !ops || !ops->probe_id || !ops->set_linefeed ||
	    !ops->now_ms)
		return DXS_ERR_INVAL;

	memset(dev, 0, sizeof(*dev));
	dev->ops = ops;
	dev->phase = DXS_PH_UNINIT;
	dev->linefeed = DXS_LF_DISABLED;
	return DXS_OK;
}

int dxs_identify(struct dxs_dev *dev)
{
	struct dxs_chip_id id;
	int ret;

	if (!dev || !dev->ops || !dev->ops->probe_id)
		return DXS_ERR_INVAL;

	memset(&id, 0, sizeof(id));
	ret = dev->ops->probe_id(dev->ops->ctx, &id);
	if (ret != DXS_OK)
		return ret;

	if (id.prod_id == 0U || dxs_word_is_wedged(id.prod_id))
		return DXS_ERR_IO;

	dev->id = id;
	dev->phase = DXS_PH_IDENTIFIED;
	dev->linefeed = DXS_LF_DISABLED;
	return DXS_OK;
}

static int dxs_start_cal_step(struct dxs_dev *dev,
			      const uint8_t *bbd, size_t bbd_len)
{
	int ret;

	if (!dev->ops->load_bbd || !dev->ops->cal_start || !dev->ops->cal_poll)
		return DXS_ERR_INVAL;

	ret = dev->ops->load_bbd(dev->ops->ctx, bbd, bbd_len);
	if (ret != DXS_OK)
		return ret;

	ret = dev->ops->cal_start(dev->ops->ctx);
	if (ret != DXS_OK)
		return ret;

	dev->cal_start_ms = dev->ops->now_ms(dev->ops->ctx);
	dev->phase = DXS_PH_CALIBRATING;
	return DXS_OK;
}

static int dxs_check_bbd_only(const uint8_t *bbd, size_t bbd_len)
{
	struct dxs_bbd_info bbd_info;

	return dxs_parse_bbd_header(bbd, bbd_len, &bbd_info);
}

static int dxs_maybe_load_fw(const struct dxs_dev *dev,
			     const uint8_t *fw, size_t fw_len)
{
	struct dxs_fw_info fw_info;
	int ret;

	if (!fw || fw_len == 0U)
		return DXS_OK;
	ret = dxs_parse_fw_header(fw, fw_len, &fw_info);
	if (ret != DXS_OK)
		return ret;
	if (!dev->ops->load_fw)
		return DXS_ERR_INVAL;
	return dev->ops->load_fw(dev->ops->ctx, fw, fw_len);
}

int dxs_boot_and_calibrate(struct dxs_dev *dev,
			   const uint8_t *fw, size_t fw_len,
			   const uint8_t *bbd, size_t bbd_len)
{
	int ret;

	if (!dev || !dev->ops || dev->phase != DXS_PH_IDENTIFIED)
		return DXS_ERR_STATE;

	ret = dxs_check_bbd_only(bbd, bbd_len);
	if (ret != DXS_OK)
		return ret;

	ret = dxs_maybe_load_fw(dev, fw, fw_len);
	if (ret != DXS_OK)
		return ret;

	dev->phase = DXS_PH_FW_READY;
	return dxs_start_cal_step(dev, bbd, bbd_len);
}

int dxs_poll_cal(struct dxs_dev *dev)
{
	bool done = false;
	bool fault = false;
	int ret;

	if (!dev || !dev->ops || dev->phase != DXS_PH_CALIBRATING)
		return DXS_ERR_STATE;

	ret = dev->ops->cal_poll(dev->ops->ctx, &done, &fault);
	if (ret != DXS_OK || fault) {
		(void)dxs_enter_fault(dev);
		return fault ? DXS_ERR_IO : ret;
	}

	if (done) {
		dev->phase = DXS_PH_READY;
		dev->linefeed = DXS_LF_STANDBY;
		return dev->ops->set_linefeed(dev->ops->ctx, DXS_LF_STANDBY);
	}

	if (dxs_elapsed_ge(dev->ops->now_ms(dev->ops->ctx),
			   dev->cal_start_ms, DXS_CAL_TIMEOUT_MS))
		return dxs_enter_fault(dev);

	return DXS_ERR_BUSY;
}

int dxs_configure_pcm(struct dxs_dev *dev, const struct dxs_pcm_cfg *cfg)
{
	if (!dev || !dev->ops || !cfg || !dev->ops->set_pcm)
		return DXS_ERR_INVAL;
	if (dev->phase != DXS_PH_READY)
		return DXS_ERR_STATE;
	if (cfg->dcl_khz != 2048U && cfg->dcl_khz != 4096U)
		return DXS_ERR_INVAL;
	if (cfg->rx_slot > 63U || cfg->tx_slot > 63U)
		return DXS_ERR_INVAL;

	return dev->ops->set_pcm(dev->ops->ctx, cfg);
}

static int dxs_check_ring_req(const struct dxs_dev *dev, uint32_t dur_ms)
{
	if (dev->off_hook)
		return DXS_ERR_BUSY;
	if (dur_ms == 0U || dur_ms > DXS_MAX_RING_BURST_MS)
		return DXS_ERR_INVAL;
	return DXS_OK;
}

int dxs_set_linefeed(struct dxs_dev *dev, enum dxs_linefeed lf,
		     uint32_t ring_duration_ms)
{
	int ret;

	if (!dev || !dev->ops)
		return DXS_ERR_INVAL;
	if (lf == DXS_LF_DISABLED) {
		dev->linefeed = DXS_LF_DISABLED;
		dev->ring_active = false;
		return dev->ops->set_linefeed(dev->ops->ctx, DXS_LF_DISABLED);
	}
	if (dev->phase != DXS_PH_READY)
		return DXS_ERR_STATE;
	if (lf == DXS_LF_RINGING) {
		ret = dxs_check_ring_req(dev, ring_duration_ms);
		if (ret != DXS_OK)
			return ret;
	}

	ret = dev->ops->set_linefeed(dev->ops->ctx, lf);
	if (ret != DXS_OK)
		return ret;

	dev->linefeed = lf;
	dev->ring_active = (lf == DXS_LF_RINGING);
	if (dev->ring_active) {
		dev->ring_start_ms = dev->ops->now_ms(dev->ops->ctx);
		dev->ring_limit_ms = ring_duration_ms;
	}
	return DXS_OK;
}

int dxs_recover(struct dxs_dev *dev)
{
	if (!dev || !dev->ops)
		return DXS_ERR_INVAL;
	if (dev->phase != DXS_PH_FAULT)
		return DXS_ERR_STATE;

	dev->phase = DXS_PH_UNINIT;
	dev->linefeed = DXS_LF_DISABLED;
	dev->ring_active = false;
	dev->off_hook = false;
	return dev->ops->set_linefeed(dev->ops->ctx, DXS_LF_DISABLED);
}

static void dxs_apply_event(struct dxs_dev *dev, enum dxs_event_type ev)
{
	if (ev == DXS_EV_OFF_HOOK) {
		dev->off_hook = true;
		if (dev->ring_active) {
			dev->ring_active = false;
			dev->linefeed = DXS_LF_ACTIVE;
			(void)dev->ops->set_linefeed(dev->ops->ctx,
						     DXS_LF_ACTIVE);
		}
	} else if (ev == DXS_EV_ON_HOOK) {
		dev->off_hook = false;
	} else if (ev == DXS_EV_FAULT) {
		(void)dxs_enter_fault(dev);
	}
}

static void dxs_check_ring_expiry(struct dxs_dev *dev)
{
	if (!dev->ring_active)
		return;
	if (dxs_elapsed_ge(dev->ops->now_ms(dev->ops->ctx),
			   dev->ring_start_ms, dev->ring_limit_ms)) {
		dev->ring_active = false;
		dev->linefeed = DXS_LF_STANDBY;
		(void)dev->ops->set_linefeed(dev->ops->ctx, DXS_LF_STANDBY);
	}
}

int dxs_tick(struct dxs_dev *dev, enum dxs_event_type *ev_out,
	     uint8_t *code_out)
{
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;
	int ret;

	if (!dev || !dev->ops || !ev_out || !code_out)
		return DXS_ERR_INVAL;

	if (dev->phase == DXS_PH_CALIBRATING) {
		ret = dxs_poll_cal(dev);
		*ev_out = (ret == DXS_ERR_TIMEOUT) ? DXS_EV_FAULT : DXS_EV_NONE;
		*code_out = 0U;
		return ret;
	}

	if (dev->ops->poll_event) {
		ret = dev->ops->poll_event(dev->ops->ctx, &ev, &code);
		if (ret != DXS_OK)
			return ret;
		dxs_apply_event(dev, ev);
	}

	dxs_check_ring_expiry(dev);
	*ev_out = ev;
	*code_out = code;
	return DXS_OK;
}

/* ---- Wire-level mailbox framing helpers ---- */

const char *dxs_sdd_code_name(uint8_t code)
{
	switch (code & 0x1fU) {
	case DXS_SDD_CODE_OFF_HOOK:
		return "off-hook";
	case DXS_SDD_CODE_OPMODE:
		return "opmode";
	case DXS_SDD_CODE_ON_HOOK:
		return "on-hook";
	case DXS_SDD_CODE_EVENT_11:
		return "sdd-11";
	default:
		return "sdd-other";
	}
}

bool dxs_word_is_wedged(uint16_t val)
{
	return val == DXS_REG_WEDGED_F1 || val == DXS_REG_WEDGED_FF;
}

uint16_t dxs_mbx_inbox_free_bytes(uint16_t reg18_val)
{
	/* Stock 0x80413d10: low byte is free 16-bit halfwords -> << 1 bytes. */
	return (uint16_t)((reg18_val & 0x00ffU) << 1);
}

uint16_t dxs_mbx_outbox_bytes(uint16_t reg18_val)
{
	/* Stock 0x80414370: high byte is outbox halfwords ready -> << 1 bytes. */
	return (uint16_t)(((reg18_val >> 8) & 0x00ffU) << 1);
}

uint32_t dxs_mbx_build_hdr(const struct dxs_mbx_hdr *h)
{
	uint32_t w = 0U;

	w |= (h->read ? (uint32_t)DXS_MBX_RW_READ : 0U) << 24;
	w |= (uint32_t)(h->cmd & DXS_MBX_CMD_MASK) << 24;
	w |= (uint32_t)(h->ch & DXS_MBX_CH_MASK) << 16;
	w |= (uint32_t)(h->mod & DXS_MBX_MOD_MASK) << 13;
	w |= (uint32_t)(h->ecmd & DXS_MBX_ECMD_MASK) << 8;
	w |= (uint32_t)h->len;
	return w;
}

int dxs_mbx_pack_frame(const struct dxs_mbx_hdr *h, const uint8_t *payload,
		       uint8_t *out, size_t out_cap, size_t *out_len)
{
	size_t total;

	if (!h || !out || !out_len || h->len > DXS_MBX_MAX_PAYLOAD)
		return DXS_ERR_INVAL;
	if (h->len > 0U && !payload)
		return DXS_ERR_INVAL;

	total = DXS_MBX_HDR_LEN + (size_t)h->len;
	if (total > out_cap || total > DXS_MBX_MAX_FRAME)
		return DXS_ERR_INVAL;

	dxs_put_be32(out, dxs_mbx_build_hdr(h));
	if (h->len > 0U)
		memcpy(out + DXS_MBX_HDR_LEN, payload, h->len);
	*out_len = total;
	return DXS_OK;
}

int dxs_mbx_chunk_next(size_t total_len, size_t cursor, size_t max_payload,
		       struct dxs_mbx_chunk *out)
{
	size_t rem;
	size_t lim;
	size_t take;

	if (!out || cursor >= total_len || max_payload < DXS_MBX_CHUNK_ALIGN)
		return DXS_ERR_INVAL;

	rem = total_len - cursor;
	lim = (max_payload > DXS_MBX_MAX_PAYLOAD) ?
	      DXS_MBX_MAX_PAYLOAD : max_payload;
	lim &= ~(size_t)(DXS_MBX_CHUNK_ALIGN - 1U);
	if (lim == 0U)
		return DXS_ERR_INVAL;

	take = (rem > lim) ? lim : rem;
	out->offset = cursor;
	out->len = take;
	out->is_last = (cursor + take == total_len);
	return DXS_OK;
}

int dxs_mbx_decode_caps(const uint8_t *cap0_be4, const uint8_t *cap1_be4,
			struct dxs_mbx_caps *out)
{
	uint32_t c0;
	uint32_t c1;

	if (!cap0_be4 || !cap1_be4 || !out)
		return DXS_ERR_INVAL;

	c0 = dxs_be32(cap0_be4);
	c1 = dxs_be32(cap1_be4);
	if ((c0 == 0U && c1 == 0U) || (c0 == 0xffffffffU && c1 == 0xffffffffU) ||
	    c0 == 0xf1f1f1f1U || c1 == 0xf1f1f1f1U)
		return DXS_ERR_IO;

	out->cap0 = c0;
	out->cap1 = c1;
	out->prod_id = dxs_be16(cap0_be4);
	out->hw_rev = dxs_be16(cap0_be4 + 2U);
	out->fw_ver = c1;
	return DXS_OK;
}

size_t dxs_mbx_event_len(const uint8_t *frame, size_t avail)
{
	size_t total;

	if (!frame || avail < DXS_MBX_HDR_LEN)
		return 0U;
	/* Real DUSLIC XS mailbox frames carry 4-byte-aligned payload lengths. */
	if ((frame[3] & 3U) != 0U)
		return 0U;
	total = DXS_MBX_HDR_LEN + (size_t)frame[3];
	if (total > DXS_MBX_MAX_FRAME || total > avail)
		return 0U;
	return total;
}

static enum dxs_event_type dxs_map_sig_event(uint8_t sig)
{
	switch (sig) {
	case DXS_EV_SIG_ON_HOOK:
		return DXS_EV_ON_HOOK;
	case DXS_EV_SIG_OFF_HOOK:
		return DXS_EV_OFF_HOOK;
	case DXS_EV_SIG_FLASH:
		return DXS_EV_HOOK_FLASH;
	case DXS_EV_SIG_DTMF:
		return DXS_EV_DTMF;
	case DXS_EV_SIG_FAULT:
		return DXS_EV_FAULT;
	default:
		return DXS_EV_NONE;
	}
}

static uint8_t dxs_ev_tail_byte(const uint8_t *frame, size_t len, uint8_t dflt)
{
	return (len >= 8U) ? frame[7] : dflt;
}

static void dxs_decode_sdd_event(const uint8_t *frame, size_t len,
				 enum dxs_event_type *ev_out, uint8_t *code_out)
{
	uint8_t raw = dxs_ev_tail_byte(frame, len, 0U);
	uint8_t sc = (uint8_t)(raw & 0x1fU);

	if (sc == DXS_SDD_CODE_OFF_HOOK) {
		*ev_out = DXS_EV_OFF_HOOK;
		*code_out = sc;
	} else if (sc == DXS_SDD_CODE_ON_HOOK) {
		*ev_out = DXS_EV_ON_HOOK;
		*code_out = sc;
	} else if (sc == DXS_SDD_CODE_FLASH) {
		*ev_out = DXS_EV_HOOK_FLASH;
		*code_out = sc;
	} else {
		*ev_out = DXS_EV_SDD;
		*code_out = raw;
	}
}

static bool dxs_decode_sys_event(const uint8_t *frame, size_t len,
				 enum dxs_event_type *ev_out, uint8_t *code_out)
{
	uint8_t raw2 = frame[2];
	uint8_t cls = (uint8_t)(raw2 & DXS_MBX_ECMD_MASK);

	if ((raw2 & DXS_EV_CLS_MASK_HI) == DXS_EV_CLS_BOOT_READY && cls == 0U) {
		*ev_out = DXS_EV_BOOT_READY;
		*code_out = dxs_ev_tail_byte(frame, len, 0U);
		return true;
	}
	if (raw2 == DXS_EV_CLS_CAP0_RESP || raw2 == DXS_EV_CLS_CAP1_RESP) {
		*ev_out = DXS_EV_CAP_RESP;
		*code_out = frame[3];
		return true;
	}
	if (raw2 == DXS_EV_CLS_SDD) {
		dxs_decode_sdd_event(frame, len, ev_out, code_out);
		return true;
	}
	if (raw2 == DXS_EV_CLS_SYS) {
		/* Reject zero-padded / stray tail bytes (e.g. 00 00 00 01 01). */
		if (frame[0] == 0x00U || (frame[3] & 3U) != 0U || len < 8U)
			return true;
		*ev_out = DXS_EV_FAULT;
		*code_out = dxs_ev_tail_byte(frame, len, 1U);
		return true;
	}
	return false;
}

int dxs_mbx_decode_event(const uint8_t *frame, size_t len,
			 enum dxs_event_type *ev_out, uint8_t *code_out)
{
	uint8_t cls;

	if (!frame || !ev_out || !code_out || len < DXS_MBX_HDR_LEN)
		return DXS_ERR_INVAL;

	*ev_out = DXS_EV_NONE;
	*code_out = 0U;
	if (dxs_decode_sys_event(frame, len, ev_out, code_out))
		return DXS_OK;
	cls = (uint8_t)(frame[2] & DXS_MBX_ECMD_MASK);
	if (cls == DXS_EV_CLS_SIG && len >= 8U) {
		*ev_out = dxs_map_sig_event((uint8_t)(frame[7] & 0x1fU));
		*code_out = frame[6];
	}
	return DXS_OK;
}

static bool dxs_pcm_cfg_valid(const struct dxs_pcm_cfg *cfg)
{
	if (!cfg)
		return false;
	if (cfg->dcl_khz != 2048U && cfg->dcl_khz != 4096U)
		return false;
	return cfg->rx_slot <= 63U && cfg->tx_slot <= 63U;
}

int dxs_build_pcm_if_frame(const struct dxs_pcm_cfg *cfg, uint8_t tx_off,
			   uint8_t rx_off, uint8_t out[8])
{
	/* Stock 0x8041da44..0x8041db30 & 0x803f786c..0x803f789c (GR6011: c7 01 00 00). */
	if (!out || !dxs_pcm_cfg_valid(cfg) || tx_off > 7U || rx_off > 7U)
		return DXS_ERR_INVAL;
	out[0] = 0x06U;
	out[1] = 0x00U;
	out[2] = 0x00U;
	out[3] = 0x04U;
	out[4] = (uint8_t)(0xc0U | (tx_off & 0x07U));
	out[5] = (uint8_t)((cfg->tx_rising ? 0x00U : 0x40U) |
			   (cfg->rx_falling ? 0x00U : 0x20U) |
			   (rx_off & 0x07U));
	out[6] = 0x00U;
	out[7] = 0x00U;
	return DXS_OK;
}

int dxs_build_pcm_frame(uint8_t ch, const struct dxs_pcm_cfg *cfg,
			uint8_t out[8])
{
	uint8_t mode_bits;

	/* Stock 0x8041d788..0x8041d838: [06, ch, 01, 04, 0x80|coding, 0, rx_ts, tx_ts]. */
	if (!out || ch > 1U || !dxs_pcm_cfg_valid(cfg))
		return DXS_ERR_INVAL;

	if (cfg->coding == DXS_PCM_ALAW)
		mode_bits = 0x20U;
	else if (cfg->coding == DXS_PCM_ULAW)
		mode_bits = 0x30U;
	else
		mode_bits = 0x00U;	/* NB 16-bit linear (stock coding=2) */

	out[0] = 0x06U;
	out[1] = (uint8_t)(ch & 0x0fU);
	out[2] = 0x01U;
	out[3] = 0x04U;
	out[4] = (uint8_t)(0x80U | mode_bits);
	out[5] = 0x00U;
	out[6] = (uint8_t)(cfg->rx_slot & 0x7fU);
	out[7] = (uint8_t)(cfg->tx_slot & 0x7fU);
	return DXS_OK;
}

int dxs_build_pcm_loop_frame(uint8_t tx_slot, uint8_t rx_slot, bool enable,
			     uint8_t out[8])
{
	/* Stock 0x8041e078..0x8041e0a8 / 0x8041e1d0: [06, ch=0, 04, 04, 0, 0, 0, en]. */
	if (!out || tx_slot > 31U || rx_slot > 15U)
		return DXS_ERR_INVAL;
	out[0] = 0x06U;
	out[1] = 0x00U;
	out[2] = 0x04U;
	out[3] = 0x04U;
	out[4] = 0x00U;
	out[5] = 0x00U;
	out[6] = 0x00U;
	out[7] = enable ? 0x01U : 0x00U;
	return DXS_OK;
}

int dxs_build_lf_frame(uint8_t ch, enum dxs_linefeed lf, bool allow_ring,
		       uint8_t out[8])
{
	/* Stock 0x8041918c..0x804191cc / 0x804196e4: [01, ch, 07, 04, 0, opmode, 0, 0]. */
	if (!out || ch > 1U)
		return DXS_ERR_INVAL;
	if (lf == DXS_LF_RINGING && !allow_ring)
		return DXS_ERR_PERM;
	if ((unsigned int)lf > (unsigned int)DXS_LF_RINGING)
		return DXS_ERR_INVAL;

	out[0] = 0x01U;
	out[1] = (uint8_t)(ch & 0x0fU);
	out[2] = 0x07U;
	out[3] = 0x04U;
	out[4] = 0x00U;
	out[5] = dxs_lf_to_opmode(lf);
	out[6] = 0x00U;
	out[7] = 0x00U;
	return DXS_OK;
}

int dxs_build_cal_frame(uint8_t ch, bool start, uint8_t out[8])
{
	/* Stock 0x80419a98: calibration enters SDD opmode=6 via [01, ch, 07, 04, 0, 6, 0, 0]. */
	if (!out || ch > 1U)
		return DXS_ERR_INVAL;

	out[0] = 0x01U;
	out[1] = (uint8_t)(ch & 0x0fU);
	out[2] = 0x07U;
	out[3] = 0x04U;
	out[4] = 0x00U;
	out[5] = start ? DXS_OPMODE_CALIBRATE : DXS_OPMODE_POWER_DOWN;
	out[6] = 0x00U;
	out[7] = 0x00U;
	return DXS_OK;
}
