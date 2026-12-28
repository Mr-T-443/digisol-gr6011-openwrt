#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Offline mock test suite for gr6011-antiflap laser-parking guard.

set -eu

REPO_ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SCRIPT="${REPO_ROOT}/openwrt-port/target/linux/realtek/base-files/usr/sbin/gr6011-antiflap"
PASS=0
FAIL=0
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

ok() { PASS=$((PASS + 1)); printf 'PASS: %s\n' "$1"; }
fail() { FAIL=$((FAIL + 1)); printf 'FAIL: %s\n' "$1" >&2; }

assert_eq() {
	got="$1"; want="$2"; name="$3"
	if [ "$got" = "$want" ]; then
		ok "$name"
	else
		fail "$name (got='$got', want='$want')"
	fi
}

setup_env() {
	rm -rf "$TMP/env"
	mkdir -p "$TMP/env/var/run" "$TMP/env/proc" \
		"$TMP/env/sys/kernel/debug/rtl9603d-pon" \
		"$TMP/env/sys/devices/platform/1b040000.pon"
	printf '1\n' > "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser"
	printf '0\n' > "$TMP/env/sys/kernel/debug/rtl9603d-pon/tx_dis"
	printf '100.00 0.00\n' > "$TMP/env/proc/uptime"
	: > "$TMP/env/oamd.log"
	cat > "$TMP/env/oamd-init" <<EOF
#!/bin/sh
printf '%s\n' "\$1" >> "${TMP}/env/oamd.log"
EOF
	chmod 0755 "$TMP/env/oamd-init"
	write_oamd 0 0 0 0
}

write_oamd() {
	cat > "$TMP/env/var/run/oamd.status" <<EOF
state up
deregistered $1
oam_lost $2
los $3
register_refused $4
EOF
}

set_time() {
	printf '%s.00 0.00\n' "$1" > "$TMP/env/proc/uptime"
}

run_af() {
	ANTIFLAP_ROOT="$TMP/env" \
	ANTIFLAP_NO_UCI=1 \
	ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" \
	"$SCRIPT" "$@" 2>/dev/null
}

get_state() {
	sed -n "s/^${1}=//p" "$TMP/env/var/run/gr6011-antiflap.state" | head -n1
}

# 1. Baseline idle + normal counters do not park.
setup_env
run_af check
assert_eq "$(get_state mode)" "monitoring" "initial baseline monitoring"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "1" "laser untouched on baseline"

set_time 110
write_oamd 1 0 0 0
run_af check
assert_eq "$(get_state short_count)" "1" "counts single dereg"
assert_eq "$(get_state mode)" "monitoring" "single flap stays monitoring"

# 2. Counter drop (oamd restart) does not trigger false flap burst.
set_time 120
write_oamd 0 0 0 0
run_af check
assert_eq "$(get_state short_count)" "1" "counter reset yields delta 0"
assert_eq "$(get_state mode)" "monitoring" "counter reset does not park"

# 3. Short-window burst (5 flaps in 120s) parks laser OFF + stops oamd.
set_time 130
write_oamd 2 2 0 0
run_af check
assert_eq "$(get_state mode)" "parked" "short-window burst parks laser"
assert_eq "$(get_state latched)" "0" "trip 1 enters cooldown (not latched)"
assert_eq "$(get_state trips)" "1" "trip count increments to 1"
assert_eq "$(get_state retry_at)" "430" "trip 1 cooldown = 300s"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "0" "laser forced to 0"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/tx_dis")" "0" "tx_dis left untouched on park"
assert_eq "$(tail -n1 "$TMP/env/oamd.log")" "stop" "oamd stopped on park"

# 4. Stays parked before retry_at; unparks cleanly at retry_at.
set_time 429
run_af check
assert_eq "$(get_state mode)" "parked" "stays parked before retry_at"
set_time 430
run_af check
assert_eq "$(get_state mode)" "monitoring" "auto-unparks at retry_at"
assert_eq "$(tail -n1 "$TMP/env/oamd.log")" "start" "oamd restarted on unpark"

# 5. Long-window storm (12 flaps in 600s) trips cooldown 2 (900s) and trip 3 latches OFF.
write_oamd 0 0 0 0
run_af check
set_time 500; write_oamd 3 0 0 0; run_af check
set_time 650; write_oamd 6 0 0 0; run_af check
set_time 800; write_oamd 9 0 0 0; run_af check
set_time 950; write_oamd 12 0 0 0; run_af check
assert_eq "$(get_state mode)" "parked" "long-window storm parks laser"
assert_eq "$(get_state trips)" "2" "trip count increments to 2"
assert_eq "$(get_state latched)" "0" "trip 2 still cooldown"
assert_eq "$(get_state retry_at)" "1850" "trip 2 backoff = 900s"

