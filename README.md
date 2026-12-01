# Исследование головного устройства BMW EntryEvo (`xse-j6-apn-entryevo`) и проектирование плагина `sxdrive`

> **Граница доказательной базы (`R3`)**: Все фактические утверждения о прошивке, сервисах, сети, безопасности и интерфейсах головного устройства в данном комплекте отчётов опираются **исключительно** на копию корневой файловой системы устройства в каталоге `d:\projects\nav2\scpfiles` (в тексте далее — `scpfiles/...`). В рабочей директории `d:\projects\nav2` присутствуют более ранние внешние артефакты разработки вне `scpfiles/` (включая `memory.md`, `xdrive_entrynav/`, `id6_entrynav/`, `AA-EntryNav/`, `carplay_entrynav/`, `docs/BMW_ENTRYNAV2_VERIFICATION_GUIDE.md` и др.); они **исключены** из доказательной базы поведения головного устройства.

---

## 1. Исполнительное резюме (Executive Summary)

Головное устройство **BMW EntryEvo / EntryNav2** (`xse-j6-apn-entryevo`, `scpfiles/etc/hostname`) работает под управлением встраиваемого дистрибутива **`Alpine EntryEvo Sample Distro 1.5.1`** (`scpfiles/etc/issue`, релиз `G1826E1R` в `scpfiles/etc/profile.d/evo-environment-variables.sh`, сборка `201806271558` в `scpfiles/etc/version`) на базе ARMhf-платформы **Texas Instruments DRA7xx / Jacinto 6 (Cortex-A15)** с ядром Linux **`3.12.25-FR21.0`** (`scpfiles/boot/zImage-3.12.25-FR21.0`, `scpfiles/lib/modules/3.12.25-FR21.0`) и библиотекой **`glibc 2.15`** (`scpfiles/lib/libc-2.15.so`).

### Ключевые архитектурные характеристики
1. **Двухступенчатая загрузка и жёсткая политика разделов**:
   - На первом этапе `/sbin/init` (в дампе `scpfiles/sbin/init`, побайтово идентичен `scpfiles/usr/bin/earlystarter`) монтирует псевдо-ФС, настраивает `phram`, запускает графический композитор Wayland (`winston`), `pvrsrvinit`, `MONITOR` и `bootwart-daemon`, после чего передаёт управление `systemd` (`scpfiles/lib/systemd/systemd`).
   - Корневая ФС `/` смонтирована как **`ext4 ro`** (только чтение), пользовательский раздел `/var/local` — как **`ext4 rw,nosuid,nodev,noexec`** (запрет выполнения бинарных файлов!), раздел `/opt/app/cisu` — `rw` (слои AUFS), а `/tmp`, `/run`, `/home/root`, `/var/cache`, `/var/lib` — в `tmpfs` (`scpfiles/etc/mtab`).
2. **Сеть, межсетевой экран и SSH-доступ**:
   - Сетевой мост `vbr0` объединяет Ethernet-интерфейс `eth0` (`ks8851_mll_new`) и TAP-туннель `icec0` к MCU RL78/M4, имеет адрес `192.168.11.11/24` (`vbr0:1`) и три VLAN (`vbr0.73` для SOME/IP, `vbr0.77` для IPv4/IPv6, `vbr0.80` для SIP/RTP) с ограничением полосы через `tc` HTB (`scpfiles/usr/local/bin/net-init.sh`).
   - Базовые правила `iptables` (`scpfiles/etc/sysconfig/iptables.rules`) задают политику **`DROP` по умолчанию** на `INPUT`, `FORWARD` и `OUTPUT`. Дополнительные правила загружаются скриптом `scpfiles/usr/local/bin/iptables-firewall` из каталога `scpfiles/etc/firewall`.
   - `sshd.socket` слушает TCP-порт `22` с `PermitRootLogin yes` и подсистемой `sftp-server` (`scpfiles/etc/ssh/sshd_config`, `scpfiles/usr/lib/openssh/sftp-server`), однако порт `22` открывается правилом `scpfiles/etc/firewall/sshd.rules` **только** при наличии файла-флага `/run/backdoor`, создаваемого сервисом `shadow-odp` (`scpfiles/etc/systemd/system/shadow-odp.service`).
