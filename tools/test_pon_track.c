// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#define PON_TRACK_NO_MAIN 1
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pon_track.h"

extern void pt_collect_ex(const struct pt_paths *p, const char *epon_fallback,
			  struct pt_data *d);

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

static void mk_fixture_path(char *out, size_t n, const char *dir, const char *name)
{
	int wr = snprintf(out, n, "%s/%s", dir, name);

	assert(wr > 0 && (size_t)wr < n);
}

static void rm_fixture_dir(const char *dir)
{
	char cmd[256];

	assert(snprintf(cmd, sizeof(cmd), "rm -rf %s", dir) < (int)sizeof(cmd));
	assert(system(cmd) == 0);
}

static void test_epon_sysfs_only_and_priority(void)
{
	char dir[] = "/tmp/pt_sysfs_XXXXXX";
	char p_sys[128], p_dbg[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_sys, sizeof(p_sys), dir, "sysfs_epon_status");
	mk_fixture_path(p_dbg, sizeof(p_dbg), dir, "debugfs_epon_status");
	write_file(p_sys,
		   "mode epon\nsds_cfg 0x0000000c (mode=0x0c)\nlaser 1 (auth=1)\n"
		   "signal_detect 1\nrx_sync 1\nrx_state 0x00000111\noam_up 1 loopback 0\n"
		   "llid 0 valid 1 llid 0x00aa mac 00:00:00:00:00:00 flows 1\n"
		   "cnt_032e80 disc=10 fec_corr=3 fec_uncorr=0 crc8=0\n"
		   "oam_rx=11 oam_rx_drop=0 oam_tx=12 oam_tx_drop=0\n"
		   "pbo_sidvalid0 0x000000ff\n");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_sys;
	pt_collect_ex(&p, p_dbg, &d);
	assert(d.epon_present == 1);
	assert(strcmp(d.llid0, "0x00aa") == 0);
	assert(d.fec_corr == 3 && d.oam_rx == 11);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"llid0\":\"0x00aa\"") != NULL);

	/* When both sysfs and debugfs exist, sysfs takes precedence. */
	write_file(p_dbg,
		   "mode gpon\nllid 0 valid 1 llid 0x00bb mac 00:00:00:00:00:00 flows 1\n"
		   "cnt_032e80 disc=99 fec_corr=99 fec_uncorr=9 crc8=9\n");
	pt_collect_ex(&p, p_dbg, &d);
	assert(d.epon_present == 1);
	assert(strcmp(d.mode, "epon") == 0);
	assert(strcmp(d.llid0, "0x00aa") == 0);
	assert(d.fec_corr == 3);

	rm_fixture_dir(dir);
}

static void test_epon_debugfs_fallback(void)
{
	char dir[] = "/tmp/pt_dbgfb_XXXXXX";
	char p_sys[128], p_dbg[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_sys, sizeof(p_sys), dir, "missing_sysfs_epon");
	mk_fixture_path(p_dbg, sizeof(p_dbg), dir, "debugfs_epon_status");
	write_file(p_dbg,
		   "mode epon\nlaser 0 (auth=0)\nsignal_detect 1\nrx_sync 1\n"
		   "oam_up 0 loopback 0\n"
		   "llid 0 valid 1 llid 0x00cd mac 00:00:00:00:00:00 flows 0\n"
		   "cnt_032e80 disc=7 fec_corr=1 fec_uncorr=0 crc8=0\n");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_sys;
	pt_collect_ex(&p, p_dbg, &d);
	assert(d.epon_present == 1);
	assert(strcmp(d.mode, "epon") == 0);
	assert(strcmp(d.llid0, "0x00cd") == 0);
	assert(d.laser == 0 && d.disc == 7 && d.fec_corr == 1);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"mode\":\"epon\",") != NULL);
	assert(strstr(buf, "\"llid0\":\"0x00cd\"") != NULL);

	rm_fixture_dir(dir);
}

