# 03. Сервисы, шины IPC, подсистемы `/opt`, `/Data` и `/var/local/data` (`xse-j6-apn-entryevo`)

Все пути вида `scpfiles/...` соответствуют физически существующим файлам и каталогам в `d:\projects\nav2\scpfiles`. Пути без префикса `scpfiles/` (например `/tmp/session_bus_socket`, `/opt/app/usr`) относятся к runtime-среде живого устройства.

---

## 1. Шины IPC и транспортные демоны

### 1.1 D-Bus (системная и сессионная шины)
- **Сессионная шина**: `scpfiles/etc/profile.d/dbus-session.sh` (строка 1) экспортирует `DBUS_SESSION_BUS_ADDRESS="unix:path=/tmp/session_bus_socket"`, что соответствует сокету в `scpfiles/etc/systemd/system/dbus_session.socket` (строка 5) и сервису `scpfiles/etc/systemd/system/dbus_session.service`.
- **Политики системной шины (`scpfiles/etc/dbus-1/system.d` — 19 файлов)**:
  1. `scpfiles/etc/dbus-1/system.d/bluetooth.conf`
  2. `scpfiles/etc/dbus-1/system.d/cisu.conf`
  3. `scpfiles/etc/dbus-1/system.d/com.EntryEVO.UcmService.conf`
  4. `scpfiles/etc/dbus-1/system.d/org.agent.conf`
  5. `scpfiles/etc/dbus-1/system.d/org.alpine.ResetManager.conf`
  6. `scpfiles/etc/dbus-1/system.d/org.alps.evolution.conf`
  7. `scpfiles/etc/dbus-1/system.d/org.evo.conf`
  8. `scpfiles/etc/dbus-1/system.d/org.freedesktop.UDisks.conf`
  9. `scpfiles/etc/dbus-1/system.d/org.freedesktop.hostname1.conf`
  10. `scpfiles/etc/dbus-1/system.d/org.freedesktop.locale1.conf`
  11. `scpfiles/etc/dbus-1/system.d/org.freedesktop.login1.conf`
  12. `scpfiles/etc/dbus-1/system.d/org.freedesktop.machine1.conf`
  13. `scpfiles/etc/dbus-1/system.d/org.freedesktop.systemd1.conf`
  14. `scpfiles/etc/dbus-1/system.d/org.freedesktop.systemd1_mplayer.conf`
  15. `scpfiles/etc/dbus-1/system.d/org.freedesktop.timedate1.conf`
  16. `scpfiles/etc/dbus-1/system.d/org.genivi.NodeStateManager.conf`
  17. `scpfiles/etc/dbus-1/system.d/org.genivi.persistence.admin.conf`
  18. `scpfiles/etc/dbus-1/system.d/org.neard.conf`
  19. `scpfiles/etc/dbus-1/system.d/org.ofono.conf`

### 1.2 CommonAPI и SOME/IP
- `scpfiles/etc/CommonAPI/CommonAPI.conf` (строки 1–2) задаёт привязку `{binding:SomeIP}` (`alias=SOMEIP`), а сервис `scpfiles/etc/systemd/system/multi-user.target.wants/SomeIP-SD.service` запускает `scpfiles/usr/local/bin/sd-daemon`.
- `scpfiles/etc/CommonApiDBus/dbusAddresses.conf` (строки 1–42) отображает **21** интерфейс CommonAPI на конечные точки `/BMW/...`:
  - `BMW.INFOTAINMENT.*` (`SatellitePositioning`, `ConsumptionHistory`, `KombiInterface`, `AshellMsgHandler`, `EgoModelUpload`, `Telephone`, `WLANAccessPoint`, `DataCommunication`, `NFC.NfcMaster`, `REMOTEINSTRUMENTCLUSTER.*`, `ControllerElements`);
  - `BMW.DASS.XView3D`;
  - `BMW.ENVIRONMENTALMODEL.*` (`RoadProperties`, `LaneBoundaries`, `RangeOfSight`, `SignRecognitionFrontCamera`);
  - `BMW.BODY.ComfortFunction`.
- В библиотеке `scpfiles/usr/local/lib/libSomeIPGen-apn.so.0` и конфигах CommonAPI/SOME/IP **нет ни одного сервиса управления xDrive/VTG/LMV**.

