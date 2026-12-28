// SPDX-License-Identifier: GPL-2.0-only
/*
 * pon-track: ultra-lightweight chronyc-tracking-style EPON telemetry CLI.
 * Zero libm, zero popen(), single-pass reads from sysfs/debugfs/procfs.
 */
#define _POSIX_C_SOURCE 200809L
#include "pon_track.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define PT_SCHEMA_VERSION 1
#define PT_EPON_SYSFS_PATH "/sys/devices/platform/1b700000.pon/epon_status"
#define PT_EPON_DEBUGFS_PATH "/sys/kernel/debug/rtl9603d-pon/epon_status"
#define PT_EPON_REGS_DEBUGFS_PATH "/sys/kernel/debug/rtl9603d-pon/epon"
#define PT_ANTIFLAP_STATE_PATH "/var/run/gr6011-antiflap.state"

/* 100 * log10(1 + i/16) rounded, i=0..16 for integer-only dBm*10 conversion. */
static const int16_t log16_x100[17] = {
	0, 26, 51, 75, 97, 118, 138, 158, 176, 194, 211, 227, 243, 258, 273, 287, 301
};

/* Returns 10 * dBm (e.g. -228 for -22.8 dBm), or -999 for <= 0 uW. */
int pt_uw_to_dbm_x10(int32_t uw)
{
	int64_t val = uw;
	int exp10 = -3; /* uW / 1000 = mW */
	int rem;
	int base;
	int frac;
	int dbm_x100;

	if (uw <= 0)
		return -999;

	/* Scale val into [100000, 1000000) while tracking power of 10. */
	while (val < 100000) {
		val *= 10;
		exp10--;
	}
	while (val >= 1000000) {
		val /= 10;
		exp10++;
	}
	exp10 += 5; /* normalized against 1e5 */

	/* Coarse factor 2 steps so m in [100000, 200000). */
	dbm_x100 = exp10 * 1000;
	while (val >= 200000) {
		val /= 2;
		dbm_x100 += 301;
	}
	/* Linear interp in log16_x100 over [1.0, 2.0) -> 16 bins of 6250. */
	rem = (int)(val - 100000);
	base = rem / 6250;
	if (base > 15)
		base = 15;
	frac = rem - base * 6250;
	dbm_x100 += log16_x100[base] +
		    ((log16_x100[base + 1] - log16_x100[base]) * frac) / 6250;

	if (dbm_x100 >= 0)
		return (dbm_x100 + 5) / 10;
	return (dbm_x100 - 5) / 10;
}

static void copy_str(char *dst, size_t n, const char *src)
{
	size_t i = 0;

	while (i + 1 < n && src[i] != '\0' && src[i] != '\n' && src[i] != '\r') {
		dst[i] = src[i];
		i++;
	}
	dst[i] = '\0';
}

static int parse_i32(const char *s, int32_t *out)
{
	char *end = NULL;
	long v;

	errno = 0;
	v = strtol(s, &end, 10);
	if (errno != 0 || end == s || v < INT32_MIN || v > INT32_MAX)
		return 0;
	*out = (int32_t)v;
	return 1;
}

static int parse_u64(const char *s, uint64_t *out)
{
	const unsigned char *p = (const unsigned char *)s;
	char *end = NULL;
	unsigned long long v;

	while (isspace(*p))
		p++;
	if (*p == '-' || *p == '\0')
		return 0;
	errno = 0;
	v = strtoull((const char *)p, &end, 10);
	if (errno != 0 || end == (const char *)p)
		return 0;
	*out = (uint64_t)v;
	return 1;
}

static int parse_u32(const char *s, uint32_t *out)
{
	uint64_t v = 0;

	if (!parse_u64(s, &v) || v > UINT32_MAX)
		return 0;
	*out = (uint32_t)v;
	return 1;
}

static int parse_u64_exact(const char *s, uint64_t *out)
{
	char *end = NULL;
	unsigned long long v;

	if (!s || !isdigit((unsigned char)s[0]))
		return 0;
	errno = 0;
	v = strtoull(s, &end, 10);
	if (errno != 0 || !end || *end != '\0')
		return 0;
	*out = (uint64_t)v;
	return 1;
}

static int parse_u32_exact(const char *s, uint32_t *out)
{
	uint64_t v = 0;

	if (!parse_u64_exact(s, &v) || v > UINT32_MAX)
		return 0;
	*out = (uint32_t)v;
	return 1;
}

static int parse_bool_flag(const char *s, int *out)
{
	if (strcmp(s, "0") == 0 || strcmp(s, "false") == 0) {
		*out = 0;
		return 1;
	}
	if (strcmp(s, "1") == 0 || strcmp(s, "true") == 0) {
		*out = 1;
		return 1;
	}
	return 0;
}

static int read_str(const char *path, char *buf, size_t n)
{
	FILE *fp;

	if (!path || n == 0)
		return 0;
	fp = fopen(path, "r");
	if (!fp)
		return 0;
	if (!fgets(buf, (int)n, fp)) {
		fclose(fp);
		return 0;
	}
	fclose(fp);
	buf[strcspn(buf, "\r\n")] = '\0';
	return 1;
}

static int read_str_leaf(const char *dir, const char *leaf, char *buf, size_t n)
{
	char path[160];

	if (!dir || !leaf)
		return 0;
	if (snprintf(path, sizeof(path), "%s/%s", dir, leaf) >= (int)sizeof(path))
		return 0;
	return read_str(path, buf, n);
}

static int read_i32(const char *dir, const char *leaf, int32_t *out)
{
	char buf[48];

	if (!read_str_leaf(dir, leaf, buf, sizeof(buf)))
		return 0;
	return parse_i32(buf, out);
}

static int read_u64_file(const char *dir, const char *leaf, uint64_t *out)
{
	char buf[48];

	if (!read_str_leaf(dir, leaf, buf, sizeof(buf)))
		return 0;
	return parse_u64(buf, out);
}

static const char *skip_ws(const char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	return s;
}

static int parse_u32_tok(const char *s, uint32_t *out)
{
	char *end = NULL;
	unsigned long long v;

	if (!s || !isdigit((unsigned char)s[0]))
		return 0;
	errno = 0;
	v = strtoull(s, &end, 10);
	if (errno != 0 || !end || v > UINT32_MAX)
		return 0;
	if (*end != '\0' && !isspace((unsigned char)*end))
		return 0;
	*out = (uint32_t)v;
	return 1;
}

static int parse_hex_u32_exact(const char *s, uint32_t *out)
{
	const char *p = skip_ws(s);
	char *end = NULL;
	unsigned long long v;

	if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
		return 0;
	if (!isxdigit((unsigned char)p[2]))
		return 0;
	errno = 0;
	v = strtoull(p, &end, 16);
	if (errno != 0 || !end || v > UINT32_MAX)
		return 0;
	if (*skip_ws(end) != '\0')
		return 0;
	*out = (uint32_t)v;
	return 1;
}

static int kv_u32(const char *line, const char *key, uint32_t *out)
{
	const char *hit = strstr(line, key);

	if (!hit)
		return 0;
	return parse_u32(hit + strlen(key), out);
}

static int kv_u32_tok(const char *line, const char *key, uint32_t *out)
{
	const char *hit = strstr(line, key);

	if (!hit)
		return 0;
	return parse_u32_tok(hit + strlen(key), out);
}