static void test_epon_malformed_sysfs(void)
{
	char dir[] = "/tmp/pt_badsys_XXXXXX";
	char p_sys[128], p_dbg[128], p_missing[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_sys, sizeof(p_sys), dir, "sysfs_bad");
	mk_fixture_path(p_dbg, sizeof(p_dbg), dir, "debugfs_ok");
	mk_fixture_path(p_missing, sizeof(p_missing), dir, "no_debugfs");
	write_file(p_sys,
		   "garbage line\nmode \nlaser notanint\nsignal_detect xyz\n"
		   "cnt_032e80 disc=nope fec_corr=bad\noam_rx=oops\n");
	write_file(p_dbg, "mode epon\nlaser 1 (auth=1)\n");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_sys;
	/* Malformed sysfs with no debugfs stays absent with null JSON fields. */
	pt_collect_ex(&p, p_missing, &d);
	assert(d.epon_present == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"mode\":null") != NULL);
	assert(strstr(buf, "\"laser\":null") != NULL);

	/* Malformed sysfs with valid debugfs falls back cleanly. */
	pt_collect_ex(&p, p_dbg, &d);
	assert(d.epon_present == 1);
	assert(strcmp(d.mode, "epon") == 0 && d.laser == 1);

	/* Partially valid sysfs keeps valid fields and ignores malformed ones. */
	write_file(p_sys, "mode epon\nlaser bogus\ncnt_032e80 disc=42 crc8=bad\n");
	pt_collect_ex(&p, p_dbg, &d);
	assert(d.epon_present == 1);
	assert(strcmp(d.mode, "epon") == 0 && d.laser == 0);
	assert(d.disc == 42 && d.crc8 == 0);

	rm_fixture_dir(dir);
}

static void test_counter_wraparound_and_bounds(void)
{
	char dir[] = "/tmp/pt_wrap_XXXXXX";
	char p_epon[128], p_pon[128], p_pstat[128], tmp[256], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_epon, sizeof(p_epon), dir, "epon_status");
	mk_fixture_path(p_pon, sizeof(p_pon), dir, "pon0");
	mk_fixture_path(p_pstat, sizeof(p_pstat), dir, "pon0/statistics");
	assert(snprintf(tmp, sizeof(tmp), "mkdir -p %s", p_pstat) < (int)sizeof(tmp));
	assert(system(tmp) == 0);

	write_file(p_epon,
		   "mode epon\n"
		   "cnt_032e80 disc=-1 fec_corr=4294967295 fec_uncorr=0 crc8=4294967296\n"
		   "oam_rx=4294967295 oam_rx_drop=4294967296 oam_tx=0 oam_tx_drop=0\n");
	populate_net_fixture(p_pon, p_pstat, "18446744073709551615\n");
	mk_fixture_path(tmp, sizeof(tmp), p_pstat, "tx_bytes");
	write_file(tmp, "18446744073709551616\n");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_epon;
	p.pon_dir = p_pon;
	pt_collect_ex(&p, NULL, &d);
	assert(d.epon_present == 1);
	assert(d.fec_corr == UINT32_MAX && d.crc8 == 0 && d.disc == 0);
	assert(d.oam_rx == UINT32_MAX && d.oam_rx_drop == 0);
	assert(d.pon.rx_bytes == UINT64_MAX);
	assert((d.pon.has_stat & PT_STAT_TX_BYTES) == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"fec_corr\":4294967295") != NULL);
	assert(strstr(buf, "\"rx_bytes\":18446744073709551615") != NULL);
	assert(strstr(buf, "\"tx_bytes\":null") != NULL);
	assert(pt_uw_to_dbm_x10(INT32_MIN) == -999);

	rm_fixture_dir(dir);
}

static void test_json_escaping_extended(void)
{
	struct pt_data d;
	char buf[4096];

	memset(&d, 0, sizeof(d));
	d.epon_present = 1;
	d.oamd_present = 1;
	strcpy(d.mode, "x\b\f\r\t\x01\x1f");
	strcpy(d.llid0, "0x\"1\\2");
	strcpy(d.oamd_state, "up\nok");
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"mode\":\"x\\b\\f\\r\\t\\u0001\\u001f\"") != NULL);
	assert(strstr(buf, "\"llid0\":\"0x\\\"1\\\\2\"") != NULL);
	assert(strstr(buf, "\"state\":\"up\\nok\"") != NULL);
}

static void render_full_to_buf(const struct pt_data *d, char *buf, size_t n)
{
	FILE *memfp;

	memset(buf, 0, n);
	memfp = fmemopen(buf, n - 1, "w");
	assert(memfp != NULL);
	pt_render_full(d, memfp);
	fclose(memfp);
}

static void render_compact_to_buf(const struct pt_data *d, char *buf, size_t n)
{
	FILE *memfp;

	memset(buf, 0, n);
	memfp = fmemopen(buf, n - 1, "w");
	assert(memfp != NULL);
	pt_render_compact(d, memfp);
	fclose(memfp);
}