### 1.3 vMOST, ICEC и диагностический прокси (`DiagProxyIC`, `dtcproxy`)
- **`scpfiles/usr/local/bin/icecd`** (45 144 Б, запускается в `focussed.target`): создаёт TAP-интерфейс `icec0` (`/dev/net/tun`), обеспечивает обмен с микроконтроллером **RL78/M4** по протоколу `4CIPC` и чтение MAC-адреса из NOR через `/dev/mem`.
- **`scpfiles/usr/local/bin/ipcvmost`** (18 504 Б, `platform.target`): мост IPC <-> vMOST через Unix-сокет `/var/run/IMC_Vmost_socket`.
- **`scpfiles/usr/local/bin/vmostd`** (110 440 Б, `platform.target`, конфиг `scpfiles/usr/local/etc/vmostd.conf` — 84 строки, плагин `vmostpluginimc`, включена фильтрация по функциям и FBlock): основной демон vMOST (`scpfiles/usr/local/lib/libvmost.so.1`), уведомляет `bootwart-daemon` сигналом `SIGUSR2`.
- **`scpfiles/usr/local/bin/DiagProxyIC`** (59 200 Б, `focussed.target`): слинкован с `libEthDiagMM.so.0` и `libvmostclient.so.1`; транслирует диагностические HSFZ-запросы (входящий TCP `6801` на `vbr0`) в функциональные блоки vMOST для самого головного устройства.
- **`scpfiles/usr/local/bin/dtcproxy`** (30 756 Б, `platform.target`): слинкован с `libvmostclient.so.1`, пересылает коды неисправностей (DTC) по vMOST.
- **`scpfiles/usr/local/bin/stop-reset.sh`** (25 строк) и **`scpfiles/usr/local/bin/stop-reset_without-RL78.sh`** (16 строк): останавливают `ResetManager`, сбрасывают heartbeat в SRAM M4-A15 (`devmem2 0x925F0040 b 0x00`), а `stop-reset.sh` (строки 19–24) дополнительно переводит `gpio145` в `1` для отключения аппаратного сторожевого таймера RL78-M4.

### 1.4 DLT-трассировка (`dlt*.conf`, `a15_dlt_manager`, `saveLog2eMMC.sh`)
В каталоге `scpfiles/etc` присутствуют ровно **8** конфигурационных файлов DLT:
1. `scpfiles/etc/dlt.conf` (163 строки): `ECUId = EEvA` (строка 35), `SharedMemorySize = 1400000`, кольцевой буфер `10–60 MB`, офлайн-трассы в `/tmp/logdata/InternalTrace`.
2. `scpfiles/etc/dlt_variant.conf` (163 строки, передаётся `dlt-daemon -c /etc/dlt_variant.conf` в `scpfiles/etc/systemd/system/dlt.service`, строка 23): `ECUId = EEvA`, `ContextLogLevel = 2`, `OfflineTraceDirectory = /tmp/logdata/errLog`.
3. `scpfiles/etc/dlt-dbus.conf` (137 строк): трансляция системной шины D-Bus (`org.bluez`, `org.ofono`, `org.alps.evo.*`, `org.freedesktop.systemd1.*`, `PersistenceResChange`) в DLT (`ApplicationId = DBUS`).
4. `scpfiles/etc/dlt-system.conf` (262 строки): системный сборщик (`ApplicationId = SYS`, syslog по UDP `47111`, перенос файлов из `/tmp/logdata/transfer`, метрики `/proc/stat`, `Top.log`, `Free.log`).
5. `scpfiles/etc/dlt-runtime.cfg`
6. `scpfiles/etc/dlt-runtime-application.cfg`
7. `scpfiles/etc/dlt-runtime-context.cfg`
8. `scpfiles/etc/dlt-runtime-subsystem.cfg`

Демон `scpfiles/usr/local/bin/a15_dlt_manager` (570 916 Б) управляет режимами логирования и временем системы, а скрипт `scpfiles/usr/local/bin/saveLog2eMMC.sh` (218 строк) сжимает трассы из `/tmp/logdata/errLog/` в `scpfiles/var/local/data/DLT` (с квотой `100 MB` и ротацией старых архивов).