static int parse_epon_rpt_gate(const char *line, struct pt_data *d)
{
	uint32_t rpt = 0;
	uint32_t gate = 0;

	if (!kv_u32_tok(line, "rpt0=", &rpt) || !kv_u32_tok(line, "gate0=", &gate))
		return 0;
	d->rpt0 = rpt;
	d->gate0 = gate;
	d->has_rpt_gate = 1;
	return 1;
}

static int parse_hex_u32_tok(const char *s, uint32_t *out)
{
	const char *p = skip_ws(s);
	char *end = NULL;
	unsigned long long v;

	if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
		return 0;
	if (!isxdigit((unsigned char)p[2]))
		return 0;
	errno = 0;
	v = strtoull(p, &end, 16);
	if (errno != 0 || !end || v > UINT32_MAX)
		return 0;
	if (*end != '\0' && !isspace((unsigned char)*end))
		return 0;
	*out = (uint32_t)v;
	return 1;
}

static void set_gate_ana_raw(struct pt_data *d, uint32_t val)
{
	d->not_force_rpt = (val >> 16) & 0xFFFFU;
	d->hidden_gnt_cnt = (val >> 8) & 0xFFU;
	d->btb_gnt_cnt = val & 0xFFU;
	d->has_gate_ana = 1;
}

static int parse_epon_gate_ana(const char *line, struct pt_data *d)
{
	uint32_t val = 0;

	if (strncmp(line, "gate_ana ", 9) != 0)
		return 0;
	if (!parse_hex_u32_tok(line + 9, &val))
		return 0;
	set_gate_ana_raw(d, val);
	return 1;
}

static int parse_reg_prefix(const char *line, const char *reg, uint32_t *out)
{
	size_t rlen = strlen(reg);

	if (strncmp(line, reg, rlen) != 0)
		return 0;
	if (line[rlen] != ':' && line[rlen] != ' ')
		return 0;
	return parse_hex_u32_exact(line + rlen + 1, out);
}

static int parse_epon_reg_line(const char *line, struct pt_data *d)
{
	uint32_t val = 0;

	if (parse_reg_prefix(line, "0x036044", &val)) {
		d->rpt_timer = (val >> 16) & 0x3FU;
		d->rpt_timeout = (val >> 22) & 0x1U;
		d->has_rpt_regs = 1;
		return 1;
	}
	if (!d->has_gate_ana && parse_reg_prefix(line, "0x036104", &val)) {
		set_gate_ana_raw(d, val);
		return 1;
	}
	return 0;
}

static int parse_epon_counters(const char *line, struct pt_data *d)
{
	int ok = 0;

	if (strncmp(line, "cnt_032e80 ", 11) == 0) {
		ok |= kv_u32(line, "disc=", &d->disc);
		ok |= kv_u32(line, "fec_corr=", &d->fec_corr);
		ok |= kv_u32(line, "fec_uncorr=", &d->fec_uncorr);
		ok |= kv_u32(line, "crc8=", &d->crc8);
		return ok;
	}
	if (strncmp(line, "cnt_032ea8 ", 11) == 0)
		return parse_epon_rpt_gate(line, d);
	if (strncmp(line, "oam_rx=", 7) == 0) {
		ok |= kv_u32(line, "oam_rx=", &d->oam_rx);
		ok |= kv_u32(line, "oam_rx_drop=", &d->oam_rx_drop);
		ok |= kv_u32(line, "oam_tx=", &d->oam_tx);
		ok |= kv_u32(line, "oam_tx_drop=", &d->oam_tx_drop);
		return ok;
	}
	if (strncmp(line, "pbo_sidvalid0 ", 14) == 0)
		return sscanf(line + 14, "%15s", d->sidvalid) == 1;
	return 0;
}

static int parse_epon_flag_key(const char *line, const char *key, int *out)
{
	size_t klen = strlen(key);
	int32_t v;

	if (strncmp(line, key, klen) != 0 || !parse_i32(line + klen, &v))
		return 0;
	*out = (int)v;
	return 1;
}

static int parse_epon_flags(const char *line, struct pt_data *d)
{
	if (parse_epon_flag_key(line, "laser ", &d->laser))
		return 1;
	if (parse_epon_flag_key(line, "signal_detect ", &d->sig_det))
		return 1;
	if (parse_epon_flag_key(line, "rx_sync ", &d->rx_sync))
		return 1;
	if (parse_epon_flag_key(line, "oam_up ", &d->oam_up))
		return 1;
	return 0;
}

static int parse_epon_line(const char *line, struct pt_data *d)
{
	if (parse_epon_counters(line, d) || parse_epon_flags(line, d))
		return 1;
	if (parse_epon_gate_ana(line, d))
		return 1;
	if (strncmp(line, "mode ", 5) == 0) {
		copy_str(d->mode, sizeof(d->mode), line + 5);
		return d->mode[0] != '\0';
	}
	if (strncmp(line, "sds_cfg ", 8) == 0)
		return sscanf(line + 8, "%15s", d->sds_cfg) == 1;
	if (strncmp(line, "rx_state ", 9) == 0)
		return sscanf(line + 9, "%15s", d->rx_state) == 1;
	if (strncmp(line, "llid 0 valid 1 llid ", 20) == 0)
		return sscanf(line + 20, "%15s", d->llid0) == 1;
	return 0;
}

static int parse_oamd_line(const char *line, struct pt_data *d)
{
	if (strncmp(line, "state ", 6) == 0)
		copy_str(d->oamd_state, sizeof(d->oamd_state), line + 6);
	else if (strncmp(line, "ctc_version ", 12) == 0)
		(void)sscanf(line + 12, "%15s", d->ctc_ver);
	else if (strncmp(line, "auth ", 5) == 0)
		copy_str(d->auth, sizeof(d->auth), line + 5);
	else if (strncmp(line, "registered ", 11) == 0)
		(void)parse_u32(line + 11, &d->reg);
	else if (strncmp(line, "deregistered ", 13) == 0)
		(void)parse_u32(line + 13, &d->dereg);
	else if (strncmp(line, "los ", 4) == 0)
		(void)parse_u32(line + 4, &d->los);
	else if (strncmp(line, "oam_lost ", 9) == 0)
		(void)parse_u32(line + 9, &d->oam_lost);
	else if (strncmp(line, "driver_errors ", 14) == 0)
		(void)parse_u32(line + 14, &d->drv_err);
	else
		return 0;
	return 1;
}

static int read_file_lines(const char *path, int (*cb)(const char *, struct pt_data *),
			   struct pt_data *d, int *matched)
{
	FILE *fp;
	char line[256];

	if (matched)
		*matched = 0;
	if (!path)
		return 0;
	fp = fopen(path, "r");
	if (!fp)
		return 0;
	while (fgets(line, (int)sizeof(line), fp)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (cb(line, d) && matched)
			*matched = 1;
	}
	fclose(fp);
	return 1;
}