static void test_antiflap_missing_and_malformed(void)
{
	char dir[] = "/tmp/pt_afbad_XXXXXX";
	char p_af[128], p_missing[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_af, sizeof(p_af), dir, "antiflap.state");
	mk_fixture_path(p_missing, sizeof(p_missing), dir, "missing.state");

	memset(&p, 0, sizeof(p));
	p.antiflap_state = p_missing;
	pt_collect(&p, &d);
	assert(d.antiflap.present == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":false,\"mode\":null,\"latched\":null,"
		      "\"trips\":null,\"max_trips\":null,\"flaps_short\":null,"
		      "\"flaps_long\":null,\"retry_in_s\":null,\"reason\":null}") != NULL);
	render_full_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "Anti-Flap") == NULL);
	render_compact_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "antiflap=") == NULL);

	write_file(p_af,
		   "garbage\n=noval\nmode=\nlatched=maybe\ntrips=-1\n"
		   "max_trips=3abc\nshort_count=nope\nlong_count=4294967296\n"
		   "retry_at=-5\nreason=\n");
	p.antiflap_state = p_af;
	pt_collect(&p, &d);
	assert(d.antiflap.present == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":false,\"mode\":null") != NULL);

	write_file(p_af, "mode=monitoring\nlatched=bad\ntrips=2\nreason=a\"b\\c\n");
	pt_collect(&p, &d);
	assert(d.antiflap.present == 1);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":true,\"mode\":\"monitoring\","
		      "\"latched\":null,\"trips\":2,\"max_trips\":null,"
		      "\"flaps_short\":null,\"flaps_long\":null,\"retry_in_s\":null,"
		      "\"reason\":\"a\\\"b\\\\c\"}") != NULL);

	rm_fixture_dir(dir);
}

static void test_antiflap_states(void)
{
	char dir[] = "/tmp/pt_afst_XXXXXX";
	char p_af[128], p_up[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_af, sizeof(p_af), dir, "antiflap.state");
	mk_fixture_path(p_up, sizeof(p_up), dir, "uptime");
	write_file(p_up, "1000.75 2000.00\n");

	memset(&p, 0, sizeof(p));
	p.uptime = p_up;
	p.antiflap_state = p_af;

	/* Monitoring state */
	write_file(p_af,
		   "mode=monitoring\nlatched=0\ntrips=0\nmax_trips=3\n"
		   "short_count=1\nlong_count=2\nretry_at=0\nreason=none\n");
	pt_collect(&p, &d);
	assert(d.antiflap.present == 1);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":true,\"mode\":\"monitoring\","
		      "\"latched\":false,\"trips\":0,\"max_trips\":3,"
		      "\"flaps_short\":1,\"flaps_long\":2,\"retry_in_s\":null,"
		      "\"reason\":\"none\"}") != NULL);
	render_full_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "Anti-Flap       : monitoring") != NULL);
	render_compact_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, " antiflap=monitoring\n") != NULL);

	/* Cooldown-parked state */
	write_file(p_af,
		   "mode=parked\nlatched=0\ntrips=1\nmax_trips=3\n"
		   "short_count=5\nlong_count=5\nretry_at=1300\n"
		   "reason=short_window_5_in_120s\n");
	pt_collect(&p, &d);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":true,\"mode\":\"parked\","
		      "\"latched\":false,\"trips\":1,\"max_trips\":3,"
		      "\"flaps_short\":5,\"flaps_long\":5,\"retry_in_s\":300,"
		      "\"reason\":\"short_window_5_in_120s\"}") != NULL);
	render_full_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "Anti-Flap       : parked (cooldown 300s, trips 1/3") != NULL);
	render_compact_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, " antiflap=parked(300s)\n") != NULL);

	/* Expired cooldown clamps retry_in_s to 0 */
	write_file(p_af, "mode=parked\nlatched=0\ntrips=1\nretry_at=900\nreason=test\n");
	pt_collect(&p, &d);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"retry_in_s\":0") != NULL);

	/* Hard-latched parked state */
	write_file(p_af,
		   "mode=parked\nlatched=1\ntrips=3\nmax_trips=3\n"
		   "short_count=5\nlong_count=12\nretry_at=0\n"
		   "reason=short_window_5_in_120s\n");
	pt_collect(&p, &d);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"antiflap\":{\"present\":true,\"mode\":\"parked\","
		      "\"latched\":true,\"trips\":3,\"max_trips\":3,"
		      "\"flaps_short\":5,\"flaps_long\":12,\"retry_in_s\":null,"
		      "\"reason\":\"short_window_5_in_120s\"}") != NULL);
	render_full_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "Anti-Flap       : parked (LATCHED OFF, trips 3/3") != NULL);
	render_compact_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, " antiflap=parked(latched)\n") != NULL);

	rm_fixture_dir(dir);
}

