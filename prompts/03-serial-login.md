# Task: Explain how the stock serial console login works on DIGISOL DG-GR6011 (Realtek RTL9607C Luna SDK) and find the credentials / bypass

You are a reverse-engineering research assistant. Working directory: `<REPO_ROOT>`.

## Context
- Stock firmware `HG322G_all_V1.0.00-240813_Digisolver.tar` is unpacked read-only at `<REPO_ROOT>/firmware/240813/` (`rootfs_tree/`, `custconf_tree/`, `uImage.kernel`, `dtb.dts`, etc.).
- `/etc/inittab` has `ttyS0::respawn:/bin/login -p`. On the live UART (115200 8N1) the prompt is `login: ` then `Password: `.
- On the live unit (factory-reset, in bridge mode), `admin` / `<STOCK_DEFAULT_PASSWORD>` and `admin` / `<ALT_TEST_PASSWORD>` both FAIL on the UART console (it returns to `login: ` immediately). Those credentials are reportedly for the web UI / telnet on 192.168.3.1.
- `rootfs_tree/bin/login` (10 KB, MIPS big-endian uClibc, stripped/no section headers) is a custom Realtek login. `strings` shows: `mib_get`, `crypt`, `getpwnam`, `getpass`, `REALUSER=%s`, `/var/run/cli.pid`, `/var/telnetd_su.lock`, `/var/telnetd.lock`, `/tmp/Authkey_productmode`, `/var/config/Authkey_productmode`, `You have logined error %d consecutive times! Please wait %d seconds for retry`, `[2JPassword: `.
- `rootfs_tree/etc/passwd -> /var/passwd` (ramfs, created at boot). `rootfs_tree/bin/systemd` (vendor daemon, NOT systemd) contains `/var/passwd` and format strings like `%s:%s:0:0:root:%s:%s`, `root`, `%s:%s:0:0::%s:%s`, `nobody`, and functions `do_update_user_account`, `do_write_boa_passwd_file`, `/var/boaUser.passwd`, `/var/boaSuper.passwd`, `/var/boaE8BD.passwd`.
- `rootfs_tree/bin/flash`, `configd`, `loadconfig`, `saveconfig`, `mib` contain MIB keys `USER_NAME`, `USER_PASSWORD`, `SUSER_NAME`, `SUSER_PASSWORD`, `E8BDUSER_*`, `DEFAULT_USER_PASSWORD`, `DEFAULT_SUSER_PASSWORD`, `TELNET_PASSWD`, and literal strings `<STOCK_DEFAULT_PASSWORD>`, `<ALT_DEFAULT_PASSWORD>`, `subadmin`, `12345678`, `<STOCK_SHELL_KEY>`, `FTTH`, `e8c`, `e8ftp`.
- `rootfs_tree/etc/init.d/rc2` sets up `/var` as ramfs; `rc3` runs `configd -D`, `rc32` starts `startup -d` and `systemd` (need to verify which rc starts `systemd`). `custconf_tree/config_default.xml` is 14 KB and may be encrypted/obfuscated (also `etc/scripts/update_ver.sh` uses `/bin/.get_new_sw_ver -d` to decrypt province XML).

