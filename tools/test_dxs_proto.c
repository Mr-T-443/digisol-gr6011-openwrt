// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/dxs_proto.h"

struct mock_hw {
	uint16_t prod_id;
	uint16_t hw_rev;
	uint32_t fw_ver;
	uint32_t now;
	bool cal_done;
	bool cal_fault;
	int fw_loads;
	int bbd_loads;
	int pcm_sets;
	enum dxs_linefeed last_lf;
	enum dxs_event_type next_ev;
	uint8_t next_code;
};

static int m_probe_id(void *ctx, struct dxs_chip_id *out)
{
	const struct mock_hw *m = ctx;

	out->prod_id = m->prod_id;
	out->hw_rev = m->hw_rev;
	out->fw_ver = m->fw_ver;
	return DXS_OK;
}

static int m_load_fw(void *ctx, const uint8_t *d, size_t l)
{
	struct mock_hw *m = ctx;

	(void)d;
	(void)l;
	m->fw_loads++;
	return DXS_OK;
}

static int m_load_bbd(void *ctx, const uint8_t *d, size_t l)
{
	struct mock_hw *m = ctx;

	(void)d;
	(void)l;
	m->bbd_loads++;
	return DXS_OK;
}

static int m_cal_start(void *ctx)
{
	(void)ctx;
	return DXS_OK;
}

static int m_cal_poll(void *ctx, bool *done, bool *fault)
{
	const struct mock_hw *m = ctx;

	*done = m->cal_done;
	*fault = m->cal_fault;
	return DXS_OK;
}

static int m_set_lf(void *ctx, enum dxs_linefeed lf)
{
	struct mock_hw *m = ctx;

	m->last_lf = lf;
	return DXS_OK;
}

static int m_set_pcm(void *ctx, const struct dxs_pcm_cfg *cfg)
{
	struct mock_hw *m = ctx;

	(void)cfg;
	m->pcm_sets++;
	return DXS_OK;
}

static int m_poll_ev(void *ctx, enum dxs_event_type *ev, uint8_t *code)
{
	struct mock_hw *m = ctx;

	*ev = m->next_ev;
	*code = m->next_code;
	m->next_ev = DXS_EV_NONE;
	m->next_code = 0U;
	return DXS_OK;
}

static uint32_t m_now(void *ctx)
{
	const struct mock_hw *m = ctx;

	return m->now;
}

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static void build_synthetic_fw(uint8_t *buf, size_t total)
{
	memset(buf, 0, total);
	put_be32(buf + 0x00U, 0xd0000001U);
	put_be32(buf + 0x04U, (uint32_t)(total - 0x2cU));
	memcpy(buf + 0x08U, "DXSF", 4);
	put_be32(buf + 0x0cU, 0x02010300U);
	put_be32(buf + 0x14U, 0U);
	put_be32(buf + 0x18U, 32U);
	put_be32(buf + 0x1cU, 32U);
	put_be32(buf + 0x20U, 28U);
	put_be32(buf + 0x24U, 60U);
	put_be32(buf + 0x28U, (uint32_t)(total - 0x2cU - 60U));
	memcpy(buf + total - 12U, "DXS2", 4);
}

static void build_synthetic_bbd(uint8_t *buf, size_t total)
{
	memset(buf, 0, total);
	memcpy(buf + 0x08U, "!bbdDXS!", 8);
	buf[total - 8U] = 0x55U;
	buf[total - 7U] = 0x55U;
	buf[total - 6U] = 0x33U;
	buf[total - 5U] = 0x33U;
}

static void test_fw_section_select(const struct dxs_fw_info *fwi, size_t total)
{
	size_t sec_off = 0U, sec_len = 0U;

	assert(dxs_select_fw_section(fwi, total, 1U, false,
				     &sec_off, &sec_len) == DXS_OK);
	assert(sec_off == 0x2cU && sec_len == 32U);
	assert(dxs_select_fw_section(fwi, total, 2U, true,
				     &sec_off, &sec_len) == DXS_OK);
	assert(sec_off == 0x2cU + 32U && sec_len == 4U);
	assert(dxs_select_fw_section(fwi, total, 2U, false,
				     &sec_off, &sec_len) == DXS_OK);
	assert(sec_off == 0x2cU + 60U && sec_len == 12U);
	assert(dxs_select_fw_section(fwi, total, 3U, false,
				     &sec_off, &sec_len) == DXS_ERR_BADFMT);
}