3. **IPC, подсистемы `/opt` и данные**:
   - Взаимодействие с подсистемами автомобиля и внутренними модулями реализовано через D-Bus (`scpfiles/etc/dbus-1/system.d`), CommonAPI/SOME/IP (`scpfiles/etc/CommonAPI/CommonAPI.conf`, `scpfiles/etc/CommonApiDBus/dbusAddresses.conf`), vMOST (`scpfiles/usr/local/bin/vmostd`), ICEC (`scpfiles/usr/local/bin/icecd`), диагностический прокси `DiagProxyIC` (`scpfiles/usr/local/bin/DiagProxyIC`) и DLT-логирование (`scpfiles/etc/dlt.conf`, `scpfiles/etc/dlt_variant.conf`).
   - В ядре **полностью отсутствуют** драйверы SocketCAN (`0` CAN-модулей в `scpfiles/lib/modules/3.12.25-FR21.0` и `scpfiles/lib/modules/3.12.25-FR21.0/modules.builtin`).
   - Подсистемы `/opt`: графика и HMI (`scpfiles/opt/hmi`), речевой движок Nuance NATP (`scpfiles/opt/speech`), интегрированное руководство пользователя (`scpfiles/opt/iba/bmw/iba_swe1.bigfile`), манифесты целостности ПО (`scpfiles/opt/.ids/db`), резервный каталог плагина (`scpfiles/opt/.entrynav-boostdeck.old`) и пустые каталоги `scpfiles/opt/pal`, `scpfiles/opt/navd`, `scpfiles/opt/navid`.
4. **HMI и механизм плагинов меню (`/opt/hmi`)**:
   - Интерфейс `HmiMain3D` (`scpfiles/opt/hmi/bin/HmiMain3D`) — это проприетарный движок на **C++ / OpenGL / Lua / Protobuf** (библиотеки Qt/QML отсутствуют).
   - Плагины меню размещаются в `scpfiles/opt/hmi/data/ro/Plugins` и описываются через `<App>.manifest`, `<App>.xml`, ZIP-архивы текстов/изображений и ARMhf-библиотеку `lib<App>.so`, экспортирующую 24-байтовую структуру **`pluginAppInfo`** (`apiVersion = 1`), слинкованную с `scpfiles/opt/hmi/lib/libAppFramework.A.so` и `scpfiles/opt/hmi/lib/libCoreFramework.A.so`.

---

## 2. Обзорная схема архитектуры

```text
+---------------------------------------------------------------------------------+
|                   BMW EntryEvo (xse-j6-apn-entryevo, TI DRA7xx/J6)              |
|  Linux 3.12.25-FR21.0 (ARMhf, glibc 2.15) | "/" ext4 ro | "/var/local" noexec   |
+---------------------------------------------------------------------------------+
         |                              |                              |
         v                              v                              v
+------------------+         +---------------------+        +---------------------+
|  Boot & Core OS  |         |  HMI & Menu Plugins |        |  Network & Vehicle  |
|  earlystarter -> |         |  HmiMain3D (C++/GL) |        |  vbr0 = eth0+icec0  |
|  systemd targets |         |  Plugins/<App>/     |        |  VLAN 73: SOME/IP   |
|  shadow-odp ->   |         |  - EngineCodes      |        |  VLAN 77: IPv4/IPv6 |
|  /run/backdoor   |         |  - ShiftDeck        |        |  VLAN 80: SIP/RTP   |
|  sshd:22 + SFTP  |         |  - AAEntryNav       |        |  DiagProxyIC (6801) |
+------------------+         |  - CPEntryNav       |        |  vmostd <-> ipcvmost|
                             |  - SXDriveG (stub)  |        |  icecd <-> RL78/M4  |
                             +----------+----------+        +----------+----------+
                                        |                              |
                                        +--- UDP 6811 (DIAGADR10) -----+---> ZGW / ECU
                                        +--- TCP 6801 (HSFZ / UDS) ----+     (DME 0x12
                                             [разрешено rules]                подтверждён;
                                                                              VTG/LMV НЕТ)
```

---

## 3. Указатель отчётов

