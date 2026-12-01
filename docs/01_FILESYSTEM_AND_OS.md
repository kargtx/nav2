# 01. Файловая система, операционная система, загрузка и хранение (`xse-j6-apn-entryevo`)

Все пути вида `scpfiles/...` в данном документе соответствуют реальным файлам и каталогам в `d:\projects\nav2\scpfiles`. Пути вида `/...` без префикса `scpfiles/` обозначают точки монтирования и runtime-пути живой ОС Linux на головном устройстве, отсутствующие в дампе `scpfiles`.

---

## 1. Полная инвентаризация корневой структуры `scpfiles`

В корне `d:\projects\nav2\scpfiles` находятся ровно **10 каталогов верхнего уровня** и **0 файлов верхнего уровня**. При копировании по `scp` с устройства символические ссылки POSIX были разыменованы (dereferenced) в обычные копии файлов и каталогов.

| № | Каталог | Элементов (каталоги / файлы) | Структура 1–2 уровня и ключевое содержимое |
|---:|---|---:|---|
| 1 | `scpfiles/bin` | 83 (0 / 83) | 47 идентичных копий `scpfiles/bin/busybox.nosuid` (667 380 Б), 3 идентичные копии `scpfiles/bin/busybox.suid` (68 072 Б: `busybox.suid`, `ping`, `ping6`), 2 идентичные копии `scpfiles/bin/bash` (671 484 Б: `bash`, `sh`), а также 31 утилита (`chattr`, `chattr.e2fsprogs`, `dbus-cleanup-sockets`, `dbus-daemon`, `dbus-uuidgen`, `journalctl`, `kill`, `kill.procps`, `kmod`, `login`, `login.shadow`, `loginctl`, `lsmod`, `lsmod.kmod`, `machinectl`, `mount`, `mount.util-linux`, `ps`, `ps.procps`, `su`, `su.shadow`, `systemctl`, `systemd-ask-password`, `systemd-inhibit`, `systemd-machine-id-setup`, `systemd-notify`, `systemd-tmpfiles`, `systemd-tty-ask-password-agent`, `udevadm`, `udisks`, `udisks-tcp-bridge`). |
| 2 | `scpfiles/boot` | 2 (0 / 2) | Образ ядра `scpfiles/boot/zImage` (3 667 056 Б) и `scpfiles/boot/zImage-3.12.25-FR21.0` (3 667 056 Б). |
| 3 | `scpfiles/Data` | 3 (3 / 0) | Подсистемы persistency: `scpfiles/Data/mnt-backup` (3 каталога), `scpfiles/Data/mnt-c` (23 каталога), `scpfiles/Data/mnt-wt` (23 каталога). |
| 4 | `scpfiles/etc` | 100 (39 / 61) | Конфигурации системы, сети, firewall, SSH, systemd, D-Bus, DLT, CommonAPI, modprobe, Browser, Portal (`scpfiles/etc/alps`, `scpfiles/etc/avahi`, `scpfiles/etc/Browser`, `scpfiles/etc/CommonAPI`, `scpfiles/etc/CommonApiDBus`, `scpfiles/etc/dbus-1`, `scpfiles/etc/default`, `scpfiles/etc/dhcp`, `scpfiles/etc/firewall`, `scpfiles/etc/fonts`, `scpfiles/etc/gpio-config`, `scpfiles/etc/iproute2`, `scpfiles/etc/libnl`, `scpfiles/etc/MediaPlayer`, `scpfiles/etc/modprobe.d`, `scpfiles/etc/modules-load.d`, `scpfiles/etc/network`, `scpfiles/etc/pango`, `scpfiles/etc/pim`, `scpfiles/etc/pimdic`, `scpfiles/etc/pimdic_mirror`, `scpfiles/etc/Portal`, `scpfiles/etc/profile.d`, `scpfiles/etc/ringtone`, `scpfiles/etc/rpm`, `scpfiles/etc/skel`, `scpfiles/etc/ssh`, `scpfiles/etc/sysconfig`, `scpfiles/etc/sysctl.d`, `scpfiles/etc/systemd`, `scpfiles/etc/terminfo`, `scpfiles/etc/tmpfiles.d`, `scpfiles/etc/udev`, `scpfiles/etc/udhcpc.d`, `scpfiles/etc/wayland`, `scpfiles/etc/xdg`, плюс пустые `scpfiles/etc/binfmt.d`, `scpfiles/etc/depmod.d`, `scpfiles/etc/rcS.d`). |
| 5 | `scpfiles/home` | 1 (1 / 0) | Единственный пустой каталог `scpfiles/home/root` (домашний каталог `root` согласно `scpfiles/etc/passwd`). |
| 6 | `scpfiles/lib` | 102 (9 / 93) | Базовые библиотеки (`scpfiles/lib/libc-2.15.so`, `scpfiles/lib/ld-linux-armhf.so.3` и др.), `scpfiles/lib/dbus` (`dbus-daemon-launch-helper`), `scpfiles/lib/depmod.d` (`search.conf`), `scpfiles/lib/firmware`, `scpfiles/lib/lib` (разыменованная копия `/lib/lib -> .`, 101 элемент), `scpfiles/lib/modprobe.d` (пуст), `scpfiles/lib/modules` (`3.12.25-FR21.0`), `scpfiles/lib/systemd` (32 элемента, включая `system` с 171 элементом), `scpfiles/lib/udev`, `scpfiles/lib/udisks`. |
| 7 | `scpfiles/opt` | 8 (8 / 0) | Все 8 подсистем: `scpfiles/opt/.entrynav-boostdeck.old`, `scpfiles/opt/.ids`, `scpfiles/opt/hmi`, `scpfiles/opt/iba`, `scpfiles/opt/navd`, `scpfiles/opt/navid`, `scpfiles/opt/pal`, `scpfiles/opt/speech`. |
| 8 | `scpfiles/sbin` | 93 (0 / 93) | Инициализация (`scpfiles/sbin/init`), копии `systemctl` (`halt`, `poweroff`, `reboot`, `runlevel`, `shutdown`), сетевые утилиты (`dhclient`, `udhcpc`, `ip.iproute2`, `tc`, `vconfig`), ФС и AUFS (`e2fsck`, `fsck.ext4`, `mke2fs`, `mkfs.ext4`, `mount.aufs`, `umount.aufs`, `mount-copybind`), ранние скрипты (`early-boot.analog`, `early-boot.digital`, `early-boot.splash`), `udevd`, `nologin`. |
| 9 | `scpfiles/usr` | 7 (7 / 0) | `scpfiles/usr/bin` (260 элементов), `scpfiles/usr/games` (пуст), `scpfiles/usr/lib` (317 элементов), `scpfiles/usr/local` (`bin` [90], `etc` [5], `lib` [137], `share` [2]), `scpfiles/usr/sbin` (83 элемента), `scpfiles/usr/share` (17 подкаталогов), `scpfiles/usr/src` (пуст). |
| 10 | `scpfiles/var` | 10 (10 / 0) | `scpfiles/var/backups` (пуст), `scpfiles/var/cache`, `scpfiles/var/lib`, `scpfiles/var/local` (`scpfiles/var/local/.version_inf`, `scpfiles/var/local/data` [28 подкаталогов], `scpfiles/var/local/lost+found`), `scpfiles/var/lock`, `scpfiles/var/log` (`btmp`, `wtmp`), `scpfiles/var/run` (19 элементов), `scpfiles/var/spool` (`mail` пуст), `scpfiles/var/tmp` (пуст), `scpfiles/var/volatile`. |