static void test_chunk_boundaries(void)
{
	struct dxs_mbx_chunk ch;
	size_t cursor = 0U, sum = 0U;
	unsigned int steps = 0U;

	while (cursor < 61U) {
		assert(dxs_mbx_chunk_next(61U, cursor, DXS_MBX_MAX_PAYLOAD,
					  &ch) == DXS_OK);
		assert(ch.len > 0U && ch.len <= 28U);
		if (!ch.is_last)
			assert((ch.len & 3U) == 0U);
		cursor += ch.len;
		sum += ch.len;
		steps++;
	}
	assert(sum == 61U && steps == 3U && ch.is_last);
	assert(dxs_mbx_chunk_next(61U, 61U, 28U, &ch) == DXS_ERR_INVAL);
	assert(dxs_mbx_chunk_next(61U, 0U, 3U, &ch) == DXS_ERR_INVAL);
}

static void test_containers_and_chunks(void)
{
	struct dxs_fw_info fwi;
	struct dxs_bbd_info bbdi;
	static uint8_t fw[140];
	static uint8_t bbd[64];

	build_synthetic_fw(fw, sizeof(fw));
	build_synthetic_bbd(bbd, sizeof(bbd));

	assert(dxs_parse_fw_header(fw, sizeof(fw), &fwi) == DXS_OK);
	assert(fwi.magic_offset == 8U && fwi.version == 0x02010300U);
	assert(fwi.sec1_off == 0U && fwi.sec1_len == 32U);
	assert(fwi.sec2_off == 32U && fwi.sec2_len == 28U);
	assert(fwi.sec3_off == 60U && fwi.sec3_len == 36U);
	assert(fwi.has_dxs2_trailer);

	test_fw_section_select(&fwi, sizeof(fw));
	assert(dxs_parse_fw_header(fw, sizeof(fw) - 1U, &fwi) == DXS_ERR_BADFMT);
	assert(dxs_parse_fw_header(fw, 10U, &fwi) == DXS_ERR_BADFMT);
	assert(dxs_parse_fw_header(fw, DXS_MAX_FW_SIZE + 1U, &fwi) ==
	       DXS_ERR_BADFMT);

	assert(dxs_parse_bbd_header(bbd, sizeof(bbd), &bbdi) == DXS_OK);
	assert(bbdi.magic_offset == 8U && bbdi.has_end_marker);
	bbd[sizeof(bbd) - 8U] = 0x00U;
	assert(dxs_parse_bbd_header(bbd, sizeof(bbd), &bbdi) == DXS_ERR_BADFMT);
	assert(dxs_parse_bbd_header(bbd, 10U, &bbdi) == DXS_ERR_BADFMT);

	test_chunk_boundaries();
}