set_time 1850; run_af check
assert_eq "$(get_state mode)" "monitoring" "unparks after trip 2 cooldown"
write_oamd 0 0 0 0; run_af check
set_time 1860; write_oamd 5 0 0 0; run_af check
assert_eq "$(get_state mode)" "parked" "trip 3 parks laser"
assert_eq "$(get_state trips)" "3" "trip count increments to 3"
assert_eq "$(get_state latched)" "1" "trip 3 hard-latches OFF"
assert_eq "$(get_state retry_at)" "0" "latched has no auto-retry"

# Stays latched even far in future.
set_time 99999; run_af check
assert_eq "$(get_state mode)" "parked" "latched never auto-unparks"

# 6. Manual unpark resets latch & trips.
run_af unpark
assert_eq "$(get_state mode)" "monitoring" "manual unpark resumes monitoring"
assert_eq "$(get_state trips)" "0" "manual unpark resets trips"
assert_eq "$(get_state latched)" "0" "manual unpark clears latch"

# 7. Manual park hard-latches OFF immediately.
set_time 100010
run_af park "test_manual"
assert_eq "$(get_state mode)" "parked" "manual park sets parked"
assert_eq "$(get_state latched)" "1" "manual park hard-latches"
assert_eq "$(get_state reason)" "test_manual" "manual park stores reason"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "0" "manual park sets laser=0"

# 8. Unpark respects laser opt-in=0 (does not restart oamd).
: > "$TMP/env/oamd.log"
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=0 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" unpark 2>/dev/null
assert_eq "$(cat "$TMP/env/oamd.log")" "" "unpark keeps laser/oamd off when opt-in!=1"

# 9. Healthy link resets trip count after reset_s.
setup_env
set_time 100; write_oamd 0 0 0 0; run_af check
set_time 110; write_oamd 6 0 0 0; run_af check
assert_eq "$(get_state trips)" "1" "trip 1 recorded"
set_time 410; run_af check
set_time 420; write_oamd 0 0 0 0; run_af check
set_time 4700; write_oamd 0 0 0 0; run_af check
assert_eq "$(get_state trips)" "0" "stable window resets trip count"

# 10. Source switch (oamd -> sysfs) re-baselines cleanly without false trip.
setup_env
write_oamd 1 0 0 0
run_af check
rm -f "$TMP/env/var/run/oamd.status"
printf 'oam_rx=100 oam_tx=100 dereg=115 refused=0\n' > "$TMP/env/sys/devices/platform/1b040000.pon/epon_status"
set_time 110
run_af check
assert_eq "$(get_state mode)" "monitoring" "source switch oamd->sysfs does not false-trip"
assert_eq "$(get_state src)" "sysfs" "tracks active counter source"
assert_eq "$(get_state short_count)" "0" "source switch yields zero delta"

# 11. Status output & invalid arg exit code.
if run_af status | grep -q '^mode=monitoring$'; then
	ok "status prints mode"
else
	fail "status prints mode"
fi
if run_af bogus_cmd >/dev/null 2>&1; then
	fail "invalid arg should fail"
else
	ok "invalid arg returns nonzero"
fi

# 11. Disabled flag skips parking.
setup_env
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_ENABLED=0 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
assert_eq "$(get_state mode)" "disabled" "antiflap_enabled=0 disables guard"

# 12. Park writes laser=0, leaves tx_dis untouched (avoids TX_DIS_OPTIC_OE=1), and stops oamd with no write error.
setup_env
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" park "contract_check" 2>"$TMP/park_ok.err"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "0" "contract park laser=0"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/tx_dis")" "0" "contract park leaves tx_dis untouched"
if grep -q 'failed writing' "$TMP/park_ok.err"; then
	fail "park emitted unexpected write error"
else
	ok "park emits no write errors"
fi

# 13. Fail-closed: laser=0 and oamd stop still run if tx_dis is read-only.
setup_env
chmod 0444 "$TMP/env/sys/kernel/debug/rtl9603d-pon/tx_dis"
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" park "ro_txdis" 2>"$TMP/park.err"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "0" "fail-closed laser=0 when tx_dis ro"
assert_eq "$(tail -n1 "$TMP/env/oamd.log")" "stop" "fail-closed oamd stop when tx_dis ro"