---

## 2. Разыменованные символические ссылки и отсутствующие каталоги

### 2.1 Доказанные разыменованные симлинки (по SHA-256 и структуре)
- `scpfiles/sbin/init` (35 616 Б) и `scpfiles/usr/bin/earlystarter` (35 616 Б) имеют идентичный SHA-256 (`f5de0891384bfb62638bdbeec3ff629e6175a9af7357ed65dd62fd674b8d126d`), что подтверждает `/sbin/init -> /usr/bin/earlystarter`.
- `scpfiles/bin/busybox.nosuid` (667 380 Б): **47** побайтово идентичных копий в `scpfiles/bin` (`ash`, `busybox`, `busybox.nosuid`, `cat`, `chgrp`, `chmod`, `chown`, `cp`, `cpio`, `date`, `dd`, `df`, `dmesg`, `dnsdomainname`, `dumpkmap`, `echo`, `egrep`, `false`, `fgrep`, `grep`, `gunzip`, `gzip`, `hostname`, `ln`, `ls`, `mkdir`, `mknod`, `mktemp`, `more`, `mv`, `netstat`, `pidof`, `pwd`, `rm`, `rmdir`, `sed`, `sleep`, `stty`, `sync`, `tar`, `touch`, `true`, `umount`, `uname`, `usleep`, `vi`, `zcat`).
- `scpfiles/bin/busybox.suid` (68 072 Б): **3** идентичные копии в `scpfiles/bin` (`busybox.suid`, `ping`, `ping6`).
- `scpfiles/bin/bash` (671 484 Б): **2** идентичные копии в `scpfiles/bin` (`bash`, `sh`).
- `scpfiles/bin/systemctl` (313 024 Б): **5** идентичных копий в `scpfiles/sbin` (`halt`, `poweroff`, `reboot`, `runlevel`, `shutdown`).
- `scpfiles/lib/lib`: содержит 101 элемент против 102 элементов в `scpfiles/lib` (разница — сам каталог `lib`), что подтверждает разыменование ссылки `/lib/lib -> .` на 1 уровень.
- `scpfiles/opt/pal/pal`: повторяет пустые подкаталоги `bin`, `data`, `lib`, `share` из `scpfiles/opt/pal`, что подтверждает `/opt/pal/pal -> .`.