static void test_rpt_regs_and_missing_debugfs(void)
{
	char dir[] = "/tmp/pt_rptr_XXXXXX";
	char p_epon[128], p_regs[128], p_missing[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_epon, sizeof(p_epon), dir, "epon_status");
	mk_fixture_path(p_regs, sizeof(p_regs), dir, "epon");
	mk_fixture_path(p_missing, sizeof(p_missing), dir, "no_debugfs_epon");
	write_file(p_epon, "mode epon\ncnt_032ea8 reg_ack=1 rpt0=992 gate0=1000 reg_req=2\n");

	/* CONFIG_DEBUG_FS=n: epon debugfs file missing -> rpt_timer/rpt_timeout omitted. */
	memset(&p, 0, sizeof(p));
	p.epon_status = p_epon;
	p.epon_regs = p_missing;
	pt_collect_ex(&p, NULL, &d);
	assert(d.epon_present == 1 && d.has_rpt_gate == 1 && d.has_rpt_regs == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_gate_ratio\":0.992") != NULL);
	assert(strstr(buf, "\"rpt_timer\"") == NULL);
	assert(strstr(buf, "\"rpt_timeout\"") == NULL);

	/* Valid 0x036044 decode: [21:16]=0x12 (18), [22]=1. */
	write_file(p_regs,
		   "0x036040: 0x0000002b\n"
		   "0x036044: 0x00520001\n"
		   "0x036048: 0x00000000\n");
	p.epon_regs = p_regs;
	pt_collect_ex(&p, NULL, &d);
	assert(d.has_rpt_regs == 1 && d.rpt_timer == 18 && d.rpt_timeout == 1);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_timer\":18,\"rpt_timeout\":1") != NULL);

	/* Boundary decode: [21:16]=0x3f (63), [22]=0. */
	write_file(p_regs, "0x036044: 0x003f0000\n");
	pt_collect_ex(&p, NULL, &d);
	assert(d.has_rpt_regs == 1 && d.rpt_timer == 63 && d.rpt_timeout == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_timer\":63,\"rpt_timeout\":0") != NULL);

	rm_fixture_dir(dir);
}

static void test_rpt_gate_zero_and_malformed(void)
{
	char dir[] = "/tmp/pt_rptm_XXXXXX";
	char p_epon[128], p_regs[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_epon, sizeof(p_epon), dir, "epon_status");
	mk_fixture_path(p_regs, sizeof(p_regs), dir, "epon");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_epon;
	p.epon_regs = p_regs;

	/* gate0 == 0 must not divide by zero; rpt_gate_ratio omitted. */
	write_file(p_epon, "mode epon\ncnt_032ea8 reg_ack=1 rpt0=50 gate0=0 reg_req=2\n");
	write_file(p_regs, "0x036044: nothex\n");
	pt_collect_ex(&p, NULL, &d);
	assert(d.epon_present == 1 && d.has_rpt_gate == 1 && d.gate0 == 0);
	assert(d.has_rpt_regs == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_gate_ratio\"") == NULL);
	assert(strstr(buf, "\"rpt_timer\"") == NULL);

	/* Rounding check: 2/3 -> 0.667; malformed hex overflow/trailing garbage ignored. */
	write_file(p_epon, "mode epon\ncnt_032ea8 reg_ack=1 rpt0=2 gate0=3 reg_req=1\n");
	write_file(p_regs, "0x036044: 0x100000000\n0x036044: 0x0012xyz\n0x036044: 12345\n");
	pt_collect_ex(&p, NULL, &d);
	assert(d.has_rpt_regs == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_gate_ratio\":0.667") != NULL);
	assert(strstr(buf, "\"rpt_timer\"") == NULL);

	/* Malformed cnt_032ea8 values rejected cleanly. */
	write_file(p_epon, "mode epon\ncnt_032ea8 reg_ack=1 rpt0=bad gate0=10 reg_req=1\n");
	pt_collect_ex(&p, NULL, &d);
	assert(d.has_rpt_gate == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rpt_gate_ratio\"") == NULL);

	rm_fixture_dir(dir);
}