static void parse_irqs(const char *path, struct pt_data *d)
{
	FILE *fp;
	char line[256];

	if (!path)
		return;
	fp = fopen(path, "r");
	if (!fp)
		return;
	while (fgets(line, (int)sizeof(line), fp)) {
		if (strstr(line, "eth0")) {
			int irq = 0;
			unsigned long long c0 = 0, c1 = 0;

			if (sscanf(line, " %d: %llu %llu", &irq, &c0, &c1) == 3) {
				d->eth_irq = irq;
				d->eth_c0 = (uint64_t)c0;
				d->eth_c1 = (uint64_t)c1;
			}
		} else if (strncmp(line, "ERR:", 4) == 0) {
			if (parse_u64(line + 4, &d->irq_err))
				d->has_irq_err = 1;
		}
	}
	fclose(fp);
}

static void parse_mem_field(const char *line, const char *key,
			    uint32_t *out, uint8_t *flags, uint8_t bit)
{
	size_t klen = strlen(key);

	if (strncmp(line, key, klen) == 0 && parse_u32(line + klen, out))
		*flags |= bit;
}

static void parse_mem(const char *path, struct pt_data *d)
{
	FILE *fp;
	char line[128];

	if (!path)
		return;
	fp = fopen(path, "r");
	if (!fp)
		return;
	while (fgets(line, (int)sizeof(line), fp)) {
		parse_mem_field(line, "MemTotal:", &d->mem_total_kb, &d->mem_flags, PT_MEM_TOTAL);
		parse_mem_field(line, "MemFree:", &d->mem_free_kb, &d->mem_flags, PT_MEM_FREE);
		parse_mem_field(line, "MemAvailable:", &d->mem_avail_kb, &d->mem_flags, PT_MEM_AVAIL);
		parse_mem_field(line, "Slab:", &d->slab_kb, &d->mem_flags, PT_MEM_SLAB);
	}
	fclose(fp);
}

static int is_decimal_str(const char *s)
{
	int dots = 0;
	int digits = 0;

	while (*s != '\0') {
		if (*s == '.' && dots == 0) {
			dots = 1;
		} else if (isdigit((unsigned char)*s)) {
			digits = 1;
		} else {
			return 0;
		}
		s++;
	}
	return digits;
}

static void parse_uptime(const char *path, struct pt_data *d)
{
	char buf[64];

	if (read_str(path, buf, sizeof(buf)) && parse_u64(buf, &d->uptime_s))
		d->has_uptime = 1;
}

static void parse_loadavg(const char *path, struct pt_data *d)
{
	char buf[128];

	if (!read_str(path, buf, sizeof(buf)))
		return;
	if (sscanf(buf, "%15s %15s %15s", d->load1, d->load5, d->load15) != 3)
		return;
	if (is_decimal_str(d->load1) && is_decimal_str(d->load5) && is_decimal_str(d->load15))
		d->has_load = 1;
}

static void parse_stat(const char *path, struct pt_data *d)
{
	FILE *fp;
	char line[256];
	unsigned long long u = 0, n = 0, s = 0, id = 0, io = 0, irq = 0, sirq = 0;

	if (!path)
		return;
	fp = fopen(path, "r");
	if (!fp)
		return;
	if (fgets(line, (int)sizeof(line), fp) && strncmp(line, "cpu ", 4) == 0 &&
	    sscanf(line + 4, " %llu %llu %llu %llu %llu %llu %llu",
		   &u, &n, &s, &id, &io, &irq, &sirq) == 7) {
		(void)n;
		d->cpu_user = (uint64_t)u;
		d->cpu_sys = (uint64_t)s;
		d->cpu_idle = (uint64_t)id;
		d->cpu_iowait = (uint64_t)io;
		d->cpu_irq = (uint64_t)irq;
		d->cpu_softirq = (uint64_t)sirq;
		d->has_cpu = 1;
	}
	fclose(fp);
}

static int parse_af_u32_field(const char *k, const char *v, const char *name,
			      uint32_t *out, uint16_t *flags, uint16_t bit)
{
	if (strcmp(k, name) != 0)
		return 0;
	if (!parse_u32_exact(v, out))
		return 0;
	*flags |= bit;
	return 1;
}

static int parse_af_u32_kv(const char *k, const char *v, struct pt_antiflap *af)
{
	if (parse_af_u32_field(k, v, "trips", &af->trips, &af->flags, PT_AF_TRIPS))
		return 1;
	if (parse_af_u32_field(k, v, "max_trips", &af->max_trips, &af->flags, PT_AF_MAX_TRIPS))
		return 1;
	if (parse_af_u32_field(k, v, "short_count", &af->flaps_short, &af->flags, PT_AF_FLAPS_SHORT))
		return 1;
	if (parse_af_u32_field(k, v, "flaps_short", &af->flaps_short, &af->flags, PT_AF_FLAPS_SHORT))
		return 1;
	if (parse_af_u32_field(k, v, "long_count", &af->flaps_long, &af->flags, PT_AF_FLAPS_LONG))
		return 1;
	return parse_af_u32_field(k, v, "flaps_long", &af->flaps_long, &af->flags, PT_AF_FLAPS_LONG);
}

static int parse_af_retry_kv(const char *k, const char *v, struct pt_antiflap *af)
{
	if (strcmp(k, "retry_at") == 0) {
		if (!parse_u64_exact(v, &af->retry_at))
			return 0;
		af->flags |= PT_AF_RETRY_AT;
		return 1;
	}
	if (strcmp(k, "retry_in_s") == 0) {
		if (!parse_u64_exact(v, &af->retry_in_s))
			return 0;
		af->flags |= PT_AF_RETRY_IN;
		return 1;
	}
	return 0;
}

static int parse_af_misc_kv(const char *k, const char *v, struct pt_antiflap *af)
{
	if (strcmp(k, "mode") == 0) {
		copy_str(af->mode, sizeof(af->mode), v);
		af->flags |= PT_AF_MODE;
		return 1;
	}
	if (strcmp(k, "reason") == 0) {
		copy_str(af->reason, sizeof(af->reason), v);
		af->flags |= PT_AF_REASON;
		return 1;
	}
	if (strcmp(k, "latched") == 0) {
		if (!parse_bool_flag(v, &af->latched))
			return 0;
		af->flags |= PT_AF_LATCHED;
		return 1;
	}
	return parse_af_retry_kv(k, v, af);
}

static int parse_antiflap_line(const char *line, struct pt_data *d)
{
	struct pt_antiflap *af = &d->antiflap;
	const char *eq = strchr(line, '=');
	char key[24];
	const char *val;
	size_t klen;

	if (!eq || eq == line)
		return 0;
	klen = (size_t)(eq - line);
	if (klen >= sizeof(key))
		return 0;
	memcpy(key, line, klen);
	key[klen] = '\0';
	val = eq + 1;
	if (val[0] == '\0')
		return 0;
	if (parse_af_u32_kv(key, val, af))
		return 1;
	return parse_af_misc_kv(key, val, af);
}

static int af_needs_retry_calc(const struct pt_antiflap *af, int has_uptime)
{
	if (!has_uptime || (af->flags & PT_AF_RETRY_IN) != 0)
		return 0;
	if ((af->flags & PT_AF_MODE) == 0 || strcmp(af->mode, "parked") != 0)
		return 0;
	if ((af->flags & PT_AF_LATCHED) != 0 && af->latched)
		return 0;
	return (af->flags & PT_AF_RETRY_AT) != 0 && af->retry_at > 0;
}

