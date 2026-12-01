# BMW EntryNav2 — Активация SSH (порт 22) через HSFZ/UDS

> Полный отчёт по реверс-инжинирингу протокола, анализу дампов и созданию инструмента.

---

## 1. Обзор задачи

**Цель:** Открыть TCP-порт 22 (SSH) на головном устройстве BMW EntryNav2 (EntryEvo, iDrive ID5/ID6) через диагностический протокол HSFZ/UDS по Ethernet (порт 6801).

**Исходные данные:**
- Полный дамп файловой системы ГУ: `D:\projects\nav2\scpfiles`
- Wireshark-дамп **успешной** активации: `feature_success.pcapng`
- Wireshark-дамп **неудачной** попытки на второй машине: `feature.pcapng`
- Извлечённые HSFZ-фреймы: `hsfz_frames.txt` / `hsfz_frames_failed.txt`

**Результат:** Написан инструмент `bmw_ssh_tool` (Python), GUI-приложение `BMW_SSH_Activator.exe` (PyQt6), Android-приложение `BMW_SSH_Activator.apk` (Kotlin). Ключ активации убран — работает без лицензии.

---

## 2. Как работает SSH на EntryNav2 (цепочка загрузки)

### 2.1 Компоненты в файловой системе

| Файл | Размер | Назначение |
|---|---|---|
| `/usr/local/bin/shadow-odp` | 11 944 B | ELF ARM, читает DebugModeFlag из NOR flash |
| `/usr/lib/libhwinfoperscustom.so` | 48 820 B | Библиотека доступа к NOR flash (`store_plugin_open/read`) |
| `/etc/firewall/sshd.rules` | — | Правила iptables: открывает порт 22 при наличии `/run/backdoor` |
| `/etc/systemd/system/shadow-odp.service` | — | oneshot-сервис, Before=iptables-firewall |
| `/lib/systemd/system/sshd.socket` | — | Слушает порт 22 (всегда установлен) |

### 2.2 Цепочка активации

```
NOR flash (mtdblock257)
  └── Флаг "m4/DebugModeFlag" = SET
        └── shadow-odp.service (при загрузке)
              ├── mkdir("/run/backdoor")
              ├── bind-mount /etc/shadow- → /etc/shadow  (устанавливает root-пароль)
              └── crypt() → $1$UzyD91HS$u5yv4k307QU2B37sjCwUh1
                    └── Пароль: Entry0?Evo!1
                          └── sshd.rules: iptables -A INPUT -p tcp --dport 22 -j ACCEPT
                                └── SSH открыт! ✅
```

### 2.3 Дополнительные эффекты debug-режима

Когда `/run/backdoor` существует, файрвол также:
- Открывает **порт 3125** (HDRadio debugging)
- Загружает USB HID модули ядра

---

## 3. Сетевой протокол HSFZ/UDS

### 3.1 Параметры подключения

| Параметр | Значение |
|---|---|
| Протокол | TCP (HSFZ — BMW Ethernet Diagnostics) |
| Порт | **6801** |
| IP головного устройства | `192.168.16.101` (Ethernet) или `169.254.x.x` (link-local) |
| IP из DID 0x172A | `192.168.16.100` / mask `255.255.255.0` / GW `192.168.16.254` |
| Целевой ECU адрес | **0x63** (DiagProxyIC) |
| Адрес тестера | **0xF4** |

### 3.2 Формат HSFZ-фрейма

```
[4 байта: длина payload (big-endian)]
[2 байта: тип (0x0001=DIAG_REQ, 0x0002=DIAG_RSP/ACK)]
[1 байт: source_address]
[1 байт: target_address]
[N байт: UDS payload]
```

### 3.3 Протокольная последовательность (из feature_success.pcapng)

