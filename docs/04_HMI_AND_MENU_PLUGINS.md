# 04. Архитектура `/opt/hmi`, механизм плагинов меню и разбор `fault codes` (`EngineCodes`)

Все пути вида `scpfiles/...` указывают на реально существующие файлы и каталоги в `d:\projects\nav2\scpfiles`. Пути без префикса `scpfiles/` (например `/opt/hmi/data/ro/Plugins/CPEntryNav/libCPEntryNav.so`) обозначают отсутствующие в дампе или runtime-пути.

---

## 1. Архитектура графического движка `/opt/hmi`

### 1.1 Сервис запуска и бинарный файл `HmiMain3D`
Сервис `scpfiles/etc/systemd/system/HmiMain3D.service` (17 строк) запускается на стадии `focussed.target` после `winston.service` и `PersistencyManager.service` с приоритетом `Nice=-19` и сторожевым таймером `WatchdogSec=75`:
- Исполняемый файл: `scpfiles/opt/hmi/bin/HmiMain3D` (67 118 788 Б, ARMhf ELF).
- Аргументы запуска (строка 7): `-ro=/opt/hmi/data/ro -rw=/var/local/data/HMI -ibabfroot=/opt/iba -resprof`.
- Переменные окружения (строка 9): `LD_LIBRARY_PATH=/usr/local/lib:/opt/hmi/lib`, `XDG_RUNTIME_DIR=/run/system/0`.

`HmiMain3D` — это проприетарный движок на **C++ / OpenGL / Lua / Protobuf** (библиотеки Qt/QML в `scpfiles/opt/hmi/lib` и `scpfiles/usr/lib` полностью отсутствуют).

### 1.2 Все 36 разделяемых библиотек в `scpfiles/opt/hmi/lib`