### 2.2 Отсутствующие стандартные и runtime-каталоги в дампе `scpfiles`
На живой системе существуют, но при снятии дампа `scpfiles` не были включены или отсутствуют:
- Стандартные корневые каталоги и псевдо-ФС: `/dev`, `/proc`, `/sys`, `/tmp`, `/mnt`, `/run` (runtime-файлы частично отражены в `scpfiles/var/run`), `/media`, `/srv`, `/root`.
- Внешние точки монтирования runtime: `/opt/app` (указан в `scpfiles/etc/mtab`, строка 15 и `scpfiles/usr/local/bin/aufs_mount.sh`, строки 7–9) и `/opt/navi` (указан в `scpfiles/etc/systemd/system/apnl6.service`, строка 9).
- Стандартные файлы идентификации дистрибутива: `/etc/os-release`, `/etc/redhat-release`, `/etc/lsb-release` в `scpfiles/etc` **отсутствуют**.

### 2.3 Пустые конечные каталоги (215 шт.)
Суммарно в `scpfiles` присутствует **215 пустых конечных каталогов** (leaf directories):
- **`scpfiles/Data`**: пустые `node/` в `scpfiles/Data/mnt-backup/Browser`, `scpfiles/Data/mnt-backup/MediaPlayer`, `scpfiles/Data/mnt-backup/PIA`; 18 пустых подкаталогов в `scpfiles/Data/mnt-c`; все 23 подкаталога в `scpfiles/Data/mnt-wt` (подробно в `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`).
- **`scpfiles/etc`**: `scpfiles/etc/binfmt.d`, `scpfiles/etc/dbus-1/session.d`, `scpfiles/etc/depmod.d`, `scpfiles/etc/rcS.d`, `scpfiles/etc/systemd/ntp-units.d`, `scpfiles/etc/systemd/system/lazy.target.wants`, `scpfiles/etc/systemd/user`, `scpfiles/etc/udev/hwdb.d`, `scpfiles/etc/xdg/systemd/user`.
- **`scpfiles/home`**: `scpfiles/home/root`.
- **`scpfiles/lib`**: `scpfiles/lib/modprobe.d`, `scpfiles/lib/systemd/system-shutdown`, `scpfiles/lib/systemd/system-sleep`, `scpfiles/lib/systemd/system/timers.target.wants` (а также их копии под `scpfiles/lib/lib`).
- **`scpfiles/opt`**: `scpfiles/opt/hmi/data/rw`, `scpfiles/opt/navd`, `scpfiles/opt/navid`, `scpfiles/opt/pal/bin`, `scpfiles/opt/pal/data`, `scpfiles/opt/pal/lib`, `scpfiles/opt/pal/share`, `scpfiles/opt/pal/pal/bin`, `scpfiles/opt/pal/pal/data`, `scpfiles/opt/pal/pal/lib`, `scpfiles/opt/pal/pal/share`, `scpfiles/opt/speech/share`, `scpfiles/opt/speech/test`.
- **`scpfiles/usr`**: `scpfiles/usr/games`, `scpfiles/usr/lib/binfmt.d`, `scpfiles/usr/lib/modules-load.d`, `scpfiles/usr/lib/ssl/certs`, `scpfiles/usr/lib/ssl/private`, `scpfiles/usr/lib/systemd/ntp-units.d`, `scpfiles/usr/lib/systemd/user-generators`, `scpfiles/usr/share/dict`, `scpfiles/usr/share/info`, `scpfiles/usr/share/man`, `scpfiles/usr/share/misc`, `scpfiles/usr/src`.
- **`scpfiles/var`**: `scpfiles/var/backups`, `scpfiles/var/cache/fontconfig`, `scpfiles/var/cache/man`, `scpfiles/var/lib/arpd`, `scpfiles/var/lib/dbus`, `scpfiles/var/lib/misc`, `scpfiles/var/lib/systemd`, `scpfiles/var/lib/udisks`, `scpfiles/var/lib/wdj/l10n`, `scpfiles/var/local/lost+found`, `scpfiles/var/lock/lockdev`, `scpfiles/var/lock/subsys`, `scpfiles/var/run/backdoor`, `scpfiles/var/run/dbus`, `scpfiles/var/run/sshd`, `scpfiles/var/run/udisks`, `scpfiles/var/run/user`, каталоги под `scpfiles/var/run/lock`, `scpfiles/var/run/systemd`, `scpfiles/var/run/udev`, `scpfiles/var/spool/mail`, `scpfiles/var/tmp`, `scpfiles/var/volatile/root-home`, `scpfiles/var/volatile/tmp` (плюс пустые подкаталоги в `scpfiles/var/volatile/cache`, `scpfiles/var/volatile/lib`, а также 10 пустых разделов в `scpfiles/var/local/data`, включая `scpfiles/var/local/data/xdrive`).

