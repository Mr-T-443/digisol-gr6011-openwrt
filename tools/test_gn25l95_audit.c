// SPDX-License-Identifier: GPL-2.0-only
/*
 * Deterministic host safety audit harness for Semtech GN25L95 optical frontend:
 *   - SFF-8472 DDM conversions (signed negative temp, 0/max/corrupt, uW -> dBm,
 *     a2_show negative sub-degree formatting, oamd drv_optics round-trip clamp)
 *   - 100,000-iteration calibration length, offset, bounds & fault-injection fuzz
 *   - Fail-closed I2C / eectl==0xff / PERSIST_OFF / stale-refused / tx_bias /
 *     level_set / laser=0 default invariant verification
 */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GN25L95_A2			0x100U
#define GN25L95_A2_DDM			0x60U
#define GN25L95_A2_WORD(ddm)		(GN25L95_A2_DDM + 2U * (ddm))
#define GN25L95_A2_SOFT_TX_DIS		0x6eU
#define GN25L95_A2_PASSWORD		0x7bU
#define GN25L95_A2_PAGE			0x7fU

#define GN25L95_TBL2_ER_CTRL		0xa5U
#define GN25L95_TBL2_ER_CTRL_AUTO	0x01U
#define GN25L95_TBL2_APCSET		0xa8U
#define GN25L95_TBL2_PERSIST		0xc7U
#define GN25L95_TBL2_PERSIST_OFF	0x03U

#define GN25L95_LEVEL_MODES		3U
#define GN25L95_LEVEL_BIAS_MAX		(40000U / 2U)

#define GN25L95_CAL_SIZE		0x400U
#define GN25L95_BIN_A2_LO		0x100U
#define GN25L95_BIN_TBL0		0x180U
#define GN25L95_BIN_TBL2		0x200U
#define GN25L95_BIN_LUT4		0x280U
#define GN25L95_BIN_LUT5		0x300U
#define GN25L95_BIN_LUT6		0x380U

#define FUZZ_ITERS			100000U

enum gn25l95_ddm {
	GN25L95_TEMP = 0,
	GN25L95_VCC = 1,
	GN25L95_BIAS = 2,
	GN25L95_TX = 3,
	GN25L95_RX = 4,
};

/* Exact replica of Linux kernel DIV_ROUND_CLOSEST for signed 32-bit values. */
static int32_t div_round_closest_i32(int32_t x, int32_t d)
{
	if (x >= 0)
		return (x + d / 2) / d;
	return (x - d / 2) / d;
}

static int32_t ddm_temp_mc(uint16_t raw)
{
	int32_t s = (int32_t)(int16_t)raw;

	return div_round_closest_i32(s * 1000, 256);
}

static int32_t ddm_vcc_mv(uint16_t raw)
{
	return div_round_closest_i32((int32_t)raw, 10);
}

static int32_t ddm_bias_ma(uint16_t raw)
{
	return div_round_closest_i32((int32_t)raw, 500);
}

static int32_t ddm_power_uw(uint16_t raw)
{
	return div_round_closest_i32((int32_t)raw, 10);
}

static uint16_t clamp_u16_i64(int64_t v)
{
	if (v < 0)
		return 0U;
	if (v > 65535)
		return 65535U;
	return (uint16_t)v;
}

/* Matches pon-track pt_uw_to_dbm_x10: integer-only, -999 sentinel for <= 0. */
static const int16_t log16_x100[17] = {
	0, 26, 51, 75, 97, 118, 138, 158, 176, 194, 211, 227, 243, 258, 273, 287, 301
};

static int uw_to_dbm_x10(int32_t uw)
{
	int64_t val = uw;
	int exp10 = -3;
	int rem, base, frac, dbm_x100;

	if (uw <= 0)
		return -999;
	while (val < 100000) {
		val *= 10;
		exp10--;
	}
	while (val >= 1000000) {
		val /= 10;
		exp10++;
	}
	exp10 += 5;
	dbm_x100 = exp10 * 1000;
	while (val >= 200000) {
		val /= 2;
		dbm_x100 += 301;
	}
	rem = (int)(val - 100000);
	base = rem / 6250;
	if (base > 15)
		base = 15;
	frac = rem - base * 6250;
	dbm_x100 += log16_x100[base] +
		    ((log16_x100[base + 1] - log16_x100[base]) * frac) / 6250;
	return dbm_x100 >= 0 ? (dbm_x100 + 5) / 10 : (dbm_x100 - 5) / 10;
}

static void format_a2_temp(uint16_t raw, char *out, size_t n)
{
	int32_t mdeg = ddm_temp_mc(raw);
	int32_t mag = mdeg < 0 ? -mdeg : mdeg;

	snprintf(out, n, "%s%d.%03d C", mdeg < 0 ? "-" : "", mag / 1000, mag % 1000);
}

/* Mock GN25L95 register space and driver state mirroring gn25l95.c. */
struct mock_gn {
	uint8_t a0[256];
	uint8_t a2_lo[128];
	uint8_t tbl[8][128];
	bool tx_disable_asserted;
	bool refused;
	bool told_refused;
	uint8_t apcset0;
	bool ref;
	uint8_t mode;
	uint16_t p0;
	uint8_t apcset[GN25L95_LEVEL_MODES];
	bool t2_open;
	uint8_t t2_eectl;
	uint8_t t2_tabsel;