| Библиотека | Размер (Б) | Назначение и ключевые экспорты |
|---|---:|---|
| `scpfiles/opt/hmi/lib/libAppFramework.A.so` | 40 860 | SDK плагинов (254 экспорта: `bmw::PluginApp`, `PluginAppHandler`, `Variant`, `Message`) |
| `scpfiles/opt/hmi/lib/libCoreFramework.A.so` | 71 788 | Базовый SDK плагинов (509 экспортов: `bmw::IDispatcher`, `Dispatcher`, `Parcel`, `Looper`, `DynamicLibrary`, `BasicString`) |
| `scpfiles/opt/hmi/lib/libhmiplugin.so` | 172 792 | Внутренний загрузчик HMI-плагинов (1 084 экспорта: `PluginFramework`, `hmiplugin::CHmiPluginUsage`, `IHmiPluginBundle`, `tinyxml2`) |
| `scpfiles/opt/hmi/lib/libhmil6services.so` | 5 545 236 | Прокси L6/VMOST сервисов автомобиля (`CPxyVehicle::CM_DriveTwo2`, `CMSystems`, `CLongitudinalGradientRoadway` и др.) |
| `scpfiles/opt/hmi/lib/libhmicoding.so` | 629 904 | Декодер кодировочных флагов автомобиля (`EFF_DYN_TYPE_DRIVETRAIN`, `M_ALLRAD`, `M_ALLRAD_2WD`, `MDRIVE`) |
| `scpfiles/opt/hmi/lib/libhmiservices.so` | 383 084 | Базовые сервисы HMI |
| `scpfiles/opt/hmi/lib/libhmigraphicbase.so` | 2 030 348 | Графическое ядро OpenGL / 3D |
| `scpfiles/opt/hmi/lib/libhmispeechdialog.so` | 2 415 052 | Диалоги голосового управления |
| `scpfiles/opt/hmi/lib/libhmispeechtypes.so` | 101 476 | Типы данных речевого интерфейса |
| `scpfiles/opt/hmi/lib/libhmispeedlock.so` | 28 444 | Блокировки интерфейса в движении (Speedlock) |
| `scpfiles/opt/hmi/lib/libhmiwebserverservice.so` | 178 572 | Встроенный веб-сервер HMI |
| `scpfiles/opt/hmi/lib/libhmidb.so` | 1 160 164 | Доступ к базам текстов и ресурсов |
| `scpfiles/opt/hmi/lib/libhmibase.so` | 272 032 | Базовые типы и утилиты HMI |
| `scpfiles/opt/hmi/lib/libhmicom.so` | 131 084 | Коммуникационный слой HMI |
| `scpfiles/opt/hmi/lib/libhmiaudio.so` | 121 700 | Управление аудио HMI |
| `scpfiles/opt/hmi/lib/libhmivideo.so` | 58 292 | Управление видео HMI |
| `scpfiles/opt/hmi/lib/libhmistatistic.so` | 144 476 | Телеметрия и статистика HMI |
| `scpfiles/opt/hmi/lib/libhmilog.so` | 44 460 | Журналирование HMI |
| `scpfiles/opt/hmi/lib/libhmiperformancemonitor.so` | 44 544 | Мониторинг производительности (`-resprof`) |
| `scpfiles/opt/hmi/lib/libhmiregistry.so` | 44 032 | Клиент реестра HMI |
| `scpfiles/opt/hmi/lib/libhmifwsupport.so` | 23 300 | Поддержка фреймворка |
| `scpfiles/opt/hmi/lib/libhmizip.so` | 26 960 | Чтение ZIP-баз (`_ALL_Images.zip`, `_ALL_Texts.zip`) |
| `scpfiles/opt/hmi/lib/libboost_regex.so` | 6 220 491 | Boost.Regex |
| `scpfiles/opt/hmi/lib/libboost_filesystem.so` | 617 686 | Boost.Filesystem |
| `scpfiles/opt/hmi/lib/libboost_system.so` | 59 691 | Boost.System |
| `scpfiles/opt/hmi/lib/libicui18n.so` | 2 190 062 | ICU интернационализация |
| `scpfiles/opt/hmi/lib/libicuuc.so` | 1 426 951 | ICU Unicode |
| `scpfiles/opt/hmi/lib/libicudt.so` | 5 318 | Заглушка данных ICU (использует `icudt54l.dat`) |
| `scpfiles/opt/hmi/lib/libDevIL.so` | 475 248 | Декодер изображений DevIL |
| `scpfiles/opt/hmi/lib/libILU.so` | 49 540 | Утилиты DevIL |
| `scpfiles/opt/hmi/lib/libfreetype2.so` | 299 864 | Растеризатор шрифтов FreeType 2 |
| `scpfiles/opt/hmi/lib/libharfbuzz.so` | 362 356 | Формирование текста HarfBuzz |
| `scpfiles/opt/hmi/lib/libfribidi.so` | 74 560 | Двунаправленный текст FriBidi |
| `scpfiles/opt/hmi/lib/libiwnn.1.6.6-r1.so` | 344 276 | Движок ввода iWnn IME |
| `scpfiles/opt/hmi/lib/libiwnn.so` | 231 484 | Библиотека iWnn IME |
| `scpfiles/opt/hmi/lib/libOpenCTM.so` | 76 158 | Сжатые 3D-сетки OpenCTM |

### 1.3 Структура ресурсов `scpfiles/opt/hmi/data/ro` (14 подкаталогов и корневые файлы)
Корневые файлы `scpfiles/opt/hmi/data/ro`: `scpfiles/opt/hmi/data/ro/version.txt` (`EntryEvo_ID5_1803_Release ID5_1803-510-1749P Build 79`), `scpfiles/opt/hmi/data/ro/version_textdb.txt`, `scpfiles/opt/hmi/data/ro/icudt54l.dat` (30 006 048 Б), `scpfiles/opt/hmi/data/ro/license.txt`, `scpfiles/opt/hmi/data/ro/revoke_crl.p7b`, 5 XML-описаний удалённых сервисов (`scpfiles/opt/hmi/data/ro/HmiGen_FilesRemoteService.xml`, `HmiGen_GracenoteRemoteService.xml`, `HmiGen_NavigationRemoteService.xml`, `HmiGen_PhoneRemoteService.xml`, `HmiGen_TVRemoteService.xml`) и 15 бинарных флагов конфигурации.