static void parse_antiflap(const char *path, struct pt_data *d)
{
	struct pt_antiflap *af = &d->antiflap;
	int matched = 0;

	if (!read_file_lines(path, parse_antiflap_line, d, &matched) || !matched)
		return;
	af->present = 1;
	if (af_needs_retry_calc(af, d->has_uptime)) {
		af->retry_in_s = af->retry_at > d->uptime_s ?
			af->retry_at - d->uptime_s : 0;
		af->flags |= PT_AF_RETRY_IN;
	}
}

static void read_one_net_stat(const char *dir, const char *leaf,
			      uint64_t *out, uint16_t *mask, uint16_t bit)
{
	if (read_u64_file(dir, leaf, out))
		*mask |= bit;
}

static void read_net_dir(const char *dir, struct pt_net *n)
{
	int32_t spd = 0;

	if (!dir)
		return;
	if (read_str_leaf(dir, "operstate", n->state, sizeof(n->state)))
		n->present = 1;
	if (read_i32(dir, "speed", &spd) && spd >= 0) {
		n->speed = spd;
		n->has_speed = 1;
		n->present = 1;
	}
	if (read_str_leaf(dir, "duplex", n->duplex, sizeof(n->duplex)))
		n->present = 1;
	read_one_net_stat(dir, "statistics/rx_bytes", &n->rx_bytes, &n->has_stat, PT_STAT_RX_BYTES);
	read_one_net_stat(dir, "statistics/tx_bytes", &n->tx_bytes, &n->has_stat, PT_STAT_TX_BYTES);
	read_one_net_stat(dir, "statistics/rx_packets", &n->rx_packets, &n->has_stat, PT_STAT_RX_PKT);
	read_one_net_stat(dir, "statistics/tx_packets", &n->tx_packets, &n->has_stat, PT_STAT_TX_PKT);
	read_one_net_stat(dir, "statistics/rx_errors", &n->rx_errors, &n->has_stat, PT_STAT_RX_ERR);
	read_one_net_stat(dir, "statistics/tx_errors", &n->tx_errors, &n->has_stat, PT_STAT_TX_ERR);
	read_one_net_stat(dir, "statistics/rx_dropped", &n->rx_dropped, &n->has_stat, PT_STAT_RX_DROP);
	read_one_net_stat(dir, "statistics/tx_dropped", &n->tx_dropped, &n->has_stat, PT_STAT_TX_DROP);
	read_one_net_stat(dir, "statistics/rx_length_errors", &n->rx_length_errors,
			  &n->has_stat, PT_STAT_RX_LEN_ERR);
	if (n->has_stat != 0)
		n->present = 1;
}

static void sync_legacy_net(struct pt_data *d)
{
	if (d->pon.state[0] != '\0')
		copy_str(d->pon_state, sizeof(d->pon_state), d->pon.state);
	d->pon_speed = d->pon.speed;
	if (d->pon.duplex[0] != '\0')
		copy_str(d->pon_duplex, sizeof(d->pon_duplex), d->pon.duplex);
	d->pon_rx_pkt = d->pon.rx_packets;
	d->pon_tx_pkt = d->pon.tx_packets;
	d->pon_rx_drop = d->pon.rx_dropped;
	d->pon_tx_drop = d->pon.tx_dropped;
	d->lan_speed = d->lan.speed;
	if (d->lan.duplex[0] != '\0')
		copy_str(d->lan_duplex, sizeof(d->lan_duplex), d->lan.duplex);
}

static void read_ddm(const char *hwmon_dir, struct pt_data *d)
{
	if (!read_i32(hwmon_dir, "temp1_input", &d->temp_mc))
		return;
	d->has_ddm = 1;
	if (read_i32(hwmon_dir, "in0_input", &d->vcc_mv))
		d->ddm_flags |= PT_DDM_VCC;
	if (read_i32(hwmon_dir, "curr1_input", &d->bias_ma))
		d->ddm_flags |= PT_DDM_BIAS;
	if (read_i32(hwmon_dir, "power1_input", &d->tx_uw))
		d->ddm_flags |= PT_DDM_TX;
	if (read_i32(hwmon_dir, "power2_input", &d->rx_uw))
		d->ddm_flags |= PT_DDM_RX;
}

static void reset_epon_fields(struct pt_data *d)
{
	d->epon_present = 0;
	copy_str(d->mode, sizeof(d->mode), "unknown");
	d->sds_cfg[0] = '\0';
	d->rx_state[0] = '\0';
	d->llid0[0] = '\0';
	d->sidvalid[0] = '\0';
	d->laser = 0;
	d->sig_det = 0;
	d->rx_sync = 0;
	d->oam_up = 0;
	d->fec_corr = 0;
	d->fec_uncorr = 0;
	d->crc8 = 0;
	d->disc = 0;
	d->oam_rx = 0;
	d->oam_rx_drop = 0;
	d->oam_tx = 0;
	d->oam_tx_drop = 0;
	d->has_rpt_gate = 0;
	d->rpt0 = 0;
	d->gate0 = 0;
	d->has_gate_ana = 0;
	d->not_force_rpt = 0;
	d->hidden_gnt_cnt = 0;
	d->btb_gnt_cnt = 0;
}

static int read_epon_status(const char *primary, const char *fallback,
			    struct pt_data *d)
{
	int matched = 0;

	(void)read_file_lines(primary, parse_epon_line, d, &matched);
	if (matched)
		return 1;
	reset_epon_fields(d);
	if (!fallback)
		return 0;
	(void)read_file_lines(fallback, parse_epon_line, d, &matched);
	if (matched)
		return 1;
	reset_epon_fields(d);
	return 0;
}

void pt_collect_ex(const struct pt_paths *p, const char *epon_fallback,
		   struct pt_data *d)
{
	char buf[32];

	memset(d, 0, sizeof(*d));
	reset_epon_fields(d);
	copy_str(d->oamd_state, sizeof(d->oamd_state), "stopped");
	copy_str(d->auth, sizeof(d->auth), "n/a");
	copy_str(d->ctc_ver, sizeof(d->ctc_ver), "-");
	copy_str(d->pon_state, sizeof(d->pon_state), "down");
	copy_str(d->pon_duplex, sizeof(d->pon_duplex), "-");
	copy_str(d->lan_duplex, sizeof(d->lan_duplex), "-");
	d->eth_irq = -1;

	if (!p)
		return;
	d->epon_present = read_epon_status(p->epon_status, epon_fallback, d);
	(void)read_file_lines(p->epon_regs, parse_epon_reg_line, d, NULL);
	if (read_file_lines(p->oamd_status, parse_oamd_line, d, NULL))
		d->oamd_present = 1;
	read_ddm(p->hwmon_dir, d);
	if (read_str(p->thermal_temp, buf, sizeof(buf)) && parse_i32(buf, &d->soc_mc))
		d->has_soc = 1;
	read_net_dir(p->pon_dir, &d->pon);
	read_net_dir(p->lan_dir, &d->lan);
	read_net_dir(p->eth_dir, &d->eth);
	sync_legacy_net(d);
	parse_irqs(p->interrupts, d);
	parse_mem(p->meminfo, d);
	parse_uptime(p->uptime, d);
	parse_loadavg(p->loadavg, d);
	parse_stat(p->stat, d);
	parse_antiflap(p->antiflap_state, d);
}