### 1.5 Persistency и браузер NetFront NX3
- **`scpfiles/usr/local/bin/PersistencyManager`** (72 968 Б, `platform.target`) и **`scpfiles/usr/local/bin/NORDataHandler`** (20 540 Б, `platform.target`) управляют хранением параметров в PCL (`/Data/mnt-c/shared/public/pcl_custom_key_value_file.dat` и `.bak`) и в NOR-флеше через `/dev/mem`.
- **`scpfiles/usr/local/bin/browserd`** (2 965 112 Б, `connectivity.target`, `LD_LIBRARY_PATH=/opt/app/usr/Browser/lib:...`) — браузер **NetFront NX3** (`NFNX_Browser*`) с конфигурациями `scpfiles/etc/Browser/browserd.conf` и `scpfiles/etc/Browser/browserdCSM.conf`, обслуживающий локальный AppFS (`scpfiles/var/local/data/Browser/AppFS`) и веб-сервер `lighttpd`.

---

## 2. Все не-HMI подсистемы в `scpfiles/opt`

Помимо `scpfiles/opt/hmi` (подробно разобрана в `docs/04_HMI_AND_MENU_PLUGINS.md`), каталог `scpfiles/opt` включает 7 подсистем:

| № | Подкаталог `scpfiles/opt` | Назначение и ключевые файлы |
|---:|---|---|
| 1 | `scpfiles/opt/.ids` | База контрольных манифестов ПО в `scpfiles/opt/.ids/db` (**11 каталогов**, в каждом `.la` и 260-байтовый `.sal`): `scpfiles/opt/.ids/db/ibad_00003bd3` (`./iba/mini/iba_swe1.bigfile`), `scpfiles/opt/.ids/db/ibad_00003bd4` (`./iba/li/iba_swe1.bigfile`), `scpfiles/opt/.ids/db/ibad_00003bd5` (`./iba/bmw/iba_swe1.bigfile`), `scpfiles/opt/.ids/db/swfl_00003bb8` (`./opt/isp/speech/bin/natp*`, `/sbin/*`), `scpfiles/opt/.ids/db/swfl_00003bbd` (`./hmi/data/ro/bmw/id5/*`), `scpfiles/opt/.ids/db/swfl_00003bbe` (`./hmi/data/ro/mini/id5/*`), `scpfiles/opt/.ids/db/swfl_00003bbf` (`./hmi/data/ro/app/hmimycar/*`), `scpfiles/opt/.ids/db/swfl_00003bc0` (`./hmi/data/ro/bmwm/id6l/*`), `scpfiles/opt/.ids/db/swfl_00003bc1` (`./hmi/data/ro/bmwi/id5/*`), `scpfiles/opt/.ids/db/swfl_00003bc2` (`./hmi/data/ro/common/widgetasset/*`), `scpfiles/opt/.ids/db/swfl_00004ec9` (`./hmi/data/ro/j29/id6l/*`). |
| 2 | `scpfiles/opt/speech` | Речевой движок **Nuance NATP**: `scpfiles/opt/speech/bin/natp` (50 283 Б), `scpfiles/opt/speech/bin/natp_media.cfg` (28 416 Б, 435 строк — профили AudioMatrix/SAIP/SAOP/SSE на 22 050 Гц), 11 акустических `.bsd`-профилей в `scpfiles/opt/speech/data/bsd` (`entryevo_sse_cp_facetime.bsd`, `entryevo_sse_cp_facetime_1mic.bsd`, `entryevo_sse_cp_siri_1mic.bsd`, `entryevo_sse_cp_tel_wb.bsd`, `entryevo_sse_cp_tel_wb_1mic.bsd`, `entryevo_sse_hf_bt_tel.bsd`, `entryevo_sse_hf_bt_tel_1mic.bsd`, `entryevo_sse_hf_voicenotes.bsd`, `entryevo_sse_vr_bt_siri.bsd`, `entryevo_sse_vr_bt_siri_1mic.bsd`, `entryevo_sse_vr_embedded.bsd`), JSON-конфиги `scpfiles/opt/speech/data/grammar/common_json/audioconfig.json` и `scpfiles/opt/speech/data/grammar/common_json/logger.json`, а также **35** `.so`-библиотек в `scpfiles/opt/speech/lib` (`libdd_asr.so`, `libve.so`, `libdd_audio.so`, `libvocon_ssl.so`, `libdd_common.so`, `libNuanceApi.so`, `libsse.so`, `libpal_core.so`, `libnatp_config.so` и др.). Каталоги `scpfiles/opt/speech/share` и `scpfiles/opt/speech/test` пусты. Цепочка запуска: `speechstarter.service` -> `NATP.service` -> `PALSpeech.service` (последний пропускается из-за отсутствия `/opt/pal/bin/speechd`). |
| 3 | `scpfiles/opt/iba` | Интегрированное руководство по эксплуатации BMW (Integrated Owner's Handbook): единственный файл `scpfiles/opt/iba/bmw/iba_swe1.bigfile` (129 073 152 Б, заголовок `ME\x00\x01`, сжатый XML-индекс `/zh-tw.zip/txt/...cml#...`). Передаётся в HMI флагом `-ibabfroot=/opt/iba` (`scpfiles/etc/systemd/system/HmiMain3D.service`, строка 7). |
| 4 | `scpfiles/opt/.entrynav-boostdeck.old` | Резервная копия ранее установленного плагина **BoostDeck** (`0.1.3`), сохранённая при обновлении/удалении (12 файлов): `.installed-by-entrynav-apps`, `BoostDeck.manifest`, `BoostDeck.xml`, `BoostDeck_ALL_Images.zip`, `MD5SUMS`, `VERSION`, `boostdeck-collector`, `ena-gateway`, `frameworks.md5`, `libBoostDeck.so`, `plugin.json`, `setup.sh`. |
| 5 | `scpfiles/opt/pal` | Пустой каркас `PAL` (`bin`, `data`, `lib`, `share` и разыменованный `scpfiles/opt/pal/pal` — все пусты). |
| 6 | `scpfiles/opt/navd` | Пустой каталог (точка монтирования навигационных данных `/opt/navd` из `/dev/mmcblk0p6` в `earlystarter`). |
| 7 | `scpfiles/opt/navid` | Пустой каталог (служебная точка навигации). |

---

## 3. Структура `scpfiles/Data`

`scpfiles/Data` хранит иерархию persistency-разделов (зеркалируется также в `scpfiles/var/local/data/pcl`):
- **`scpfiles/Data/mnt-backup`** (3 каталога: `Browser`, `MediaPlayer`, `PIA` — все с пустыми `node/`).
- **`scpfiles/Data/mnt-c`** (23 каталога):
  - **Заполненные (5)**:
    - `scpfiles/Data/mnt-c/Browser/node` (`Browser_Bookmark`, `Browser_CertHostName`, `Browser_Setting`);
    - `scpfiles/Data/mnt-c/CarPlay/node` (`CarPlay_Data` 0 Б);
    - `scpfiles/Data/mnt-c/MediaPlayer/node` (`USB_DeviceInfo`, `USB_LastUserModeData_01` и др.);
    - `scpfiles/Data/mnt-c/PIA/node` (`CollectionConfigurationSwVersion`, `PiaAttributeBackupFile`, `PiaMiscellaneousBackupFile`, `PiaProfileBackupFile`, `PiaWhitelistBackupFile`);
    - `scpfiles/Data/mnt-c/shared/public` (`pcl_custom_key_value_file.dat` и `pcl_custom_key_value_file.bak`, по 20 484 Б).
  - **Пустые (18)**: `ApplicationDiag`, `BTMedia`, `CARP`, `CDMedia`, `CHNNavigation`, `DAB`, `EBNavigation`, `EBPositioning`, `HD_Radio`, `KISU`, `PIM`, `Portal`, `SDARS`, `TelematicsCom`, `TimeServer`, `Video`, `VoiceIn`, `WLAN`.
- **`scpfiles/Data/mnt-wt`** (23 каталога, **все пустые**): 21 подсистема (те же, что в `mnt-c`, кроме `CarPlay` и `shared`, плюс `HMI`, `MediaPlayer`, `PIA` и др.), а также `custom` и `shared/public`.

---

## 4. Полный обзор всех 28 каталогов `scpfiles/var/local/data`

Раздел `/var/local/data` содержит **18 заполненных** и **10 пустых** подкаталогов:

### 4.1 Заполненные каталоги (18)
1. `scpfiles/var/local/data/AA` (5 файлов, 163 Б): `scpfiles/var/local/data/AA/install-record` (`version=0.1.8`), `scpfiles/var/local/data/AA/vehicle` (`series=G30`, `year=2018`, `side=left`, `fuel=diesel`), флаги `gps-telephone`, `usb`, `wireless-off`.
2. `scpfiles/var/local/data/BTMedia` (`evo.cfg` — UART Bluetooth HCI `/dev/ttyS0`, `3686400` бод).
3. `scpfiles/var/local/data/Browser` (245 файлов, 4.84 MB): NetFront NX3 кэш `.netfrontnx3`, `AppFS`, `AppList/applist.json` (`ENTRYEVO`, `1280x480`), `lighttpd/lighttpd.conf`.
4. `scpfiles/var/local/data/Browser_CSM` (16 файлов, 622.7 KB): отдельный экземпляр браузера для CSM.
5. `scpfiles/var/local/data/DLT` (**17 695 файлов**, 98.07 MB): 17 680 архивов `.dlt.gz`, `sequenceNum.txt` (`17680`), `BurnHU.cfg` и 13 runtime-конфигов DLT.
6. `scpfiles/var/local/data/EntryNavApps` (3 файла, 19 Б): `scpfiles/var/local/data/EntryNavApps/gateway-ip.txt` (`192.168.16.101`), `scpfiles/var/local/data/EntryNavApps/boostdeck-temperature` (`C`), `scpfiles/var/local/data/EntryNavApps/shiftdeck-speed` (`K`).
7. `scpfiles/var/local/data/Flashing` (3 файла, 26 Б): `ActLineFile` (`1`), `IPAddressFile` (`192.168.16.102`), `LinkLocalFile` (`169.254.1.0`).
8. `scpfiles/var/local/data/HMI` (30 файлов, 1.20 MB): `reg_hu.efs.ffs*`, `resprof.txt`, `servicehistorie.bin`, `statistics_1.dat`, `statistics_2.dat`, `RHMI-Cache/`.
9. `scpfiles/var/local/data/IDS` (2 файла, 12 Б): `last_checked_content` (`3/604`), `LogFileIndex` (`0/0/0/0`).
10. `scpfiles/var/local/data/MediaPlayer` (203 файла, 25.97 MB): БД `cinemo_mm.db` (23.84 MB), кэш обложек/метаданных USB-устройств.
11. `scpfiles/var/local/data/PIM` (40 файлов, 2.26 MB): контакты и голосовые заметки в `private/` (`audionotes.db`, `pict_*.jpeg`).
12. `scpfiles/var/local/data/PersisMgr` (`lastPositioneMMC.txt`, 8 Б).
13. `scpfiles/var/local/data/Portal` (18 файлов, 368.2 KB): `DriveLog_master.db`, `OTA_ConfigurationFile.xml`, `dummd.conf`, `telematicsassistd.conf`, `telexd.conf`.
14. `scpfiles/var/local/data/Portal_CSM` (6 файлов, 279.7 KB): `WORK_17_ENAVEVO_55.xml`, `Certificate/BMWCertificate.xml`.
15. `scpfiles/var/local/data/ResetMgr` (18 файлов, 13.71 MB): дампы падений `CoreDump/01..06` (`core.aa-entrynav.*.gz`, `core.bootwart-daemon.*.gz`, `core.pclDbusLoop.*.gz`, `core.vmostAuxinDiag.*.gz`, `core.vmostAuxInUSB.*.gz`).
16. `scpfiles/var/local/data/TelematicsCom` (`datacomipd.conf`, 526 Б).
17. `scpfiles/var/local/data/pcl` (19 файлов, 48.0 KB): зеркало persistency (`mnt-backup`, `mnt-c`, `mnt-wt`).
18. `scpfiles/var/local/data/sms` (900 файлов, 73.12 MB): словари и ресурсы SiriusXM (`sirius-xm/`).

### 4.2 Пустые каталоги (10)
`scpfiles/var/local/data/CP`, `scpfiles/var/local/data/CarPlay`, `scpfiles/var/local/data/DAB`, `scpfiles/var/local/data/EBNavigation`, `scpfiles/var/local/data/KISU`, `scpfiles/var/local/data/PIA`, `scpfiles/var/local/data/SDARS`, `scpfiles/var/local/data/WLAN`, `scpfiles/var/local/data/speech` (подкаталог `speech/share/speech` пуст) и **`scpfiles/var/local/data/xdrive`** (полностью пуст, `0` файлов).
