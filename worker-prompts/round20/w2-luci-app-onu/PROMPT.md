# Worker 2 (`w2-luci-app-onu`) — Add Native DG-GR6011 PON Support to `Mr-T-443/luci-app-onu`

**Isolation:** Clone `https://github.com/Mr-T-443/luci-app-onu.git` into `~/gr6011-workers/w2-luci-app-onu/luci-app-onu/`. Do NOT edit `~/routerv1`. Do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! Zero secrets, passwords, full MACs, public IPs, LLIDs, internal hostnames, `/home/` paths, or proprietary vendor bytes!

**Goal:** Extend `Mr-T-443/luci-app-onu` so **one lean LuCI package** seamlessly supports **BOTH**:
1. **Existing SFP ONU mode** (100% preserved — zero regressions to existing functionality!).
2. **Native DG-GR6011 (`RTL9603CVD` / `rtl9603d-pon`) built-in PON mode** (auto-detected when `/sys/kernel/debug/rtl9603d-pon/` exists or user selects `native` in UCI config!).

**Exact DG-GR6011 sysfs/debugfs interfaces (all already live-verified on OpenWrt `6.18.68`):**
- `/sys/kernel/debug/rtl9603d-pon/status`, `epon_status`, `laser`, `mode`, `serdes` (read-only telemetry; NEVER auto-write `laser` from GUI!).
- `/sys/class/hwmon/hwmon*/` (`gn25l95` DDM): temperature, supply voltage, TX bias current, TX power, RX power (convert cleanly to °C / V / mA / dBm!).
- `oamd` process / `ubus call service list '{"name":"oamd"}'` + `/sys/class/net/pon0/statistics/{rx_bytes,tx_bytes,rx_packets,tx_packets}` + `operstate` + `pppoe-wan` status (`ubus call network.interface.wan status`).
- Optional FXS summary card (shown **ONLY** if `/dev/rtkfxs0` or `/usr/sbin/rtkfxs_selftest` exists!): runs read-only `rtkfxs_selftest --status` (passive, zero DMA churn) to show `state`, `linefeed`, `hook`, `fw_ver`.

**Implementation rules:**
- **Read existing repo structure & style first** (Makefile, `rpcd`/ACL JSON, `menu.d`, `luci` JS view or Lua CBI — follow the repo's exact convention!).
- **Stay ultra-lean:** zero heavy dependencies (only standard LuCI + `rpcd`/`uclient`/shell/ucode already in repo!).
- **Backend selector in UCI/UI:** `auto` (default: prefers native `rtl9603d-pon` if present, else SFP ONU!), `native`, `sfp`.
- **Safe read-only telemetry:** ACL JSON grants read-only access only to the exact required files/ubus calls; never expose `CONFIG_DEVMEM`, never trigger ringing or toggle laser silently!
- **Validate everything:** `sh -n`, `json` validation (`python3 -m json.tool`), `node --check` (if JS), `luac -p` (if Lua), Makefile syntax check, privacy grep.
- **Commit & push cleanly to `Mr-T-443/luci-app-onu`** (default branch — `main`/`master` — per user instruction so it's immediately usable by our weekly release CI!).

**Output:** Write concise report (exact files added/changed, backend detection, ACL summary, test results) to `~/gr6011-workers/w2-luci-app-onu/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