---

## 3. Операционная система, аппаратная платформа и ядро

### 3.1 Идентификация ОС и тулчейна
- **Имя дистрибутива**: `Alpine EntryEvo Sample Distro 1.5.1 \n \l` (`scpfiles/etc/issue`, строка 1). Несмотря на слово `Alpine` в названии OEM-сборки от Alpine Electronics, это **не** musl-based Alpine Linux: система собрана на базе Yocto/RPM (`arm-aeevo-linux-gnueabi`, `xse_j6_apn_entryevo-.*-linux.*`, `cortexa15t2hf_vfp_neon-.*-linux.*` в `scpfiles/etc/rpm/platform`, строки 1–3) и использует **`glibc 2.15`** (`scpfiles/lib/libc-2.15.so`, `scpfiles/lib/ld-linux-armhf.so.3`).
- **Имя хоста**: `xse-j6-apn-entryevo` (`scpfiles/etc/hostname`, строка 1).
- **Версия сборки**: `201806271558` (`scpfiles/etc/version`, строка 1), `RELEASE_VERSION=G1826E1R`, `BUILD_TIME=1`, `LD_LIBRARY_PATH=$LD_LIBRARY_PATH:/usr/local/lib`, `TERM=xterm` (`scpfiles/etc/profile.d/evo-environment-variables.sh`, строки 2–6).
- **Версия раздела `/var/local`**: `2503171000` (`scpfiles/var/local/.version_inf`, строка 1).