static void test_live_v32_boot_events(void)
{
	/* Exact live v32 outbox bytes (12 B = 0x0610): 4 B + 8 B concatenated. */
	static const uint8_t stream[12] = {
		0x09U, 0x00U, 0xe0U, 0x00U,
		0x09U, 0x00U, 0x24U, 0x04U, 0x00U, 0x00U, 0x00U, 0x05U,
	};
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0xffU;
	size_t elen;

	elen = dxs_mbx_event_len(stream, sizeof(stream));
	assert(elen == 4U);
	assert(dxs_mbx_decode_event(stream, elen, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_BOOT_READY && code == 0U);

	elen = dxs_mbx_event_len(stream + 4U, sizeof(stream) - 4U);
	assert(elen == 8U);
	assert(dxs_mbx_decode_event(stream + 4U, elen, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_SDD && code == 0x05U);

	/* Truncated / oversized event returns 0 length safely. */
	assert(dxs_mbx_event_len(stream + 4U, 6U) == 0U);
	assert(dxs_mbx_event_len(stream, 3U) == 0U);
}

static void test_v37_stock_frames(void)
{
	struct dxs_pcm_cfg pcfg;
	uint8_t ev_buf[8];
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;

	memset(ev_buf, 0, sizeof(ev_buf));
	ev_buf[2] = DXS_EV_CLS_SIG;
	ev_buf[7] = DXS_EV_SIG_OFF_HOOK;
	assert(dxs_mbx_decode_event(ev_buf, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_OFF_HOOK);

	ev_buf[6] = (uint8_t)'9';
	ev_buf[7] = DXS_EV_SIG_DTMF;
	assert(dxs_mbx_decode_event(ev_buf, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_DTMF);
	assert(code == (uint8_t)'9');

	ev_buf[0] = 0x09U;
	ev_buf[2] = DXS_EV_CLS_SYS;
	ev_buf[3] = 0x04U;
	ev_buf[7] = 0x42U;
	assert(dxs_mbx_decode_event(ev_buf, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_FAULT);
	assert(code == 0x42U);

	/* Stock SDD hook events (0x01=off-hook, 0x09=on-hook, 0x0a=flash). */
	ev_buf[2] = DXS_EV_CLS_SDD;
	ev_buf[7] = DXS_SDD_CODE_OFF_HOOK;
	assert(dxs_mbx_decode_event(ev_buf, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_OFF_HOOK);
	ev_buf[7] = DXS_SDD_CODE_ON_HOOK;
	assert(dxs_mbx_decode_event(ev_buf, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_ON_HOOK);

	pcfg.dcl_khz = 2048U;
	pcfg.rx_slot = 0U;
	pcfg.tx_slot = 0U;
	pcfg.coding = DXS_PCM_LINEAR_16;
	pcfg.tx_rising = true;
	pcfg.rx_falling = true;
	assert(dxs_build_sys_cfg_frame(false, 3U, ev_buf) == DXS_OK);
	assert(ev_buf[0] == 0x06U);
	assert(ev_buf[2] == 0xe8U);
	assert(ev_buf[7] == 0x4cU);
	assert(dxs_build_pcm_if_frame(&pcfg, DXS_PCM_IF_TX_OFF_STOCK,
				      DXS_PCM_IF_RX_OFF_STOCK, ev_buf) == DXS_OK);
	assert(ev_buf[4] == 0xc7U);
	assert(ev_buf[5] == 0x01U);
	assert(dxs_build_pcm_frame(0U, &pcfg, ev_buf) == DXS_OK);
	assert(ev_buf[2] == 0x01U);
	assert(ev_buf[4] == 0x80U);
	assert(dxs_build_pcm_loop_frame(0U, 0U, true, ev_buf) == DXS_OK);
	assert(ev_buf[0] == 0x06U);
	assert(ev_buf[2] == 0x04U);
	assert(ev_buf[7] == 0x01U);
	assert(dxs_build_lf_frame(0U, DXS_LF_RINGING, false, ev_buf) == DXS_ERR_PERM);
	assert(dxs_build_lf_frame(0U, DXS_LF_DISABLED, false, ev_buf) == DXS_OK);
	assert(ev_buf[0] == 0x01U);
	assert(ev_buf[2] == 0x07U);
	assert(ev_buf[5] == 0x00U);
	assert(dxs_build_lf_frame(0U, DXS_LF_STANDBY, false, ev_buf) == DXS_OK);
	assert(ev_buf[5] == DXS_OPMODE_STANDBY);
	assert(dxs_build_lf_frame(0U, DXS_LF_ACTIVE, false, ev_buf) == DXS_OK);
	assert(ev_buf[5] == DXS_OPMODE_ACTIVE);
	assert(dxs_build_cal_frame(0U, true, ev_buf) == DXS_OK);
	assert(ev_buf[5] == DXS_OPMODE_CALIBRATE);
}

static void test_mailbox_framing_and_events(void)
{
	struct dxs_mbx_hdr h = {
		.read = true, .cmd = 0x06U, .ch = 0U,
		.mod = 0U, .ecmd = 0x02U, .len = 4U,
	};
	struct dxs_mbx_caps caps;
	uint8_t frame[32];
	const uint8_t c0[4] = { 0x32U, 0x01U, 0x00U, 0x0cU };
	const uint8_t c1[4] = { 0x02U, 0x01U, 0x03U, 0x00U };
	const uint8_t wedge[4] = { 0xf1U, 0xf1U, 0xf1U, 0xf1U };
	const uint8_t bad0[4] = { 0U, 0U, 0U, 0U };
	const uint8_t bad1[4] = { 0U, 0U, 0U, 0U };
	size_t flen = 0U;
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;

	assert(DXS_FW_CTRL_RUN == 0x0000U);
	assert(DXS_FW_CTRL_DL == 0x0003U);
	assert(DXS_ACCESS_MBX_INIT == 0x0084U);
	assert(DXS_IEN0_INIT == 0x0801U);
	assert(DXS_IEN1_INIT == 0x0300U);
	assert(dxs_word_is_wedged(0xf1f1U));
	assert(dxs_word_is_wedged(0xffffU));
	assert(!dxs_word_is_wedged(0x0610U));
	assert(dxs_mbx_outbox_bytes(0x0610U) == 12U);
	assert(dxs_mbx_inbox_free_bytes(0x0610U) == 32U);

	assert(dxs_mbx_build_hdr(&h) == DXS_MBX_HDR_CAP0_RD);
	h.ecmd = 0x03U;
	assert(dxs_mbx_build_hdr(&h) == DXS_MBX_HDR_CAP1_RD);
	h.mod = 0x07U;
	h.ecmd = 0x06U;
	h.len = 12U;
	assert(dxs_mbx_build_hdr(&h) == DXS_MBX_HDR_FW_MODE_RD);

	h.len = 29U;
	assert(dxs_mbx_pack_frame(&h, c0, frame, sizeof(frame), &flen) ==
	       DXS_ERR_INVAL);
	assert(dxs_mbx_decode_caps(c0, c1, &caps) == DXS_OK);
	assert(caps.prod_id == 0x3201U);
	assert(caps.hw_rev == 0x000cU);
	assert(caps.fw_ver == 0x02010300U);
	assert(dxs_mbx_decode_caps(bad0, bad1, &caps) == DXS_ERR_IO);
	assert(dxs_mbx_decode_caps(wedge, c1, &caps) == DXS_ERR_IO);

	{
		static const uint8_t cap0_ev[12] = {
			0x09U, 0x00U, 0xe2U, 0x08U,
			0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U
		};
		static const uint8_t cap1_ev[8] = {
			0x09U, 0x00U, 0xe3U, 0x04U, 0x02U, 0x01U, 0x03U, 0x00U
		};

		assert(dxs_mbx_event_len(cap0_ev, sizeof(cap0_ev)) == 12U);
		assert(dxs_mbx_decode_event(cap0_ev, sizeof(cap0_ev), &ev, &code) == DXS_OK);
		assert(ev == DXS_EV_CAP_RESP);
		assert(code == 8U);
		assert(dxs_mbx_event_len(cap1_ev, sizeof(cap1_ev)) == 8U);
		assert(dxs_mbx_decode_event(cap1_ev, sizeof(cap1_ev), &ev, &code) == DXS_OK);
		assert(ev == DXS_EV_CAP_RESP);
		assert(code == 4U);
	}
	test_v37_stock_frames();
}

static void init_mock_ops(struct mock_hw *hw, struct dxs_ops *ops)
{
	memset(hw, 0, sizeof(*hw));
	hw->prod_id = 0x3201U;
	hw->hw_rev = 0x000cU;
	hw->fw_ver = 0x02000000U;
	hw->now = 0xfffffff0U;

	memset(ops, 0, sizeof(*ops));
	ops->ctx = hw;
	ops->probe_id = m_probe_id;
	ops->load_fw = m_load_fw;
	ops->load_bbd = m_load_bbd;
	ops->cal_start = m_cal_start;
	ops->cal_poll = m_cal_poll;
	ops->set_linefeed = m_set_lf;
	ops->set_pcm = m_set_pcm;
	ops->poll_event = m_poll_ev;
	ops->now_ms = m_now;
}

static void test_lifecycle_and_safety(void)
{
	static struct mock_hw hw;
	static struct dxs_ops ops;
	static struct dxs_dev dev;
	struct dxs_pcm_cfg pcfg;
	static uint8_t fw[140];
	static uint8_t bbd[64];
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;

	init_mock_ops(&hw, &ops);
	build_synthetic_fw(fw, sizeof(fw));
	build_synthetic_bbd(bbd, sizeof(bbd));

	hw.prod_id = 0xffffU;
	assert(dxs_init(&dev, &ops) == DXS_OK);
	assert(dxs_identify(&dev) == DXS_ERR_IO);
	hw.prod_id = 0xf1f1U;
	assert(dxs_identify(&dev) == DXS_ERR_IO);

	hw.prod_id = 0x3201U;
	assert(dxs_identify(&dev) == DXS_OK);
	assert(hw.fw_loads == 0 && hw.bbd_loads == 0);
	assert(dev.linefeed == DXS_LF_DISABLED);
	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), NULL, 0U) ==
	       DXS_ERR_BADFMT);

	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), bbd, sizeof(bbd)) ==
	       DXS_OK);
	hw.now += 4999U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_ERR_BUSY);
	hw.now += 1U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_ERR_TIMEOUT);
	assert(dev.phase == DXS_PH_FAULT && hw.last_lf == DXS_LF_DISABLED);
	assert(ev == DXS_EV_FAULT);
	assert(dxs_set_linefeed(&dev, DXS_LF_STANDBY, 0U) == DXS_ERR_STATE);
	assert(dxs_recover(&dev) == DXS_OK && dev.phase == DXS_PH_UNINIT);

	assert(dxs_identify(&dev) == DXS_OK);
	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), bbd, sizeof(bbd)) ==
	       DXS_OK);
	hw.cal_done = true;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.phase == DXS_PH_READY && dev.linefeed == DXS_LF_STANDBY);

	pcfg.dcl_khz = 4096U;
	pcfg.rx_slot = 0U;
	pcfg.tx_slot = 0U;
	pcfg.coding = DXS_PCM_LINEAR_16;
	pcfg.tx_rising = true;
	pcfg.rx_falling = true;
	assert(dxs_configure_pcm(&dev, &pcfg) == DXS_OK);
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 10001U) == DXS_ERR_INVAL);
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 10000U) == DXS_OK);
	hw.now += 10000U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.linefeed == DXS_LF_STANDBY);

	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 5000U) == DXS_OK);
	hw.next_ev = DXS_EV_OFF_HOOK;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.linefeed == DXS_LF_ACTIVE && !dev.ring_active);
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 2000U) == DXS_ERR_BUSY);
}