# 14. Fail-closed: oamd stop still runs and tx_dis stays untouched if laser file missing.
setup_env
rm -f "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser"
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" park "no_laser" 2>/dev/null
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/tx_dis")" "0" "fail-closed tx_dis untouched without laser file"
assert_eq "$(tail -n1 "$TMP/env/oamd.log")" "stop" "fail-closed oamd stop without laser file"

# 15. Opt-in 1:1 Bad-Mode (NOT_FORCE_RPT) detector: default OFF emits zero warnings.
setup_env
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=997 gate0=1000 reg_req=1
gate_ana 0x036104=0x00000001 not_force_rpt=1
EOF
set_time 100; write_oamd 0 0 0 0; run_af check
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_off.err"
if grep -q 'NOT_FORCE_RPT' "$TMP/rpt_off.err"; then
	fail "rpt_warn default off should not emit warning"
else
	ok "rpt_warn default off emits zero warnings"
fi
if run_af status | grep -q '^rpt_warn=0$'; then
	ok "status exposes rpt_warn=0 when default off"
else
	fail "status missing rpt_warn=0"
fi

# 16. Opt-in ON with GOOD ratio 0.500 (not_force_rpt=0) + oam_lost delta stays silent.
setup_env
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=500 gate0=1000 reg_req=1
gate_ana 0x036104=0x00000000 not_force_rpt=0
EOF
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_good.err"
if grep -q 'NOT_FORCE_RPT' "$TMP/rpt_good.err"; then
	fail "rpt_warn good 0.500 should stay silent"
else
	ok "rpt_warn good 0.500 stays silent"
fi
assert_eq "$(get_state mode)" "monitoring" "rpt_warn good 0.500 stays monitoring"
if ANTIFLAP_RPT_WARN=1 run_af status | grep -q '^last_not_force_rpt=0$'; then
	ok "status exposes last_not_force_rpt=0"
else
	fail "status missing last_not_force_rpt=0"
fi

# 17. Opt-in ON with BAD ratio 0.997 (not_force_rpt=1) + oam_lost delta emits warning once, no park.
setup_env
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=997 gate0=1000 reg_req=1
gate_ana 0x036104=0x00000001 not_force_rpt=1
EOF
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_bad1.err"
if grep -q 'rpt0=997' "$TMP/rpt_bad1.err" && \
   grep -q 'gate0=1000' "$TMP/rpt_bad1.err" && \
   grep -q 'not_force_rpt=1' "$TMP/rpt_bad1.err"; then
	ok "rpt_warn bad 0.997 logs rpt0, gate0, and not_force_rpt"
else
	fail "rpt_warn bad 0.997 missing expected fields: $(cat "$TMP/rpt_bad1.err")"
fi
assert_eq "$(get_state mode)" "monitoring" "rpt_warn bad 0.997 does not auto-park"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "1" "rpt_warn bad 0.997 leaves laser=1"
assert_eq "$(cat "$TMP/env/oamd.log")" "" "rpt_warn bad 0.997 does not stop oamd"
if ANTIFLAP_RPT_WARN=1 run_af status | grep -q '^rpt_warn=1$'; then
	ok "status exposes rpt_warn=1"
else
	fail "status missing rpt_warn=1"
fi
if ANTIFLAP_RPT_WARN=1 run_af status | grep -q '^last_not_force_rpt=1$'; then
	ok "status exposes last_not_force_rpt=1"
else
	fail "status missing last_not_force_rpt=1"
fi

# Rate-limit: immediate next tick with another oam_lost delta suppresses duplicate warning.
set_time 120; write_oamd 0 2 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_bad2.err"
if grep -q 'NOT_FORCE_RPT' "$TMP/rpt_bad2.err"; then
	fail "rpt_warn should rate-limit repeat warning within cooldown"
else
	ok "rpt_warn rate-limits repeat warning within cooldown"
fi

# Also supports gate_ana line in epon_status when debugfs epon file is absent.
setup_env
cat > "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=960 gate0=1000 reg_req=1
gate_ana 0x036104=0x00000002 not_force_rpt=2
EOF
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_sysfs.err"
if grep -q 'rpt0=960' "$TMP/rpt_sysfs.err" && grep -q 'not_force_rpt=2' "$TMP/rpt_sysfs.err"; then
	ok "rpt_warn falls back to gate_ana line in epon_status"
