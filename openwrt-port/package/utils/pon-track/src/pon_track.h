/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef PON_TRACK_H
#define PON_TRACK_H

#include <stdint.h>
#include <stdio.h>

#define PT_STAT_RX_BYTES (1U << 0)
#define PT_STAT_TX_BYTES (1U << 1)
#define PT_STAT_RX_PKT   (1U << 2)
#define PT_STAT_TX_PKT   (1U << 3)
#define PT_STAT_RX_ERR   (1U << 4)
#define PT_STAT_TX_ERR   (1U << 5)
#define PT_STAT_RX_DROP    (1U << 6)
#define PT_STAT_TX_DROP    (1U << 7)
#define PT_STAT_RX_LEN_ERR (1U << 8)

#define PT_MEM_TOTAL (1U << 0)
#define PT_MEM_FREE  (1U << 1)
#define PT_MEM_AVAIL (1U << 2)
#define PT_MEM_SLAB  (1U << 3)

#define PT_DDM_VCC  (1U << 0)
#define PT_DDM_BIAS (1U << 1)
#define PT_DDM_TX   (1U << 2)
#define PT_DDM_RX   (1U << 3)

#define PT_AF_MODE        (1U << 0)
#define PT_AF_LATCHED     (1U << 1)
#define PT_AF_TRIPS       (1U << 2)
#define PT_AF_MAX_TRIPS   (1U << 3)
#define PT_AF_FLAPS_SHORT (1U << 4)
#define PT_AF_FLAPS_LONG  (1U << 5)
#define PT_AF_RETRY_AT    (1U << 6)
#define PT_AF_RETRY_IN    (1U << 7)
#define PT_AF_REASON      (1U << 8)

struct pt_paths {
	const char *epon_status;
	const char *oamd_status;
	const char *hwmon_dir;
	const char *thermal_temp;
	const char *pon_dir;
	const char *lan_dir;
	const char *interrupts;
	const char *meminfo;
	/* Optional telemetry sources (may be NULL). */
	const char *uptime;
	const char *loadavg;
	const char *stat;
	const char *eth_dir;
	const char *overlay_path;
	const char *antiflap_state;
	const char *epon_regs;
};

struct pt_antiflap {
	int present;
	uint16_t flags;
	char mode[16];
	int latched;
	uint32_t trips;
	uint32_t max_trips;
	uint32_t flaps_short;
	uint32_t flaps_long;
	uint64_t retry_at;
	uint64_t retry_in_s;
	char reason[64];
};

struct pt_net {
	int present;
	char state[16];
	int has_speed;
	int speed;
	char duplex[12];
	uint16_t has_stat;
	uint64_t rx_bytes;
	uint64_t tx_bytes;
	uint64_t rx_packets;
	uint64_t tx_packets;
	uint64_t rx_errors;
	uint64_t tx_errors;
	uint64_t rx_dropped;
	uint64_t tx_dropped;
	uint64_t rx_length_errors;
};

struct pt_data {
	int epon_present;
	char mode[16];
	char sds_cfg[16];
	char rx_state[16];
	char llid0[16];
	char sidvalid[16];
	int laser;
	int sig_det;
	int rx_sync;
	int oam_up;
	uint32_t fec_corr;
	uint32_t fec_uncorr;
	uint32_t crc8;
	uint32_t disc;
	uint32_t oam_rx;
	uint32_t oam_rx_drop;
	uint32_t oam_tx;
	uint32_t oam_tx_drop;
	int has_rpt_gate;
	uint32_t rpt0;
	uint32_t gate0;
	int has_rpt_regs;
	uint32_t rpt_timer;
	uint32_t rpt_timeout;
	int has_gate_ana;
	uint32_t not_force_rpt;
	uint32_t hidden_gnt_cnt;
	uint32_t btb_gnt_cnt;

	int oamd_present;
	char oamd_state[16];
	char ctc_ver[16];
	char auth[16];
	uint32_t reg;
	uint32_t dereg;
	uint32_t los;
	uint32_t oam_lost;
	uint32_t drv_err;

	int has_ddm;
	uint8_t ddm_flags;
	int32_t temp_mc;
	int32_t vcc_mv;
	int32_t bias_ma;
	int32_t tx_uw;
	int32_t rx_uw;
	int has_soc;
	int32_t soc_mc;

	struct pt_net pon;
	struct pt_net lan;
	struct pt_net eth;

	char pon_state[16];
	int pon_speed;
	char pon_duplex[12];
	uint64_t pon_rx_pkt;
	uint64_t pon_tx_pkt;
	uint64_t pon_rx_drop;
	uint64_t pon_tx_drop;

	int lan_speed;
	char lan_duplex[12];

	int eth_irq;
	uint64_t eth_c0;
	uint64_t eth_c1;
	int has_irq_err;
	uint64_t irq_err;

	uint8_t mem_flags;
	uint32_t mem_total_kb;
	uint32_t mem_free_kb;
	uint32_t mem_avail_kb;
	uint32_t slab_kb;

	int has_uptime;
	uint64_t uptime_s;

	int has_load;
	char load1[16];
	char load5[16];
	char load15[16];

	int has_cpu;
	uint64_t cpu_user;
	uint64_t cpu_sys;
	uint64_t cpu_idle;
	uint64_t cpu_iowait;
	uint64_t cpu_irq;
	uint64_t cpu_softirq;

	struct pt_antiflap antiflap;
};

int pt_uw_to_dbm_x10(int32_t uw);
void pt_collect(const struct pt_paths *p, struct pt_data *d);
void pt_render_full(const struct pt_data *d, FILE *out);
void pt_render_compact(const struct pt_data *d, FILE *out);
void pt_render_jsonl(const struct pt_data *d, FILE *out);

#endif