static void test_v36_coeff_tlv(const uint8_t *bbd,
			       const struct dxs_bbd_tlv *tlv, bool is_ext)
{
	uint8_t f32[DXS_MBX_MAX_FRAME];
	uint16_t hw_cur = 0U;
	size_t flen = 0U;
	unsigned int pkts = 0U;

	if (is_ext) {
		assert(dxs_bbd_coeff_next(bbd + tlv->val_offset, tlv->len,
					  true, &hw_cur, f32, &flen) == DXS_OK);
		assert(flen > 4U && (f32[4] & 0x80U) == 0x80U);
		return;
	}
	for (;;) {
		assert(dxs_bbd_coeff_next(bbd + tlv->val_offset, tlv->len,
					  false, &hw_cur, f32, &flen) == DXS_OK);
		if (flen == 0U)
			break;
		assert(f32[0] == 0x01U && f32[2] == 0x0dU && (f32[4] & 0x80U) == 0U);
		pkts++;
	}
	assert(hw_cur == 184U && pkts >= 14U);
}

static void test_v36_fixed_1003_1005(const uint8_t *p, uint32_t len,
				     uint16_t tag, const uint8_t cur24[24])
{
	uint8_t f24[24];

	if (tag == 0x1003U) {
		assert(dxs_bbd_build_1003(p, len, f24) == DXS_OK);
		assert(f24[2] == 0x05U && f24[3] == 0x14U);
		assert(f24[20] == 0x00U && f24[21] == 0x00U);
		return;
	}
	assert(dxs_bbd_merge_1005(p, len, 4U, cur24, f24) == DXS_OK);
	assert(f24[2] == 0x04U && f24[3] == 0x14U);
	assert((f24[4] & 0xf0U) == 0xf0U && (f24[5] & 0x0fU) == 0x0fU);
	assert(f24[18] == 0xffU && f24[19] == 0xffU);
}

