# 06. Чек-лист независимой проверки путей и полноты покрытия `scpfiles`

Настоящий отчёт фиксирует результаты автоматической независимой проверки всех 6 отчётов (`README.md`, `docs/01_FILESYSTEM_AND_OS.md`, `docs/02_NETWORK_SSH_AND_SECURITY.md`, `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`, `docs/04_HMI_AND_MENU_PLUGINS.md`, `docs/05_SXDRIVE_GAP_AND_DESIGN.md`) на предмет:
1. Физического существования на диске под `d:\projects\nav2\scpfiles` **100%** упомянутых путей вида `scpfiles/...`.
2. Полного отсутствия подстановочных масок (`*`, `?`, `{a,b}`) в ссылках `scpfiles/...`.
3. Полного отсутствия префикса `scpfiles/` у отсутствующих runtime-путей (`/dev`, `/proc`, `/etc/os-release`, `/opt/hmi/data/ro/Plugins/CPEntryNav/libCPEntryNav.so` и т.п.) и предлагаемых целевых путей (`/etc/firewall/entrynav-sxdrive.rules`, `/var/local/data/EntryNavApps/sxdrive-profile.conf`).
4. 100%-го покрытия всех **10 корневых каталогов** `scpfiles` и всех **8 подкаталогов** `scpfiles/opt`, а также ключевых конфигурационных групп и каталогов данных.

---

## 1. Итоги проверки существования путей `scpfiles/...` по документам

Проверка выполнена Python-скриптом с извлечением каждого токена `scpfiles/...` и проверкой `os.path.exists(...)` в файловой системе `d:\projects\nav2`:

| Документ | Уникальных путей `scpfiles/...` | Несуществующих путей | Масок / `{a,b}` в `scpfiles/...` | Статус |
|---|---:|---:|---:|---|
| `README.md` | 52 | 0 | 0 | PASS |
| `docs/01_FILESYSTEM_AND_OS.md` | 201 | 0 | 0 | PASS |
| `docs/02_NETWORK_SSH_AND_SECURITY.md` | 48 | 0 | 0 | PASS |
| `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | 131 | 0 | 0 | PASS |
| `docs/04_HMI_AND_MENU_PLUGINS.md` | 94 | 0 | 0 | PASS |
| `docs/05_SXDRIVE_GAP_AND_DESIGN.md` | 24 | 0 | 0 | PASS |
| **Итого уникальных путей по комплекту (`README` + `01..05`)** | **429** | **0** | **0** | **PASS (100%)** |

---

## 2. Чек-лист покрытия корневых каталогов и подсистем `scpfiles`

### 2.1 Все 10 каталогов верхнего уровня `d:\projects\nav2\scpfiles` (10 / 10)
- [x] `scpfiles/bin` — разобран в `docs/01_FILESYSTEM_AND_OS.md` (83 файла: 47 `busybox.nosuid`, 3 `busybox.suid`, 2 `bash`, 31 утилита)
- [x] `scpfiles/boot` — разобран в `docs/01_FILESYSTEM_AND_OS.md` (`zImage`, `zImage-3.12.25-FR21.0`)
- [x] `scpfiles/Data` — разобран в `docs/01_FILESYSTEM_AND_OS.md` и `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` (`mnt-backup`, `mnt-c`, `mnt-wt`)
- [x] `scpfiles/etc` — разобран в `docs/01_FILESYSTEM_AND_OS.md`, `docs/02_NETWORK_SSH_AND_SECURITY.md`, `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` (100 элементов)
- [x] `scpfiles/home` — разобран в `docs/01_FILESYSTEM_AND_OS.md` (`scpfiles/home/root`)
- [x] `scpfiles/lib` — разобран в `docs/01_FILESYSTEM_AND_OS.md` (`libc-2.15.so`, `firmware`, `modules/3.12.25-FR21.0`, `systemd`, разыменованный `lib/lib`)
- [x] `scpfiles/opt` — разобран в `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` и `docs/04_HMI_AND_MENU_PLUGINS.md` (все 8 подкаталогов)
- [x] `scpfiles/sbin` — разобран в `docs/01_FILESYSTEM_AND_OS.md` (`init`, 5 копий `systemctl`, утилиты ФС/сети)
- [x] `scpfiles/usr` — разобран в `docs/01_FILESYSTEM_AND_OS.md`, `docs/02_NETWORK_SSH_AND_SECURITY.md`, `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` (`bin`, `sbin`, `lib`, `local`, `share`)
- [x] `scpfiles/var` — разобран в `docs/01_FILESYSTEM_AND_OS.md` и `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` (`local/data`, `run`, `log`, `volatile`)

### 2.2 Все 8 подкаталогов `scpfiles/opt` (8 / 8)
- [x] `scpfiles/opt/.entrynav-boostdeck.old` — 12 файлов резервной копии плагина `BoostDeck` (`docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`, `docs/04_HMI_AND_MENU_PLUGINS.md`)
- [x] `scpfiles/opt/.ids` — `scpfiles/opt/.ids/db` и все 11 каталогов `ibad_*`/`swfl_*` (`docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)
- [x] `scpfiles/opt/hmi` — `HmiMain3D`, все 36 библиотек `scpfiles/opt/hmi/lib`, все 14 подкаталогов `scpfiles/opt/hmi/data/ro`, все 5 плагинов (`docs/04_HMI_AND_MENU_PLUGINS.md`)
- [x] `scpfiles/opt/iba` — `scpfiles/opt/iba/bmw/iba_swe1.bigfile` (`docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)
- [x] `scpfiles/opt/navd` — пустой каталог точки монтирования (`docs/01_FILESYSTEM_AND_OS.md`, `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)
- [x] `scpfiles/opt/navid` — пустой служебный каталог (`docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)
- [x] `scpfiles/opt/pal` — пустой каркас и разыменованный `scpfiles/opt/pal/pal` (`docs/01_FILESYSTEM_AND_OS.md`, `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)
- [x] `scpfiles/opt/speech` — `natp`, `natp_media.cfg`, 11 `.bsd`, JSON-конфиги и 35 `.so` (`docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md`)