**Все 14 подкаталогов `scpfiles/opt/hmi/data/ro`**:
1. `scpfiles/opt/hmi/data/ro/app` (15 доменов, 167 файлов: `hmicarplay`, `hmicommon`, `hmicommunication`, `hmiconnecteddrive`, `hmigenengine/hmigen_generationrules.pbg`, `hmihome`, `hmiic`, `hmimedia`, `hmimycar`, `hminavi`, `hminightvision`, `hminotifications`, `hmiparking`, `hmisideview`, `speech`).
2. `scpfiles/opt/hmi/data/ro/BIS` (13 бинарных файлов кодирования BIS).
3. `scpfiles/opt/hmi/data/ro/bmw` (9 132 файла: `db/`, `id5/`, `id6l/`, `widget/`, `widgetasset/`).
4. `scpfiles/opt/hmi/data/ro/bmwi` (3 246 файлов: включая шрифт `BMWiTARG.ttf`, `id5/`, `id6l/`).
5. `scpfiles/opt/hmi/data/ro/bmwm` (2 173 файла: `db/`, `id6l/`, `widget/`, `widgetasset/`).
6. `scpfiles/opt/hmi/data/ro/common` (8 603 файла в 11 подкаталогах: `assetDB/`, `communication/`, `ego_model/` с 25 3D-моделями кузовов `F15.zip`, `F90.zip`, `G01.zip`, `G05.zip`, `font/`, 54 `.lua`-скрипта в `script/`, 92 `.shd`-шейдера в `shader/`, `speech/`, 6 `.h264`-видео в `video/`, `webserver/`, `widget/`, `widgetasset/`).
7. `scpfiles/opt/hmi/data/ro/FEP` (62 файла словарей рукописного ввода).
8. `scpfiles/opt/hmi/data/ro/hdb` (11 бинарных баз IME для CJK, Arabic, LatinCG, Thai).
9. `scpfiles/opt/hmi/data/ro/hmiplugins` (4 файла: `A4APlugin.xml` + `libhmia4a.so`, `RemotingPlugin.xml` + `libhmiremoting.so`).
10. `scpfiles/opt/hmi/data/ro/j29` (2 440 файлов: ресурсы для J29/Supra `id6l`).
11. `scpfiles/opt/hmi/data/ro/mini` (5 695 файлов: `db/`, `font/`, `id5/`, `id6l/`, `widget/`, `widgetasset/`).
12. **`scpfiles/opt/hmi/data/ro/Plugins`** (5 установленных подкаталогов плагинов меню: `AAEntryNav`, `CPEntryNav`, `EngineCodes`, `SXDriveG`, `ShiftDeck`).
13. `scpfiles/opt/hmi/data/ro/RSE_HIGH` (15 файлов фич).
14. `scpfiles/opt/hmi/data/ro/Rueko` (15 файлов фич).

Суммарно в ресурсах `scpfiles/opt/hmi/data/ro` преобладают: 13 399 `.png`, 7 118 `.rsvi` (3D-меши), 5 627 `.shd` (GLSL-шейдеры), 4 456 `.pbw` (protobuf виджетов), 323 `.pbx`, 165 `.pba` (protobuf экранов), 1 `.pbg` и 87 `.lua`-скриптов.

---

## 2. Механизм интеграции плагинов меню (`PluginApp` ABI v1)

### 2.1 Обнаружение и загрузка плагинов в `HmiMain3D`
В таблице символов и секции `.rodata` файла `scpfiles/opt/hmi/bin/HmiMain3D` подтверждён точный жизненный цикл загрузки:
- Методы: `CAppManager::searchPlugins`, `CAppManager::searchPluginsInSubDir`, `ManagedPluginApp::init()`, `CHmiIntegrator::integratePluginApplication`, `CLocalPluginAppConnector`.
- При старте HMI сканирует `/opt/hmi/data/ro/Plugins/` (а также `/PluginsCoded`), ищет файл `<App>.manifest`, из `<file>{pluginDir}/<App></file>` формирует имя `lib<App>.so` и через `dlopen`/`dlsym` ищет символ **`pluginAppInfo`**.