void pt_collect(const struct pt_paths *p, struct pt_data *d)
{
	const char *fb = NULL;

	if (p && p->epon_status &&
	    strcmp(p->epon_status, PT_EPON_SYSFS_PATH) == 0)
		fb = PT_EPON_DEBUGFS_PATH;
	pt_collect_ex(p, fb, d);
}

static void fmt_dbm(int32_t uw, char *buf, size_t n)
{
	int x10 = pt_uw_to_dbm_x10(uw);
	int neg = x10 < 0;
	int mag = neg ? -x10 : x10;

	if (x10 <= -999)
		snprintf(buf, n, "no-signal");
	else
		snprintf(buf, n, "%s%d.%d dBm", neg ? "-" : "+", mag / 10, mag % 10);
}

static void render_af_prefix(const struct pt_antiflap *af, const char *mode, FILE *out)
{
	fprintf(out, "Anti-Flap       : %s (", mode);
	if (strcmp(mode, "parked") != 0)
		return;
	if ((af->flags & PT_AF_LATCHED) != 0 && af->latched)
		fputs("LATCHED OFF, ", out);
	else if ((af->flags & PT_AF_RETRY_IN) != 0)
		fprintf(out, "cooldown %" PRIu64 "s, ", af->retry_in_s);
	else
		fputs("cooldown, ", out);
}

static void render_antiflap_full(const struct pt_antiflap *af, FILE *out)
{
	const char *mode = (af->flags & PT_AF_MODE) ? af->mode : "unknown";
	const char *reason = (af->flags & PT_AF_REASON) ? af->reason : "-";

	render_af_prefix(af, mode, out);
	if ((af->flags & PT_AF_TRIPS) != 0) {
		if ((af->flags & PT_AF_MAX_TRIPS) != 0)
			fprintf(out, "trips %u/%u, ", af->trips, af->max_trips);
		else
			fprintf(out, "trips %u, ", af->trips);
	}
	if ((af->flags & PT_AF_FLAPS_SHORT) != 0 && (af->flags & PT_AF_FLAPS_LONG) != 0)
		fprintf(out, "flaps %u/%u, ", af->flaps_short, af->flaps_long);
	fprintf(out, "reason %s)\n", reason);
}

static void render_antiflap_compact(const struct pt_antiflap *af, FILE *out)
{
	const char *mode = (af->flags & PT_AF_MODE) ? af->mode : "unknown";

	fprintf(out, " antiflap=%s", mode);
	if (strcmp(mode, "parked") != 0)
		return;
	if ((af->flags & PT_AF_LATCHED) && af->latched)
		fputs("(latched)", out);
	else if (af->flags & PT_AF_RETRY_IN)
		fprintf(out, "(%" PRIu64 "s)", af->retry_in_s);
}

void pt_render_full(const struct pt_data *d, FILE *out)
{
	char txdb[20], rxdb[20];
	const char *st = d->oam_up ? "OPERATIONAL" : (d->rx_sync ? "SIGNAL LOCK" : "DOWN");

	fmt_dbm(d->tx_uw, txdb, sizeof(txdb));
	fmt_dbm(d->rx_uw, rxdb, sizeof(rxdb));
	fprintf(out, "Link ID         : %s LLID0 (%s)\n", d->mode, d->llid0[0] ? d->llid0 : "-");
	fprintf(out, "State           : %s (oamd %s, CTC %s, auth %s)\n",
		st, d->oamd_state, d->ctc_ver, d->auth);
	fprintf(out, "Optical TX      : %s (%s, %ld uW, %ld mA)\n",
		d->laser ? "ON" : "OFF", txdb, (long)d->tx_uw, (long)d->bias_ma);
	fprintf(out, "Optical RX      : %s (%ld uW, sig=%d sync=%d %s)\n",
		rxdb, (long)d->rx_uw, d->sig_det, d->rx_sync, d->rx_state);
	if (d->has_ddm) {
		fprintf(out, "Temp / Supply   : %ld.%ld C / %ld.%02ld V (SoC %ld.%ld C)\n",
			(long)(d->temp_mc / 1000), (long)(abs(d->temp_mc % 1000) / 100),
			(long)(d->vcc_mv / 1000), (long)(abs(d->vcc_mv % 1000) / 10),
			(long)(d->soc_mc / 1000), (long)(abs(d->soc_mc % 1000) / 100));
	}
	fprintf(out, "SerDes / PBO    : sds_cfg %s | sidvalid %s\n",
		d->sds_cfg[0] ? d->sds_cfg : "-", d->sidvalid[0] ? d->sidvalid : "-");
	fprintf(out, "OAM Counters    : reg %u | dereg %u | los %u | lost %u | err %u\n",
		d->reg, d->dereg, d->los, d->oam_lost, d->drv_err);
	fprintf(out, "FEC / CRC8      : corr %u | uncorr %u | crc8 %u | disc %u\n",
		d->fec_corr, d->fec_uncorr, d->crc8, d->disc);
	fprintf(out, "OAM PDUs        : rx %u (drop %u) | tx %u (drop %u)\n",
		d->oam_rx, d->oam_rx_drop, d->oam_tx, d->oam_tx_drop);
	fprintf(out, "pon0 Traffic    : %s %dM/%s | rx %llu (drop %llu) | tx %llu (drop %llu)\n",
		d->pon_state, d->pon_speed, d->pon_duplex,
		(unsigned long long)d->pon_rx_pkt, (unsigned long long)d->pon_rx_drop,
		(unsigned long long)d->pon_tx_pkt, (unsigned long long)d->pon_tx_drop);
	fprintf(out, "LAN1 / IRQ      : %dM/%s | eth0 IRQ %d (C0:%llu C1:%llu ERR:%llu)\n",
		d->lan_speed, d->lan_duplex, d->eth_irq,
		(unsigned long long)d->eth_c0, (unsigned long long)d->eth_c1,
		(unsigned long long)d->irq_err);
	fprintf(out, "Memory          : Free %u.%u MiB | Avail %u.%u MiB\n",
		d->mem_free_kb / 1024U, ((d->mem_free_kb % 1024U) * 10U) / 1024U,
		d->mem_avail_kb / 1024U, ((d->mem_avail_kb % 1024U) * 10U) / 1024U);
	if (d->antiflap.present)
		render_antiflap_full(&d->antiflap, out);
}

void pt_render_compact(const struct pt_data *d, FILE *out)
{
	char txdb[20], rxdb[20];

	fmt_dbm(d->tx_uw, txdb, sizeof(txdb));
	fmt_dbm(d->rx_uw, rxdb, sizeof(rxdb));
	fprintf(out, "%s oam=%s tx=%s(%s) rx=%s temp=%ld.%ldC fec=%u/%u dereg=%u mem=%u.%uM",
		d->mode, d->oam_up ? "up" : "down",
		d->laser ? "on" : "off", txdb, rxdb,
		(long)(d->temp_mc / 1000), (long)(abs(d->temp_mc % 1000) / 100),
		d->fec_corr, d->fec_uncorr, d->dereg,
		d->mem_avail_kb / 1024U, ((d->mem_avail_kb % 1024U) * 10U) / 1024U);
	if (d->has_gate_ana)
		fprintf(out, " not_force_rpt=%u hidden=%u btb=%u",
			d->not_force_rpt, d->hidden_gnt_cnt, d->btb_gnt_cnt);
	if (d->antiflap.present)
		render_antiflap_compact(&d->antiflap, out);
	fputc('\n', out);
}