### 2.3 Контрольные группы подсистем и конфигураций
| Контрольная группа | Проверено / Всего | Где документировано | Статус |
|---|---:|---|---|
| Файлы `scpfiles/etc/firewall` | 6 / 6 | `docs/02_NETWORK_SSH_AND_SECURITY.md` | PASS |
| Файлы `scpfiles/etc/ssh` | 8 / 8 | `docs/02_NETWORK_SSH_AND_SECURITY.md` | PASS |
| Политики `scpfiles/etc/dbus-1/system.d` | 19 / 19 | `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | PASS |
| Конфигурации DLT (`dlt*.conf`, `dlt*.cfg` в `scpfiles/etc`) | 8 / 8 | `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | PASS |
| Каталоги `scpfiles/opt/.ids/db` | 11 / 11 | `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | PASS |
| Библиотеки `scpfiles/opt/hmi/lib` | 36 / 36 | `docs/04_HMI_AND_MENU_PLUGINS.md` | PASS |
| Подкаталоги `scpfiles/opt/hmi/data/ro` | 14 / 14 | `docs/04_HMI_AND_MENU_PLUGINS.md` | PASS |
| Плагины `scpfiles/opt/hmi/data/ro/Plugins` | 5 / 5 | `docs/04_HMI_AND_MENU_PLUGINS.md` | PASS |
| Каталоги `scpfiles/var/local/data` (18 заполненных + 10 пустых) | 28 / 28 | `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` | PASS |

---

## 3. Проверка требований `R3` и `R4`

- **Граница доказательной базы (`R3`)**: ни одно утверждение о прошивке головного устройства не опирается на внешние черновики (`memory.md`, `xdrive_entrynav/`, `id6_entrynav/`, `AA-EntryNav/`) — все факты подкреплены 429 уникальными проверенными путями `scpfiles/...`.
- **Честная фиксация пробелов (`R4`)**: в `README.md` и `docs/05_SXDRIVE_GAP_AND_DESIGN.md` явно зафиксировано отсутствие диагностического адреса ЭБУ VTG/LMV и UDS-команд отключения xDrive в `scpfiles`, неприменимость штатного M-xDrive прокси (`CM_DriveTwo2`) и обязательный защитный барьер `UNCONFIGURED_ECU_PROFILE` без единого вымышленного байта команд.