static void test_pon_rx_len_err_and_dropped_u64(void)
{
	char dir[] = "/tmp/pt_rxle_XXXXXX";
	char p_pon[128], p_pstat[128], tmp[256], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_pon, sizeof(p_pon), dir, "pon0");
	mk_fixture_path(p_pstat, sizeof(p_pstat), dir, "pon0/statistics");
	assert(snprintf(tmp, sizeof(tmp), "mkdir -p %s", p_pstat) < (int)sizeof(tmp));
	assert(system(tmp) == 0);

	populate_net_fixture(p_pon, p_pstat, "1024\n");
	mk_fixture_path(tmp, sizeof(tmp), p_pstat, "rx_dropped");
	write_file(tmp, "18446744073709551613\n");
	mk_fixture_path(tmp, sizeof(tmp), p_pstat, "rx_length_errors");
	write_file(tmp, "18446744073709551614\n");

	memset(&p, 0, sizeof(p));
	p.pon_dir = p_pon;
	pt_collect_ex(&p, NULL, &d);
	assert((d.pon.has_stat & PT_STAT_RX_DROP) != 0);
	assert((d.pon.has_stat & PT_STAT_RX_LEN_ERR) != 0);
	assert(d.pon.rx_dropped == 18446744073709551613ULL);
	assert(d.pon.rx_length_errors == 18446744073709551614ULL);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rx_dropped\":18446744073709551613") != NULL);
	assert(strstr(buf, "\"rx_length_errors\":18446744073709551614") != NULL);

	/* Malformed/overflow rx_length_errors is omitted cleanly. */
	write_file(tmp, "18446744073709551616\n");
	pt_collect_ex(&p, NULL, &d);
	assert((d.pon.has_stat & PT_STAT_RX_LEN_ERR) == 0);
	render_jsonl_to_buf(&d, buf, sizeof(buf));
	assert(strstr(buf, "\"rx_length_errors\"") == NULL);

	rm_fixture_dir(dir);
}


static void assert_gate_ana_absent(const struct pt_data *d, char *buf, size_t n)
{
	assert(d->has_gate_ana == 0);
	render_jsonl_to_buf(d, buf, n);
	assert(strstr(buf, "\"not_force_rpt\"") == NULL);
	assert(strstr(buf, "\"hidden_gnt_cnt\"") == NULL);
	assert(strstr(buf, "\"btb_gnt_cnt\"") == NULL);
	render_compact_to_buf(d, buf, n);
	assert(strstr(buf, "not_force_rpt=") == NULL);
}

static void assert_gate_ana_eq(const struct pt_data *d, uint32_t nfr,
			       uint32_t hidden, uint32_t btb,
			       char *buf, size_t n)
{
	char want_json[128];
	char want_cmp[128];

	assert(d->has_gate_ana == 1);
	assert(d->not_force_rpt == nfr);
	assert(d->hidden_gnt_cnt == hidden);
	assert(d->btb_gnt_cnt == btb);
	snprintf(want_json, sizeof(want_json),
		 "\"not_force_rpt\":%u,\"hidden_gnt_cnt\":%u,\"btb_gnt_cnt\":%u",
		 nfr, hidden, btb);
	snprintf(want_cmp, sizeof(want_cmp),
		 " not_force_rpt=%u hidden=%u btb=%u",
		 nfr, hidden, btb);
	render_jsonl_to_buf(d, buf, n);
	assert(strstr(buf, want_json) != NULL);
	render_compact_to_buf(d, buf, n);
	assert(strstr(buf, want_cmp) != NULL);
}