static void json_write_char(FILE *out, unsigned char c)
{
	static const char specials[] = "\"\\\b\f\n\r\t";
	static const char mapped[] = "\"\\bfnrt";
	const char *hit = strchr(specials, (int)c);

	if (hit != NULL) {
		fputc('\\', out);
		fputc(mapped[hit - specials], out);
	} else if (c < 0x20) {
		fprintf(out, "\\u%04x", (unsigned int)c);
	} else {
		fputc((int)c, out);
	}
}

static void json_write_str(FILE *out, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	fputc('"', out);
	while (*p != '\0')
		json_write_char(out, *p++);
	fputc('"', out);
}

static void json_opt_str(FILE *out, const char *key, const char *val, int ok)
{
	fprintf(out, "\"%s\":", key);
	if (ok && val != NULL)
		json_write_str(out, val);
	else
		fputs("null", out);
}

static void json_opt_i32(FILE *out, const char *key, int32_t val, int ok)
{
	if (ok)
		fprintf(out, "\"%s\":%" PRId32, key, val);
	else
		fprintf(out, "\"%s\":null", key);
}

static void json_opt_u64(FILE *out, const char *key, uint64_t val, int ok)
{
	if (ok)
		fprintf(out, "\"%s\":%" PRIu64, key, val);
	else
		fprintf(out, "\"%s\":null", key);
}

static void json_opt_bool(FILE *out, const char *key, int val, int ok)
{
	if (ok)
		fprintf(out, "\"%s\":%s", key, val ? "true" : "false");
	else
		fprintf(out, "\"%s\":null", key);
}

static void render_json_sys(const struct pt_data *d, FILE *out)
{
	int has_eth_irq = d->eth_irq >= 0;

	fputs("\"sys\":{", out);
	json_opt_u64(out, "uptime_s", d->uptime_s, d->has_uptime);
	fputc(',', out);
	json_opt_str(out, "load1", d->load1, d->has_load);
	fputc(',', out);
	json_opt_str(out, "load5", d->load5, d->has_load);
	fputc(',', out);
	json_opt_str(out, "load15", d->load15, d->has_load);
	fputc(',', out);
	json_opt_u64(out, "mem_total_kb", d->mem_total_kb, (d->mem_flags & PT_MEM_TOTAL) != 0);
	fputc(',', out);
	json_opt_u64(out, "mem_free_kb", d->mem_free_kb, (d->mem_flags & PT_MEM_FREE) != 0);
	fputc(',', out);
	json_opt_u64(out, "mem_avail_kb", d->mem_avail_kb, (d->mem_flags & PT_MEM_AVAIL) != 0);
	fputc(',', out);
	json_opt_u64(out, "slab_kb", d->slab_kb, (d->mem_flags & PT_MEM_SLAB) != 0);
	fputc(',', out);
	json_opt_u64(out, "cpu_user", d->cpu_user, d->has_cpu);
	fputc(',', out);
	json_opt_u64(out, "cpu_sys", d->cpu_sys, d->has_cpu);
	fputc(',', out);
	json_opt_u64(out, "cpu_idle", d->cpu_idle, d->has_cpu);
	fputc(',', out);
	json_opt_u64(out, "cpu_iowait", d->cpu_iowait, d->has_cpu);
	fputc(',', out);
	json_opt_u64(out, "cpu_irq", d->cpu_irq, d->has_cpu);
	fputc(',', out);
	json_opt_u64(out, "cpu_softirq", d->cpu_softirq, d->has_cpu);
	fputc(',', out);
	json_opt_i32(out, "eth_irq", (int32_t)d->eth_irq, has_eth_irq);
	fputc(',', out);
	json_opt_u64(out, "eth_c0", d->eth_c0, has_eth_irq);
	fputc(',', out);
	json_opt_u64(out, "eth_c1", d->eth_c1, has_eth_irq);
	fputc(',', out);
	json_opt_u64(out, "irq_err", d->irq_err, d->has_irq_err);
	fputc('}', out);
}

static void render_json_optics(const struct pt_data *d, FILE *out)
{
	int has_tx = d->has_ddm && (d->ddm_flags & PT_DDM_TX) != 0;
	int has_rx = d->has_ddm && (d->ddm_flags & PT_DDM_RX) != 0;
	int tx_dbm_ok = has_tx && d->tx_uw > 0;
	int rx_dbm_ok = has_rx && d->rx_uw > 0;

	fputs("\"thermal\":{", out);
	json_opt_i32(out, "soc_mc", d->soc_mc, d->has_soc);
	fputc(',', out);
	json_opt_i32(out, "bosa_mc", d->temp_mc, d->has_ddm);
	fprintf(out, "},\"optics\":{\"has_ddm\":%s,", d->has_ddm ? "true" : "false");
	json_opt_i32(out, "temp_mc", d->temp_mc, d->has_ddm);
	fputc(',', out);
	json_opt_i32(out, "vcc_mv", d->vcc_mv, d->has_ddm && (d->ddm_flags & PT_DDM_VCC) != 0);
	fputc(',', out);
	json_opt_i32(out, "bias_ma", d->bias_ma, d->has_ddm && (d->ddm_flags & PT_DDM_BIAS) != 0);
	fputc(',', out);
	json_opt_i32(out, "tx_uw", d->tx_uw, has_tx);
	fputc(',', out);
	json_opt_i32(out, "rx_uw", d->rx_uw, has_rx);
	fputc(',', out);
	json_opt_i32(out, "tx_dbm_x10", tx_dbm_ok ? pt_uw_to_dbm_x10(d->tx_uw) : 0, tx_dbm_ok);
	fputc(',', out);
	json_opt_i32(out, "rx_dbm_x10", rx_dbm_ok ? pt_uw_to_dbm_x10(d->rx_uw) : 0, rx_dbm_ok);
	fputc('}', out);
}

static void json_rpt_gate_ratio(FILE *out, uint32_t rpt0, uint32_t gate0)
{
	uint64_t scaled = ((uint64_t)rpt0 * UINT64_C(1000) + (uint64_t)gate0 / UINT64_C(2)) /
			  (uint64_t)gate0;

	fprintf(out, ",\"rpt_gate_ratio\":%" PRIu64 ".%03" PRIu64,
		scaled / UINT64_C(1000), scaled % UINT64_C(1000));
}

static void render_json_pon_rpt(const struct pt_data *d, FILE *out)
{
	if (d->epon_present && d->has_rpt_gate && d->gate0 > 0)
		json_rpt_gate_ratio(out, d->rpt0, d->gate0);
	if (d->has_rpt_regs) {
		fputc(',', out);
		json_opt_u64(out, "rpt_timer", d->rpt_timer, 1);
		fputc(',', out);
		json_opt_u64(out, "rpt_timeout", d->rpt_timeout, 1);
	}
	if (d->has_gate_ana) {
		fputc(',', out);
		json_opt_u64(out, "not_force_rpt", d->not_force_rpt, 1);
		fputc(',', out);
		json_opt_u64(out, "hidden_gnt_cnt", d->hidden_gnt_cnt, 1);
		fputc(',', out);
		json_opt_u64(out, "btb_gnt_cnt", d->btb_gnt_cnt, 1);
	}
}