## Questions to answer (with evidence: file paths, strings, disassembly snippets)
1. Exactly what does `/bin/login` authenticate against? Walk through its logic (you may install/use `capstone` in Python user site to disassemble `_ftext`/main; note the binary has no section headers, ELF header gives entry point; or use `objdump`/`llvm-objdump -D -b binary -m mips:isa32r2 -EB --adjust-vma=...`). Which usernames does it accept? Where do the password hashes come from (`/var/passwd`? MIB? `/var/boaSuper.passwd`? `Authkey_productmode`)?
2. How is `/var/passwd` populated at boot? Which process/function writes it (vendor `systemd`'s `do_update_user_account`?), from which MIB values (`SUSER_NAME`/`SUSER_PASSWORD`, `USER_NAME`/`USER_PASSWORD`, ...)? Note the `systemd` string order was: `/var/passwd`, `%s:%s:0:0:root:%s:%s`, `root`, `%s:%s:0:0::%s:%s`, `%s:%s:0:0::/tmp:/dev/null`, `nobody`, `%s:%s:1:0::%s:%s`. Which usernames (root/admin/<ALT_DEFAULT_PASSWORD>/support/...) exist and what shell/home do they get? Does it hash passwords with crypt()/MD5/DES?
3. What are the factory-default values of `SUSER_NAME`/`SUSER_PASSWORD`/`USER_NAME`/`USER_PASSWORD` in this Digisolver build? Check strings/rodata of `configd`, `flash`, `mib`, `loadconfig`, `saveconfig`, encrypted `config_default.xml` (try decrypt with `/bin/.get_new_sw_ver` or check strings), `custconf_tree/web_custom`, `/etc/scripts/*`. The literals `<STOCK_DEFAULT_PASSWORD>`, `<ALT_DEFAULT_PASSWORD>`, `12345678`, `<STOCK_SHELL_KEY>` may be default username/password pairs in a table — figure out which MIB key each belongs to (look at table ordering near the string addresses or code references).
4. Why would `admin`/`<STOCK_DEFAULT_PASSWORD>` and `admin`/`<ALT_TEST_PASSWORD>` fail on the UART login when they're the web/telnet credentials? Possible causes: (a) serial login expects `root` + another password, (b) `/var/passwd` doesn't exist or is empty because `systemd` didn't create it / MIB not initialized, (c) lockout from our previous failed attempts (`You have logined error %d consecutive times!`), (d) login requires username from `SUSER_NAME` (maybe `admin` is right, password from `SUSER_PASSWORD` may be `<STOCK_DEFAULT_PASSWORD>` hashed differently or set by factory-reset config in config JFFS2). Look at the lockout logic and whether a failure prints any message (on the live unit we saw a silent return to `login:` — maybe the message goes to syslog or is suppressed).
5. From the live serial console (without logging in), what are legitimate non-destructive ways to get a root shell or U-Boot prompt? Check stock kernel config/strings (`uImage.kernel`) for `CONFIG_MAGIC_SYSRQ`/serial sysrq, `init=/bin/sh` handling, `rdinit`, `single`, U-Boot `bootdelay` / autoboot keys, and what stock inittab does on SIGINT / Ctrl-C at login. Also check whether a serial BREAK + SysRq works on this kernel (CONFIG_MAGIC_SYSRQ_DEFAULT_ENABLE / serial sysrq).
6. Check the `bin/login` options/usage strings and `Authkey_productmode` logic (maybe Telnet "super admin" backdoor or product-mode password).

Note: We control the live UART (`/dev/ttyUSB0`, 115200) but DO NOT open or write to `/dev/ttyUSB0` yourself — the main agent is driving it. Your job is static analysis + a prioritized list of safe next tests (e.g. "try username X with password Y", "send BREAK then h/B to test SysRq").

## Constraints
- Write ONLY to `<REPO_ROOT>/docs/analysis/02-serial-login.md` (create it). You may create temp files under `/tmp` only. Do NOT modify any other files in the repo, do NOT touch `firmware/240813/`, do NOT touch `/dev/ttyUSB0`, do NOT spawn tmux sessions.
- Do not run any network scans or connect to the device over the network.

## Deliverable
`<REPO_ROOT>/docs/analysis/02-serial-login.md`: concise, evidence-backed report with:
- Login program flow and auth source (with disassembly excerpts at the relevant addresses).
- `/var/passwd` generation + exact expected usernames and default password table with confidence levels.
- Ranked list of credential pairs to try on serial (in order), and any lockout caveats.
- Non-credential access routes (SysRq/U-Boot/init override) with exact steps.
- When done, print a short summary to your terminal.