	/* Fault injection & telemetry */
	bool bus_float_ff;
	bool bus_ro_eperm;
	int fail_read_at;
	int fail_write_at;
	int read_ops;
	int write_ops;
	int t2_writes;
	uint8_t first_t2_reg;
	bool saw_soft_tx_dis_write;
	bool apc_tracks_tx;
	uint16_t tx_per_apc;
};

static void mock_probe_init(struct mock_gn *gn)
{
	memset(gn, 0, sizeof(*gn));
	/* Hard TX_DISABLE asserted at probe (laser=0 default invariant). */
	gn->tx_disable_asserted = true;
	gn->fail_read_at = -1;
	gn->fail_write_at = -1;
	gn->tbl[2][GN25L95_TBL2_PERSIST - 0x80U] = GN25L95_TBL2_PERSIST_OFF;
	gn->tbl[2][GN25L95_TBL2_ER_CTRL - 0x80U] = 0xe3U;
	gn->tbl[2][GN25L95_TBL2_APCSET - 0x80U] = 0x80U;
}

static int mock_addr(uint32_t reg, uint16_t *addr, uint8_t *sub)
{
	if (reg >= 0x200U)
		return -EINVAL;
	*addr = (uint16_t)(0x50U + (reg >> 8));
	*sub = (uint8_t)(reg & 0xffU);
	return 0;
}

static uint8_t *mock_reg_ptr(struct mock_gn *gn, uint16_t addr, uint8_t sub)
{
	if (addr == 0x50U)
		return &gn->a0[sub];
	if (sub < 0x80U)
		return &gn->a2_lo[sub];
	return &gn->tbl[gn->a2_lo[GN25L95_A2_PAGE] & 0x07U][sub - 0x80U];
}

static int mock_read(struct mock_gn *gn, uint32_t reg, uint8_t *val)
{
	uint16_t addr;
	uint8_t sub;
	int err = mock_addr(reg, &addr, &sub);

	if (err)
		return err;
	if (gn->fail_read_at >= 0 && gn->read_ops == gn->fail_read_at) {
		gn->read_ops++;
		return -EIO;
	}
	gn->read_ops++;
	if (gn->bus_float_ff) {
		*val = 0xffU;
		return 0;
	}
	*val = *mock_reg_ptr(gn, addr, sub);
	return 0;
}

static void mock_sync_apc_tx(struct mock_gn *gn, uint8_t val)
{
	uint32_t tx = (uint32_t)val * (uint32_t)gn->tx_per_apc;
	uint16_t tx16 = tx > 65534U ? 65534U : (uint16_t)tx;

	gn->a2_lo[GN25L95_A2_WORD(GN25L95_TX)] = (uint8_t)(tx16 >> 8);
	gn->a2_lo[GN25L95_A2_WORD(GN25L95_TX) + 1U] = (uint8_t)(tx16 & 0xffU);
}

static void mock_record_write(struct mock_gn *gn, uint16_t addr, uint8_t sub,
			      uint8_t val)
{
	if (addr == 0x51U && sub == GN25L95_A2_SOFT_TX_DIS)
		gn->saw_soft_tx_dis_write = true;
	if (addr == 0x51U && sub >= 0x80U && gn->a2_lo[GN25L95_A2_PAGE] == 0x02U) {
		if (gn->t2_writes == 0)
			gn->first_t2_reg = sub;
		gn->t2_writes++;
		if (sub == GN25L95_TBL2_APCSET && gn->apc_tracks_tx)
			mock_sync_apc_tx(gn, val);
	}
}

static int mock_write(struct mock_gn *gn, uint32_t reg, uint8_t val)
{
	uint16_t addr;
	uint8_t sub;
	int err = mock_addr(reg, &addr, &sub);

	if (err)
		return err;
	if (gn->bus_ro_eperm) {
		gn->refused = true;
		return -EPERM;
	}
	if (gn->fail_write_at >= 0 && gn->write_ops == gn->fail_write_at) {
		gn->write_ops++;
		gn->refused = false;
		return -EIO;
	}
	gn->write_ops++;
	gn->refused = false;
	*mock_reg_ptr(gn, addr, sub) = val;
	mock_record_write(gn, addr, sub, val);
	return 0;
}

static int mock_write_changed(struct mock_gn *gn, uint32_t reg, uint8_t val)
{
	uint8_t now = 0;
	int err = mock_read(gn, reg, &now);

	if (err || now == val)
		return err;
	return mock_write(gn, reg, val);
}

static int mock_a2_word(struct mock_gn *gn, unsigned int a2, uint16_t *val)
{
	uint8_t hi = 0, lo = 0;
	int err;

	if (a2 > 0xfeU)
		return -EINVAL;
	err = mock_read(gn, GN25L95_A2 + a2, &hi);
	if (err)
		return err;
	err = mock_read(gn, GN25L95_A2 + a2 + 1U, &lo);
	if (err)
		return err;
	*val = (uint16_t)(((uint16_t)hi << 8) | lo);
	return 0;
}