### 3.2 Ядро, прошивки DSP/M4/Wi-Fi и модули ядра
- **Ядро**: `scpfiles/boot/zImage-3.12.25-FR21.0` (и идентичный `scpfiles/boot/zImage`, 3 667 056 Б).
- **Прошивки (`scpfiles/lib/firmware`)**:
  - `scpfiles/lib/firmware/dra7-dsp1-fw.xe66` (1 399 808 Б) — прошивка DSP1 процессора TI DRA7xx/J6;
  - `scpfiles/lib/firmware/dra7-ipu2-fw.xem4` (826 684 Б) — прошивка сопроцессора IPU2 Cortex-M4;
  - `scpfiles/lib/firmware/TIInit_12.8.32.bts` (70 316 Б) и `scpfiles/lib/firmware/TIInit_12.10.28.bts` (18 343 Б) — скрипты инициализации Bluetooth TI WiLink;
  - `scpfiles/lib/firmware/ti-connectivity/wl18xx-conf.bin` (1 226 Б) и `scpfiles/lib/firmware/ti-connectivity/wl18xx-fw-4.bin` (681 116 Б) — прошивка Wi-Fi TI WL18xx.
- **Модули ядра (`scpfiles/lib/modules/3.12.25-FR21.0`)**:
  - Всего **233** загружаемых модуля `.ko` (в том числе 6 в `scpfiles/lib/modules/3.12.25-FR21.0/extra`: `cmemk.ko`, `epfcd.ko`, `omapdrm_pvr.ko`, `texfat.ko`, `tfat.ko`, `tntfs.ko`; 7 в `scpfiles/lib/modules/3.12.25-FR21.0/updates`: `compat.ko`, `wl12xx.ko`, `wl18xx.ko`, `wlcore.ko`, `wlcore_sdio.ko`, `mac80211.ko`, `cfg80211.ko`; остальные под `scpfiles/lib/modules/3.12.25-FR21.0/kernel`).
  - Ключевые платформенные модули: `panel-entryevo.ko`, `snd-soc-dra7-entryevo.ko`, `dra7xx_radio.ko`, `ks8851_mll_new.ko`, `phram.ko`, `aufs.ko`, `omapdrm.ko`, `omap_remoteproc_deferred.ko`, `rpmsg_proto.ko`.
  - **Отсутствие CAN на уровне ядра**: среди всех 233 `.ko` и 101 встроенного модуля в `scpfiles/lib/modules/3.12.25-FR21.0/modules.builtin` **нет ни одного CAN-модуля (`0` упоминаний)**.
  - **Политика отложенной загрузки**: 10 конфигов в `scpfiles/etc/modules-load.d` (включая `cmemk`, `epfcd`, `fbcon`, `i2c-dev`, `mtdblock`, `omapdrm`, `panel-entryevo`, `phram`, `omap_remoteproc`, `snd-aloop`) и чёрный список в `scpfiles/etc/modprobe.d/blacklist.conf` (блокирует раннюю автозагрузку 10 драйверов: `spi_ti_qspi`, `fbcon`, `omap_remoteproc`, `panel-entryevo`, `panel-innolux`, `omapdrm`, `wl18xx`, `wlcore_sdio`, `phram`, `ks8851_mll_new`), чтобы порядок инициализации строго задавали `deferred-modules-load.service` и пользовательские сервисы.

---

## 4. Двухэтапная загрузка (`earlystarter` -> `systemd`)