static void test_v36_fixed_tlv(const uint8_t *bbd,
			       const struct dxs_bbd_tlv *tlv)
{
	static const uint8_t cur24[24] = {
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
	};
	static const uint8_t cur12[12] = {
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
	};
	uint8_t f12[12];
	const uint8_t *p = bbd + tlv->val_offset;

	if (tlv->tag == 0x1003U || tlv->tag == 0x1005U) {
		test_v36_fixed_1003_1005(p, tlv->len, tlv->tag, cur24);
		return;
	}
	if (tlv->tag == 0x1009U) {
		assert(dxs_bbd_merge_1009(p, tlv->len, cur12, f12) == DXS_OK);
		assert(f12[2] == 0x0cU && f12[3] == 0x08U);
		assert((f12[5] & 0x08U) == 0x08U);
		return;
	}
	assert(dxs_bbd_build_1008(p, tlv->len, f12) == DXS_OK);
	assert(f12[2] == 0x06U && f12[3] == 0x08U);
}

static void test_v36_one_tlv(const uint8_t *bbd, const struct dxs_bbd_tlv *tlv)
{
	if (tlv->tag == 0x1001U || tlv->tag == 0x1020U)
		test_v36_coeff_tlv(bbd, tlv, tlv->tag == 0x1020U);
	else
		test_v36_fixed_tlv(bbd, tlv);
}

