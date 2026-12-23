# Worker 2 (`w2-luci-app-onu-ui`) — Fix Native DG-GR6011 UI in `Mr-T-443/luci-app-onu` (Match SFP Visual Quality!)

**Isolation:** Work ONLY in `~/gr6011-workers/w2-luci-app-onu/luci-app-onu/` (repo `Mr-T-443/luci-app-onu`, `main` @ `8d9e90b`). Do NOT edit `~/routerv1`. Commit & push directly to `Mr-T-443/luci-app-onu` `main` when all checks pass.

**Reference screenshots on disk (LOOK AT BOTH before editing!):**
- Current cursed native UI: `~/images/from_gr6011.jpeg`
- Target visual quality (existing SFP UI): `~/images/from_r3.jpeg`

**6 exact bugs to fix (seen live in `~/images/from_gr6011.jpeg`):**
1. **Page title & tabs leak SFP terminology in `native` mode:**
   - Title still says `SFP ONU` → show **`DG-GR6011 PON ONU`** (with subtitle `RTL9603CVD Built-in EPON • gn25l95 DDM • Native OpenWrt`) when `backend === 'native'` (keep `SFP ONU` when `backend === 'sfp'`).
   - **HIDE** the `SFP Cages (sfp1 & sfp2)` tab completely in `native` mode! Show clean native tabs: **`Overview & Diagnostics`**, **`EPON & SerDes`**, **`FXS Port`** (only if `fxs.present === true`), and **`Live Charts`** (reuse existing chart rendering with RX/TX dBm, temp, `pon0` throughput, RAM!).
2. **Broken CSS / jammed label-value pairs:**
   - Every card rendered `Backendnative`, `Modeepon`, `oamdstopped`, `RX Power-23.01 dBm`, `Voltage3.25 V`, `Temp27.7 °C`, `StateIDLE...` with **zero spacing/table layout** because the native branch didn't reuse the repo's existing styled card/row/badge/table CSS classes from `from_r3.jpeg`!
   - Reuse the **exact same CSS classes** (status header bar with green/amber/red pills, 4 top KPI hero cards, clean 2-column key-value `<table>` panels with muted labels left + crisp bold values right, monospace code badges)!
3. **Greedy `ucode` FXS regex bug (`root/usr/share/rpcd/ucode/luci.onu`):**
   - Live `ubus call luci.onu status` returned the ENTIRE multiline tail inside `fxs.state`, `fxs.linefeed`, `fxs.hook`, and `fxs.fw_ver`!
   - Fix regexes to match single tokens/values cleanly (stop at whitespace/newline `\n`), e.g.:
     - `state`: `IDLE (3)`
     - `fw_loaded`: `1` / `0`
     - `linefeed`: `STANDBY (1)`
     - `hook`: `on-hook` / `off-hook`
     - `fault`: `NONE (0)`
     - `fw_ver`: `0x02010300`
     - `rx_overruns`, `tx_underruns`, `dma_errors`: exact integers.
   - Add a regression test in `tests/` feeding the exact multiline `rtkfxs_selftest --status` output!
4. **Parse `epon_status` & `status` into real structured tables (NOT raw `<pre>` dumps front-and-center!):**
   - On `Overview & Diagnostics`, show:
     - **Header card:** DG-GR6011 status dot, uptime, mode (`EPON`/`GPON`), refresh indicator, status badges (`LASER ON`/`OFF`, `OAMD UP`/`STOPPED`, `RX SYNC`, `AUTH`, `FXS STANDBY`/`OFF-HOOK`).
     - **4 top KPI cards** (matching `from_r3.jpeg`!):
       1. `Optical Power (gn25l95)` — RX dBm, TX dBm, Bias mA, Vcc V, `RX LOS` / `OK` badge.
       2. `Thermal & Limits` — DDM Temp °C (+ progress bar vs 70/85 °C).
       3. `PON Throughput (pon0)` — live RX/TX rate + totals + `UP`/`DOWN` badge.
       4. `System & RAM` — RAM avail / total (from `luci.onu` or `system.info`), CPU/load, `oamd` badge.
     - **2×2 structured panels:** `EPON & OAM Control Plane` (signal_detect, rx_sync, oam_up, LLID valid/id, FEC corr/uncorr, gates/reports/OAM TX/RX/dereg, PBO US/DS), `Optical DDM (gn25l95)` (table rows), `pon0 & WAN Interface` (operstate, packets, bytes, WAN IP/status), and `FXS Port (PEF32001)` (only when `fxs.present` — clean table with state, linefeed, hook, fault, fw_ver, overruns/underruns/dma_errors).
   - Move raw `status` / `epon_status` / `serdes` dumps to the **`EPON & SerDes`** tab (or collapsible `<details>Raw Debugfs Diagnostics</details>`).
5. **Read-only safety preserved:** Never auto-toggle `laser`, never trigger ringing, never expose `DEVMEM`, keep `sfp` mode 100% untouched.
6. **Note on `from_gr6011.jpeg` `menu.d`:** Keep menu title clean (`ONU` or `PON / ONU` — not hardcoded `SFP ONU`!).
7. **FIX LuCI Overview home page widget (`htdocs/luci-static/resources/view/status/include/25_onu.js`):** `/cgi-bin/luci/admin/status/overview` is also messed up in `native` mode! Make `25_onu.js` render a clean styled standard LuCI `cbi-section`/table widget (label | value rows with proper spacing, badges, zero SFP-cage references, parsed single-line FXS summary when present, zero giant `<pre>` walls) matching the rest of LuCI Status Overview!

**Checks:** `make test`, `node --check`, `json.tool`, `cppcheck`, `lizard -C 10 -w`, `test-views.cjs` asserting: (a) native mode has **zero** `SFP Cages` tab, **zero** `SFP ONU` header, clean `fxs.state === "IDLE (3)"`, proper table cells, and (b) SFP mode stays 100% intact! Privacy grep.

**Output:** Commit & push to `Mr-T-443/luci-app-onu` `main`. Write report to `~/gr6011-workers/w2-luci-app-onu/REPORT-UI-FIX.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