### 4.1 Этап 1: `scpfiles/usr/bin/earlystarter` (`scpfiles/sbin/init`)
Бинарник `earlystarter` (35 616 Б, слинкован с `libbootwart.so` и `libhwinfoperscustom.so`) выполняет раннюю инициализацию до запуска `systemd`:
1. Монтирует `/proc`, `/tmp`, `/sys`, `/dev/shm`, `/dev/pts`, `/run`, `/media`, `/var/volatile`, `/sys/fs/cgroup`, `/sys/fs/cgroup/systemd`.
2. Настраивает обработчик дампов падений `/proc/sys/kernel/core_pattern` (`|/usr/local/bin/MakeCoreGz core.%e.%p sig=%s TraceON` -> `/tmp/logdata/coredump`).
3. Инициализирует `phram` (`ipcl`, `coding`) и вызывает `coding_init` (`coding_CID_DISPLAY_RES`), выбирает профиль экрана и bind-монтирует `/etc/powervr.ini`.
4. Монтирует `/dev/mmcblk0p6` в `/opt/app/cisu` и `/opt/navd`.
5. Запускает `scpfiles/usr/bin/pvrsrvinit`, графический композитор Wayland `scpfiles/usr/bin/winston` (`XDG_RUNTIME_DIR=/run/system/0`, `DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/session_bus_socket`), `scpfiles/usr/local/bin/videoapp`, `scpfiles/usr/bin/MONITOR` (с конфигом `scpfiles/etc/monitor.conf`) и `scpfiles/usr/bin/bootwart-daemon`.
6. Выполняет `exec /lib/systemd/systemd systemd.unit=default.target`.

### 4.2 Этап 2: Граф целей `systemd`
`scpfiles/lib/systemd/system/default.target` требует `multi-user.target` (строки 11–12), а пользовательские таргеты из `scpfiles/etc/systemd/system` выстраивают строгую последовательность стадий запуска:

```text
basic.target (scpfiles/lib/systemd/system/basic.target)
  ├── sockets.target (dbus_session.socket, rpcbind.socket, sshd.socket)
  ├── paths.target (SomeIP-SD.path, connectivity.path, dlt.path)
  └── platform.target (11 юнитов: PerspartitoinMount, PersistencyManager, NORDataHandler,
        │              ResetManager, SystemManager, VideoApp, dtcproxy, ipceventwatcher,
        │              ipcvmost, vmostd, winston)
        v
      focussed.target (5 юнитов: DiagProxyIC, HmiMain3D, icecd, net-init, vmostMMP)
        │
        v
      unfocussed.target (26 юнитов: DAB, HD_Radio, SDARS, PIA, MediaManagementServer,
        │                aufs_mount, a15_dlt_manager, dlt-dbus, dlt-system, btmtel, wland, ...)
        v
      lazy.target (пуст) -> multi-user.target (14 юнитов: shadow-odp, iptables, SomeIP-SD,
                                               CETrigger, suppliermenu, treadahead, ...)
```

Дополнительно по появлению файлов-триггеров (`paths.target` и `SystemManager.service`) активируются три ветки:
- **`navigation.target`** (`scpfiles/etc/systemd/system/navigation.target.wants`, 10 сервисов: `CARPLAY`, `EBNavigation`, `MDNS`, `MapUpdate`, `NATP`, `PALNaviGuidance`, `PALSpeech`, `apnl6`, `enlu`, `speechstarter`) — запускается через `navigation.path` (файл `/tmp/bootwart/bootwart_multimedia_start_navigation`, инициируется в `scpfiles/etc/systemd/system/SystemManager.service`, строка 7);
- **`connectivity.target`** (`scpfiles/etc/systemd/system/connectivity.target.wants`, 11 сервисов: `CISUEnvChecker`, `CISUManager`, `CISUPkgHandler`, `browserd`, `datacomipd`, `dummd`, `nfcd`, `pimmo`, `pimpim`, `telematicsassistd`, `telexd`) — по `connectivity.path` (`/tmp/bootwart/bootwart_multimedia_start_connectivity`);
- **`ET_Service.target`** (`scpfiles/etc/systemd/system/ET_Service.target.wants`, 2 сервиса: `ET_Client`, `ET_Server`) — по `SomeIP-SD.path` (`/tmp/some-ip/et`).

