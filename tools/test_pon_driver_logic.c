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
		epon_trace_append(&ring, (struct epon_trace_entry){ i, 1, 2, 3, ~i });
		assert(ring.count == (i < 64 ? i : 64));
		for (u32 j = 0; j < ring.count; j++) {
			struct epon_trace_entry e = ring.entries[epon_trace_index(&ring, j)];

			assert(e.ktime_ms == i - ring.count + j + 1);
			assert(e.detail == ~e.ktime_ms);
		}
	}
}

int main(void)
{
	test_registers();
	test_parse();
	test_targets();
	test_state();
	test_ring();
	puts("PON driver logic PASS");
	return 0;
}
