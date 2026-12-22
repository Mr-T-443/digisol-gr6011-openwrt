# Stock Serial Console Login Analysis — DIGISOL DG-GR6011 (V1.0.00-240813)

Static reverse-engineering analysis of `/bin/login`, `/bin/systemd`, `/bin/cli`, `/bin/startup`, `/bin/flash`, `libmib.so.0`, `custconf_tree/config_default.xml`, `etc/autoAgeingConfig.xml`, and `uImage.kernel` from `<REPO_ROOT>/firmware/240813/`.

---

## Executive Summary

1. **Why UART silently returned to `login:`:** On serial (`/etc/inittab`: `ttyS0::respawn:/bin/login -p`), `-p` sets `$19 = 1`. On authentication failure, `0x4017e8` explicitly **skips both `"Error!"` and the lockout counter** — it logs to syslog, sleeps 1 s, and loops straight back to `login:`. **There is no serial lockout.**
2. **Expected credentials in this Digisolver build:** Decrypting `custconf_tree/config_default.xml` (repeating XOR key **`tecomtec`**) gives:
   - Superuser (`SUSER_NAME` / `SUSER_PASSWORD`): **`admin` / `<STOCK_DEFAULT_PASSWORD>`**
   - Telnet (`TELNET_USER` / `TELNET_PASSWD`): **`admin` / `<STOCK_DEFAULT_PASSWORD>`**
   - Normal user (`USER_NAME` / `USER_PASSWORD`): **`user` / `user`** (`CF_USER_NORMAL_ENABLE=1`)
   - `root` has password field **`x`** (locked — cannot log in directly).
3. **Likely reasons `admin` / `<STOCK_DEFAULT_PASSWORD>` failed on the live UART:**
   - **High probability — `\r` line ending bug:** `/bin/login` calls `strchr(buf, '\n')` (`0x401258`) and **never strips `\r`**. If the terminal/script sends `\r\n` and `ICRNL` is off, `"admin\r"` fails `strcmp("admin")`.
   - **High probability — `SUSER_PASSWORD` differs on the live unit** (e.g., `admin` from `autoAgeingConfig.xml`, `<STOCK_ALT_SUPER_PASSWORD>` from `DEFAULT_SUSER_PASSWORD`, or a value stored in JFFS2 `/var/config`). Note **`user` / `user`** has not been tried yet.
   - **Medium probability — `/var/passwd` missing `root`:** Even when `SUSER_NAME`/`SUSER_PASSWORD` match on `-p`, `/bin/login` executes `execlp(get_shell("root"), ...)` (`0x40149c`). If `root` is absent from `/var/passwd`, `execlp(NULL, ...)` fails and falls through to `crypt()` (`0x4014d0`), silently looping back to `login:`.
4. **Best non-credential route:** **Magic SysRq is NOT compiled into `uImage.kernel`.** The cleanest non-destructive root shell is interrupting U-Boot on cold boot (`bootdelay=1`) and booting temporarily with `init=/bin/sh` (without `saveenv`).
5. **Bonus finding:** `CF_USER_SHELLKEY_STR` (`0x32d3`) = **`<STOCK_SHELL_KEY>`**, `CF_USER_SHELLKEY_ENABLE` (`0x32d2`) = `0`. And `Authkey_productmode` (or default MAC `80:14:a8:00:00:00` / `00:e0:4c:86:70:01`) bypasses `/bin/cli` and drops `SUSER` straight into `sh`.

---

## 1. `/bin/login` Program Flow & Authentication Logic

Binary: `<REPO_ROOT>/firmware/240813/rootfs_tree/bin/login` (9.9 KiB, MIPS32r2 BE uClibc, no section headers, base `0x400000`, entry `0x401880`).
Disassembled with `llvm-objdump -d --mcpu=mips32r2` after adding synthetic section headers in `/tmp/login.elf`; PLT stubs resolved via `DT_JMPREL` (`0x400df4`, 51 entries).