static void mock_set_ddm_word(struct mock_gn *gn, enum gn25l95_ddm ddm,
			      uint16_t v)
{
	unsigned int off = GN25L95_A2_WORD((unsigned int)ddm);

	gn->a2_lo[off] = (uint8_t)(v >> 8);
	gn->a2_lo[off + 1U] = (uint8_t)(v & 0xffU);
}

static int mock_check_eectl(uint8_t eectl)
{
	if (eectl == 0xffU)
		return -EIO;
	if ((eectl & GN25L95_TBL2_PERSIST_OFF) != GN25L95_TBL2_PERSIST_OFF)
		return -EPERM;
	return 0;
}

static int mock_t2_show(struct mock_gn *gn)
{
	uint8_t eectl = 0;
	int err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x02U);

	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST, &eectl);
	if (!err)
		err = mock_check_eectl(eectl);
	return err;
}

static void mock_t2_hide(struct mock_gn *gn, uint8_t tabsel)
{
	(void)mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, tabsel);
}

static int mock_tx_bias(struct mock_gn *gn, uint16_t *tx, uint16_t *bias)
{
	int err = mock_a2_word(gn, GN25L95_A2_WORD(GN25L95_TX), tx);

	if (err)
		return err;
	return mock_a2_word(gn, GN25L95_A2_WORD(GN25L95_BIAS), bias);
}

static bool mock_tx_bias_valid(uint16_t tx, uint16_t bias)
{
	return tx != 0U && tx != UINT16_MAX && bias <= GN25L95_LEVEL_BIAS_MAX;
}

static bool mock_target_reached(uint16_t tx, uint16_t target, int step)
{
	return step < 0 ? tx <= target : tx >= target;
}

static int mock_level_target(struct mock_gn *gn, unsigned int mode,
			     uint16_t tx, uint16_t bias, uint16_t *target)
{
	if (!gn->mode) {
		if (!tx)
			return -ENODATA;
		if (!mock_tx_bias_valid(tx, bias))
			return -ERANGE;
		gn->p0 = tx;
	}
	if (!gn->p0)
		return -ENODATA;
	*target = (uint16_t)(gn->p0 >> mode);
	return *target ? 0 : -ERANGE;
}

static int mock_level_search(struct mock_gn *gn, unsigned int mode, uint8_t cur,
			     uint16_t tx, uint16_t bias, uint16_t target)
{
	const uint32_t apc_reg = GN25L95_A2 + GN25L95_TBL2_APCSET;
	int apc = cur;
	int step = tx > target ? -1 : 1;
	int i, err;

	for (i = 0; i <= 255; i++) {
		if (!mock_tx_bias_valid(tx, bias))
			return -ERANGE;
		if (mock_target_reached(tx, target, step)) {
			gn->apcset[mode] = (uint8_t)apc;
			return 0;
		}
		apc += step;
		if (apc < 0 || apc > (int)gn->apcset0)
			return -ERANGE;
		err = mock_write(gn, apc_reg, (uint8_t)apc);
		if (!err)
			err = mock_tx_bias(gn, &tx, &bias);
		if (err)
			return err;
	}
	return -ERANGE;
}

static int mock_level_set(struct mock_gn *gn, unsigned int mode, bool measure)
{
	const uint32_t apc_reg = GN25L95_A2 + GN25L95_TBL2_APCSET;
	uint16_t tx = 0, bias = 0, target = 0;
	uint8_t cur = 0;
	int err;

	if (!mode)
		return mock_write(gn, apc_reg, gn->apcset0);
	if (!measure)
		return gn->apcset[mode] ?
		       mock_write(gn, apc_reg, gn->apcset[mode]) : -ENODATA;
	err = mock_read(gn, apc_reg, &cur);
	if (!err)
		err = mock_tx_bias(gn, &tx, &bias);
	if (err)
		return err;
	err = mock_level_target(gn, mode, tx, bias, &target);
	if (err)
		return err;
	return mock_level_search(gn, mode, cur, tx, bias, target);
}

static int mock_apply_level(struct mock_gn *gn, unsigned int mode, bool measure)
{
	uint8_t tabsel = 0;
	int err = mock_read(gn, GN25L95_A2 + GN25L95_A2_PAGE, &tabsel);

	if (err)
		return err;
	err = mock_t2_show(gn);
	if (!err) {
		err = mock_level_set(gn, mode, measure);
		if (!err)
			gn->mode = (uint8_t)mode;
		else if (mock_level_set(gn, 0U, false))
			gn->mode = UINT8_MAX;
		else
			gn->mode = 0U;
	}
	mock_t2_hide(gn, tabsel);
	return err;
}

static int mock_check_level_args(const struct mock_gn *gn, unsigned int mode,
				 bool measure)
{
	if (!gn->ref || mode >= GN25L95_LEVEL_MODES)
		return -EOPNOTSUPP;
	if (!measure && mode && !gn->apcset[mode])
		return -ENODATA;
	return 0;
}

