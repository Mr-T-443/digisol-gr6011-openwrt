// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#define GR6011_TIDY_NO_MAIN 1
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "gr6011_tidy.h"

static void write_file(const char *path, const char *txt)
{
	FILE *fp = fopen(path, "w");

	assert(fp != NULL);
	fputs(txt, fp);
	fclose(fp);
}

int main(void)
{
	char tmpl[] = "/tmp/test_tidy_XXXXXX";
	char *dir = mkdtemp(tmpl);
	char path[256], stale[256], fresh[256], keep[256], oldlog[256];
	struct tidy_meminfo mi;
	struct tidy_opts opt = {
		.low_avail_kb = 8192,
		.crit_avail_kb = 5120,
		.min_cached_kb = 4096,
		.min_sreclaim_kb = 2048,
	};
	struct utimbuf ut;
	int64_t now = 2000000000LL;

	assert(dir != NULL);
	snprintf(path, sizeof(path), "%s/meminfo", dir);
	write_file(path,
		   "MemTotal:          53848 kB\n"
		   "MemFree:           20000 kB\n"
		   "MemAvailable:      28000 kB\n"
		   "Buffers:               0 kB\n"
		   "Cached:            12000 kB\n"
		   "SReclaimable:       3000 kB\n"
		   "Dirty:                 4 kB\n");
	assert(tidy_parse_meminfo(path, &mi) == 0);
	assert(mi.total_kb == 53848 && mi.avail_kb == 28000 && mi.sreclaim_kb == 3000 && mi.dirty_kb == 4);
	assert(tidy_decide_drop(&mi, &opt, 0) == 0);

	mi.avail_kb = 7000;
	assert(tidy_decide_drop(&mi, &opt, 0) == 1);
	mi.avail_kb = 4000;
	assert(tidy_decide_drop(&mi, &opt, 1) == 3);
	mi.avail_kb = 6000;
	assert(tidy_decide_drop(&mi, &opt, 1) == 0);
	mi.avail_kb = 4000;
	mi.cached_kb = 1000;
	assert(tidy_decide_drop(&mi, &opt, 0) == 3);
	mi.avail_kb = 28000;
	opt.force = 1;
	assert(tidy_decide_drop(&mi, &opt, 0) == 1);
	mi.cached_kb = 12000;
	assert(tidy_decide_drop(&mi, &opt, 0) == 1);

	assert(tidy_is_stale_name("tmp.abc123") == 1);
	assert(tidy_is_stale_name("foo.log.old") == 1);
	assert(tidy_is_stale_name("fw.bin") == 0);
	assert(tidy_is_stale_name("dhcp.leases") == 0);
	assert(tidy_is_stale_name("tmp.") == 0);

	snprintf(stale, sizeof(stale), "%s/tmp.stale1", dir);
	snprintf(fresh, sizeof(fresh), "%s/tmp.fresh1", dir);
	snprintf(keep, sizeof(keep), "%s/keep.txt", dir);
	snprintf(oldlog, sizeof(oldlog), "%s/app.log.old", dir);
	write_file(stale, "x");
	write_file(fresh, "x");
	write_file(keep, "x");
	write_file(oldlog, "x");
	ut.actime = ut.modtime = (time_t)(now - 30000);
	assert(utime(stale, &ut) == 0);
	assert(utime(keep, &ut) == 0);
	assert(utime(oldlog, &ut) == 0);
	ut.actime = ut.modtime = (time_t)(now - 60);
	assert(utime(fresh, &ut) == 0);

	assert(tidy_clean_tmp(dir, 21600, 1, now) == 2);
	assert(access(stale, F_OK) == 0);
	assert(tidy_clean_tmp(dir, 21600, 0, now) == 2);
	assert(access(stale, F_OK) != 0);
	assert(access(oldlog, F_OK) != 0);
	assert(access(fresh, F_OK) == 0);
	assert(access(keep, F_OK) == 0);

	unlink(path);
	unlink(fresh);
	unlink(keep);
	rmdir(dir);
	puts("gr6011-tidy unit tests PASSED");
	return 0;
}
