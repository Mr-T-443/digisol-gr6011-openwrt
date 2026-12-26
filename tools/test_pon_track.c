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

static void assert_single_jsonl_line(const char *buf)
{
	size_t len = strlen(buf);
	const char *nl = strchr(buf, '\n');

	assert(len > 2);
	assert(buf[0] == '{');
	assert(buf[len - 1] == '\n');
	assert(buf[len - 2] == '}');
	assert(nl == buf + len - 1);
	assert(strstr(buf, "\"schema\":1,") != NULL);
}

static void render_jsonl_to_buf(const struct pt_data *d, char *buf, size_t n)
{
	FILE *memfp;

	memset(buf, 0, n);
	memfp = fmemopen(buf, n - 1, "w");
	assert(memfp != NULL);
	pt_render_jsonl(d, memfp);
	fclose(memfp);
	assert_single_jsonl_line(buf);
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

static void populate_net_fixture(const char *dir, const char *pstat, const char *rx_bytes)
{
	char tmp[512];

	snprintf(tmp, sizeof(tmp), "%s/operstate", dir);
	write_file(tmp, "up\n");
	snprintf(tmp, sizeof(tmp), "%s/speed", dir);
	write_file(tmp, "1000\n");
	snprintf(tmp, sizeof(tmp), "%s/duplex", dir);
	write_file(tmp, "full\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_bytes", pstat);
	write_file(tmp, rx_bytes);
	snprintf(tmp, sizeof(tmp), "%s/tx_bytes", pstat);
	write_file(tmp, "4096\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_packets", pstat);
	write_file(tmp, "123\n");
	snprintf(tmp, sizeof(tmp), "%s/tx_packets", pstat);
	write_file(tmp, "91\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_errors", pstat);
	write_file(tmp, "2\n");
	snprintf(tmp, sizeof(tmp), "%s/tx_errors", pstat);
	write_file(tmp, "1\n");
	snprintf(tmp, sizeof(tmp), "%s/rx_dropped", pstat);
	write_file(tmp, "4\n");
	snprintf(tmp, sizeof(tmp), "%s/tx_dropped", pstat);
	write_file(tmp, "0\n");
}

static void populate_full_fixture(const char *dir, struct pt_paths *p)
{
	static char p_epon[128], p_oamd[128], p_th[128], p_irq[128], p_mem[128];
	static char p_up[128], p_load[128], p_stat[128];
	static char p_pon[128], p_pstat[128], p_lan[128], p_lstat[128];
	static char p_eth[128], p_estat[128];
	char tmp[512];

	snprintf(p_epon, sizeof(p_epon), "%s/epon_status", dir);
	snprintf(p_oamd, sizeof(p_oamd), "%s/oamd.status", dir);
	snprintf(p_th, sizeof(p_th), "%s/temp", dir);
	snprintf(p_irq, sizeof(p_irq), "%s/interrupts", dir);
	snprintf(p_mem, sizeof(p_mem), "%s/meminfo", dir);
	snprintf(p_up, sizeof(p_up), "%s/uptime", dir);
	snprintf(p_load, sizeof(p_load), "%s/loadavg", dir);
	snprintf(p_stat, sizeof(p_stat), "%s/stat", dir);
	snprintf(p_pon, sizeof(p_pon), "%s/pon0", dir);
	snprintf(p_pstat, sizeof(p_pstat), "%s/pon0/statistics", dir);
	snprintf(p_lan, sizeof(p_lan), "%s/lan1", dir);
	snprintf(p_lstat, sizeof(p_lstat), "%s/lan1/statistics", dir);
	snprintf(p_eth, sizeof(p_eth), "%s/eth0", dir);
	snprintf(p_estat, sizeof(p_estat), "%s/eth0/statistics", dir);
	assert(system(NULL) != 0);
	snprintf(tmp, sizeof(tmp), "mkdir -p %s %s %s", p_pstat, p_lstat, p_estat);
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
	populate_net_fixture(p_pon, p_pstat, "18446744073709551610\n");
	populate_net_fixture(p_lan, p_lstat, "8192\n");
	populate_net_fixture(p_eth, p_estat, "16384\n");
	write_file(p_irq, " 26: 12 18446744073709550000 rtl9603d-gisr 26 eth0\nERR: 7\n");
	write_file(p_mem,
		   "MemTotal: 52500 kB\nMemFree: 29696 kB\nMemAvailable: 31744 kB\nSlab: 6144 kB\n");
	write_file(p_up, "86401.25 123456.78\n");
	write_file(p_load, "0.12 0.34 1.56 1/42 999\n");
	write_file(p_stat, "cpu  100 20 30 4000 50 6 7 0 0 0\ncpu0 100 20 30 4000 50 6 7 0 0 0\n");

	memset(p, 0, sizeof(*p));
	p->epon_status = p_epon; p->oamd_status = p_oamd; p->hwmon_dir = dir;
	p->thermal_temp = p_th; p->pon_dir = p_pon; p->lan_dir = p_lan;
	p->interrupts = p_irq; p->meminfo = p_mem; p->uptime = p_up;
	p->loadavg = p_load; p->stat = p_stat; p->eth_dir = p_eth;
}

static void assert_full_jsonl(const char *buf)
{
	assert(strstr(buf, "\"uptime_s\":86401") != NULL);
	assert(strstr(buf, "\"load1\":\"0.12\",\"load5\":\"0.34\",\"load15\":\"1.56\"") != NULL);
	assert(strstr(buf, "\"mem_total_kb\":52500,\"mem_free_kb\":29696") != NULL);
	assert(strstr(buf, "\"slab_kb\":6144") != NULL);
	assert(strstr(buf, "\"cpu_user\":100,\"cpu_sys\":30,\"cpu_idle\":4000") != NULL);
	assert(strstr(buf, "\"cpu_iowait\":50,\"cpu_irq\":6,\"cpu_softirq\":7") != NULL);
	assert(strstr(buf, "\"eth_c1\":18446744073709550000,\"irq_err\":7") != NULL);
	assert(strstr(buf, "\"thermal\":{\"soc_mc\":40000,\"bosa_mc\":29500}") != NULL);
	assert(strstr(buf, "\"has_ddm\":true") != NULL);
	assert(strstr(buf, "\"rx_bytes\":18446744073709551610") != NULL);
	assert(strstr(buf, "\"eth0\":{") != NULL);
	assert(strstr(buf, "\"present\":true,\"state\":\"up\",\"ctc_version\":\"0x30\"") != NULL);
}

static void test_collect_and_render(void)
{
	char dir[] = "/tmp/pt_test_XXXXXX";
	char tmp[512], buf[4096];
	struct pt_paths p;
	struct pt_data d;
	FILE *memfp;

	assert(mkdtemp(dir) != NULL);
	populate_full_fixture(dir, &p);
	pt_collect(&p, &d);

	assert(strcmp(d.mode, "epon") == 0);
	assert(d.laser == 1 && d.oam_up == 1 && d.fec_corr == 2 && d.crc8 == 1);
	assert(d.eth_irq == 26 && d.eth_c1 == 18446744073709550000ULL && d.mem_free_kb == 29696);
	assert(d.pon.rx_bytes == 18446744073709551610ULL);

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

	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert_full_jsonl(buf);

	snprintf(tmp, sizeof(tmp), "rm -rf %s", dir);
	assert(system(tmp) == 0);
}

static void test_missing_and_null_paths(void)
{
	struct pt_paths empty;
	struct pt_data d;
	char buf[4096];

	memset(&empty, 0, sizeof(empty));
	pt_collect(&empty, &d);
	render_jsonl_to_buf(&d, buf, sizeof(buf));

	assert(strstr(buf, "\"uptime_s\":null") != NULL);
	assert(strstr(buf, "\"load1\":null,\"load5\":null,\"load15\":null") != NULL);
	assert(strstr(buf, "\"cpu_user\":null") != NULL);
	assert(strstr(buf, "\"eth_irq\":null,\"eth_c0\":null,\"eth_c1\":null,\"irq_err\":null") != NULL);
	assert(strstr(buf, "\"thermal\":{\"soc_mc\":null,\"bosa_mc\":null}") != NULL);
	assert(strstr(buf, "\"has_ddm\":false,\"temp_mc\":null,\"vcc_mv\":null") != NULL);
	assert(strstr(buf, "\"tx_dbm_x10\":null,\"rx_dbm_x10\":null") != NULL);
	assert(strstr(buf, "\"oamd\":{\"present\":false,\"state\":null") != NULL);
	assert(strstr(buf, "\"mode\":null") != NULL);
	assert(strstr(buf, "\"eth0\"") == NULL);
}

static void test_negative_temps_and_corrupt_files(void)
{
	char dir[] = "/tmp/pt_neg_XXXXXX";
	char p_th[128], p_load[128], p_stat[128], p_up[128], tmp[512], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	snprintf(tmp, sizeof(tmp), "%s/temp1_input", dir); write_file(tmp, "-5200\n");
	snprintf(tmp, sizeof(tmp), "%s/power1_input", dir); write_file(tmp, "0\n");
	snprintf(tmp, sizeof(tmp), "%s/power2_input", dir); write_file(tmp, "-10\n");
	snprintf(p_th, sizeof(p_th), "%s/soc_temp", dir); write_file(p_th, "-3500\n");
	snprintf(p_load, sizeof(p_load), "%s/loadavg", dir); write_file(p_load, "bad 1..2 nope\n");
	snprintf(p_stat, sizeof(p_stat), "%s/stat", dir); write_file(p_stat, "cpu 1 2 3\n");
	snprintf(p_up, sizeof(p_up), "%s/uptime", dir); write_file(p_up, "-99.5 0\n");

	memset(&p, 0, sizeof(p));
	p.hwmon_dir = dir; p.thermal_temp = p_th;
	p.loadavg = p_load; p.stat = p_stat; p.uptime = p_up;
	pt_collect(&p, &d);
	render_jsonl_to_buf(&d, buf, sizeof(buf));

	assert(strstr(buf, "\"thermal\":{\"soc_mc\":-3500,\"bosa_mc\":-5200}") != NULL);
	assert(strstr(buf, "\"temp_mc\":-5200") != NULL);
	assert(strstr(buf, "\"tx_dbm_x10\":null,\"rx_dbm_x10\":null") != NULL);
	assert(strstr(buf, "\"load1\":null") != NULL);
	assert(strstr(buf, "\"cpu_user\":null") != NULL);
	assert(strstr(buf, "\"uptime_s\":null") != NULL);

	snprintf(tmp, sizeof(tmp), "rm -rf %s", dir);
	assert(system(tmp) == 0);
}

static void test_json_escaping_and_u64(void)
{
	struct pt_data d;
	char buf[4096];

	memset(&d, 0, sizeof(d));
	d.epon_present = 1;
	strcpy(d.mode, "a\"b\\c\nd\te\x07");
	d.pon.present = 1;
	d.pon.has_stat = PT_STAT_RX_BYTES | PT_STAT_TX_BYTES;
	d.pon.rx_bytes = 18446744073709551615ULL;
	d.pon.tx_bytes = 9223372036854775808ULL;
	render_jsonl_to_buf(&d, buf, sizeof(buf));

	assert(strstr(buf, "\"mode\":\"a\\\"b\\\\c\\nd\\te\\u0007\"") != NULL);
	assert(strstr(buf, "\"rx_bytes\":18446744073709551615") != NULL);
	assert(strstr(buf, "\"tx_bytes\":9223372036854775808") != NULL);
}

int main(void)
{
	test_dbm_accuracy();
	test_collect_and_render();
	test_missing_and_null_paths();
	test_negative_temps_and_corrupt_files();
	test_json_escaping_and_u64();
	puts("pon-track unit tests passed");
	return 0;
}
