// SPDX-License-Identifier: GPL-2.0-only
/*
 * Clean-room MaxLinear DUSLIC XS (PEF32001, IBB12) container validation and
 * safe bring-up controller (identify -> fw -> BBD -> cal -> PCM -> linefeed).
 */

#include "dxs_proto.h"

#include <string.h>

#define DXS_FW_HDR_MIN_SIZE	0x24U
#define DXS_FW_WRAP_OFFSET	0x08U
#define DXS_FW_WRAP_HDR_END	0x2cU
#define DXS_FW_MAGIC_LEN	4U
#define DXS_FW_TRAILER_SIZE	12U

#define DXS_BBD_WRAP_OFFSET	0x08U
#define DXS_BBD_MAGIC_LEN	8U
#define DXS_BBD_END_LEN		4U

static uint32_t dxs_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) |
	       ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) |
	       (uint32_t)p[3];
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
	out->sec1_len = dxs_be32(buf + base + 0x10U);
	out->sec2_len = dxs_be32(buf + base + 0x18U);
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
	out->body_offset = base + DXS_BBD_MAGIC_LEN;
	out->body_len = len - out->body_offset;
	out->has_end_marker =
		dxs_has_bbd_end_marker(buf, out->body_offset, len);
	return out->has_end_marker ? DXS_OK : DXS_ERR_BADFMT;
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

	if (id.prod_id == 0U || id.prod_id == 0xffffU)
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

int dxs_boot_and_calibrate(struct dxs_dev *dev,
			   const uint8_t *fw, size_t fw_len,
			   const uint8_t *bbd, size_t bbd_len)
{
	struct dxs_fw_info fw_info;
	struct dxs_bbd_info bbd_info;
	int ret;

	if (!dev || !dev->ops || dev->phase != DXS_PH_IDENTIFIED)
		return DXS_ERR_STATE;

	/* IBB12 BBD is mandatory before DC/DC start. */
	ret = dxs_parse_bbd_header(bbd, bbd_len, &bbd_info);
	if (ret != DXS_OK)
		return ret;

	/* PRAM patch (fw_dxs) is optional; validate strictly if supplied. */
	if (fw && fw_len > 0U) {
		ret = dxs_parse_fw_header(fw, fw_len, &fw_info);
		if (ret != DXS_OK)
			return ret;
		if (!dev->ops->load_fw)
			return DXS_ERR_INVAL;
		ret = dev->ops->load_fw(dev->ops->ctx, fw, fw_len);
		if (ret != DXS_OK)
			return ret;
	}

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
	int ret = DXS_OK;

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
