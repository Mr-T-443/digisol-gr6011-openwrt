# wan-failover (Zero-mwan3 OpenWrt WAN -> WWAN Failover Guard)

Lightweight, pure POSIX `sh` failover guard for OpenWrt routers without `mwan3`.
Procd-managed with RAM-only runtime state under `/var/run` (zero flash writes).

## How It Works

1. **Direct primary probing**: Queries `ubus call network.interface.<primary> status` for `up` and `l3_device` (works for both PPPoE `pppoe-wan` and DHCP interfaces such as `wan_r3`), then runs `ping -I <l3_device>` against configurable probe targets (`1.1.1.1 9.9.9.9 8.8.8.8`).
2. **Instant link-down fallback**: If the primary interface is down (`up != true` or no `l3_device`) and the backup interface (`wwan`, normally at metric `100`) is up, immediately installs a default route override at metric `5` via the backup gateway/device.
3. **Blackhole detection**: If the primary interface is up but all probe targets fail for `fail_threshold` consecutive polls (default `3` x `10s` = `30s`), installs the metric `5` override route via the backup interface.
4. **Failback hysteresis**: While on backup, primary probes continue directly on `<l3_device>`. Failback removes the metric `5` override only after `pass_threshold` consecutive passing polls (default `12` x `10s` = `2 min` steady WAN), preventing oscillation onto a flaky link. Any probe failure resets the recovery counter.
5. **Clean teardown & backup-drop recovery**: Removes the metric `5` override immediately if the backup interface disconnects or when the daemon stops (`INT`/`TERM`/`HUP`/`EXIT` trap).
6. **Hooks**: On failover, failback, or backup-disconnect cleanup, invokes `chronyc onoffline` and `/usr/sbin/onu-sync auto` if executable.

## Install on OpenWrt

```sh
install -m 0755 wan-failover /usr/sbin/wan-failover
install -m 0755 wan-failover.init /etc/init.d/wan-failover
/etc/init.d/wan-failover enable
/etc/init.d/wan-failover start
```

Ensure your backup interface (e.g. `wwan`) is configured with a higher default route metric (default `100`) in `/etc/config/network`:

```text
config interface 'wwan'
    option proto 'dhcp'
    option metric '100'
```

## Configuration

Settings can be overridden via UCI (`/etc/config/wan_failover`, section `main`) or environment variables:

| UCI (`wan_failover.main.*`) | Environment Variable | Default | Description |
| --- | --- | --- | --- |
| `enabled` | `WAN_FAILOVER_ENABLED` | `1` | Enable (`1`) or disable (`0`) guard |
| `primary_iface` | `WAN_FAILOVER_PRIMARY` | `wan` | Logical primary interface (`wan`, `wan_r3`, etc.) |
| `backup_iface` | `WAN_FAILOVER_BACKUP` | `wwan` | Logical backup interface |
| `backup_metric` | `WAN_FAILOVER_BACKUP_METRIC` | `100` | Expected baseline backup route metric |
| `override_metric` | `WAN_FAILOVER_OVERRIDE_METRIC` | `5` | Temporary default route metric during failover |
| `probe_targets` | `WAN_FAILOVER_PROBE_TARGETS` | `1.1.1.1 9.9.9.9 8.8.8.8` | Space-separated ping targets (any 1 pass = healthy) |
| `poll_s` | `WAN_FAILOVER_POLL_S` | `10` | Poll interval in seconds |
| `fail_threshold` | `WAN_FAILOVER_FAIL_THRESHOLD` | `3` | Consecutive probe failures before blackhole failover |
| `pass_threshold` | `WAN_FAILOVER_PASS_THRESHOLD` | `12` | Consecutive steady passes before failback |
| `ping_count` | `WAN_FAILOVER_PING_COUNT` | `1` | ICMP echo count per target |
| `ping_timeout` | `WAN_FAILOVER_PING_TIMEOUT` | `2` | Per-ping timeout in seconds |

## CLI Subcommands

```sh
wan-failover daemon   # Run continuous monitor loop (used by procd)
wan-failover check    # Run one evaluation cycle and exit
wan-failover status   # Print current state, devices, override status, and counters
```

## Offline Verification

```sh
sh -n tools/wan-failover/wan-failover tools/wan-failover/wan-failover.init tools/wan-failover/test_wan_failover.sh
shellcheck -s sh tools/wan-failover/wan-failover tools/wan-failover/wan-failover.init tools/wan-failover/test_wan_failover.sh
sh tools/wan-failover/test_wan_failover.sh
```