### 2.2 Бинарный контракт `pluginAppInfo` (24 байта, little-endian ARMhf)
Декодирование `.dynsym` и содержимого всех 4 присутствующих в `scpfiles` плагинов `.so` подтверждает идентичную 24-байтовую структуру:
- `+0x00`: `uint32_t apiVersion` (значение `1`);
- `+0x04`: `const char* name` (строка имени плагина);
- `+0x08`: `const char* vendor` (поставщик);
- `+0x0C`: `uint32_t version` (значение `1`);
- `+0x10`: `void* create_app` (указатель на Thumb-функцию конструктора);
- `+0x14`: `void* destroy_app` (указатель на Thumb-функцию деструктора).

| Библиотека плагина | Адрес `pluginAppInfo` | `apiVersion` | `name` | `vendor` | `version` | `create_app` | `destroy_app` |
|---|---:|---:|---|---|---:|---:|---:|
| `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/libEngineCodes.so` | `0x9100` | `1` | `"EngineCodes"` | `"EntryNav-Apps"` | `1` | `0x271d` | `0x25a5` |
| `scpfiles/opt/hmi/data/ro/Plugins/ShiftDeck/libShiftDeck.so` | `0xe144` | `1` | `"ShiftDeck"` | `"owner-development"` | `1` | `0x2041` | `0x1eed` |
| `scpfiles/opt/.entrynav-boostdeck.old/libBoostDeck.so` | `0xc14c` | `1` | `"BoostDeck"` | `"owner-development"` | `1` | `0x21fd` | `0x20a9` |
| `scpfiles/opt/hmi/data/ro/Plugins/AAEntryNav/libAAEntryNav.so` | `0x1a28c` | `1` | `"Android Auto"` | `"AAEntryNav"` | `1` | `0x3055` | `0x2d9d` |

### 2.3 Декларативные файлы плагина (`.manifest`, `.xml`, ZIP-базы)
- **Манифест `<App>.manifest`**: задаёт `<name>`, `<type>App</type>`, `<file>{pluginDir}/<App></file>`, `<autoStart>yes</autoStart>`, коннектор `<pluginAppConnector><type>Etch</type><id>...</id><asyncCallbacks>yes</asyncCallbacks></pluginAppConnector>`, а также пути `<DescFile>`, `<ImageDBFile>` и (опционально) `<TextDBFile>`.
- **Описание UI `<App>.xml`**: определяет два способа встраивания кнопки входа (`<entryButton>`) в штатное меню:
  1. `applicationType="VehicleInformation"` (например `EngineCodes`, `ShiftDeck`, `BoostDeck`) — встраивает пункт в раздел информации об автомобиле без явных `entryButtonFocusID`;
  2. `applicationType="Custom"` с `entryButtonFocusID`, `insertAfterFocusID="2270"`, `insertStateID="20"` (например `AAEntryNav`, `CPEntryNav`, `SXDriveG`) — вставляет иконку и пункт в главное/пользовательское меню после элемента `2270`.

---

## 3. Сквозной разбор эталонного приложения `fault codes` (`EngineCodes`)