Всего под `scpfiles/etc/systemd/system` расположено 108 элементов (включая `.wants/` и отдельные юниты, например `scpfiles/etc/systemd/system/shadow-odp.service` и `scpfiles/etc/systemd/system/iptables-firewall.service`), а под `scpfiles/lib/systemd/system` — 171 элемент (включая `scpfiles/lib/systemd/system/sshd@.service`, `scpfiles/lib/systemd/system/sshd.socket` и др.).

---

## 5. Разделы хранения и политика монтирования

Согласно `scpfiles/etc/fstab` (строки 3–8) и фактической таблице монтирования `scpfiles/etc/mtab` (строки 1–23):

| Точка монтирования (runtime) | Устройство / ФС | Флаги | Источник / назначение |
|---|---|---|---|
| `/` | `/dev/root` (`ext4`) | `ro,relatime,data=ordered` | Корневая ФС **только для чтения** (`scpfiles/etc/mtab`, строка 2; `scpfiles/etc/fstab`, строка 3) |
| `/var/local` | `/dev/mmcblk0p2` (`ext4`) | `rw,nosuid,nodev,noexec,relatime` | Постоянные данные с запретом исполнения (`noexec` — `scpfiles/etc/mtab`, строка 20; `scpfiles/usr/local/bin/PerspartitionMount.sh`, строка 8) |
| `/opt/app/cisu` | `/dev/mmcblk0p6` (`ext4`) | `rw,nosuid,nodev,relatime` | Область обновлений CISU / AUFS (`scpfiles/etc/mtab`, строка 15; `scpfiles/usr/local/bin/aufs_mount.sh`, строка 6) |
| `/tmp`, `/run`, `/dev/shm`, `/media`, `/var/volatile`, `/var/cache`, `/var/lib`, `/home/root` | `tmpfs` | `rw` (до `496204k`) | Оперативная память, сбрасывается при перезагрузке (`scpfiles/etc/mtab`, строки 5–23) |
| `/etc/machine-id` | `tmpfs` | `ro,relatime` | Статический machine-id (`scpfiles/etc/mtab`, строка 17) |
| `/dev/mtdblock256` (`ipcl`), `/dev/mtdblock257` (`coding`) | `phram` (RAM) | `ipcl`: rw; `coding`: `ro` | Отображение областей ОЗУ `0x91E00000` (6664 KiB) и `0x92538000` (800 KiB, `ro`) через `scpfiles/etc/modprobe.d/phram.conf` (строка 1) |

### Ключевые скрипты управления разделами
- **`scpfiles/usr/local/bin/PerspartitionMount.sh`** (109 строк): монтирует `/dev/mmcblk0p2` в `/var/local` строго с опциями `-o noexec,nosuid,nodev` (строки 8, 14, 25), сверяет версию в `scpfiles/var/local/.version_inf` (`2503171000`) с версией на разделе (при несовпадении major-версии переформатирует раздел и копирует эталонные данные с `mmcblk0p3`; при несовпадении minor — чистит `pcl_custom_key_value_file.*` и `*.itz`), переносит `shutdown_completed` в `/var/run/shutdown_completed` (строка 78) и выдаёт группе `disk` права на `/dev/mtdblock257` (строки 81–91).
- **`scpfiles/usr/local/bin/aufs_mount.sh`** (79 строк): проверяет наличие образов `layer1.filestore` / `layer2.filestore` в `/opt/app/cisu/HeadUnitInstaller/install/` и монтирует поверх `/opt/app/usr` слои AUFS (строки 30–49), после чего создаёт маркер `/tmp/bootwart/aufsReady` (строка 79).