### 1.1 Argument Parsing (`0x4010e8..0x401140`)
```asm
4010e8: addiu $16, $16, 0x1f78   # "h:p"
401104: jal   getopt             # getopt(argc, argv, "h:p")
401118: beq   $2, 'h', 0x40113c  # $17 = optarg (remote host IP; NULL on UART)
401120: beql  $2, 'p', 0x4010fc  # $19 = 1 (serial/preserved-env mode from inittab)
```
On UART (`/etc/inittab` line 33: `ttyS0::respawn:/bin/login -p`): **`$17 = NULL` (no `-h`), `$19 = 1` (`-p`)**, `optind = argc = 2`.

### 1.2 Lockout Check (`0x4011b8..0x4011cc`, helper `0x401b88`)
- Calls `check_lock(host, "/var/telnetd.lock")`.
- First instruction of `0x401b88`: `beqz $4, 0x401c70` — if `host == NULL` (UART), immediately returns `0` (**no lockout**).
- For Telnet (`host != NULL`), reads `<host>./var/telnetd.lock` formatted as `%d,%lu` (`count,uptime`). If `count >= 5` and `(now - uptime) < 60` (`0x3c`), prints:
  `"You have logined error %d consecutive times! Please wait %d seconds for retry\n"` and exits.

### 1.3 Username & Password Prompt (`0x401218..0x4012b4`)
```asm
40121c: jal   printf             # "login: "
401240: jal   fgets              # fgets(0x412790, 0x80, stdin)
401258: jal   strchr             # strchr(buf, '\n') -> replace with '\0' (does NOT strip '\r'!)
401288: bnezl $19, 0x40129c      # if -p: printf("Password: ")
401298: addiu $4, $4, 0x1f98     # else:  printf("\x1b[1;1H\x1b[2JPassword: ")
4012a8: jal   getpass            # getpass("")
```
> **Trap:** Only `'\n'` (`0x0a`) is stripped from the username (lines `0x401258..0x401284`). Trailing `'\r'` (`0x0d`) is left intact.

### 1.4 Authentication Branches

```text
if ($19 == 0) [Telnet, no -p]:
    mib_get(0x1cf, tuser)          # TELNET_USER
    mib_get(0x1d0, tpass)          # TELNET_PASSWD
    if strcmp(user, tuser) != 0 || strcmp(pass, tpass) != 0:
        syslog(LOG_ERR, "Authentication attempt failed ...")
        sleep(1)
        inc_lock(host, "/var/telnetd.lock")
        puts("\x1b[1;1H\x1b[2JError!\n")
        exit(0)
    mib_get(0xac, user)            # overwrite with SUSER_NAME
    mib_get(0xad, pass)            # overwrite with SUSER_PASSWORD

pw = getpwnam(user)                # reads /var/passwd (etc/passwd -> /var/passwd)
pw_passwd = pw ? pw->pw_passwd : NULL

if ($19 == 1) [UART, -p]:
    mib_get(0xac, suser)           # SUSER_NAME
    mib_get(0xad, spass)           # SUSER_PASSWORD
    if strcmp(user, suser) == 0 && strcmp(pass, spass) == 0:
        shell = is_productmode() ? "sh" : get_shell("root")
        syslog(LOG_INFO, "Authentication successful ...")
        putenv("REALUSER=" + suser)
        execlp(shell, shell, NULL) # 0x40149c — NOTE: no -c / -u args!
        # Falls through to 0x4014d0 if execlp() fails (e.g., shell == NULL)!

# Fallback / normal /var/passwd auth (0x4014ac..0x401530):
if pass == NULL || pw_passwd == NULL:
    goto fail_silent_if_p          # 0x4017e8
enc = crypt(pass, pw_passwd)       # uClibc SHA-256 ($5$) supported
if !(enc && strcmp(enc, pw_passwd) == 0) && pw_passwd[0] != '\0':
    syslog(LOG_ERR, "Authentication attempt failed ...")
    sleep(1)
fail_silent_if_p:                  # 0x4017e8
    if ($19 == 1): goto 0x4011f4   # SILENT loop back to "login: " (no "Error!", no lock!)
    puts("\x1b[1;1H\x1b[2JError!\n")
    inc_lock(host, "/var/telnetd.lock")
    exit(0)
```