static void render_json_pon(const struct pt_data *d, FILE *out)
{
	int ok = d->epon_present;

	fputs("\"pon\":{", out);
	json_opt_str(out, "mode", d->mode, ok && d->mode[0] != '\0');
	fputc(',', out);
	json_opt_str(out, "sds_cfg", d->sds_cfg, ok && d->sds_cfg[0] != '\0');
	fputc(',', out);
	json_opt_str(out, "llid0", d->llid0, ok && d->llid0[0] != '\0');
	fputc(',', out);
	json_opt_str(out, "sidvalid", d->sidvalid, ok && d->sidvalid[0] != '\0');
	fputc(',', out);
	json_opt_i32(out, "laser", (int32_t)d->laser, ok);
	fputc(',', out);
	json_opt_i32(out, "signal_detect", (int32_t)d->sig_det, ok);
	fputc(',', out);
	json_opt_i32(out, "rx_sync", (int32_t)d->rx_sync, ok);
	fputc(',', out);
	json_opt_str(out, "rx_state", d->rx_state, ok && d->rx_state[0] != '\0');
	fputc(',', out);
	json_opt_i32(out, "oam_up", (int32_t)d->oam_up, ok);
	fputc(',', out);
	json_opt_u64(out, "fec_corr", d->fec_corr, ok);
	fputc(',', out);
	json_opt_u64(out, "fec_uncorr", d->fec_uncorr, ok);
	fputc(',', out);
	json_opt_u64(out, "crc8", d->crc8, ok);
	fputc(',', out);
	json_opt_u64(out, "disc", d->disc, ok);
	fputc(',', out);
	json_opt_u64(out, "oam_rx", d->oam_rx, ok);
	fputc(',', out);
	json_opt_u64(out, "oam_rx_drop", d->oam_rx_drop, ok);
	fputc(',', out);
	json_opt_u64(out, "oam_tx", d->oam_tx, ok);
	fputc(',', out);
	json_opt_u64(out, "oam_tx_drop", d->oam_tx_drop, ok);
	render_json_pon_rpt(d, out);
	fputc('}', out);
}

static void render_json_oamd(const struct pt_data *d, FILE *out)
{
	int ok = d->oamd_present;

	fprintf(out, "\"oamd\":{\"present\":%s,", ok ? "true" : "false");
	json_opt_str(out, "state", d->oamd_state, ok && d->oamd_state[0] != '\0');
	fputc(',', out);
	json_opt_str(out, "ctc_version", d->ctc_ver, ok && d->ctc_ver[0] != '\0');
	fputc(',', out);
	json_opt_str(out, "auth", d->auth, ok && d->auth[0] != '\0');
	fputc(',', out);
	json_opt_u64(out, "reg", d->reg, ok);
	fputc(',', out);
	json_opt_u64(out, "dereg", d->dereg, ok);
	fputc(',', out);
	json_opt_u64(out, "los", d->los, ok);
	fputc(',', out);
	json_opt_u64(out, "oam_lost", d->oam_lost, ok);
	fputc(',', out);
	json_opt_u64(out, "drv_err", d->drv_err, ok);
	fputc('}', out);
}

static void render_json_net_opt(FILE *out, const struct pt_net *n)
{
	if ((n->has_stat & PT_STAT_RX_LEN_ERR) != 0) {
		fputc(',', out);
		json_opt_u64(out, "rx_length_errors", n->rx_length_errors, 1);
	}
}

static void render_json_net_if(FILE *out, const char *name, const struct pt_net *n)
{
	fprintf(out, "\"%s\":{", name);
	json_opt_str(out, "state", n->state, n->present && n->state[0] != '\0');
	fputc(',', out);
	json_opt_i32(out, "speed", n->speed, n->present && n->has_speed);
	fputc(',', out);
	json_opt_str(out, "duplex", n->duplex, n->present && n->duplex[0] != '\0');
	fputc(',', out);
	json_opt_u64(out, "rx_bytes", n->rx_bytes, (n->has_stat & PT_STAT_RX_BYTES) != 0);
	fputc(',', out);
	json_opt_u64(out, "tx_bytes", n->tx_bytes, (n->has_stat & PT_STAT_TX_BYTES) != 0);
	fputc(',', out);
	json_opt_u64(out, "rx_packets", n->rx_packets, (n->has_stat & PT_STAT_RX_PKT) != 0);
	fputc(',', out);
	json_opt_u64(out, "tx_packets", n->tx_packets, (n->has_stat & PT_STAT_TX_PKT) != 0);
	fputc(',', out);
	json_opt_u64(out, "rx_errors", n->rx_errors, (n->has_stat & PT_STAT_RX_ERR) != 0);
	fputc(',', out);
	json_opt_u64(out, "tx_errors", n->tx_errors, (n->has_stat & PT_STAT_TX_ERR) != 0);
	fputc(',', out);
	json_opt_u64(out, "rx_dropped", n->rx_dropped, (n->has_stat & PT_STAT_RX_DROP) != 0);
	fputc(',', out);
	json_opt_u64(out, "tx_dropped", n->tx_dropped, (n->has_stat & PT_STAT_TX_DROP) != 0);
	render_json_net_opt(out, n);
	fputc('}', out);
}

static void render_json_antiflap(const struct pt_data *d, FILE *out)
{
	const struct pt_antiflap *af = &d->antiflap;
	int ok = af->present;

	fprintf(out, "\"antiflap\":{\"present\":%s,", ok ? "true" : "false");
	json_opt_str(out, "mode", af->mode, ok && (af->flags & PT_AF_MODE) != 0);
	fputc(',', out);
	json_opt_bool(out, "latched", af->latched, ok && (af->flags & PT_AF_LATCHED) != 0);
	fputc(',', out);
	json_opt_u64(out, "trips", af->trips, ok && (af->flags & PT_AF_TRIPS) != 0);
	fputc(',', out);
	json_opt_u64(out, "max_trips", af->max_trips, ok && (af->flags & PT_AF_MAX_TRIPS) != 0);
	fputc(',', out);
	json_opt_u64(out, "flaps_short", af->flaps_short, ok && (af->flags & PT_AF_FLAPS_SHORT) != 0);
	fputc(',', out);
	json_opt_u64(out, "flaps_long", af->flaps_long, ok && (af->flags & PT_AF_FLAPS_LONG) != 0);
	fputc(',', out);
	json_opt_u64(out, "retry_in_s", af->retry_in_s, ok && (af->flags & PT_AF_RETRY_IN) != 0);
	fputc(',', out);
	json_opt_str(out, "reason", af->reason, ok && (af->flags & PT_AF_REASON) != 0);
	fputc('}', out);
}

void pt_render_jsonl(const struct pt_data *d, FILE *out)
{
	fprintf(out, "{\"schema\":%d,", PT_SCHEMA_VERSION);
	render_json_sys(d, out);
	fputc(',', out);
	render_json_optics(d, out);
	fputc(',', out);
	render_json_pon(d, out);
	fputc(',', out);
	render_json_oamd(d, out);
	fputs(",\"net\":{", out);
	render_json_net_if(out, "pon0", &d->pon);
	fputc(',', out);
	render_json_net_if(out, "lan1", &d->lan);
	if (d->eth.present) {
		fputc(',', out);
		render_json_net_if(out, "eth0", &d->eth);
	}
	fputs("},", out);
	render_json_antiflap(d, out);
	fputs("}\n", out);
}

