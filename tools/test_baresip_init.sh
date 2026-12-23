#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu

fail() {
	echo "FAIL: $1" >&2
	exit 1
}

root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
files=$root/openwrt-port/package/baresip-mod-rtkfxs/files
init=$files/baresip-rtkfxs.init
setup=$files/gr6011-voip-setup
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
out="$tmp/test dir"
log=$tmp/log
unset SIP_USER SIP_PASSWORD SIP_REGISTRAR SIP_DISPLAY_NAME

sh -n "$init"
sh -n "$setup"

# Scan the five tracked inputs without echoing a possible match.
for file in "$init" "$setup" "$files/config.template" "$files/accounts.template" "$root/tools/test_baresip_init.sh"; do
	awk '
		/([[:xdigit:]][[:xdigit:]][:-]){5}[[:xdigit:]][[:xdigit:]]/ { bad = 1 }
		/([[:xdigit:]]+:){4}|[[:xdigit:]]+::[[:xdigit:]]+/ { bad = 1 }
		/LLID[[:space:]]*[:=][[:space:]]*[0-9]|BEGIN [A-Z ]*PRIVATE KEY|[A-Za-z0-9+\/]{64}/ { bad = 1 }
		/(auth_pass|auth_user|SIP_PASSWORD|SIP_REGISTRAR|SIP_USER)=["\047]?[[:alnum:]]/ { bad = 1 }
		/<sip:[[:alnum:]]+@|@[[:alnum:]-]+\.[[:alpha:]]+/ { bad = 1 }
		{
			gsub(/(^|[^0-9])(0\.0\.0\.0|127\.0\.0\.1)([^0-9]|$)/, "")
			if (/([0-9]+\.){3}[0-9]+/) bad = 1
		}
		END { exit bad }
	' "$file" || fail "privacy scan of $file"
done

modes() {
	[ "$(stat -c %a "$out")" = 700 ] || fail 'directory permissions'
	[ "$(stat -c %a "$out/accounts")" = 600 ] || fail 'accounts permissions'
	[ "$(stat -c %a "$out/config")" = 600 ] || fail 'config permissions'
}

# Use loopback only. No SIP process or device access is needed.
peer=127.0.0.1
"$setup" --lan-test "$peer" --out-dir "$out" >"$log" 2>&1
modes
cmp "$files/config.template" "$out/config"
grep -Fq "@$peer>;regint=0;" "$out/accounts" || fail 'LAN registration'
if grep -Eq 'auth_|<SIP_' "$out/accounts"; then fail 'LAN credentials'; fi

# Generate disposable fixtures and ensure LAN mode ignores them.
export SIP_USER="$$-test" SIP_PASSWORD="$$%&!" SIP_REGISTRAR="$peer:5060"
export SIP_DISPLAY_NAME="Line $$"
"$setup" --out-dir "$out" --lan-test "sip:$$@$peer:5061" >>"$log" 2>&1
grep -Fq "<sip:$$@$peer:5061>;regint=0;" "$out/accounts" || fail 'LAN URI'
if grep -Fq "$SIP_PASSWORD" "$out/accounts"; then fail 'LAN leaked password'; fi

# Replace a permissive account file without writing to the old inode.
chmod 755 "$out"
chmod 644 "$out/accounts"
ln "$out/accounts" "$tmp/old"
"$setup" --out-dir "$out" >>"$log" 2>&1
modes
sed "s/<SIP_USER>/$SIP_USER/g; s/<SIP_REGISTRAR>/$SIP_REGISTRAR/" \
	"$files/accounts.template" >"$tmp/expected"
IFS= read -r line <"$tmp/expected"
printf '"%s" %s%s%s\n' "$SIP_DISPLAY_NAME" "${line%<SIP_PASSWORD>*}" \
	"$SIP_PASSWORD" "${line#*<SIP_PASSWORD>}" >"$tmp/expected"
cmp -s "$tmp/expected" "$out/accounts" || fail 'provisioned account'

reject() {
	if "$setup" --out-dir "$out" "$@" </dev/null >>"$log" 2>&1; then
		fail 'invalid provisioning accepted'
	fi
	cmp -s "$tmp/expected" "$out/accounts" || fail 'failed setup changed accounts'
}

reject --password "$SIP_PASSWORD"
reject --lan-test ''
reject --lan-test 'sip:<SIP_USER>@<SIP_REGISTRAR>'
reject --lan-test "sip:$$:$$@$peer"
SIP_USER='' reject
SIP_PASSWORD='' reject
SIP_REGISTRAR='' reject
SIP_USER='<SIP_USER>' reject
SIP_PASSWORD='<SIP_PASSWORD>' reject
SIP_REGISTRAR='<SIP_REGISTRAR>' reject
SIP_DISPLAY_NAME='<SIP_DISPLAY_NAME>' reject
SIP_PASSWORD="$SIP_PASSWORD;regint=0" reject
SIP_PASSWORD="$(printf '%01024d' 0)" reject
SIP_USER="$SIP_USER
" reject

# Source the rc.common hooks and capture procd actions in the sandbox.
logger() { echo "$*" >>"$log"; echo logged >"$tmp/logged"; }
procd_open_instance() { echo open >>"$tmp/procd"; }
procd_set_param() { echo "$*" >>"$tmp/procd"; }
procd_close_instance() { echo close >>"$tmp/procd"; }
# shellcheck disable=SC1090
. "$init"
[ "$START/$USE_PROCD/$EXTRA_COMMANDS" = 98/1/check ] || fail 'rc.common settings'
# shellcheck disable=SC2034
config_dir=$out

refuse() {
	if check >>"$log" 2>&1; then fail 'check accepted unready service'; fi
	: >"$tmp/procd"
	: >"$tmp/logged"
	start_service
	[ -s "$tmp/logged" ] || fail 'missing refusal log'
	[ ! -s "$tmp/procd" ] || fail 'started unready service'
}

device=$tmp/missing
refuse
# shellcheck disable=SC2034
device=/dev/null
check >>"$log" 2>&1
start_service
if [ -x /usr/bin/taskset ]; then
	printf 'open\ncommand /usr/bin/taskset 1 /usr/bin/baresip -f %s\nrespawn 3600 5 5\nclose\n' "$out" >"$tmp/want"
else
	printf 'open\ncommand /usr/bin/baresip -f %s\nrespawn 3600 5 5\nclose\n' "$out" >"$tmp/want"
fi
cmp "$tmp/want" "$tmp/procd"
rm "$out/accounts"
refuse
echo '# no active account' >"$out/accounts"
refuse
cp "$files/accounts.template" "$out/accounts"
refuse
for placeholder in '<SIP_USER>' '<SIP_PASSWORD>' '<SIP_REGISTRAR>'; do
	printf '<sip:%s@%s>;auth_pass=%s\n' "$SIP_USER" "$peer" "$placeholder" >"$out/accounts"
	refuse
done

for value in "$SIP_PASSWORD" "$SIP_USER" "$SIP_DISPLAY_NAME"; do
	if grep -Fq "$value" "$log" "$tmp/old" "$out/config" "$tmp/procd"; then
		fail 'credential disclosure'
	fi
done
# Test optional IMS-compatible overrides (outbound, alternate auth identity, regint, listen, rtp_ports)
alt_id="alt-$$"
ob_uri="sip:$peer:5060"
env SIP_OUTBOUND="$ob_uri" SIP_AUTH_USER="$alt_id" SIP_REGINT=1200 \
	SIP_LISTEN="$peer:5060" SIP_RTP_PORTS="10000-10020" \
	"$setup" --out-dir "$out" >>"$log" 2>&1
modes
grep -Fq ";outbound=\"$ob_uri\";regint=1200;" "$out/accounts" || fail 'outbound/regint override'
grep -Fq ";$(printf 'auth_%s=%s;' user "$alt_id")" "$out/accounts" || fail 'alternate auth identity override'
grep -Fq "sip_listen		$peer:5060" "$out/config" || fail 'sip_listen override'
grep -Fq "rtp_ports		10000-10020" "$out/config" || fail 'rtp_ports override'
if grep -Eq '^module[[:space:]]+stdio\.so' "$out/config"; then fail 'stdio.so enabled under procd'; fi
echo 'baresip init and setup tests passed'