static int mock_set_power_level(struct mock_gn *gn, unsigned int mode,
				bool measure, unsigned int *now, int *meas_err)
{
	uint16_t tx = 0, bias = 0;
	int err;

	*meas_err = -ENODATA;
	if (mode == gn->mode) {
		*now = mode;
		return 0;
	}
	*now = gn->mode < GN25L95_LEVEL_MODES ? gn->mode : 0U;
	err = mock_check_level_args(gn, mode, measure);
	if (err)
		return err;
	err = mock_apply_level(gn, mode, measure);
	if (!err && measure)
		*meas_err = mock_tx_bias(gn, &tx, &bias);
	*now = gn->mode < GN25L95_LEVEL_MODES ? gn->mode : 0U;
	return err;
}

static int mock_factory_apply(struct mock_gn *gn, uint8_t er, uint8_t apc)
{
	const uint32_t er_reg = GN25L95_A2 + GN25L95_TBL2_ER_CTRL;
	const uint32_t apc_reg = GN25L95_A2 + GN25L95_TBL2_APCSET;
	uint8_t apc0 = gn->ref ? gn->apcset0 : apc;
	uint8_t rb_er = 0, rb_apc = 0;
	int err;

	err = mock_write(gn, apc_reg, apc0);
	if (!err)
		err = mock_write(gn, er_reg, (uint8_t)(er | GN25L95_TBL2_ER_CTRL_AUTO));
	if (!err)
		err = mock_read(gn, er_reg, &rb_er);
	if (!err)
		err = mock_read(gn, apc_reg, &rb_apc);
	if (err)
		return err;
	if (!(rb_er & GN25L95_TBL2_ER_CTRL_AUTO) || rb_apc != apc0)
		return -EIO;
	gn->apcset0 = apc0;
	gn->ref = true;
	gn->mode = 0U;
	return 0;
}

static int mock_factory(struct mock_gn *gn)
{
	uint8_t tabsel = 0, eectl = 0, er = 0, apc = 0;
	int err = mock_read(gn, GN25L95_A2 + GN25L95_A2_PAGE, &tabsel);

	if (err)
		return err;
	err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x02U);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST, &eectl);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_ER_CTRL, &er);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_APCSET, &apc);
	if (!err)
		err = mock_check_eectl(eectl);
	if (!err)
		err = mock_factory_apply(gn, er, apc);
	mock_t2_hide(gn, tabsel);
	return err;
}

static int mock_start(struct mock_gn *gn)
{
	int err;

	gn->refused = false;
	err = mock_factory(gn);
	if (err == -EPERM && gn->refused) {
		gn->told_refused = true;
		return 0;
	}
	return err;
}

static int mock_t2_unlock(struct mock_gn *gn)
{
	int err = 0;
	unsigned int i;

	for (i = 0; i < 4U && !err; i++)
		err = mock_write(gn, GN25L95_A2 + GN25L95_A2_PASSWORD + i, 0xffU);
	if (!err)
		err = mock_write(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x02U);
	return err;
}

static int mock_t2_open(struct mock_gn *gn)
{
	uint8_t tabsel = 0, eectl = 0;
	int err;

	if (gn->t2_open)
		return -EBUSY;
	err = mock_read(gn, GN25L95_A2 + GN25L95_A2_PAGE, &tabsel);
	if (err)
		return err;
	err = mock_t2_unlock(gn);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST, &eectl);
	if (!err && eectl == 0xffU)
		err = -EIO;
	if (!err)
		err = mock_write(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST,
				 (uint8_t)(eectl & ~GN25L95_TBL2_PERSIST_OFF));
	if (err) {
		(void)mock_write(gn, GN25L95_A2 + GN25L95_A2_PAGE, tabsel);
		return err;
	}
	gn->t2_tabsel = tabsel;
	gn->t2_eectl = eectl;
	gn->t2_open = true;
	return 0;
}

static bool mock_cal_valid(const uint8_t *buf, size_t len)
{
	uint8_t c7;

	if (!buf || len != GN25L95_CAL_SIZE)
		return false;
	c7 = buf[GN25L95_BIN_TBL2 + (GN25L95_TBL2_PERSIST - 0x80U)];
	return mock_check_eectl(c7) == 0;
}

static int mock_write_table(struct mock_gn *gn, uint8_t page, const uint8_t *src)
{
	unsigned int i;
	int err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, page);

	for (i = 0; i < 0x80U && !err; i++)
		err = mock_write(gn, GN25L95_A2 + 0x80U + i, src[i]);
	return err;
}

static int mock_init_t2(struct mock_gn *gn, const uint8_t *tbl2)
{
	unsigned int i;
	int err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x02U);

	if (!err)
		err = mock_write(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST,
				 tbl2[GN25L95_TBL2_PERSIST - 0x80U]);
	for (i = 0; i < 0x80U && !err; i++) {
		if (0x80U + i == GN25L95_TBL2_PERSIST)
			continue;
		err = mock_write(gn, GN25L95_A2 + 0x80U + i, tbl2[i]);
	}
	return err;
}

static int mock_init_a2_lo(struct mock_gn *gn, const uint8_t *a2_lo)
{
	static const uint8_t extra[4] = { 0x6fU, 0x72U, 0x78U, 0x79U };
	unsigned int i;
	int err = 0;

	for (i = 0; i <= 0x4fU && !err; i++)
		err = mock_write(gn, GN25L95_A2 + i, a2_lo[i]);
	for (i = 0; i < 4U && !err; i++)
		err = mock_write(gn, GN25L95_A2 + extra[i], a2_lo[extra[i]]);
	return err;
}