static void test_gate_ana_regs_and_missing(void)
{
	char dir[] = "/tmp/pt_gana_XXXXXX";
	char p_epon[128], p_regs[128], p_missing[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_epon, sizeof(p_epon), dir, "epon_status");
	mk_fixture_path(p_regs, sizeof(p_regs), dir, "epon");
	mk_fixture_path(p_missing, sizeof(p_missing), dir, "no_debugfs_epon");
	write_file(p_epon, "mode epon\nlaser 1 (auth=1)\n");

	/* CONFIG_DEBUG_FS=n / missing files -> fields omitted cleanly. */
	memset(&p, 0, sizeof(p));
	p.epon_status = p_epon;
	p.epon_regs = p_missing;
	pt_collect_ex(&p, NULL, &d);
	assert(d.epon_present == 1);
	assert_gate_ana_absent(&d, buf, sizeof(buf));

	/* Both sources missing -> fields omitted cleanly. */
	p.epon_status = p_missing;
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_absent(&d, buf, sizeof(buf));

	/* 0x0000ff00 (GOOD): not_force_rpt=0, hidden=255, btb=0. */
	p.epon_status = p_epon;
	p.epon_regs = p_regs;
	write_file(p_regs, "0x036100: 0x00000000\n0x036104: 0x0000ff00\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 0U, 255U, 0U, buf, sizeof(buf));

	/* 0x0001ff00 (BAD): not_force_rpt=1, hidden=255, btb=0. */
	write_file(p_regs, "0x036104: 0x0001ff00\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 1U, 255U, 0U, buf, sizeof(buf));

	/* 0xffffffff boundary with space separator. */
	write_file(p_regs, "0x036104 0xffffffff\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 65535U, 255U, 255U, buf, sizeof(buf));

	rm_fixture_dir(dir);
}

static void test_gate_ana_status_pref_and_malformed(void)
{
	char dir[] = "/tmp/pt_ganas_XXXXXX";
	char p_epon[128], p_regs[128], p_missing[128], buf[4096];
	struct pt_paths p;
	struct pt_data d;

	assert(mkdtemp(dir) != NULL);
	mk_fixture_path(p_epon, sizeof(p_epon), dir, "epon_status");
	mk_fixture_path(p_regs, sizeof(p_regs), dir, "epon");
	mk_fixture_path(p_missing, sizeof(p_missing), dir, "no_debugfs_epon");

	memset(&p, 0, sizeof(p));
	p.epon_status = p_epon;
	p.epon_regs = p_regs;

	/* epon_status takes precedence over epon debugfs. */
	write_file(p_epon, "mode epon\ngate_ana 0x0000ff00 (not_force_rpt=0 hidden=255 btb=0)\n");
	write_file(p_regs, "0x036104: 0x0001ff00\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 0U, 255U, 0U, buf, sizeof(buf));

	/* epon_status works when debugfs epon file is missing. */
	p.epon_regs = p_missing;
	write_file(p_epon, "mode epon\ngate_ana 0x0001ff00 (not_force_rpt=1 hidden=255 btb=0)\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 1U, 255U, 0U, buf, sizeof(buf));

	/* Malformed hex/text in both sources rejected cleanly. */
	p.epon_regs = p_regs;
	write_file(p_epon,
		   "mode epon\n"
		   "gate_ana nothex\n"
		   "gate_ana 0x100000000\n"
		   "gate_ana 0x0001xyz\n"
		   "gate_ana 12345\n"
		   "gate_ana 0x\n"
		   "gate_ana (not_force_rpt=1 hidden=255 btb=0)\n");
	write_file(p_regs,
		   "0x036104: nothex\n"
		   "0x036104: 0x100000000\n"
		   "0x036104: 0x0001xyz\n"
		   "0x036104: 12345\n"
		   "0x0361040: 0x0001ff00\n");
	pt_collect_ex(&p, NULL, &d);
	assert(d.epon_present == 1);
	assert_gate_ana_absent(&d, buf, sizeof(buf));

	/* Malformed epon_status falls back cleanly to valid epon debugfs. */
	write_file(p_regs, "0x036104: 0x0001ff00\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 1U, 255U, 0U, buf, sizeof(buf));

	/* Uppercase hex boundary in epon_status. */
	p.epon_regs = p_missing;
	write_file(p_epon, "mode epon\ngate_ana 0XFFFFFFFF (not_force_rpt=65535 hidden=255 btb=255)\n");
	pt_collect_ex(&p, NULL, &d);
	assert_gate_ana_eq(&d, 65535U, 255U, 255U, buf, sizeof(buf));

	rm_fixture_dir(dir);
}

int main(void)
{
	test_dbm_accuracy();
	test_collect_and_render();
	test_missing_and_null_paths();
	test_negative_temps_and_corrupt_files();
	test_json_escaping_and_u64();
	test_epon_sysfs_only_and_priority();
	test_epon_debugfs_fallback();
	test_epon_malformed_sysfs();
	test_counter_wraparound_and_bounds();
	test_json_escaping_extended();
	test_antiflap_missing_and_malformed();
	test_antiflap_states();
	test_rpt_regs_and_missing_debugfs();
	test_rpt_gate_zero_and_malformed();
	test_pon_rx_len_err_and_dropped_u64();
	test_gate_ana_regs_and_missing();
	test_gate_ana_status_pref_and_malformed();
	puts("pon-track unit tests passed");
	return 0;
}
