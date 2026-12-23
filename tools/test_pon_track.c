// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#define PON_TRACK_NO_MAIN 1
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pon_track.h"

static void write_file(const char *path, const char *txt)
{
	FILE *fp = fopen(path, "w");

	assert(fp != NULL);
	fputs(txt, fp);
	fclose(fp);
}

static void test_dbm_accuracy(void)
{
	static const int32_t samples[] = {
		1, 2, 5, 10, 25, 50, 100, 250, 500, 1000,
		1618, 2000, 3162, 5000, 10000, 31623, 100000
	};
	size_t i;

	assert(pt_uw_to_dbm_x10(0) == -999);
	assert(pt_uw_to_dbm_x10(-5) == -999);
	for (i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
		double exact = 10.0 * log10((double)samples[i] / 1000.0);
		int want = (int)llround(exact * 10.0);
		int got = pt_uw_to_dbm_x10(samples[i]);

		assert(abs(got - want) <= 2);
	}
}

static void test_collect_and_render(void)
{
	char dir[] = "/tmp/pt_test_XXXXXX";
	char p_epon[128], p_oamd[128], p_th[128], p_irq[128], p_mem[128];
	char p_pon[128], p_pstat[128], p_lan[128], tmp[512], buf[2048];
	struct pt_paths p;
	struct pt_data d;
	FILE *memfp;

	assert(mkdtemp(dir) != NULL);
	snprintf(p_epon, sizeof(p_epon), "%s/epon_status", dir);
	snprintf(p_oamd, sizeof(p_oamd), "%s/oamd.status", dir);
	snprintf(p_th, sizeof(p_th), "%s/temp", dir);
	snprintf(p_irq, sizeof(p_irq), "%s/interrupts", dir);
	snprintf(p_mem, sizeof(p_mem), "%s/meminfo", dir);
	snprintf(p_pon, sizeof(p_pon), "%s/pon0", dir);
	snprintf(p_pstat, sizeof(p_pstat), "%s/pon0/statistics", dir);
	snprintf(p_lan, sizeof(p_lan), "%s/lan1", dir);
	assert(system(NULL) != 0);
	snprintf(tmp, sizeof(tmp), "mkdir -p %s %s %s", p_pon, p_pstat, p_lan);
	assert(system(tmp) == 0);

	write_file(p_epon,
		   "mode epon\nsds_cfg 0x0000000c (mode=0x0c)\nlaser 1 (auth=1)\n"
		   "signal_detect 1\nrx_sync 1\nrx_state 0x00000111\noam_up 1 loopback 0\n"
		   "llid 0 valid 1 llid 0x002b mac 00:00:00:00:00:00 flows 1\n"
		   "cnt_032e80 disc=638 fec_corr=2 fec_uncorr=0 crc8=1\n"
		   "oam_rx=53 oam_rx_drop=0 oam_tx=54 oam_tx_drop=0 gate_rx=0\n"
		   "pbo_sidvalid0 0x000001ff ponip_us 0x00000007\n");
	write_file(p_oamd,
		   "state up\nctc_version 0x30\nauth ok\nregistered 1\n"
		   "deregistered 0\nlos 0\noam_lost 0\ndriver_errors 0\n");
	snprintf(tmp, sizeof(tmp), "%s/temp1_input", dir); write_file(tmp, "29500\n");
	snprintf(tmp, sizeof(tmp), "%s/in0_input", dir); write_file(tmp, "3245\n");
	snprintf(tmp, sizeof(tmp), "%s/curr1_input", dir); write_file(tmp, "12\n");
	snprintf(tmp, sizeof(tmp), "%s/power1_input", dir); write_file(tmp, "1618\n");
	snprintf(tmp, sizeof(tmp), "%s/power2_input", dir); write_file(tmp, "5\n");
	write_file(p_th, "40000\n");
	snprintf(tmp, sizeof(tmp), "%s/operstate", p_pon); write_file(tmp, "up\n");
	snprintf(tmp, sizeof(tmp), "%s/speed", p_pon); write_file(tmp, "1000\n");
	snprintf(tmp, sizeof(tmp), "%s/duplex", p_pon); write_file(tmp, "full\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_packets", p_pstat); write_file(tmp, "123\n");
	snprintf(tmp, sizeof(tmp), "%s/tx_packets", p_pstat); write_file(tmp, "91\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_dropped", p_pstat); write_file(tmp, "4\n");
	snprintf(tmp, sizeof(tmp), "%s/tx_dropped", p_pstat); write_file(tmp, "0\n");
	snprintf(tmp, sizeof(tmp), "%s/speed", p_lan); write_file(tmp, "1000\n");
	snprintf(tmp, sizeof(tmp), "%s/duplex", p_lan); write_file(tmp, "full\n");
	write_file(p_irq, " 26: 12 456 rtl9603d-gisr 26 eth0\nERR: 0\n");
	write_file(p_mem, "MemTotal: 52500 kB\nMemFree: 29696 kB\nMemAvailable: 31744 kB\n");

	p.epon_status = p_epon; p.oamd_status = p_oamd; p.hwmon_dir = dir;
	p.thermal_temp = p_th; p.pon_dir = p_pon; p.lan_dir = p_lan;
	p.interrupts = p_irq; p.meminfo = p_mem;
	pt_collect(&p, &d);

	assert(strcmp(d.mode, "epon") == 0);
	assert(d.laser == 1 && d.oam_up == 1 && d.fec_corr == 2 && d.crc8 == 1);
	assert(d.eth_irq == 26 && d.eth_c1 == 456 && d.mem_free_kb == 29696);

	memset(buf, 0, sizeof(buf));
	memfp = fmemopen(buf, sizeof(buf) - 1, "w");
	assert(memfp != NULL);
	pt_render_full(&d, memfp);
	fclose(memfp);
	assert(strstr(buf, "OPERATIONAL") != NULL);
	assert(strstr(buf, "0x002b") != NULL);
	assert(strstr(buf, "CTC 0x30") != NULL);

	memset(buf, 0, sizeof(buf));
	memfp = fmemopen(buf, sizeof(buf) - 1, "w");
	assert(memfp != NULL);
	pt_render_compact(&d, memfp);
	fclose(memfp);
	assert(strstr(buf, "oam=up") != NULL);
	assert(strstr(buf, "fec=2/0") != NULL);

	snprintf(tmp, sizeof(tmp), "rm -rf %s", dir);
	assert(system(tmp) == 0);
}

int main(void)
{
	test_dbm_accuracy();
	test_collect_and_render();
	puts("pon-track unit tests passed");
	return 0;
}
