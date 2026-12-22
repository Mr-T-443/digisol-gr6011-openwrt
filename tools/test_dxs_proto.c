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
	struct mock_hw *m = ctx;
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

static int m_cal_start(void *ctx) { (void)ctx; return DXS_OK; }

static int m_cal_poll(void *ctx, bool *done, bool *fault)
{
	struct mock_hw *m = ctx;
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

static uint32_t m_now(void *ctx) { return ((struct mock_hw *)ctx)->now; }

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
	put_be32(buf + 0x18U, 16U);
	put_be32(buf + 0x20U, 8U);
	put_be32(buf + 0x28U, (uint32_t)(total - 0x2cU - 24U));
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

int main(void)
{
	struct mock_hw hw;
	struct dxs_ops ops;
	struct dxs_dev dev;
	struct dxs_fw_info fwi;
	struct dxs_bbd_info bbdi;
	struct dxs_pcm_cfg pcfg;
	uint8_t fw[128];
	uint8_t bbd[64];
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;

	memset(&hw, 0, sizeof(hw));
	hw.prod_id = 0x3201U;
	hw.hw_rev = 0x000cU;
	hw.fw_ver = 0x02000000U;
	hw.now = 0xfffffff0U; /* force uint32_t rollover */

	memset(&ops, 0, sizeof(ops));
	ops.ctx = &hw;
	ops.probe_id = m_probe_id;
	ops.load_fw = m_load_fw;
	ops.load_bbd = m_load_bbd;
	ops.cal_start = m_cal_start;
	ops.cal_poll = m_cal_poll;
	ops.set_linefeed = m_set_lf;
	ops.set_pcm = m_set_pcm;
	ops.poll_event = m_poll_ev;
	ops.now_ms = m_now;

	build_synthetic_fw(fw, sizeof(fw));
	build_synthetic_bbd(bbd, sizeof(bbd));

	assert(dxs_parse_fw_header(fw, sizeof(fw), &fwi) == DXS_OK);
	assert(fwi.magic_offset == 8U && fwi.version == 0x02010300U);
	assert(fwi.has_dxs2_trailer);
	assert(dxs_parse_fw_header(fw, sizeof(fw) - 1U, &fwi) == DXS_ERR_BADFMT);
	assert(dxs_parse_bbd_header(bbd, sizeof(bbd), &bbdi) == DXS_OK);
	assert(bbdi.magic_offset == 8U && bbdi.has_end_marker);
	assert(dxs_parse_bbd_header(bbd, 10U, &bbdi) == DXS_ERR_BADFMT);

	/* Identify must fail on 0x0000 / 0xffff */
	hw.prod_id = 0xffffU;
	assert(dxs_init(&dev, &ops) == DXS_OK);
	assert(dxs_identify(&dev) == DXS_ERR_IO);

	/* Valid identify -> no FW/BBD/DC-DC touched yet */
	hw.prod_id = 0x3201U;
	assert(dxs_identify(&dev) == DXS_OK);
	assert(hw.fw_loads == 0 && hw.bbd_loads == 0);
	assert(dev.linefeed == DXS_LF_DISABLED);

	/* Reject boot without BBD */
	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), NULL, 0U) ==
	       DXS_ERR_BADFMT);

	/* Boot + cal timeout across uint32_t rollover */
	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), bbd, sizeof(bbd)) ==
	       DXS_OK);
	hw.now += 4999U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_ERR_BUSY);
	hw.now += 1U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_ERR_TIMEOUT);
	assert(dev.phase == DXS_PH_FAULT && hw.last_lf == DXS_LF_DISABLED);
	assert(ev == DXS_EV_FAULT);

	/* Clean boot + cal success -> PCM -> ring cap -> ring-trip */
	assert(dxs_init(&dev, &ops) == DXS_OK);
	assert(dxs_identify(&dev) == DXS_OK);
	assert(dxs_boot_and_calibrate(&dev, fw, sizeof(fw), bbd, sizeof(bbd)) ==
	       DXS_OK);
	hw.cal_done = true;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.phase == DXS_PH_READY && dev.linefeed == DXS_LF_STANDBY);

	pcfg.dcl_khz = 4096U;
	pcfg.rx_slot = 4U;
	pcfg.tx_slot = 4U;
	pcfg.coding = DXS_PCM_LINEAR_16;
	pcfg.tx_rising = true;
	pcfg.rx_falling = true;
	assert(dxs_configure_pcm(&dev, &pcfg) == DXS_OK);
	pcfg.dcl_khz = 1000U;
	assert(dxs_configure_pcm(&dev, &pcfg) == DXS_ERR_INVAL);

	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 10001U) == DXS_ERR_INVAL);
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 10000U) == DXS_OK);
	hw.now += 9999U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.linefeed == DXS_LF_RINGING);
	hw.now += 1U;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.linefeed == DXS_LF_STANDBY);

	/* Off-hook blocks ring + mid-ring off-hook causes instant ring-trip */
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 5000U) == DXS_OK);
	hw.next_ev = DXS_EV_OFF_HOOK;
	assert(dxs_tick(&dev, &ev, &code) == DXS_OK);
	assert(dev.linefeed == DXS_LF_ACTIVE && !dev.ring_active);
	assert(dxs_set_linefeed(&dev, DXS_LF_RINGING, 2000U) == DXS_ERR_BUSY);

	printf("test_dxs_proto: ALL CHECKS PASSED\n");
	return 0;
}