| № | Файл отчёта | Содержание | Покрытие |
|---|---|---|---|
| 1 | `docs/01_FILESYSTEM_AND_OS.md` | Полная инвентаризация `scpfiles` (все 10 корневых каталогов, разыменованные симлинки, 215 пустых листьев, отсутствующие runtime-каталоги), ОС, ядро, железо DRA7xx, двухэтапная загрузка и разделы хранения | F1, F2 |
| 2 | `docs/02_NETWORK_SSH_AND_SECURITY.md` | Интерфейсы `vbr0` и VLAN 73/77/80, `tc` HTB, USB-сеть, `iptables`/`ip6tables` и все 6 файлов `etc/firewall`, `shadow-odp` и `/run/backdoor`, `sshd`/SFTP, `etc/shadow`, требования к установке с Windows по SSH | F3 |
| 3 | `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | D-Bus, CommonAPI/SOME/IP, vMOST, ICEC, `DiagProxyIC`/`dtcproxy`, DLT, Persistency, Browser/AppFS, все подсистемы `/opt` (`.ids`, `speech`, `iba`, `.entrynav-boostdeck.old`, `pal`, `navd`, `navid`), `Data/` и все 28 каталогов `var/local/data` | F4 |
| 4 | `docs/04_HMI_AND_MENU_PLUGINS.md` | Устройство `/opt/hmi` (`HmiMain3D`, все 36 `.so`, 14 подкаталогов `ro/`, `libhmil6services.so`, `libhmicoding.so`), ABI `pluginAppInfo`, подробный разбор `EngineCodes` (`fault codes`), `ShiftDeck`, `AAEntryNav`, `CPEntryNav`, `BoostDeck` и заглушки `SXDriveG` | F5 |
| 5 | `docs/05_SXDRIVE_GAP_AND_DESIGN.md` | Строгий отчёт по требованию `R4`: что подтверждено в `scpfiles`, каких адресов ECU и UDS-команд не хватает, почему штатный M-xDrive (`CM_DriveTwo2`) неприменим, и контракт проектирования внешнего профиля `M1 <-> M2` | F6 |
| 6 | `docs/06_PATH_VERIFICATION_CHECKLIST.md` | Результаты независимой автоматической проверки Python-скриптом всех путей `scpfiles/...`, упомянутых в `README.md` и `docs/01..05_*.md`, и 100%-го покрытия корневых разделов и `/opt` | F7 |

---

## 4. Статус осуществимости `sxdrive` (`R4`)

| Компонент / интерфейс | Статус в `scpfiles` | Подтверждённые факты |
|---|---|---|
| Интеграция плагина в меню HMI (`PluginApp` ABI v1) | **Подтверждено** | `scpfiles/opt/hmi/bin/HmiMain3D`, `scpfiles/opt/hmi/lib/libAppFramework.A.so`, `scpfiles/opt/hmi/lib/libCoreFramework.A.so`, `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/libEngineCodes.so` |
| UI-каркас плагина `SXDriveG` (меню, XML, тексты, иконки) | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.manifest`, `SXDriveG.xml`, `SXDriveG_ALL_Texts.zip`, `SXDriveG_ALL_Images.zip` |
| Транспорт диагностики по `vbr0` (UDP `6811` `DIAGADR10` + TCP `6801` HSFZ/UDS) | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/ena-gateway`, `engine-codes`, `scpfiles/etc/firewall/entrynav-engine-codes.rules`, `scpfiles/var/local/data/EntryNavApps/gateway-ip.txt` |
| Атомарный жизненный цикл установки (`ro`/`rw`) и деплой по SSH/SFTP | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/setup.sh`, `scpfiles/etc/ssh/sshd_config`, `scpfiles/etc/firewall/sshd.rules` |
| Рабочий бинарник `libSXDriveG.so` и воркер | **Отсутствует** | `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so` — заглушка размером 15 байт (`\x7fELFplaceholder`), каталог `scpfiles/var/local/data/xdrive` пуст |
| Диагностический адрес ЭБУ раздаточной коробки VTG/LMV (или DSC/ICM) для G-серии | **Отсутствует** | В `scpfiles` подтверждены только DME (`0x12`) и головное устройство (`DiagProxyIC`); 0 CAN-модулей в ядре |
| UDS-последовательность отключения/включения и чтения статуса xDrive (`0x10`, `0x27`, `0x31`, `0x22`, `0x2F`) | **Отсутствует** | Ни одной UDS-команды или байтового пакета управления полным приводом G-серии в `scpfiles` нет |
| Штатный HMI M-xDrive (`CM_DriveTwo2`, `CMSystems`) | **Неприменим для обычной G-серии** | Требует M-специфичных L6/VMOST прокси и кодировок `va_M_ALLRAD*` (`scpfiles/opt/hmi/lib/libhmil6services.so`, `scpfiles/opt/hmi/lib/libhmicoding.so`), отсутствующих на стандартном G30 (`scpfiles/var/local/data/AA/vehicle`) |

**Вывод**: В соответствии с требованием `R4` вымышленные ECU-адреса и неподтверждённые UDS-байты **не допускаются**. В `docs/05_SXDRIVE_GAP_AND_DESIGN.md` зафиксирована архитектурная спецификация каркаса `SXDriveG` и Windows-установщика с вынесенным внешним профилем `/var/local/data/EntryNavApps/sxdrive-profile.conf` и обязательной защитой **`UNCONFIGURED_ECU_PROFILE`**, блокирующей отправку любых диагностических кадров при отсутствии верифицированных параметров ЭБУ.
