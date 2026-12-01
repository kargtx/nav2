# 05. Анализ пробелов и проектирование `sxdrive` для G-кузова (`R4`)

Данный документ фиксирует строго доказанную картину по требованию `R4` на основании исключительно файлов `d:\projects\nav2\scpfiles` (пути `scpfiles/...`). Внешние неподтверждённые команды ЭБУ, адреса блоков или UDS-байты **не выдумываются** и не включаются в спецификацию. Целевые/предлагаемые пути для этапа реализации (M2) указаны в формате живой ФС `/...` без префикса `scpfiles/`.

---

## 1. Матрица подтверждённых и отсутствующих компонентов (`R4`)

| Компонент / требование | Статус в `scpfiles` | Подтверждение или доказательство отсутствия |
|---|---|---|
| Интеграция приложения в меню HMI (`PluginApp` ABI v1) | **Подтверждено** | `scpfiles/opt/hmi/bin/HmiMain3D`, `scpfiles/opt/hmi/lib/libAppFramework.A.so`, `scpfiles/opt/hmi/lib/libCoreFramework.A.so`, 24-байтовая структура `pluginAppInfo` в `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/libEngineCodes.so` |
| Декларативный UI-каркас `SXDriveG` (XML, тексты, иконки) | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.manifest`, `SXDriveG.xml`, `SXDriveG_ALL_Texts.zip`, `SXDriveG_ALL_Images.zip` |
| Диагностический транспорт `vbr0` (UDP `6811` `DIAGADR10` + TCP `6801` HSFZ/UDS) | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/ena-gateway`, `engine-codes`, `scpfiles/etc/firewall/entrynav-engine-codes.rules`, `scpfiles/var/local/data/EntryNavApps/gateway-ip.txt` |
| Атомарный жизненный цикл установки (`/` `ro` -> `rw` -> `ro`) | **Подтверждено** | `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/setup.sh`, `scpfiles/etc/mtab` |
| SSH/SFTP-доступ с Windows под `root` | **Подтверждено** | `scpfiles/etc/ssh/sshd_config` (`PermitRootLogin yes`, `sftp-server`), `scpfiles/etc/firewall/sshd.rules` (`/run/backdoor`), `scpfiles/usr/lib/openssh/sftp-server` |
| Реализация `libSXDriveG.so` и воркера переключения | **Отсутствует** | `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so` содержит ровно 15 байт (`\x7fELFplaceholder`); каталог `scpfiles/var/local/data/xdrive` пуст |
| Правило межсетевого экрана для `SXDriveG` | **Отсутствует** | В `scpfiles/etc/firewall` есть правила только для `boostdeck`, `engine-codes` и `shiftdeck` |
| Диагностический адрес ЭБУ VTG / LMV (или DSC / ICM) для G-серии | **Отсутствует** | В `scpfiles` подтверждён только адрес DME (`0x12`) и входящий `DiagProxyIC`; 0 CAN-модулей в `scpfiles/lib/modules/3.12.25-FR21.0/modules.builtin` |
| UDS-сессия, SecurityAccess (`0x27`), RoutineControl (`0x31`), DID (`0x22`) или IOControl (`0x2F`) для режима 2WD/AWD/статуса | **Отсутствует** | В `scpfiles` нет ни одного байта диагностических команд управления раздаточной коробкой xDrive |

---

## 2. Почему штатный интерфейс M-xDrive (`libhmil6services.so`) неприменим для обычного G-кузова

При анализе библиотек HMI обнаружены штатные символы управления M-xDrive, но они **не могут** использоваться на стандартных автомобилях BMW G-серии:
1. В `scpfiles/opt/hmi/lib/libhmil6services.so` присутствуют L6/VMOST прокси-методы `CPxyVehicle::CM_DriveTwo2::set(..., EAllWheel, ...)` и `CPxyVehicle::CMSystems::set(EAllWheel, ...)` (а также `statusAllWheelSetup`, `statusAllWheelSetupState`, `statusAvailabilityMDrive4WD`), обслуживающие в `scpfiles/opt/hmi/bin/HmiMain3D` экран `CCarMDriveXDriveSettingsActivityBase`.
2. В `scpfiles/opt/hmi/lib/libhmicoding.so` эти функции жёстко привязаны к M-кодировкам (`va_M_ALLRAD`, `va_M_ALLRAD_2WD`, `va_M_DRIVE_SYSTEMS`, `MDRIVE_CONFIG`, `va_MDRIVE`), в отличие от базовых флагов привода (`EFF_DYN_TYPE_DRIVETRAIN_allrad` / `heck` / `front`). На обычных моделях `HmiMain3D` содержит лишь экран просмотра крена и распределения момента `CCarXDriveViewActivityBase` (`ST_MyV_DrivingExcitement_xDriveView` в режиме только чтения).
3. Согласно `scpfiles/var/local/data/AA/vehicle`, целевой автомобиль — **`series=G30`**, **`year=2018`**, **`fuel=diesel`** (стандартный не-M автомобиль без M-xDrive L6/VMOST-сервиса). Более того, строки в `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG_ALL_Texts.zip` (идентификаторы `15`, `20`, `21`, `22`) прямо указывают, что отключение xDrive на G-серии выполняется в диагностическом режиме (3-кратное нажатие START без тормоза при заглушенном двигателе) через диагностический протокол HSFZ/UDS, а не через штатное меню M-xDrive.