static void test_v36_bbd6_and_events(void)
{
	static const uint8_t live_v34_e2[12] = {
		0x09U, 0x00U, 0xe2U, 0x08U,
		0x00U, 0x00U, 0x00U, 0x01U, 0x80U, 0x81U, 0x00U, 0x00U
	};
	static const uint8_t stray_tail[5] = { 0x00U, 0x00U, 0x00U, 0x01U, 0x01U };
	static const uint16_t tags[6] = {
		0x1001U, 0x1020U, 0x1003U, 0x1005U, 0x1009U, 0x1008U
	};
	static const uint16_t w1s[6] = { 1U, 1U, 2U, 4U, 1U, 2U };
	static const uint32_t lens[6] = {
		0x174U, 0x00aU, 0x014U, 0x014U, 0x008U, 0x008U
	};
	static uint8_t bbd6[0x202];
	struct dxs_bbd_info bi;
	struct dxs_bbd_tlv tlv;
	size_t cur, next = 0U, i;
	enum dxs_event_type ev3 = DXS_EV_NONE;
	uint8_t code3 = 0U, ch_en[8], lp[8];

	assert(dxs_mbx_event_len(live_v34_e2, sizeof(live_v34_e2)) == 12U);
	assert(dxs_mbx_decode_event(live_v34_e2, sizeof(live_v34_e2), &ev3, &code3) == DXS_OK);
	assert(ev3 == DXS_EV_CAP_RESP && code3 == 8U);
	assert(dxs_mbx_event_len(stray_tail, sizeof(stray_tail)) == 0U);
	assert(dxs_mbx_decode_event(stray_tail, sizeof(stray_tail), &ev3, &code3) == DXS_OK);
	assert(ev3 == DXS_EV_NONE);

	memset(bbd6, 0, sizeof(bbd6));
	memcpy(bbd6 + 0x08U, "!bbdDXS!", 8);
	cur = 0x14U;
	for (i = 0U; i < 6U; i++) {
		bbd6[cur + 0U] = (uint8_t)(tags[i] >> 8);
		bbd6[cur + 1U] = (uint8_t)tags[i];
		bbd6[cur + 2U] = (uint8_t)(w1s[i] >> 8);
		bbd6[cur + 3U] = (uint8_t)w1s[i];
		put_be32(bbd6 + cur + 4U, lens[i]);
		cur += 8U + (size_t)lens[i];
	}
	assert(cur == 0x1faU);
	put_be32(bbd6 + cur, 0x55553333U);
	assert(dxs_parse_bbd_header(bbd6, sizeof(bbd6), &bi) == DXS_OK);
	assert(bi.magic_offset == 0x08U && bi.body_offset == 0x14U);

	cur = bi.body_offset;
	for (i = 0U; i < 6U; i++) {
		assert(dxs_bbd_iter_next(bbd6, sizeof(bbd6), cur, &tlv, &next) == DXS_OK);
		assert(tlv.tag == tags[i] && tlv.w1 == w1s[i] && tlv.len == lens[i]);
		test_v36_one_tlv(bbd6, &tlv);
		cur = next;
	}
	assert(cur == 0x1faU);
	assert(dxs_bbd_iter_next(bbd6, sizeof(bbd6), cur, &tlv, &next) == DXS_OK);
	assert(next == sizeof(bbd6));
	assert(dxs_bbd_iter_next(bbd6, 0x20U, 0x14U, &tlv, &next) == DXS_ERR_BADFMT);
	assert(dxs_build_pcm_ch_frame(0U, true, ch_en) == DXS_OK);
	assert(ch_en[0] == 0x06U);
	assert(ch_en[2] == 0x01U);
	assert(ch_en[4] == 0x80U);
	assert(dxs_build_pcm_loop_frame(2U, 4U, true, lp) == DXS_OK);
	assert(lp[0] == 0x06U);
	assert(lp[1] == 0x00U);
	assert(lp[2] == 0x04U);
	assert(lp[7] == 1U);
}