else
	fail "rpt_warn epon_status fallback failed: $(cat "$TMP/rpt_sysfs.err")"
fi

# 18. Missing debugfs graceful fallback: no error, no warning.
setup_env
rm -f "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" "$TMP/env/sys/devices/platform/1b040000.pon/epon_status"
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_missing.err"
assert_eq "$(cat "$TMP/rpt_missing.err")" "" "missing debugfs emits no warning or error"
assert_eq "$(get_state mode)" "monitoring" "missing debugfs stays monitoring"

# 19. gate0 == 0 divide-safe check: no error, no false warning.
setup_env
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=10 gate0=0 reg_req=1
gate_ana 0x036104=0x00000003 not_force_rpt=3
EOF
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>"$TMP/rpt_zero.err"
assert_eq "$(cat "$TMP/rpt_zero.err")" "" "gate0=0 is divide-safe and silent"
assert_eq "$(get_state mode)" "monitoring" "gate0=0 stays monitoring"
assert_eq "$(get_state last_not_force_rpt)" "3" "gate0=0 still records last_not_force_rpt"

# 20. Raw 0x036104 hex decode shifts [31:16] (NOT_FORCE_RPT), never leaks low bits.
setup_env
cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
0x036104: 0x0000ff00
EOF
cat > "$TMP/env/sys/devices/platform/1b040000.pon/epon_status" <<'EOF'
cnt_032ea8 reg_ack=1 rpt0=500 gate0=1000 reg_req=1
EOF
set_time 100; write_oamd 0 0 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
assert_eq "$(get_state last_not_force_rpt)" "0" "raw 0x036104=0x0000ff00 decodes not_force_rpt=0"

cat > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon" <<'EOF'
0x036104: 0x00016500
EOF
set_time 110; write_oamd 0 1 0 0
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 ANTIFLAP_RPT_WARN=1 \
	ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
assert_eq "$(get_state last_not_force_rpt)" "1" "raw 0x036104=0x00016500 decodes not_force_rpt=1"

# 21. Cooldown retry resets EPON/PBO via epon_init while laser stays 0 before oamd start.
setup_env
: > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_init"
: > "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser"
set_time 100
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_REINIT_SLEEP_S=0 ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
cat > "$TMP/env/var/run/gr6011-antiflap.state" <<'EOF'
mode=parked
src=oamd
latched=0
trips=1
parked_at=100
retry_at=400
healthy_since=0
prev_dereg=-1
prev_lost=-1
prev_los=-1
prev_refused=-1
short_count=5
long_count=5
last_not_force_rpt=0
rpt_warn_at=0
reason=short_window_5_in_120s
EOF
set_time 405
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=1 \
	ANTIFLAP_REINIT_SLEEP_S=0 ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/laser")" "0" "retry keeps laser=0 before epon_init"
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_init")" "1" "retry writes 1 to epon_init"
assert_eq "$(tail -n1 "$TMP/env/oamd.log")" "start" "retry restarts oamd after epon_init"
assert_eq "$(get_state mode)" "monitoring" "retry returns to monitoring"

# 22. opt-in!=1 never writes epon_init or starts oamd on retry.
setup_env
: > "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_init"
: > "$TMP/env/oamd.log"
cat > "$TMP/env/var/run/gr6011-antiflap.state" <<'EOF'
mode=parked
src=oamd
latched=0
trips=1
parked_at=100
retry_at=400
healthy_since=0
prev_dereg=-1
prev_lost=-1
prev_los=-1
prev_refused=-1
short_count=5
long_count=5
last_not_force_rpt=0
rpt_warn_at=0
reason=short_window_5_in_120s
EOF
set_time 405
ANTIFLAP_ROOT="$TMP/env" ANTIFLAP_NO_UCI=1 ANTIFLAP_LASER_OPTIN=0 \
	ANTIFLAP_REINIT_SLEEP_S=0 ANTIFLAP_INIT_OAMD="$TMP/env/oamd-init" "$SCRIPT" check 2>/dev/null
assert_eq "$(cat "$TMP/env/sys/kernel/debug/rtl9603d-pon/epon_init")" "" "opt-in!=1 skips epon_init"
assert_eq "$(cat "$TMP/env/oamd.log")" "" "opt-in!=1 skips oamd start on retry"

printf '\nSUMMARY: %d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
