// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define BIT(n) (UINT32_C(1) << (n))
#define GENMASK(h, l) ((UINT32_MAX >> (31 - (h))) & (UINT32_MAX << (l)))
#define RTL9603D_EPON_LLID_NONE 0x7fffU
#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h"

static void test_registers(void)
{
	const u32 mask = RTL9603D_SDS_REG2_IPG_MASK;

	assert(mask == 0x3000);
	for (u32 i = 0; i <= UINT16_MAX; i++) {
		u32 on = (0xa5a50000U | i) | mask;
		u32 off = (on & ~mask) | RTL9603D_SDS_REG2_IPG_DEFAULT;

		assert(off == (0xa5a51000U | (i & ~0x3000U)));
		assert(epon_intr_ack(-5, i) == 0);
		assert(epon_intr_ack(0, i) == (~i & 15U));
	}
}

static void test_reference_fields(void)
{
	assert(RTL9603D_EPON_ASIC_TIMING_ADJUST1 == 0x036004);
	assert(RTL9603D_EPON_ASIC_TIMING_ADJUST1_CFG_EP_IPG == 0xff000000U);
	assert(RTL9603D_EPON_ASIC_TIMING_ADJUST1_RPT_TMG == 0x00ff0000U);
	assert(RTL9603D_EPON_ASIC_TIMING_ADJUST1_REG_TMG == 0x0000ff00U);
	assert(RTL9603D_EPON_ASIC_TIMING_ADJUST1_QU_TMG == 0x000000ffU);

	assert(RTL9603D_EPON_DEBUG1 == 0x036014);
	assert(RTL9603D_EPON_DEBUG1_MODE0_7FFF_HANDLE == 0x00010000U);
	assert(RTL9603D_EPON_DEBUG1_CHURN_MODE == 0x00008000U);
	assert(RTL9603D_EPON_DEBUG1_IGNORE_MPCP_CRC == 0x00004000U);
	assert(RTL9603D_EPON_DEBUG1_DIS_RANDOM_DELAY_EN == 0x00002000U);
	assert(RTL9603D_EPON_DEBUG1_MODE0_INVALID_HDL == 0x00001000U);
	assert(RTL9603D_EPON_DEBUG1_MODE1_INVALID_HDL == 0x00000800U);

	assert(RTL9603D_EPON_TIMER_CONFIG1 == 0x03601c);
	assert(RTL9603D_EPON_TIMER_CONFIG1_MPCP_TIMEOUT_VALUE == 0x0000007fU);

	assert(RTL9603D_EPON_INTR == 0x036020);
	assert(RTL9603D_EPON_INTR_ROUGE_ONT_TOO_LONG_IMS == 0x01000000U);
	assert(RTL9603D_EPON_INTR_ROUGE_ONT_TOO_LONG_IMR == 0x00800000U);
	assert(RTL9603D_EPON_INTR_ROUGE_ONT_MISMATCH_IMS == 0x00400000U);
	assert(RTL9603D_EPON_INTR_ROUGE_ONT_MISMATCH_IMR == 0x00200000U);
	assert(RTL9603D_EPON_INTR_MPCP_TIMEOUT_LLIDIDX == 0x0001fe00U);

	assert(RTL9603D_EPON_MPCP_CTR == 0x03609c);
	assert(RTL9603D_EPON_MPCP_CTR_GATE_TRAP_TYPE == 0x00000018U);
	assert(RTL9603D_EPON_MPCP_CTR_INVALID_LEN_HANDLE == 0x00000001U);

	assert(RTL9603D_EPON_GATE_ANA == 0x036100);
	assert(RTL9603D_EPON_GATE_ANA_GRANT_LATCH_TRIGGER == 0x00000008U);
	assert(RTL9603D_EPON_GATE_ANA_GRANT_LATCH_LLID == 0x00000004U);
	assert(RTL9603D_EPON_GATE_ANA_LATCH_FILTER == 0x00000003U);

	assert(RTL9603D_EPON_GATE_ANA_CNT == 0x036104);
	assert(RTL9603D_EPON_GATE_ANA_CNT_NOT_FORCE_RPT == 0xffff0000U);
	assert(RTL9603D_EPON_GATE_ANA_CNT_HIDDEN_GNT_CNT == 0x0000ff00U);
	assert(RTL9603D_EPON_GATE_ANA_CNT_BTB_GNT_CNT == 0x000000ffU);

	assert(RTL9603D_EPON_GRANT_INDACS_DATA2 == 0x036168);
	assert(RTL9603D_EPON_GRANT_INDACS_DATA2_GN_INDACS_DATA2 == 0x0000007fU);

	assert(0x040000 + RTL9603D_SDS_REG2 == 0x040808);
	assert(RTL9603D_SDS_REG2_SP_FRC_PREAMBLE == 0x0000c000U);
	assert(RTL9603D_SDS_REG2_SP_FRC_IPG == 0x00003000U);
	assert(RTL9603D_SDS_REG2_SP_FRC_CGGOOD == 0x00000c00U);
	assert(RTL9603D_SDS_REG2_SP_SDS_FRC_AN == 0x00000300U);
	assert(RTL9603D_SDS_REG2_SP_CFG_INS_IPG_MDY == 0x00000080U);
	assert(RTL9603D_SDS_REG2_SP_CFG_RDS_CMA_DET == 0x00000040U);
	assert(RTL9603D_EPON_DEBUG1_BIT13 == RTL9603D_EPON_DEBUG1_DIS_RANDOM_DELAY_EN);
	assert(RTL9603D_EPON_INTR_MPCP_TO_LLID == RTL9603D_EPON_INTR_MPCP_TIMEOUT_LLIDIDX);
	assert(RTL9603D_SDS_REG2_IPG_MASK == RTL9603D_SDS_REG2_SP_FRC_IPG);
}