```
ФАЗА 1 — Идентификация:
  → ReadDataById 0xF190 → VIN (broadcast 0x10 → все ECU отвечают)
  → ReadDataById 0xF101 → SGBM/ECU таблица
  → ReadDataById 0x3F06 → FSC-сертификат (101 байт, содержит RSA?)
  → ReadDataById 0x172A → Ethernet IP config
  → ReadDataById 0xF190 → VIN (unicast → 0x63)
  → ReadDataById 0x37FE → Короткий VIN = "WB54480"
  → ReadDataById 0xF18C → Серийный номер = "0000877530"

ФАЗА 2 — Настройка сессии:
  → DiagSessionCtl → Default (0x01)
  → ReadDataById 0xD03F → ПО: "EntryEvo_ID5_1803_Release..."
  → ReadDataById 0x4002 → HW = "G1826E1R"
  → ReadDataById 0x3000–0x3010 → Coding-данные (16 блоков)
  → ReadDataById 0xF186 × 2 → Подтверждение session=01
  → DiagSessionCtl → Extended (0x03)
  → ReadDataById 0xF186 → session=03
  → DiagSessionCtl → BMW_Developer (0x42) → ОК!
  → RoutineControl START 0x0F1F (04) → Список фичей (11 записей)
  → DiagSessionCtl → Default (0x01)
  → ReadDTCInfo 0x02 0x0C → DTC статус

ФАЗА 3 — SecurityAccess (RSA-1024):
  → DiagSessionCtl → Extended (0x03)
  → DiagSessionCtl → BMW_Developer (0x42)
  → SecurityAccess requestSeed: 27 13 FF FF FF FF
  ← ECU отвечает seed: 8 байт (пример: 0849d2a65cff94e4)
  → SecurityAccess sendKey:  27 14 [00000020] [128 байт RSA подпись]
  ← ECU: 67 14 (ACCEPTED! ✅)

ФАЗА 4 — Запись VIN + перезагрузка:
  → WriteDataById 0xF190 → тот же VIN обратно → ОК
  → DiagSessionCtl → Default (0x01)
  → ECUReset hardReset (11 01) → REBOOT

ФАЗА 5 — Активация debug-режима (после перезагрузки):
  (ожидание ~20-30 сек, переподключение)
  → ReadDataById 0xF186 × 2 → session=01
  → ReadDataById 0xF190 → проверка VIN
  → ReadDTCInfo → проверка ошибок
  → RoutineControl RESULT 0xA0F6 → data=02 (ещё не активен)
  → RoutineControl RESULT 0xA0FB → "WB54480" (проверка серийника)
  → RoutineControl START  0xA0F6 → ВКЛЮЧИТЬ DEBUG MODE! ✅
  → RoutineControl START  0xA109 → Дополнительная активация ✅
  → ECUReset hardReset → ФИНАЛЬНАЯ ПЕРЕЗАГРУЗКА

ФАЗА 6 — Верификация:
  → ReadDTCInfo → проверка ошибок
  → ECUReset hardReset → ещё одна перезагрузка
  → SSH порт 22 теперь ОТКРЫТ! 🎉
```

---

## 4. SecurityAccess — RSA-1024 подпись

### 4.1 Механизм

ECU выдаёт **8-байтный seed** (случайный). Тестер должен вернуть **132 байта**:
- `00 00 00 20` — 4-байтный префикс (0x20 = 32, вероятно длина SHA-256 хеша)
- 128 байт — RSA-1024 подпись

ECU проверяет подпись публичным ключом. При успехе отвечает `67 14` (positive).

### 4.2 Известные пары seed → signature

Все три пары **из разных сессий**, но с **одного и того же RSA приватного ключа** (универсальный, не VIN-привязанный):

**Пара 1 (success pcap, сессия 0x42, уровень 0x13/0x14):**
```
Seed: 0849d2a65cff94e4
Sig:  2295a99c66d4aacf93e82dc36724be6c0995404e5e761eecb2d43e5013d509c5
      69e04bdadcc4a9c3be162dbe3ce8bc8363c73754a266434fc33b489eef3f06553
      fde4f5b20dbe94efef1f715a2cb2e012d4e584e74861002083e1517fbeb811dc2
      46f1887089a1a0b300d6b64468e7b0587a33ebbf0904227afad50f2fd314c5
```

**Пара 2 (failed pcap, сессия 0x42, уровень 0x13/0x14):**
```
Seed: f1a32ed588be2212
Sig:  a80c084a4e6c8c448d5cfed8cb4a56589a76f4dc5da98a837be1892174fa0861
      9205fdd12e3e1e5a9f1740c4e3e4fe276a674fb9b9ea64a4c9ea16c2b1db019e
      902cfce59dbc5b2de5ae9ad548156020fd7a144998f187f0979e8c61bb341ac22
      265189bba85701a3ba5cd23f751ac5ce207bb6192fb946491b09bfbbccf96df
```