---

## 3. Архитектурный контракт каркаса с внешним профилем (`M1 <-> M2`)

Так как в `scpfiles` отсутствуют подтверждённые адрес ЭБУ раздаточной коробки VTG/LMV и конкретные байты UDS-сервисов (`0x10`, `0x27`, `0x31`, `0x22`, `0x2F`), реализация этапа M2 строится в виде **полноценного, компилируемого и тестируемого каркаса с внешним профилем параметров** и строгим защитным барьером от отправки неподтверждённых команд.

### 3.1 Идентичность и состав файлов плагина `SXDriveG` (целевая установка на `/`)
Плагин размещается в `/opt/hmi/data/ro/Plugins/SXDriveG/` (по образцу `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes`):
- `SXDriveG.manifest` (согласовано с `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.manifest`, Etch `id=212`);
- `SXDriveG.xml` (согласовано с `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.xml`, `applicationType="Custom"`, `entryButtonFocusID="32750"`, действия `21`, `23`, `25`);
- `SXDriveG_ALL_Images.zip`, `SXDriveG_ALL_Texts.zip`;
- `libSXDriveG.so` (реальная ARMhf-библиотека вместо 15-байтной заглушки);
- `sxdrive-worker` (воркер HSFZ/UDS, вызываемый через `posix_spawn`, по аналогии с `engine-codes`);
- `ena-gateway` (обнаружение диагностического шлюза по UDP `6811` `DIAGADR10` / TCP `6801`);
- `setup.sh` (жизненный цикл `check`, `install`, `status`, `gateway`, `tidy`, `uninstall`, с `mount -o remount,rw /` -> атомарная замена -> `mount -o remount,ro /`);
- `MD5SUMS`, `frameworks.md5`, `VERSION`, `plugin.json`, `.installed-by-entrynav-apps`.

### 3.2 Бинарный ABI-контракт (`pluginAppInfo` v1)
`libSXDriveG.so` должна линковаться с `libAppFramework.A.so` и `libCoreFramework.A.so` и экспортировать 24-байтовую структуру `pluginAppInfo`:
- `apiVersion = 1`
- `name = "SXDriveG"`
- `vendor = "EntryNav-Apps"` (или эквивалентный непустой идентификатор)
- `version = 1`
- валидные указатели `create_app` и `destroy_app`.

### 3.3 Межсетевой экран и разделение `/var/local` (`noexec`)
- Правило межсетевого экрана `/etc/firewall/entrynav-sxdrive.rules` (на базе `scpfiles/etc/firewall/entrynav-engine-codes.rules`) разрешает на `vbr0` исходящий TCP `6801` и двунаправленный UDP `6811`.
- Неисполняемые файлы конфигурации хранятся на `/var/local/data/EntryNavApps/`:
  - `/var/local/data/EntryNavApps/gateway-ip.txt` — IP-адрес диагностического шлюза (инициализируется из текущего или переданного шлюза);
  - `/var/local/data/EntryNavApps/sxdrive-profile.conf` — внешний профиль параметров ЭБУ VTG/LMV (заполняется пользователем при наличии проверенного профиля).

### 3.4 Обязательный защитный барьер (`UNCONFIGURED_ECU_PROFILE`)
- В коде `libSXDriveG.so`, `sxdrive-worker`, `sxdrive-profile.conf` и в Windows-установщике **строго запрещено** хардкодить неподтверждённые диагностические адреса VTG/LMV/DSC/ICM или байты UDS (`0x27`, `0x31`, `0x22`, `0x2F`).
- При отсутствии `/var/local/data/EntryNavApps/sxdrive-profile.conf` или неполноте обязательных полей профиля `sxdrive-worker` **обязан** немедленно возвращать структурированный статус **`UNCONFIGURED_ECU_PROFILE`** и **не открывать** TCP-соединение и **не отправлять** ни одного HSFZ/UDS-кадра на шину автомобиля.

### 3.5 Контракт CLI Windows-установщика (`install_sxdrive.ps1`)
Скрипт установки на Windows (`installer/install_sxdrive.ps1` и обёртка `installer/install_sxdrive.cmd`) должен поддерживать:
- Параметры: `-TargetHost`, `-User` (по умолчанию `root`), `-Port` (по умолчанию `22`), `-Action` (`check|install|uninstall|status|gateway`), `-KeyPath`, `-DryRun`, `-MockRoot`.
- Предпроверку доступности SSH (порт `22` и маркер `/run/backdoor`).
- Копирование архива во временный каталог `/tmp/` (категорически запрещено копировать или запускать исполняемые файлы в `/var/local/` из-за `noexec`) и выполнение действий `setup.sh` с гарантированной поддержкой `-DryRun` и `-MockRoot` для автономного тестирования.