static int mock_init_t1(struct mock_gn *gn, const uint8_t *tbl0)
{
	uint8_t val = 0;
	int err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x01U);

	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xf8U, tbl0[0x78U]);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + 0xf9U, &val);
	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xf9U, (uint8_t)(val | 0xc0U));
	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xfcU, tbl0[0x7cU]);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + 0xfdU, &val);
	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xfdU, (uint8_t)(val | 0xc0U));
	return err;
}

static int mock_init_finish(struct mock_gn *gn, uint8_t *b1, uint8_t *b7,
			    uint8_t *c7)
{
	unsigned int i;
	uint8_t val = 0;
	int err = mock_write_changed(gn, GN25L95_A2 + GN25L95_A2_PAGE, 0x02U);

	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xa0U, 0x6aU);
	for (i = 0; i < 4U && !err; i++)
		err = mock_write(gn, GN25L95_A2 + GN25L95_A2_PASSWORD + i, 0xffU);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + 0xbbU, &val);
	if (!err)
		err = mock_write(gn, GN25L95_A2 + 0xbbU, (uint8_t)(val | 0x01U));
	if (!err)
		err = mock_read(gn, GN25L95_A2 + 0xb1U, b1);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + 0xb7U, b7);
	if (!err)
		err = mock_read(gn, GN25L95_A2 + GN25L95_TBL2_PERSIST, c7);
	return err ? err : mock_check_eectl(*c7);
}

static int mock_init_from_bin(struct mock_gn *gn, const uint8_t *buf,
			      size_t len, long ppos)
{
	uint8_t b1 = 0, b7 = 0, c7 = 0;
	int err;

	if (ppos != 0 || !mock_cal_valid(buf, len))
		return -EINVAL;
	err = mock_write_table(gn, 0x04U, buf + GN25L95_BIN_LUT4);
	if (!err)
		err = mock_write_table(gn, 0x05U, buf + GN25L95_BIN_LUT5);
	if (!err)
		err = mock_write_table(gn, 0x06U, buf + GN25L95_BIN_LUT6);
	if (!err)
		err = mock_init_t2(gn, buf + GN25L95_BIN_TBL2);
	if (!err)
		err = mock_init_a2_lo(gn, buf + GN25L95_BIN_A2_LO);
	if (!err)
		err = mock_init_t1(gn, buf + GN25L95_BIN_TBL0);
	if (!err)
		err = mock_init_finish(gn, &b1, &b7, &c7);
	return err ? err : (int)len;
}

static uint64_t rng_next(uint64_t *state)
{
	uint64_t x = *state;

	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	*state = x;
	return x * 0x2545f4914f6cdd1dULL;
}

static void test_ddm_temp_and_scaling(void)
{
	char fbuf[32];
	int32_t prev_t = INT32_MIN;
	uint32_t raw;

	/* Exact negative, zero, positive, and extreme temperature checkpoints. */
	assert(ddm_temp_mc(0x8000U) == -128000);
	assert(ddm_temp_mc(0xff00U) == -1000);
	assert(ddm_temp_mc(0xff80U) == -500);
	assert(ddm_temp_mc(0xfff0U) == -63);
	assert(ddm_temp_mc(0xffffU) == -4);
	assert(ddm_temp_mc(0x0000U) == 0);
	assert(ddm_temp_mc(0x0001U) == 4);
	assert(ddm_temp_mc(0x1e8eU) == 30555);
	assert(ddm_temp_mc(0x7fffU) == 127996);

	/* a2_show formatting must preserve minus sign for (-1.0, 0.0) degC. */
	format_a2_temp(0xffffU, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "-0.004 C") == 0);
	format_a2_temp(0xfff0U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "-0.063 C") == 0);
	format_a2_temp(0x8000U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "-128.000 C") == 0);
	format_a2_temp(0x0000U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "0.000 C") == 0);

	/* Monotonicity across full signed 16-bit space (-32768..+32767). */
	for (int32_t s = -32768; s <= 32767; s++) {
		int32_t cur = ddm_temp_mc((uint16_t)(int16_t)s);

		assert(cur >= prev_t);
		assert(cur >= -128000);
		assert(cur <= 127996);
		prev_t = cur;
	}

	/* VCC, bias, power exact corners & full 16-bit monotonicity. */
	assert(ddm_vcc_mv(0U) == 0);
	assert(ddm_vcc_mv(32450U) == 3245);
	assert(ddm_vcc_mv(65535U) == 6554);
	assert(ddm_bias_ma(0U) == 0);
	assert(ddm_bias_ma(5825U) == 12);
	assert(ddm_bias_ma(65535U) == 131);
	assert(ddm_power_uw(0U) == 0);
	assert(ddm_power_uw(53U) == 5);
	assert(ddm_power_uw(65535U) == 6554);
	for (raw = 1U; raw <= 65535U; raw++) {
		assert(ddm_vcc_mv((uint16_t)raw) >= ddm_vcc_mv((uint16_t)(raw - 1U)));
		assert(ddm_bias_ma((uint16_t)raw) >= ddm_bias_ma((uint16_t)(raw - 1U)));
		assert(ddm_power_uw((uint16_t)raw) >= ddm_power_uw((uint16_t)(raw - 1U)));
	}
}