Relevant failure-path disassembly:
```asm
4017e0: jal   sleep              # sleep(1)
4017e4: addiu $4, $zero, 0x1
4017e8: bnez  $19, 0x4011f4      # -p (UART): skip puts("Error!") & lock, re-prompt login:
4017f4: jal   puts               # "\x1b[1;1H\x1b[2JError!\n"
401804: jal   0x401c8c           # update /var/telnetd.lock
```

On `/var/passwd` success (`0x401530..0x40178c`):
- Drops privileges with `setgid`, `initgroups`, `setuid` to `pw->pw_gid`/`pw->pw_uid`.
- For non-`-p` (Telnet), checks `/tmp/process_permission` (if missing or `0`, calls `seteuid(1)` when `pw_uid == 0`) and checks `/var/run/cli.pid` (prints `"CLI busy !!"` and exits if present).
- Launches `shell` from `get_shell(user)`:
  - If `shell` contains `"cli"` and `-p`: `execlp(shell, shell, "-c", "-u", user, NULL)` (`0x401720`).
  - If `shell` contains `"cli"` and Telnet: `execlp(shell, shell, "-u", user, NULL)` (`0x401740`).
  - Else if `-p`: `execlp(shell, shell, NULL)` (`0x401758`).
  - Note: if `execlp` fails, `0x401760` loops back to `login:`.

### 1.5 `is_productmode()` / `Authkey_productmode` Backdoor (`0x401a98..0x401b40`)

```asm
401aa8: addiu $5, $5, 0x2120     # 6 bytes: 80:14:a8:00:00:00
401abc: addiu $5, $5, 0x2128     # 6 bytes: 00:e0:4c:86:70:01 (Realtek default ELAN MAC)
401ac8: addiu $4, $zero, 0x7d2   # MIB ELAN_MAC_ADDR (2002)
401ad8: jal   mib_get_s          # mib_get_s(0x7d2, mac, 6)
401ae4: addiu $4, $4, 0x1e30     # access("/tmp/Authkey_productmode", R_OK)
401b00: addiu $4, $4, 0x1e4c     # access("/var/config/Authkey_productmode", R_OK)
401b18: jal   memcmp             # memcmp(mac, 80:14:a8:00:00:00, 6) == 0
401b2c: jal   memcmp             # memcmp(mac, 00:e0:4c:86:70:01, 6) == 0
```
Returns **`1`** if either `Authkey_productmode` file is readable OR the unit's `ELAN_MAC_ADDR` is either factory placeholder. When `1`, `SUSER` login on `-p` execs **`"sh"`** directly (bypassing `/bin/cli`). Note `/bin/startup` creates both files only during auto-ageing or factory checking.

---

## 2. How `/var/passwd` Is Populated

`/etc/passwd` is a symlink to `/var/passwd` (ramfs). `/etc/init.d/rc18` runs `/bin/systemd&`, whose `do_update_user_account` (`0x40a768..0x40a9f0`, invoked via `rtk_util_update_user_account` in `libmib.so.0`) creates `/var/passwd`.

### 2.1 Salt & Hash Algorithm (`rtk_get_crypt_salt` in `libmib.so.0` @ `0x33a88`)
- Reads MIB `0xaf` (`PWD_SALTKEY`, default **`"system"`**).
- Formats salt as **`$5$<salt>$`** (or `"$5$"` if empty) — **SHA-256 crypt**.
- Verified `$5$` support exists in `rootfs_tree/lib/libc.so.0` at offset `0x61918`.

### 2.2 Exact `/var/passwd` Entries Written by `do_update_user_account` (`0x40a768`)

`libmib.so.0` defines: `PW_HOME_DIR = "/tmp"`, `PW_CMD_SHELL = "/bin/cli"`, `PW_NULL_SHELL = "/dev/null"`.