#ifndef PON_TRACK_NO_MAIN
static int parse_watch_arg(int argc, char **argv, int *idx)
{
	int sec = 2;

	if (*idx + 1 < argc && isdigit((unsigned char)argv[*idx + 1][0]))
		sec = (int)strtol(argv[++(*idx)], NULL, 10);
	return sec < 1 ? 1 : sec;
}

static int parse_args(int argc, char **argv, int *watch_sec, int *compact,
		      int *jsonl, const char **serve_addr)
{
	int i;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-w") == 0) {
			*watch_sec = parse_watch_arg(argc, argv, &i);
		} else if (strcmp(argv[i], "-c") == 0) {
			*compact = 1;
		} else if (strcmp(argv[i], "-j") == 0 || strcmp(argv[i], "--jsonl") == 0) {
			*jsonl = 1;
		} else if (strcmp(argv[i], "--serve") == 0 && i + 1 < argc) {
			*serve_addr = argv[++i];
		} else {
			fprintf(stderr, "Usage: pon-track [-w [SEC]] [-c] [-j|--jsonl] [--serve IP:PORT]\n");
			return strcmp(argv[i], "-h") == 0 ? 1 : -1;
		}
	}
	return 0;
}

static int parse_ipv4_port(const char *spec, struct sockaddr_in *addr)
{
	char ip[64];
	const char *colon = strrchr(spec, ':');
	size_t iplen;
	char *end = NULL;
	long port;

	if (!colon || colon == spec || colon[1] == '\0')
		return -1;
	iplen = (size_t)(colon - spec);
	if (iplen >= sizeof(ip))
		return -1;
	memcpy(ip, spec, iplen);
	ip[iplen] = '\0';
	port = strtol(colon + 1, &end, 10);
	if (!end || *end != '\0' || port < 1 || port > 65535)
		return -1;
	memset(addr, 0, sizeof(*addr));
	addr->sin_family = AF_INET;
	addr->sin_port = htons((uint16_t)port);
	return inet_pton(AF_INET, ip, &addr->sin_addr) == 1 ? 0 : -1;
}

static int send_all(int fd, const char *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		ssize_t n = send(fd, buf + off, len - off, 0);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

static long render_json_buf(const struct pt_paths *paths, char *body, size_t cap)
{
	struct pt_data d;
	FILE *mem;
	long blen;

	pt_collect(paths, &d);
	mem = fmemopen(body, cap, "w");
	if (!mem)
		return -1;
	pt_render_jsonl(&d, mem);
	blen = ftell(mem);
	if (fclose(mem) != 0 || blen <= 0 || (size_t)blen >= cap)
		return -1;
	return blen;
}

static void serve_reply(int fd, const struct pt_paths *paths, const char *req)
{
	static const char resp_404[] =
		"HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	static const char resp_405[] =
		"HTTP/1.0 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	static const char resp_500[] =
		"HTTP/1.0 500 Internal Server Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
	char body[4096];
	char hdr[256];
	long blen;
	int hlen;

	if (strncmp(req, "GET ", 4) != 0) {
		(void)send_all(fd, resp_405, sizeof(resp_405) - 1);
		return;
	}
	if (strncmp(req + 4, "/metrics ", 9) != 0 &&
	    strncmp(req + 4, "/ ", 2) != 0) {
		(void)send_all(fd, resp_404, sizeof(resp_404) - 1);
		return;
	}
	blen = render_json_buf(paths, body, sizeof(body));
	if (blen < 0) {
		(void)send_all(fd, resp_500, sizeof(resp_500) - 1);
		return;
	}
	hlen = snprintf(hdr, sizeof(hdr),
			"HTTP/1.0 200 OK\r\n"
			"Content-Type: application/json\r\n"
			"Cache-Control: no-store\r\n"
			"X-Content-Type-Options: nosniff\r\n"
			"Content-Length: %ld\r\n"
			"Connection: close\r\n\r\n", blen);
	if (hlen > 0 && (size_t)hlen < sizeof(hdr) &&
	    send_all(fd, hdr, (size_t)hlen) == 0)
		(void)send_all(fd, body, (size_t)blen);
}

static void handle_client(int fd, const struct pt_paths *paths)
{
	struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
	char req[512];
	ssize_t n;

	(void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	(void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	n = recv(fd, req, sizeof(req) - 1, 0);
	if (n > 0) {
		req[n] = '\0';
		serve_reply(fd, paths, req);
	}
}

static int run_http_server(const char *spec, const struct pt_paths *paths)
{
	struct sockaddr_in addr;
	int yes = 1;
	int sfd;

	if (parse_ipv4_port(spec, &addr) != 0) {
		fprintf(stderr, "pon-track: invalid --serve IP:PORT: %s\n", spec);
		return 2;
	}
	(void)signal(SIGPIPE, SIG_IGN);
	sfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sfd < 0)
		return 1;
	(void)setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
	    listen(sfd, 4) != 0) {
		perror("pon-track --serve");
		close(sfd);
		return 1;
	}
	for (;;) {
		int cfd = accept(sfd, NULL, NULL);
		if (cfd < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		handle_client(cfd, paths);
		close(cfd);
	}
	close(sfd);
	return 1;
}

static void render_once(const struct pt_paths *paths, int clear, int compact, int jsonl)
{
	struct pt_data d;

	pt_collect(paths, &d);
	if (clear)
		fputs("\033[H\033[2J", stdout);
	if (jsonl)
		pt_render_jsonl(&d, stdout);
	else if (compact)
		pt_render_compact(&d, stdout);
	else
		pt_render_full(&d, stdout);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	static const struct pt_paths pt_default_paths = {
		.epon_status = PT_EPON_SYSFS_PATH,
		.oamd_status = "/var/run/oamd.status",
		.hwmon_dir = "/sys/class/hwmon/hwmon0",
		.thermal_temp = "/sys/class/thermal/thermal_zone0/temp",
		.pon_dir = "/sys/class/net/pon0",
		.lan_dir = "/sys/class/net/lan1",
		.interrupts = "/proc/interrupts",
		.meminfo = "/proc/meminfo",
		.uptime = "/proc/uptime",
		.loadavg = "/proc/loadavg",
		.stat = "/proc/stat",
		.eth_dir = "/sys/class/net/eth0",
		.overlay_path = NULL,
		.antiflap_state = PT_ANTIFLAP_STATE_PATH,
		.epon_regs = PT_EPON_REGS_DEBUGFS_PATH,
	};
	int watch_sec = 0;
	int compact = 0;
	int jsonl = 0;
	const char *serve_addr = NULL;
	int rc = parse_args(argc, argv, &watch_sec, &compact, &jsonl, &serve_addr);
	int clear;

	if (rc != 0)
		return rc > 0 ? 0 : 2;
	if (serve_addr)
		return run_http_server(serve_addr, &pt_default_paths);
	clear = watch_sec > 0 && isatty(STDOUT_FILENO) && !compact && !jsonl;
	do {
		render_once(&pt_default_paths, clear, compact, jsonl);
		if (watch_sec > 0)
			sleep((unsigned int)watch_sec);
	} while (watch_sec > 0);
	return 0;
}
#endif