static void test_ddm_dbm_and_clamp(void)
{
	static const struct {
		int32_t uw;
		int want_dbm_x10;
	} refs[] = {
		{ 1, -300 }, { 2, -270 }, { 5, -230 }, { 10, -200 },
		{ 50, -130 }, { 100, -100 }, { 500, -30 }, { 1000, 0 },
		{ 1618, 21 }, { 3162, 50 }, { 6554, 82 }, { 10000, 100 },
		{ 65535, 182 }, { 100000, 200 },
	};
	int prev = -999;
	size_t i;

	/* Zero and negative uW must return sentinel -999 (never fake dBm). */
	assert(uw_to_dbm_x10(0) == -999);
	assert(uw_to_dbm_x10(-1) == -999);
	assert(uw_to_dbm_x10(INT32_MIN) == -999);
	assert(uw_to_dbm_x10(INT32_MAX) >= 630 && uw_to_dbm_x10(INT32_MAX) <= 635);

	for (i = 0; i < sizeof(refs) / sizeof(refs[0]); i++) {
		int got = uw_to_dbm_x10(refs[i].uw);
		int diff = got - refs[i].want_dbm_x10;

		if (diff < 0)
			diff = -diff;
		assert(diff <= 2);
		assert(got >= prev);
		prev = got;
	}

	/* oamd drv_optics SFF-8472 inverse clamp safety on corrupt inputs. */
	assert(clamp_u16_i64(-100) == 0U);
	assert(clamp_u16_i64(0) == 0U);
	assert(clamp_u16_i64(32450) == 32450U);
	assert(clamp_u16_i64(70000) == 65535U);
	assert((int16_t)((-5200 * 256) / 1000) == -1331);
	assert((int16_t)((-128000 * 256) / 1000) == -32768);
}

static void test_fail_closed_eectl_and_bounds(void)
{
	static const uint8_t bad_c7[] = { 0x00U, 0x01U, 0x02U, 0xfcU };
	struct mock_gn gn;
	uint16_t word = 0;

	/* a2_word upper bound check prevents cross-page / u16 wrap reads. */
	mock_probe_init(&gn);
	assert(mock_a2_word(&gn, 0xfeU, &word) == 0);
	assert(mock_a2_word(&gn, 0xffU, &word) == -EINVAL);
	assert(mock_a2_word(&gn, 0x10000U, &word) == -EINVAL);

	/* eectl == 0xff (bus float) MUST fail closed with -EIO and 0 T2 writes. */
	mock_probe_init(&gn);
	gn.bus_float_ff = true;
	assert(mock_t2_show(&gn) == -EIO);
	assert(gn.t2_writes == 0);
	assert(mock_start(&gn) == -EIO);
	assert(!gn.ref);
	assert(gn.t2_writes == 0);
	assert(mock_t2_open(&gn) == -EIO);
	assert(!gn.t2_open);

	/* Missing PERSIST_OFF bits (0x00/0x01/0x02/0xfc) -> -EPERM, 0 T2 writes. */
	for (size_t i = 0; i < sizeof(bad_c7); i++) {
		mock_probe_init(&gn);
		gn.tbl[2][GN25L95_TBL2_PERSIST - 0x80U] = bad_c7[i];
		assert(mock_t2_show(&gn) == -EPERM);
		assert(gn.t2_writes == 0);
		assert(mock_start(&gn) == -EPERM);
		assert(!gn.ref);
		assert(gn.t2_writes == 0);
	}

	/* Stale gn->refused must NOT swallow -EPERM from eectl check! */
	mock_probe_init(&gn);
	gn.refused = true;
	gn.a2_lo[GN25L95_A2_PAGE] = 0x02U;
	gn.tbl[2][GN25L95_TBL2_PERSIST - 0x80U] = 0x00U;
	assert(mock_start(&gn) == -EPERM);
	assert(!gn.told_refused);
	assert(gn.t2_writes == 0);

	/* Genuine read-only bus refusal on write IS handled cleanly. */
	mock_probe_init(&gn);
	gn.bus_ro_eperm = true;
	assert(mock_start(&gn) == 0);
	assert(gn.told_refused);
	assert(!gn.ref);
}