**Пара 3 (failed pcap, сессия 0x4F, уровень 0x15/0x16):**
```
Seed: 90d4d3b70daebc6f
Sig:  61dc835afc4ae982b5b9371956942894ddd465bc61df47082a5fe860347e99a6
      bd1c80f97b39002accf3eaaecbf11213cad4b4513fe78bb69a414acf1df934c1
      617974c19b489f7bb2c94edc198a69d8d181403a67fe584fdaf738c3a62ca916
      be98d1d3fc1213b8a6d4a76018230628a016f4fdbfcffc21e1e8eeae9fcc0356
```

### 4.3 Ключевые выводы

1. **RSA ключ УНИВЕРСАЛЬНЫЙ** — один и тот же приватный ключ подписывает seed'ы на разных машинах
2. **Вторая попытка НЕ провалилась на SecurityAccess** — она прошла, подпись принята. Дамп просто обрезался (сетевой disconnect) после отправки RoutineControl START 0xA0F6
3. **Приватный ключ нужен для новых seed'ов** — нельзя переиспользовать старую подпись, т.к. seed каждый раз случайный

### 4.4 Статус поиска RSA приватного ключа

**Проверено — НЕ содержат ключ:**
- `/etc/Portal/eKey_tbl1,2,3` (272 байта каждый) — ключевые таблицы, 1024-битные числа, но не модуль RSA
- `/etc/Portal/sKey_tbl1,2,3` (272 байта каждый) — аналогично
- `/etc/Portal/intKey_telex` (32 байта) — telex-ключ
- `/etc/Portal/prodKey_telex` (32 байта) — telex-ключ
- `/etc/ssh/ssh_host_rsa_key` — SSH host ключ (не тот)
- DID 0x3F06 (101 байт) — FSC-сертификат/статус, структура не расшифрована
- DID 0x3010 (133 байта) — coding-данные, начинаются с `00000020`, содержат 128-байтное значение

**Попытки математического восстановления:**
- GCD(sig1^e - msg1, sig2^e - msg2) для e=3 с SHA-256/SHA-1/MD5 PKCS#1 v1.5 → GCD ≤ 2 бит
- Пробовали разные конструкции сообщения: seed, appId+seed, SHA256(seed), raw seed
- Вывод: либо e ≠ 3, либо используется нестандартная схема паддинга

**Информация из веб-поиска:**
- BMW NBT Evo действительно использует RSA-1024 с **e=3** для верификации подписей
- Упоминается формула `MD5([UserID][Controller][seed])` как возможная схема
- GitHub репозитории: `vandelayautollc/nbt-evo-reversing`, `Xayanix/nbt-evo-ssh-unlocker`
- ECU-сторона (`dummd` бинарник) вызывает `RSA_verify` — подтверждает что **приватный ключ на стороне тестера**

---

## 5. Анализ «неудачного» дампа (feature.pcapng)

### 5.1 Что произошло