static void check_gate_ana(u32 v, u32 rpt, u32 hidden, u32 btb)
{
	assert(epon_gate_ana_not_force_rpt(v) == rpt);
	assert(epon_gate_ana_hidden_cnt(v) == hidden);
	assert(epon_gate_ana_btb_cnt(v) == btb);
}

static void test_parse(void)
{
	u8 data[9] = { 0, 5, 1, 2, 3, 4, 0x12, 0x34, 2 };
	u16 assigned;
	u8 flag;

	for (unsigned int i = 0; i < sizeof(data); i++)
		assert(!epon_parse_register(data + sizeof(data) - i, i, &assigned, &flag));
	for (unsigned int i = 0; i <= UINT8_MAX; i++) {
		data[8] = i;
		assert(epon_parse_register(data, 9, &assigned, &flag) == (i == 2 || i == 4));
		assert(assigned == 0x1234);
		assert(flag == i);
	}
	data[8] = 4;
	data[0] = 1;
	assert(!epon_parse_register(data, 9, &assigned, &flag));
	data[0] = 0;
	data[1] = 2;
	assert(!epon_parse_register(data, 9, &assigned, &flag));
}

static void test_targets(void)
{
	u8 frame[10] = { 0, 5, 0, 0, 0, 0, 0, 0, 4 };
	u16 assigned;
	u8 flag;

	for (u32 n = 0; n <= UINT16_MAX; n++) {
		frame[6] = n >> 8;
		frame[7] = n;
		assert(epon_parse_register(frame, 9 + (n & 1), &assigned, &flag));
		assert(assigned == n);
		assert(epon_register_applies(assigned, 42) == (n == 42 || n == 0xffff));
		assert(epon_register_applies(assigned, RTL9603D_EPON_LLID_NONE));
		assert(epon_register_flags(flag, 255, true, assigned, 42) ==
		       (n == 42 ? 0x3ff04U : 0x1ff04U));
	}
	assert(epon_register_flags(2, 0, false, 42, 42) == 0x20002);
	assert(epon_register_flags(2, 1, false, 43, 42) == 0x102);
}

static void test_state(void)
{
	u16 none = RTL9603D_EPON_LLID_NONE;

	assert(epon_active_llid(42) == none);
	assert(epon_active_llid(0xffff) == none);
	assert(epon_active_llid(0x58802a) == 42);
	assert(epon_active_llid(0x8000) == 0);
	assert(!epon_oam_allowed(false, none));
	assert(!epon_oam_allowed(true, none));
	assert(!epon_oam_allowed(false, 42));
	assert(epon_oam_allowed(true, 42));
}

static void test_ring(void)
{
	struct epon_trace_ring ring = { 0 };

	for (u32 i = 1; i <= 1025; i++) {
		u32 code = i & 1 ? EPON_TRACE_INTR_RAW : EPON_TRACE_GATE_ANA;

		epon_trace_append(&ring, (struct epon_trace_entry){ i, code, 2, 3, ~i });
		assert(ring.count == (i < 64 ? i : 64));
		for (u32 j = 0; j < ring.count; j++) {
			struct epon_trace_entry e = ring.entries[epon_trace_index(&ring, j)];

			assert(e.ktime_ms == i - ring.count + j + 1);
			assert(e.event_code == (e.ktime_ms & 1 ? EPON_TRACE_INTR_RAW :
						EPON_TRACE_GATE_ANA));
			assert(e.detail == ~e.ktime_ms);
		}
	}
}

int main(void)
{
	test_registers();
	test_reference_fields();
	check_gate_ana(0x0000ff00, 0, 255, 0); /* GOOD */
	check_gate_ana(0x0001ff00, 1, 255, 0); /* BAD */
	check_gate_ana(0xffffffff, 65535, 255, 255);
	check_gate_ana(0x00000000, 0, 0, 0);
	check_gate_ana(0x12345678, 0x1234, 0x56, 0x78);
	test_parse();
	test_targets();
	test_state();
	test_ring();
	puts("PON driver logic PASS");
	return 0;
}