static void test_level_and_tx_bias_safety(void)
{
	struct mock_gn gn;
	unsigned int now = 99U;
	int meas_err = 0;

	/* Normal factory start latches apcset0 and ref=true. */
	mock_probe_init(&gn);
	assert(mock_start(&gn) == 0);
	assert(gn.ref);
	assert(gn.apcset0 == 0x80U);
	assert(gn.mode == 0U);

	/* Saturated tx=0xffff or over-bias must NOT poison gn->p0. */
	mock_set_ddm_word(&gn, GN25L95_TX, UINT16_MAX);
	mock_set_ddm_word(&gn, GN25L95_BIAS, 5000U);
	assert(mock_set_power_level(&gn, 1U, true, &now, &meas_err) == -ERANGE);
	assert(gn.p0 == 0U);
	assert(gn.mode == 0U);
	assert(now == 0U);

	mock_set_ddm_word(&gn, GN25L95_TX, 16000U);
	mock_set_ddm_word(&gn, GN25L95_BIAS, GN25L95_LEVEL_BIAS_MAX + 1U);
	assert(mock_set_power_level(&gn, 1U, true, &now, &meas_err) == -ERANGE);
	assert(gn.p0 == 0U);
	assert(gn.mode == 0U);

	/* Tiny p0=1 with mode=1 yields target=0 -> immediate -ERANGE, 0 APC writes. */
	mock_set_ddm_word(&gn, GN25L95_TX, 1U);
	mock_set_ddm_word(&gn, GN25L95_BIAS, 5000U);
	gn.t2_writes = 0;
	assert(mock_set_power_level(&gn, 1U, true, &now, &meas_err) == -ERANGE);
	/* Only restore-to-mode-0 write happens after immediate -ERANGE. */
	assert(gn.t2_writes == 1);
	assert(gn.mode == 0U);

	/* Valid mode 1 step-down, plus post-set tx_bias I2C failure detection. */
	mock_probe_init(&gn);
	gn.apc_tracks_tx = true;
	gn.tx_per_apc = 128U;
	mock_sync_apc_tx(&gn, 0x80U);
	mock_set_ddm_word(&gn, GN25L95_BIAS, 6000U);
	assert(mock_start(&gn) == 0);
	assert(mock_set_power_level(&gn, 1U, true, &now, &meas_err) == 0);
	assert(now == 1U);
	assert(meas_err == 0);
	assert(gn.apcset[1] == 0x40U);

	/* Fail post-set tx_bias readback when returning to mode 0 with measure. */
	gn.read_ops = 0;
	gn.fail_read_at = 4; /* page read + t2_show page/c7 + hide page, then tx_bias */
	assert(mock_set_power_level(&gn, 0U, true, &now, &meas_err) == 0);
	assert(now == 0U);
	assert(meas_err == -EIO);
}

static size_t fuzz_pick_len(uint64_t r)
{
	static const size_t edges[] = {
		0U, 1U, 127U, 128U, 512U, 1023U, 1024U, 1025U, 2048U
	};

	if ((r & 3U) == 0U)
		return GN25L95_CAL_SIZE;
	if ((r & 3U) == 1U)
		return edges[(r >> 8) % (sizeof(edges) / sizeof(edges[0]))];
	return (size_t)((r >> 8) % 2049U);
}

static void fuzz_fill_payload(uint8_t *buf, size_t len, uint64_t r)
{
	uint8_t pattern = (uint8_t)(r >> 16);

	if (len == 0U)
		return;
	if ((r & 7U) == 0U)
		memset(buf, 0xff, len);
	else if ((r & 7U) == 1U)
		memset(buf, 0x00, len);
	else
		memset(buf, pattern, len);
	if (len >= GN25L95_CAL_SIZE) {
		size_t c7_off = GN25L95_BIN_TBL2 + (GN25L95_TBL2_PERSIST - 0x80U);

		buf[c7_off] = (uint8_t)(r >> 24);
	}
}

static bool fuzz_maybe_inject_fault(struct mock_gn *gn, bool expect_valid,
				    uint64_t r2)
{
	if (!expect_valid || ((r2 >> 40) & 7U) != 0U)
		return false;
	if ((r2 >> 43) & 1U)
		gn->fail_write_at = (int)((r2 >> 44) % 620U);
	else
		gn->fail_read_at = (int)((r2 >> 44) % 16U);
	return true;
}

static void fuzz_verify_result(const struct mock_gn *gn, bool expect_valid,
			       bool faulted, int rc)
{
	assert(gn->tx_disable_asserted);
	assert(!gn->saw_soft_tx_dis_write);
	if (!expect_valid) {
		assert(rc == -EINVAL);
		assert(gn->write_ops == 0);
		assert(gn->t2_writes == 0);
		return;
	}
	if (!faulted) {
		assert(rc == (int)GN25L95_CAL_SIZE);
		assert(gn->t2_writes > 0);
		assert(gn->first_t2_reg == GN25L95_TBL2_PERSIST);
		return;
	}
	if (rc >= 0)
		assert(rc == (int)GN25L95_CAL_SIZE);
	if (gn->t2_writes > 0)
		assert(gn->first_t2_reg == GN25L95_TBL2_PERSIST);
}

static void fuzz_check_one(uint64_t *rng)
{
	struct mock_gn gn;
	uint64_t r1 = rng_next(rng);
	uint64_t r2 = rng_next(rng);
	size_t len = fuzz_pick_len(r1);
	long ppos = ((r1 >> 4) & 15U) == 0U ? (long)((r2 & 0xffU) + 1U) : 0L;
	uint8_t *buf = len ? malloc(len) : NULL;
	bool expect_valid, faulted;
	int rc;

	if (len > 0U)
		assert(buf != NULL);
	fuzz_fill_payload(buf, len, r2);
	mock_probe_init(&gn);
	expect_valid = (ppos == 0L) && mock_cal_valid(buf, len);
	faulted = fuzz_maybe_inject_fault(&gn, expect_valid, r2);
	rc = mock_init_from_bin(&gn, buf, len, ppos);
	fuzz_verify_result(&gn, expect_valid, faulted, rc);
	free(buf);
}