| Order | Format string | Username | Password field | UID:GID | Home | Shell | Source MIBs |
|---|---|---|---|---|---|---|---|
| 1 | `%s:%s:0:0:root:%s:%s\n` | **`root`** | **`x`** (locked) | `0:0` | `/tmp` | `/bin/cli` | hardcoded |
| 2 | `%s:%s:0:0::%s:%s\n` | `<SUSER_NAME>` | `crypt(<SUSER_PASSWORD>, salt)` | `0:0` | `/tmp` | `/bin/cli` | `0xac` / `0xad` |
| 3 | `%s:%s:0:0::/tmp:/dev/null\n` | **`nobody`** | **`x`** (locked) | `0:0` | `/tmp` | `/dev/null` | hardcoded |
| 4a | `%s:%s:1:0::%s:%s\n` | `<USER_NAME>` | `crypt(<USER_PASSWORD>, salt)` | `1:0` | `/tmp` | `/bin/cli` | `0x37` / `0x38` (if `USER_NAME[0] != '\0'`) |
| 4b | `%s:%s:1:0::%s:%s\n` | `<TELNET_USER>` | `crypt(<TELNET_PASSWD>, salt)` | `1:0` | `/tmp` | `/bin/cli` | `0x1cf` / `0x1d0` (only if `USER_NAME` empty) |
| 5 | `%s:%s:0:0::%s:%s\n` | `<CF_USER_SUBADMIN_NAME>` | `crypt(<CF_USER_SUBADMIN_PW>, salt)` | `0:0` | `/tmp` | `/bin/cli` | `0x32d5`/`0x32d6` (only if `CF_USER_SUBADMIN_ENABLE` `0x32d4 != 0`; default is `0`) |

Also executes `chmod("/tmp", 0775)` (`0x1fd` at `0x40a8cc`).

---

## 3. Factory-Default Credentials & MIB Table

### 3.1 `custconf_tree/config_default.xml` (XOR key: `tecomtec`)
`/etc/config_default.xml` symlinks to `/custconf/config_default.xml`. It is repeating-XOR encoded with ASCII key **`tecomtec`** (verified against `libmib.so.0` string `tecomtec`; decrypts cleanly to `<Config_Information_File_8671>`):

```xml
<Value Name="USER_NAME" Value="user"/>
<Value Name="USER_PASSWORD" Value="user"/>
<Value Name="SUSER_NAME" Value="admin"/>
<Value Name="SUSER_PASSWORD" Value="<STOCK_DEFAULT_PASSWORD>"/>
<Value Name="TELNET_USER" Value="admin"/>
<Value Name="TELNET_PASSWD" Value="<STOCK_DEFAULT_PASSWORD>"/>
<Value Name="CF_USER_TELNET_SYNCPW" Value="1"/>
<Value Name="CF_USER_CHANGEPW_USER" Value="1"/>
<Value Name="CF_USER_NORMAL_ENABLE" Value="1"/>
<Value Name="LAN_IP_ADDR" Value="192.168.3.1"/>
```

### 3.2 Compiled-In MIB Table Defaults (`/bin/flash` @ `0x20000..0x31800`)