static void test_1008_embedded_marker(void)
{
	uint8_t buf[24] = { 0 };
	struct dxs_bbd_tlv tlv;
	size_t next = 0U;

	buf[0] = 0x10U; buf[1] = 0x08U; buf[2] = 0x00U; buf[3] = 0x02U;
	buf[7] = 0x08U;
	buf[8] = 0x55U; buf[9] = 0x55U; buf[10] = 0x33U; buf[11] = 0x33U;
	assert(dxs_bbd_iter_next(buf, sizeof(buf), 0U, &tlv, &next) == DXS_OK);
	assert(tlv.tag == 0x1008U && tlv.val_offset == 8U && tlv.len == 8U && next == 16U);
}

static void test_v42_ring_and_sdd(void)
{
	uint8_t rf[8];
	static const uint8_t c0[4] = { 0x00U, 0x00U, 0x00U, 0x01U };
	static const uint8_t c1[4] = { 0x80U, 0x81U, 0x00U, 0x00U };
	struct dxs_mbx_caps caps;

	assert(DXS_RING_SAFE_BURST_MS == 2500U);
	assert(dxs_build_lf_frame(0U, DXS_LF_RINGING, false, rf) == DXS_ERR_PERM);
	assert(dxs_build_lf_frame(0U, DXS_LF_RINGING, true, rf) == DXS_OK);
	assert(rf[0] == 0x01U && rf[1] == 0x00U && rf[2] == 0x07U && rf[3] == 0x04U);
	assert(rf[4] == 0x00U && rf[5] == DXS_OPMODE_RING && rf[6] == 0x00U && rf[7] == 0x00U);
	assert(strcmp(dxs_sdd_code_name(DXS_SDD_CODE_EVENT_11), "sdd-11") == 0);
	assert(dxs_mbx_decode_caps(c0, c1, &caps) == DXS_OK);
	assert(caps.cap0 == 0x00000001U && caps.cap1 == 0x80810000U);
}

int main(void)
{
	test_1008_embedded_marker();
	test_containers_and_chunks();
	test_live_v32_boot_events();
	test_mailbox_framing_and_events();
	test_lifecycle_and_safety();
	test_v36_bbd6_and_events();
	test_v42_ring_and_sdd();
	printf("test_dxs_proto: ALL CHECKS PASSED\n");
	return 0;
}