static void test_cal_fuzz_100k(void)
{
	uint64_t rng = 0x9e3779b97f4a7c15ULL;
	struct mock_gn gn;
	uint8_t all_ff[GN25L95_CAL_SIZE];
	uint8_t good[GN25L95_CAL_SIZE];
	unsigned int i;

	/* Explicit regression: erased NOR flash (all 0xff) MUST be rejected! */
	memset(all_ff, 0xff, sizeof(all_ff));
	mock_probe_init(&gn);
	assert(mock_init_from_bin(&gn, all_ff, sizeof(all_ff), 0L) == -EINVAL);
	assert(gn.write_ops == 0 && gn.tx_disable_asserted);

	/* Explicit regression: readback c7==0xff fails closed with -EIO. */
	memset(good, 0x11, sizeof(good));
	good[GN25L95_BIN_TBL2 + (GN25L95_TBL2_PERSIST - 0x80U)] = 0x03U;
	mock_probe_init(&gn);
	gn.bus_float_ff = true;
	assert(mock_init_from_bin(&gn, good, sizeof(good), 0L) == -EIO);
	assert(gn.tx_disable_asserted && !gn.saw_soft_tx_dis_write);

	for (i = 0; i < FUZZ_ITERS; i++)
		fuzz_check_one(&rng);
}

static void test_sff8472_temp_vcc_bounds(void)
{
	char fbuf[32];

	/* SFF-8472 temperature bounds: -40 C, 0 C, +32.7 C, +40.1 C, +85 C, 0x7fff, 0x8000. */
	assert(ddm_temp_mc(0xd800U) == -40000);
	format_a2_temp(0xd800U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "-40.000 C") == 0);

	assert(ddm_temp_mc(0x0000U) == 0);
	format_a2_temp(0x0000U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "0.000 C") == 0);

	/* Live thermal envelope: +32.7 C (0x20b3=32.699 C, 0x20b4=32.703 C) to +40.1 C (0x281a=40.102 C). */
	assert(ddm_temp_mc(0x20b3U) == 32699);
	assert(ddm_temp_mc(0x20b4U) == 32703);
	format_a2_temp(0x20b3U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "32.699 C") == 0);

	assert(ddm_temp_mc(0x281aU) == 40102);
	format_a2_temp(0x281aU, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "40.102 C") == 0);

	assert(ddm_temp_mc(0x5500U) == 85000);
	format_a2_temp(0x5500U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "85.000 C") == 0);

	assert(ddm_temp_mc(0x7fffU) == 127996);
	format_a2_temp(0x7fffU, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "127.996 C") == 0);

	assert(ddm_temp_mc(0x8000U) == -128000);
	format_a2_temp(0x8000U, fbuf, sizeof(fbuf));
	assert(strcmp(fbuf, "-128.000 C") == 0);

	/* SFF-8472 VCC bounds (100 uV/LSB -> mV): 0, live 3.268-3.276 V, nominal 3.300 V, 0xffff. */
	assert(ddm_vcc_mv(0x0000U) == 0);
	assert(ddm_vcc_mv(32680U) == 3268);
	assert(ddm_vcc_mv(32685U) == 3269);
	assert(ddm_vcc_mv(32760U) == 3276);
	assert(ddm_vcc_mv(33000U) == 3300);
	assert(ddm_vcc_mv(0xffffU) == 6554);
}

static void test_sff8472_bias_power_bounds(void)
{
	/* SFF-8472 TX bias bounds (2 uA/LSB -> mA): 0, live 9-11 mA, 40 mA ceiling, max 0xffff. */
	assert(ddm_bias_ma(0x0000U) == 0);
	assert(ddm_bias_ma(4500U) == 9);
	assert(ddm_bias_ma(5000U) == 10);
	assert(ddm_bias_ma(5500U) == 11);
	assert(ddm_bias_ma(GN25L95_LEVEL_BIAS_MAX) == 40);
	assert(ddm_bias_ma(0xffffU) == 131);

	/* SFF-8472 TX/RX optical power bounds (0.1 uW/LSB -> uW & dBm*10): 0, 5 uW, 1708 uW, 0xffff. */
	assert(ddm_power_uw(0x0000U) == 0);
	assert(uw_to_dbm_x10(0) == -999);

	assert(ddm_power_uw(5U) == 1);
	assert(ddm_power_uw(50U) == 5);
	assert(uw_to_dbm_x10(5) == -230);

	assert(ddm_power_uw(17080U) == 1708);
	assert(uw_to_dbm_x10(1708) == 23);

	assert(ddm_power_uw(0xffffU) == 6554);
	assert(uw_to_dbm_x10(ddm_power_uw(0xffffU)) == 82);
	assert(uw_to_dbm_x10(0xffff) == 182);
}

int main(void)
{
	test_ddm_temp_and_scaling();
	test_ddm_dbm_and_clamp();
	test_sff8472_temp_vcc_bounds();
	test_sff8472_bias_power_bounds();
	test_fail_closed_eectl_and_bounds();
	test_level_and_tx_bias_safety();
	test_cal_fuzz_100k();
	printf("PASS: test_gn25l95_audit (DDM/dBm/neg-temp/SFF-8472 bounds, 100k cal fuzz, eectl==0xff/fail-closed, laser=0)\n");
	return 0;
}