| MIB ID | Name | Compiled-in Default | `config_default.xml` | `autoAgeingConfig.xml` | Confidence |
|---|---|---|---|---|---|
| `0x0037` | `USER_NAME` | `user` | **`user`** | `user` | High (verified) |
| `0x0038` | `USER_PASSWORD` | `user` | **`user`** | `user` | High (verified) |
| `0x00ac` | `SUSER_NAME` | `admin` | **`admin`** | `admin` | High (verified) |
| `0x00ad` | `SUSER_PASSWORD` | `<STOCK_DEFAULT_PASSWORD>` | **`<STOCK_DEFAULT_PASSWORD>`** | **`admin`** | High (verified) |
| `0x00af` | `PWD_SALTKEY` | `<STOCK_ALT_SUPER_PASSWORD>` | *(unset)* | *(unset)* | High (verified) |
| `0x01cf` | `TELNET_USER` | `admin` | **`admin`** | `admin` | High (verified) |
| `0x01d0` | `TELNET_PASSWD` | `<STOCK_DEFAULT_PASSWORD>` | **`<STOCK_DEFAULT_PASSWORD>`** | **`admin`** | High (verified) |
| `0x01a7` | `E8BDUSER_NAME` | `""` | *(unset)* | `""` | High (verified) |
| `0x01a8` | `E8BDUSER_PASSWORD` | `""` | *(unset)* | `""` | High (verified) |
| `0x0a1d` | `DEFAULT_USER_PASSWORD` | `<ALT_DEFAULT_PASSWORD>` | *(unset)* | *(unset)* | High (verified) |
| `0x0a1e` | `DEFAULT_SUSER_PASSWORD` | `<STOCK_ALT_SUPER_PASSWORD>` | *(unset)* | *(unset)* | High (verified) |
| `0x32d2` | `CF_USER_SHELLKEY_ENABLE` | `0` | *(unset)* | *(unset)* | High (verified) |
| `0x32d3` | `CF_USER_SHELLKEY_STR` | `<STOCK_SHELL_KEY>` | *(unset)* | *(unset)* | High (verified) |
| `0x32d4` | `CF_USER_SUBADMIN_ENABLE` | `0` | *(unset)* | *(unset)* | High (verified) |
| `0x32d5` | `CF_USER_SUBADMIN_NAME` | `subadmin` | *(unset)* | *(unset)* | High (verified) |
| `0x32d6` | `CF_USER_SUBADMIN_PW` | `subadmin` | *(unset)* | *(unset)* | High (verified) |
| `0x32d7` | `CF_USER_TELNET_SYNCPW` | `1` | `1` | *(unset)* | High (verified) |
| `0x07d2` | `ELAN_MAC_ADDR` | `00E04C867001` | *(HW)* | *(HW)* | High (verified) |

*(Strings `12345678` and `FTTH` adjacent in `.rodata` are unrelated non-login defaults — e.g., `FTTH - null 5G mac1 null null null`.)*

---

## 4. Why `admin` / `<STOCK_DEFAULT_PASSWORD>` & `admin` / `<ALT_TEST_PASSWORD>` Failed on UART

| Hypothesis | Verdict | Evidence |
|---|---|---|
| (a) Serial requires `root` + another password | **Ruled out** | `/var/passwd` sets `root:x:...` (locked), and `SUSER_NAME` is `admin`. |
| (b) Lockout from previous attempts | **Ruled out** | `0x401b88` returns 0 when `host == NULL` (no `-h`), and `0x4017e8` skips lockout on `-p`. |
| (c) **Serial driver/script sends `\r\n` instead of `\n`** | **Prime suspect** | `0x401258` only strips `'\n'`; trailing `'\r'` causes `strcmp("admin\r", "admin") != 0` and silently re-prompts `login:`. |
| (d) **`SUSER_PASSWORD` differs on live unit** | **Prime suspect** | `autoAgeingConfig.xml` uses `admin`/`admin`; `DEFAULT_SUSER_PASSWORD` is `<STOCK_ALT_SUPER_PASSWORD>`; factory/ISP config in JFFS2 `/var/config` may override `<STOCK_DEFAULT_PASSWORD>`. |
| (e) `/var/passwd` missing `root` (or empty) | **Plausible** | On `-p`, if `SUSER` matches and `is_productmode()==0`, `0x40149c` runs `execlp(get_shell("root"), ...)`. If `root` is absent, `execlp(NULL, ...)` fails, falls through to `crypt()` (`0x4014d0`), and silently returns to `login:`! |

---

## 5. Prioritized Credential Tests for Live UART

> **Important:** Send bare **`\n`** (or confirm `stty` translates `\r` -> `\n` so no trailing `\r` enters `fgets`). Watch for a ~1 s pause before `login:` returns (confirms you hit `0x4017e0: sleep(1)`). There is **no lockout** on serial.