Каталог `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes` содержит 12 файлов полного жизненного цикла рабочего диагностического плагина:
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/.installed-by-entrynav-apps` (0 Б)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/VERSION` (`0.1.3`)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/plugin.json` (`id="engine-codes"`, `name="Engine Fault Codes"`, `version="0.1.3"`, `installed_in="/opt/hmi/data/ro/Plugins/EngineCodes"`)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/EngineCodes.manifest` (Etch `id=102`)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/EngineCodes.xml` (183 строки, `applicationType="VehicleInformation"`, `applicationWeight="209"`, состояния `100` [чтение кодов] и `101` [подтверждение сброса])
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/EngineCodes_ALL_Images.zip` (5 PNG: `56700.png`..`56704.png`)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/frameworks.md5` (контрольные MD5-суммы `libAppFramework.A.so` и `libCoreFramework.A.so`)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/MD5SUMS` (14 записей целостности всех файлов плагина и правила firewall)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/libEngineCodes.so` (46 540 Б)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/engine-codes` (24 640 Б)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/ena-gateway` (20 041 Б)
- `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/setup.sh` (29 440 Б, 832 строки)

### 3.1 Цепочка выполнения HMI -> `libEngineCodes.so` -> `engine-codes` -> ЭБУ DME (`0x12`)
1. `libEngineCodes.so` слинкована с `libAppFramework.A.so`, `libCoreFramework.A.so`, `libstdc++.so.6`, `libgcc_s.so.1`, `libc.so.6`, `ld-linux-armhf.so.3`.
2. При нажатии кнопок HMI (`action="23"` — чтение, `action="27"` — подтверждение сброса) `libEngineCodes.so` читает IP шлюза из `/var/local/data/EntryNavApps/gateway-ip.txt` (в дампе `scpfiles/var/local/data/EntryNavApps/gateway-ip.txt` — `192.168.16.101`) и через `posix_spawn` + `waitpid` запускает `/opt/hmi/data/ro/Plugins/EngineCodes/engine-codes --host <IP> (--codes | --clear)` с `LD_LIBRARY_PATH=/lib:/usr/lib`.
3. **Поиск шлюза (`ena-gateway`)**: при отсутствии/недоступности IP шлюза утилита `ena-gateway` (Thumb-2 ELF) устанавливает `SO_BROADCAST`, отправляет 6-байтный широковещательный UDP-пакет `00 00 00 00 00 11` на порт **`6811`** по интерфейсу `vbr0`, разбирает ответ со строкой **`DIAGADR10`** и проверяет TCP-порт **`6801`** запросом OBD `01 00` к DME `0x12`.
4. **Обмен HSFZ/UDS (`engine-codes`)**:
   - Функция `reserve_gateway` координирует доступ между плагинами через локальный UDP-порт `127.0.0.1:28071`.
   - Функция `exchange` формирует кадр HSFZ по TCP `6801`: `[4 Б BE длина = uds_len + 2][2 Б BE тип = 0x0001][1 Б src = 0xF4][1 Б dst = 0x12][UDS]`, отвечает на alive-check `0x0012` пакетом `00 00 00 02 00 13 00 F4` и обрабатывает NRC `0x7F` (ожидая при `0x78` ResponsePending).
   - Чтение кодов (`--codes`): UDS `19 02 AF` (ожидается ответ `59 02 ...`).
   - Сброс кодов (`--clear`): UDS `14 FF FF FF` (ожидается `54`); при NRC `0x31`/`0x22`/`0x7E`/`0x7F` переключается в Extended Session (`10 03` -> `50 03`), повторяет `14 FF FF FF` и возвращает `10 01` (`50 01`).
5. **Межсетевой экран**: всё это работает только благодаря файлу `scpfiles/etc/firewall/entrynav-engine-codes.rules` (строки 10–12), разрешающему `OUTPUT -o vbr0 -p tcp --dport 6801`, `OUTPUT -o vbr0 -p udp --dport 6811` и `INPUT -i vbr0 -p udp --sport 6811`.

### 3.2 Атомарный инсталлятор `setup.sh` (832 строки)
`scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/setup.sh` реализует команды `check`, `install`, `status`, `gateway [IP]`, `tidy`, `uninstall [--purge]`:
- Проверяет права `root`, наличие утилит BusyBox, целостность `MD5SUMS`, маркер на первой строке `.rules`, режим `ro` на `/`, достаточное свободное место (`>= need * 2 + 1024 KB`), совпадение `frameworks.md5` (предупреждение) и динамическую линковку через `/lib/ld-linux-armhf.so.3` (`LD_TRACE_LOADED_OBJECTS=1 LD_BIND_NOW=yes`).
- При `install`: блокирует сигналы (`trap '' HUP INT QUIT TERM PIPE`), перемонтирует `/` в `rw`, разворачивает во временный каталог `/opt/.entrynav-engine-codes.new`, переименовывает старый каталог в `.old`, атомарно ставит `.new` на место, устанавливает `/etc/firewall/entrynav-engine-codes.rules` и гарантированно возвращает `/` в `ro` в `trap end_write EXIT`.

---

## 4. Другие плагины в `scpfiles` и заглушка `SXDriveG`

1. **`scpfiles/opt/hmi/data/ro/Plugins/ShiftDeck`**: `ShiftDeck.manifest` (Etch `id=104`), `ShiftDeck.xml` (229 строк, `VehicleInformation`, вес `207`), `ShiftDeck_ALL_Images.zip` (313 PNG), `libShiftDeck.so`, `shift-deck`, `ena-gateway`, `setup.sh`, `MD5SUMS`, `VERSION` (`0.1.3`), `plugin.json`, `frameworks.md5`. Правило firewall: `scpfiles/etc/firewall/entrynav-shiftdeck.rules`.
2. **`scpfiles/opt/.entrynav-boostdeck.old`**: сохранённый бэкап плагина `BoostDeck` (`0.1.3`, Etch `id=100`, `VehicleInformation`, вес `210`, `boostdeck-collector`). Правило firewall: `scpfiles/etc/firewall/entrynav-boostdeck.rules`.
3. **`scpfiles/opt/hmi/data/ro/Plugins/AAEntryNav`**: `AAEntryNav.manifest` (Etch `id=210`), `AAEntryNav.xml` (`Custom`, `entryButtonFocusID="32752"`, `insertAfterFocusID="2270"`, `insertStateID="20"`), `AAEntryNav_ALL_Images.zip` (11 PNG), `AAEntryNav_ALL_Texts.zip` (10 языков), `libAAEntryNav.so` (113 477 Б).
4. **`scpfiles/opt/hmi/data/ro/Plugins/CPEntryNav`**: `CPEntryNav.manifest` (Etch `id=210`), `CPEntryNav.xml` (`Custom`, `entryButtonFocusID="32753"`, `insertAfterFocusID="2270"`, `insertStateID="20"`), `CPEntryNav_ALL_Images.zip` (11 PNG), `CPEntryNav_ALL_Texts.zip` (10 языков). **Примечание**: исполняемая библиотека `/opt/hmi/data/ro/Plugins/CPEntryNav/libCPEntryNav.so` в дампе `scpfiles` отсутствует.
5. **`scpfiles/opt/hmi/data/ro/Plugins/SXDriveG`** (незавершённая заглушка):
   - `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/.installed-by-xdrive-entrynav` (0 Б);
   - **`scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so`** — **ровно 15 байт** (`\x7fELFplaceholder`), не является рабочим ARMhf ELF-файлом;
   - `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.manifest` (557 Б, Etch `id=212`, `autoStart=yes`);
   - `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.xml` (74 строки, `Custom`, вес `190`, `entryButtonFocusID="32750"`, `insertAfterFocusID="2270"`, `insertStateID="20"`, `text="sxDrive"`, действия `21` — «Отключить полный привод (100% RWD)», `23` — «Обновить статус», `25` — переход в экран инструкций `state 12`);
   - `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG_ALL_Images.zip` (835 Б, 4 PNG `63x54`);
   - `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG_ALL_Texts.zip` (1 240 Б: `de.txt`, `en-US.txt`, `ru.txt` с текстом о необходимости Диагностического режима при выключенном двигателе для G-серии).
   - В каталоге `SXDriveG` **отсутствуют** воркер-демон, `setup.sh`, `MD5SUMS`, `VERSION`, `plugin.json` и правило в `scpfiles/etc/firewall`.