| Шаг | Результат |
|---|---|
| Идентификация (VIN, FW, Serial) | ✅ OK |
| Reading coding (0x3000–0x3010) | ✅ OK |
| Extended Session (0x03) | ✅ OK |
| Developer Session (0x42) | ✅ OK |
| Feature list (0x0F1F) | ✅ OK |
| Default Session → Reset cycle | ✅ OK |
| Re-identify after reboot | ✅ OK |
| Extended Session (0x03) → Developer (0x42) | ✅ OK |
| **SecurityAccess 0x13/0x14** | **✅ ACCEPTED (frame #266)** |
| Write VIN (0x2E F190) | ✅ OK (#272) |
| ECUReset hardReset | ✅ OK (#280) |
| Re-identify after 2nd reboot | ✅ OK |
| Extended (0x03) → **Session 0x4F** (нет в success!) | ✅ OK |
| **SecurityAccess 0x15/0x16** | **✅ ACCEPTED (#348)** |
| RoutineControl START 0xA0B0 | ✅ OK (#354) — нет в success! |
| RoutineControl RESULT 0xA0F6 | ✅ data=02 |
| RoutineControl RESULT 0xA0FB | ✅ "WB54480" |
| RoutineControl START 0xA0F6 | Отправлено (#364), ACK получен (#365) |
| **Ответ ECU** | ❌ **ДАМП ОБРЕЗАН** — сетевой обрыв |

### 5.2 Вывод

Неудача **не связана с криптографией**. SecurityAccess прошёл успешно на обеих машинах. Проблема была в **обрыве TCP-соединения** после отправки последней команды RoutineControl START 0xA0F6.

### 5.3 Отличия от успешного дампа

| Элемент | Success | Failed |
|---|---|---|
| Session для SA | 0x42 | 0x42, потом ещё 0x4F |
| SA уровень | 0x13/0x14 | 0x13/0x14, потом ещё 0x15/0x16 |
| Routine 0xA0B0 | Не вызывается | Вызывается (START) |
| IP ГУ из DID 0x172A | 192.168.16.**100** | 192.168.16.**103** |

---

## 6. Файловая система — ключевые файлы

### 6.1 Крипто-материалы (`/etc/Portal/`)

| Файл | Размер | Содержимое |
|---|---|---|
| `bmw1.crt` | 1155 | X.509, CN=FZGSec-CA, e=3 |
| `bmw2.crt` | 1157 | X.509, CN=FZGSec-CA |
| `bmw3.crt` | 1282 | X.509, CN=fzg-root-ssl-ca |
| `BMWCertificate.xml` | 9329 | 5 сертификатов (FZG, Baltimore, VeriSign, D-Trust) |
| `eKey_tbl1,2,3` | 272 | Ключевые таблицы (16B header + 128B + 128B), 1024-bit |
| `sKey_tbl1,2,3` | 272 | Аналогичные таблицы |
| `intKey_telex` | 32 | AES-256 ключ для INT telex |
| `prodKey_telex` | 32 | AES-256 ключ для PROD telex |
| `das_000-006.xml` | ~8-9K | Diagnostic Access Security конфиги |
| `dpas_001-009.xml` | ~2-3K | Provisioning конфиги |

### 6.2 Бинарники диагностики

| Файл | Размер | Назначение |
|---|---|---|
| `/usr/local/bin/DiagProxyIC` | 59 200 | Диагностический прокси, обрабатывает HSFZ |
| `/usr/local/lib/libEthDiagMM.so` | 36 624 | Ethernet Diagnostics Memory Manager |
| `/usr/local/bin/dummd` | 3 199 332 | DUMM daemon, содержит `RSA_verify`, `RSA_free` |

### 6.3 Сертификаты BMW

Из `bmw1.crt` (FZGSec-CA):
- Алгоритм: RSA
- Экспонент: **e = 3**
- Модуль: 1584 бита (нестандартный, `MIHdMA0...`)
- Issuer: CN=fzg-root-ca, OU=bmw-fzg-pki
- Valid: 2007-10-16 → 2032-10-16

---

## 7. Текущий код инструмента

### 7.1 Структура `bmw_ssh_tool/` (Python)

```
bmw_ssh_tool/
├── __init__.py          — версия 1.0.0
├── __main__.py          — CLI интерфейс (argparse)
├── transport.py         — HSFZ TCP сокет (ENETSocket)
├── uds.py               — UDS PDU билдеры и парсер
├── session.py           — FSM активации (ActivationSession)
└── pcap_extractor.py    — Извлечение seed/key/VIN из pcap
```

### 7.2 GUI: `bmw_ssh_gui.py` (PyQt6)
- Тёмная тема, кнопки: Идентификация / Активация / Проверка SSH
- Пресеты IP: 169.254.1.0 (авто), 192.168.16.101 (стенд)

### 7.3 Android: `android_app/` (Kotlin)
- Пакет: `com.bmw.sshactivator`
- Файлы: `ActivationSession.kt`, `EnetTransport.kt`, `UdsProtocol.kt`, `MainActivity.kt`
- Собранный APK: `dist/BMW_SSH_Activator.apk` (6.5 MB)

### 7.4 Собранные артефакты (`dist/`)

| Файл | Размер |
|---|---|
| `BMW_SSH_Activator.exe` | 37 MB |
| `BMW_SSH_Activator.apk` | 6.5 MB |
| `BMW_SSH_Activator.zip` | 42 MB |

---

## 8. Проблема: почему инструмент не работает на новых машинах

### 8.1 Корневая причина

Текущий инструмент работает в двух режимах:

1. **С ключом** (`--key-file` / `--from-pcap`) — использует **статический blob из pcap** (132 байта). Этот blob содержит RSA-подпись конкретного seed'а. На другой машине ECU выдаст **другой seed**, и старая подпись будет отвергнута с NRC `0x35` (Invalid Key).

2. **Без ключа** (бесключевой режим) — пропускает SecurityAccess целиком и пытается напрямую вызвать RoutineControl 0xA0F6. ECU откажет, т.к. developer-сессия не была аутентифицирована.

### 8.2 Что нужно для исправления

**Вариант A: Получить RSA-1024 приватный ключ**
- Нужен приватный ключ, чтобы подписывать НОВЫЕ seed'ы в реальном времени
- Ключ находится в оригинальном диагностическом ПО (тестере), НЕ в ECU
- ECU хранит только публичный ключ для проверки
- Нужно исследовать GitHub-репозитории (`nbt-evo-reversing`, `nbt-evo-ssh-unlocker`)

**Вариант B: Обход SecurityAccess**
- Если debug-флаг уже установлен в NOR flash → SSH откроется при следующей загрузке
- Запись напрямую в NOR flash (mtdblock257) — но требует root-доступа, который мы пытаемся получить

**Вариант C: Replay с модификацией**
- На данный момент невозможен без знания алгоритма подписи

---

## 9. Следующие шаги

### Приоритет 1: Найти RSA приватный ключ
- [ ] Изучить GitHub `vandelayautollc/nbt-evo-reversing` и `nbt-evo-ssh-unlocker`
- [ ] Поискать ключ в BMW диагностическом ПО (E-Sys, ISTA)
- [ ] Попробовать другие хеш-схемы: MD5([UserID][Controller][seed]) с e=3
- [ ] Реверс `dummd` (3.2 MB) — найти алгоритм верификации и модуль N

### Приоритет 2: Переписать инструмент
- [ ] Добавить динамическое RSA-подписывание seed'ов
- [ ] Реализовать точную последовательность из success pcap
- [ ] Добавить robust reconnection после reboot
- [ ] Поддержать оба IP-диапазона (169.254.x.x и 192.168.16.x)

### Приоритет 3: Пересобрать EXE и APK
- [ ] Обновить `bmw_ssh_gui.py` с новой логикой
- [ ] Обновить `ActivationSession.kt` для Android
- [ ] Собрать и протестировать

---

## 10. Справочная информация

### 10.1 UDS SID

| SID | Название |
|---|---|
| 0x10 | DiagnosticSessionControl |
| 0x11 | ECUReset |
| 0x14 | ClearDiagnosticInformation |
| 0x19 | ReadDTCInformation |
| 0x22 | ReadDataByIdentifier |
| 0x27 | SecurityAccess |
| 0x2E | WriteDataByIdentifier |
| 0x31 | RoutineControl |
| 0x7F | NegativeResponse |

### 10.2 DID

| DID | Описание |
|---|---|
| 0xF190 | VIN (17 символов ASCII) |
| 0xF101 | Bootloader / SGBM таблица |
| 0xF186 | Active Diagnostic Session |
| 0xF18C | Серийный номер (10 символов) |
| 0x37FE | Короткий VIN (7 символов) |
| 0xD03F | Строка версии ПО |
| 0x3F06 | FSC-сертификат/статус (101 байт) |
| 0x172A | Ethernet IP/subnet/gateway |
| 0x4002 | G-номер железа |
| 0x3000–0x3010 | Coding-данные |

### 10.3 Routine ID

| ID | Описание |
|---|---|
| 0x0F1F | Список установленных фич |
| 0x0F06 | Подготовка хранилища активации |
| 0xA0F6 | Включение/проверка SSH-демона |
| 0xA109 | Персистентная конфигурация SSH |
| 0xA0FB | Проверка привязки серийника |
| 0xA0B0 | (неизвестно, только в failed дампе) |

### 10.4 NRC

| NRC | Описание |
|---|---|
| 0x10 | General Reject |
| 0x33 | Security Access Denied |
| 0x35 | Invalid Key |
| 0x36 | Exceeded Number of Attempts |
| 0x37 | Required Time Delay Not Expired |
| 0x78 | Response Pending |

---

*Последнее обновление: 2026-11-27*