1. **`admin` / `<STOCK_DEFAULT_PASSWORD>`** *(retry specifically with plain `\r` mapped to `\n` / single LF, verify no extra `\r` or echo artifacts)* — matches `config_default.xml` and `/bin/flash`.
2. **`user` / `user`** — enabled in `config_default.xml` (`CF_USER_NORMAL_ENABLE=1`), goes straight through `/var/passwd` `crypt()` path and avoids the `get_shell("root")` shortcut bug!
3. **`admin` / `admin`** — exact value in `etc/autoAgeingConfig.xml`.
4. **`admin` / `<STOCK_ALT_SUPER_PASSWORD>`** — `DEFAULT_SUSER_PASSWORD` (`0x0a1e`).
5. **`admin` / `<ALT_DEFAULT_PASSWORD>`** — `DEFAULT_USER_PASSWORD` (`0x0a1d`).
6. **`admin` / `""` (empty password)** — passes `0x401528` if `pw_passwd` is empty string.
7. **`subadmin` / `subadmin`** — only works if `CF_USER_SUBADMIN_ENABLE=1` on the live unit.
8. **`admin` / `<STOCK_SHELL_KEY>`** — actually `CF_USER_SHELLKEY_STR` (for `/bin/cli`'s `enterlinuxshell` `"Shell Password: "` prompt if prompted), worth one try.
9. Once inside `/bin/cli` (`>` prompt): run **`enterlinuxshell`** (if prompted for `"Shell Password: "`, try `<STOCK_SHELL_KEY>` or `<STOCK_DEFAULT_PASSWORD>`).

---

## 6. Non-Credential Access Routes

| Route | Available? | Details / Steps |
|---|---|---|
| **Magic SysRq** (BREAK + `h`/`b`) | **NO** | `uImage.kernel` contains **zero** `sysrq` / `SysRq` / `__handle_sysrq` / `handle_sysrq` strings (`CONFIG_MAGIC_SYSRQ` is disabled). Only `SAK` (`do_SAK`) is compiled in. |
| **Ctrl-C / Ctrl-D at `login:`** | **NO** | `/etc/inittab` has `ttyS0::respawn:/bin/login -p`; EOF (`Ctrl-D`) exits `login` (`0x401250`), and `init` immediately respawns it. |
| **U-Boot prompt** (interrupt autoboot) | **YES** (best route) | Power-cycle while spamming Enter/Space on 115200 8N1 UART (Realtek Luna `bootdelay=1`). At `RTK#` prompt you can run read-only `printenv`, `sf probe`, `md.l`, or boot **without saving env** (`saveenv` NOT called): |
| **Temporary `init=/bin/sh` via U-Boot** | **YES** (if U-Boot uses `bootargs` / non-hardcoded) | Note: stock DTB `chosen/bootargs` has `init=/init`. If stock U-Boot overrides `chosen/bootargs`, run `setenv bootargs console=ttyS0,115200 <exact mtdparts from printenv> init=/bin/sh` then `run b0` (Wait: verify `b0` doesn't overwrite `bootargs`; instead run `bootm ${img0_kernel}` directly! **Do NOT run `saveenv`.**). Reboot restores normal stock boot. |
| **Telnet via LAN (`192.168.3.1`)** | **Yes** (if enabled via web UI) | `etc/inetd.conf` runs `/bin/telnetd` → `/bin/login -h <ip>` (checks `TELNET_USER`/`TELNET_PASSWD` = `admin`/`<STOCK_DEFAULT_PASSWORD>`, **locks out for 60 s after 5 failures**). Inside `cli`, run `enterlinuxshell`. |

---

*Temp artifacts used during analysis are in `/tmp/login.elf`, `/tmp/login.dis`, `/tmp/login_ann.dis`, `/tmp/systemd.elf`, `/tmp/systemd.dis`, `/tmp/salt.elf`, and `/tmp/config_default.xml`. No repo files outside this deliverable were modified and `/dev/ttyUSB0` was not touched.*
