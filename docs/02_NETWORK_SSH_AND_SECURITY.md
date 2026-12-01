# 02. Сеть, межсетевой экран, безопасность и SSH-доступ (`xse-j6-apn-entryevo`)

Все ссылки вида `scpfiles/...` относятся к реальным файлам в `d:\projects\nav2\scpfiles`. Пути без префикса `scpfiles/` (например `/run/backdoor`, `/tmp`) относятся к runtime-объектам или точкам монтирования на живом устройстве.

---

## 1. Сетевые интерфейсы, мост `vbr0` и VLAN

### 1.1 Инициализация автомобильной сети (`scpfiles/usr/local/bin/net-init.sh`)
Скрипт `scpfiles/usr/local/bin/net-init.sh` (218 строк) запускается сервисом `scpfiles/etc/systemd/system/focussed.target.wants/net-init.service` после `icecd.service` и `SystemManager.service`:
- **Аппаратный драйвер и OUI** (строки 9–11): `APN_OUI="00:0a:08"`, `MM_OUI="b8:24:10"`, сетевой контроллер `DRV_NAME="ks8851_mll_new"` (модуль `scpfiles/lib/modules/3.12.25-FR21.0/kernel/drivers/net/ethernet/micrel/ks8851_mll_new.ko`).
- **Чтение заводского MAC** (строки 109–128): читает MAC из `/dev/mem` (`skip=599353, bs=4096`, адрес `0x924B9020`), резервное значение — `00:0a:08:18:14:6c`.
- **Мост `vbr0`** (строки 136–138, 172–173): объединяет физический интерфейс `eth0` (`ks8851_mll_new`) и виртуальный TAP-туннель `icec0` (создаваемый `scpfiles/usr/local/bin/icecd` для обмена с MCU RL78/M4).
- **IP-адресация и VLAN на `vbr0`** (строки 141–155, 171):
  - `vbr0:1` — `192.168.11.11/24` (локальная сервисная/диагностическая подсеть);
  - `vbr0.73` — `160.48.199.119/25` (VLAN 73, **SOME/IP**, IPv6 отключён в строке 154);
  - `vbr0.77` — `160.48.199.225/29` + IPv6 `2a03:1e80:a00:4d01::e1/64` (VLAN 77);
  - `vbr0.80` — `160.48.199.185/29` (VLAN 80, **SIP/RTP**, IPv6 отключён в строке 155).
- **Формирование трафика (`tc` HTB)** (строки 176–183): `vbr0.73` ограничен `24Mbit`, `vbr0.77` — `2Mbit`, `vbr0.80` — `1Mbit`.

### 1.2 USB-сеть и политика ядра (`scpfiles/etc/modprobe.d/security.conf`)
- Конфигурация `scpfiles/etc/network/usb/interfaces` (строки 1–7) описывает статический интерфейс `eth1` с адресом `192.168.11.22/24`.
- При этом `scpfiles/etc/modprobe.d/security.conf` (строки 8–10) в штатном режиме **блокирует** загрузку модулей USB-Ethernet и USB-гаджетов/HID (`usbnet`, `asix`, `ax88179_178a`, `usbhid`, `hid_generic`, `evdev` и др.).

### 1.3 Адреса шлюза и прошивки в `/var/local/data`
- **`scpfiles/var/local/data/Flashing`**:
  - `scpfiles/var/local/data/Flashing/ActLineFile` — `1`
  - `scpfiles/var/local/data/Flashing/IPAddressFile` — `192.168.16.102`
  - `scpfiles/var/local/data/Flashing/LinkLocalFile` — `169.254.1.0`
- **`scpfiles/var/local/data/EntryNavApps`**:
  - `scpfiles/var/local/data/EntryNavApps/gateway-ip.txt` — `192.168.16.101` (сохранённый IP диагностического шлюза автомобиля)
  - `scpfiles/var/local/data/EntryNavApps/boostdeck-temperature` — `C`
  - `scpfiles/var/local/data/EntryNavApps/shiftdeck-speed` — `K`

---

## 2. Межсетевой экран (`iptables`, `ip6tables`, `etc/firewall`)

### 2.1 Базовые политики (`iptables.rules` и `ip6tables.rules`)
Сервис `scpfiles/etc/systemd/system/iptables.service` (строки 1–14) загружается до `network.target` и `iptables-firewall.service`, применяя:
1. **`scpfiles/etc/sysconfig/iptables.rules`** (74 строки):
   - Строки 5–7: политики по умолчанию **`:INPUT DROP`**, **`:FORWARD DROP`**, **`:OUTPUT DROP`**.
   - Строки 10–21: разрешены `RELATED,ESTABLISHED` (во всех цепочках), `lo` (`INPUT`/`OUTPUT`) и `icmp`.
   - Строки 25–47 (`vbr0.73`): разрешён SOME/IP (TCP/UDP порты `30490:30491`, `30501:30502`, `30567`, `49152:65535`).
   - Строки 50–61 (`vbr0.80`): разрешены SIP (`5060:5061` TCP/UDP) и RTP/RTCP (`7078`, `7079`, `10000:20000` UDP).
   - Строки 64–67 (`vbr0`, `DiagProxyIC`): разрешены DHCP (`OUTPUT -o vbr0` и `FORWARD` UDP `67:68`) и **входящий** HSFZ (`INPUT -i vbr0 -p tcp --dport 6801`, `FORWARD -p tcp --dport 6801`).
   - **Важно**: в базовом `scpfiles/etc/sysconfig/iptables.rules` **отсутствуют** разрешения на **исходящий** `OUTPUT -o vbr0 -p tcp --dport 6801` и диагностический поиск по UDP `6811`. Без дополнительных правил плагин меню не сможет отправить запрос к шлюзу автомобиля.
2. **`scpfiles/etc/sysconfig/ip6tables.rules`** (13 строк): `:INPUT DROP`, `:FORWARD DROP`, `:OUTPUT DROP`; разрешён только интерфейс `lo`.

### 2.2 Динамический загрузчик правил `iptables-firewall` и все 6 файлов `scpfiles/etc/firewall`
Скрипт `scpfiles/usr/local/bin/iptables-firewall` (10 строк, вызываемый из `scpfiles/etc/systemd/system/iptables-firewall.service`) в цикле выполняет `. $rule` (т.е. **исполняет как shell-скрипт**) каждый файл `*.rules` в `/etc/firewall/`. В дампе присутствуют ровно **6** файлов правил:

| № | Файл в `scpfiles/etc/firewall` | Условие | Разрешения / действие |
|---:|---|---|---|
| 1 | `scpfiles/etc/firewall/HDRadio.rules` | `[ -e /run/backdoor ]` | Открывает `INPUT tcp --dport 3125` |
| 2 | `scpfiles/etc/firewall/sshd.rules` | `[ -e /run/backdoor ]` | Открывает `INPUT -m state --state NEW -m tcp -p tcp --dport 22 -j ACCEPT` |
| 3 | `scpfiles/etc/firewall/whitelist.rules` | `[ -e /run/backdoor ]` | Выполняет `/sbin/modprobe -a usbhid hid_generic evdev` (разблокирует USB HID-устройства) |
| 4 | `scpfiles/etc/firewall/entrynav-boostdeck.rules` | Безусловно | `OUTPUT -o vbr0 -p tcp --dport 6801`, `OUTPUT -o vbr0 -p udp --dport 6811`, `INPUT -i vbr0 -p udp --sport 6811` |
| 5 | `scpfiles/etc/firewall/entrynav-engine-codes.rules` | Безусловно | Идентичные 3 правила для плагина `EngineCodes` (строки 10–12) |
| 6 | `scpfiles/etc/firewall/entrynav-shiftdeck.rules` | Безусловно | Идентичные 3 правила для плагина `ShiftDeck` (строки 10–12) |

---

## 3. Механизм `shadow-odp`, флаг `/run/backdoor`, учётные записи и SSH/SFTP

### 3.1 `shadow-odp` и активация `/run/backdoor`
- Юнит `scpfiles/etc/systemd/system/shadow-odp.service` (13 строк; находится именно в `etc/systemd/system`, а не в `lib/systemd/system`) запускается **до** `systemd-logind.service` и `iptables-firewall.service` (`Before=systemd-logind.service iptables-firewall.service`, строка 5), после готовности устройства `/dev/mtdblock257` (`coding`).
- Бинарник `scpfiles/usr/local/bin/shadow-odp` (11 944 Б) проверяет состояние ODP/secure mode через `/dev/mem` (`odpfunc_check_securemode`, `odp_check_magic`, `odpfunc_setup_key`, `odpfunc_generate_salt`, `odpfunc_crypt_key`, `odpfunc_bind_shadow`):
  - создаёт каталог/маркер `/run/backdoor` (отражён в дампе как пустой каталог `scpfiles/var/run/backdoor`);
  - генерирует обновлённый файл `/etc/shadow-` и монтирует его поверх `/etc/shadow`.
- Именно наличие `/run/backdoor` во время запуска `iptables-firewall.service` открывает входящий TCP-порт `22` через `scpfiles/etc/firewall/sshd.rules`.

### 3.2 Конфигурация OpenSSH (`sshd.socket`, `sshd@.service`, `sshd_config`, `sftp-server`)
- **Сокет-активация**:
  - `scpfiles/etc/systemd/system/sockets.target.wants/sshd.socket` (11 строк): `ListenStream=22`, `Accept=yes`, `ExecStartPre=/bin/mkdir -p /var/run/sshd` (в дампе каталог отражён как `scpfiles/var/run/sshd`). Директива `Also=sshdgenkeys.service` ссылается на отсутствующий юнит, но ключи хоста уже предсозданы в `scpfiles/etc/ssh`.
  - `scpfiles/lib/systemd/system/sshd@.service` (9 строк): `ExecStart=-/usr/sbin/sshd -i`, `StandardInput=socket` (использует `scpfiles/usr/sbin/sshd`).
- **Ключи и конфигурация в `scpfiles/etc/ssh`** (все 8 файлов):
  - `scpfiles/etc/ssh/moduli` (242 153 Б)
  - `scpfiles/etc/ssh/ssh_config` (1 494 Б)
  - `scpfiles/etc/ssh/ssh_host_dsa_key` (668 Б)
  - `scpfiles/etc/ssh/ssh_host_ecdsa_key` (227 Б)
  - `scpfiles/etc/ssh/ssh_host_key` (989 Б)
  - `scpfiles/etc/ssh/ssh_host_rsa_key` (1 679 Б)
  - `scpfiles/etc/ssh/sshd_config` (3 242 Б)
  - `scpfiles/etc/ssh/sshd_config_readonly` (3 221 Б)
- **Параметры `scpfiles/etc/ssh/sshd_config`** (119 строк):
  - строка 21: `Protocol 2`;
  - строки 41, 82: `PermitRootLogin yes`;
  - строка 62: `PermitEmptyPasswords yes`;
  - строка 98: `UsePrivilegeSeparation no`;
  - строки 100–102: `Compression no`, `ClientAliveInterval 15`, `ClientAliveCountMax 4`;
  - строка 113: `Subsystem sftp /usr/lib/openssh/sftp-server` (бинарник присутствует по пути `scpfiles/usr/lib/openssh/sftp-server`).

### 3.3 Пользователи и пароли (`scpfiles/etc/passwd` и `scpfiles/etc/shadow`)
- `scpfiles/etc/passwd` (47 строк): строка 1 — `root:x:0:0:root:/home/root:/bin/sh`, строки 2–47 — 46 системных учётных записей с оболочкой `/bin/false` (или `nologin`).
- `scpfiles/etc/shadow` (47 строк): в строке 1 для пользователя `root` задан хэш в формате **MD5-crypt (`$1$...`)** (8-символьная соль и 22-символьный хэш: `root:$1$<8-char-salt>$<22-char-hash>:17709:0:99999:7:::` в `scpfiles/etc/shadow`); строки 2–18 заблокированы символом `*`, строки 19–47 — символом `!`.

---

## 4. Практические ограничения для установки ПО с Windows по SSH/SFTP

Из архитектуры разделов (`scpfiles/etc/mtab`) и сетевой безопасности (`scpfiles/etc/firewall/sshd.rules`, `scpfiles/etc/ssh/sshd_config`) вытекают обязательные требования к любому Windows-скрипту установки:
1. **Проверка доступа к порту `22` и `/run/backdoor`**: SSH работает только когда на головном устройстве активирован `/run/backdoor` (например, устройство подключено через Ethernet-адаптер к `192.168.11.11` или `169.254.x.x` / интерфейсу `vbr0` и правило `sshd.rules` применилось).
2. **Транспорт SFTP и учётная запись `root`**: `PermitRootLogin yes` и `scpfiles/usr/lib/openssh/sftp-server` позволяют передавать архивы по SFTP/SCP от имени `root`.
3. **Запрет запуска из `/var/local` (`noexec`)**: из-за флага `noexec` на `/dev/mmcblk0p2` (`scpfiles/etc/mtab`, строка 20) скрипт установки **не имеет права** копировать и запускать `setup.sh` или бинарники из `/var/local/...`. Промежуточная распаковка и запуск инсталлятора обязаны выполняться в `/tmp` (`tmpfs`, без `noexec`).
4. **Перемонтирование `/` в `rw` и обратно в `ro`**: целевые файлы плагина (`/opt/hmi/data/ro/Plugins/...`) и правила firewall (`/etc/firewall/...`) находятся на корневом разделе `/`, смонтированном как `ext4 ro` (`scpfiles/etc/mtab`, строка 2). Скрипт установки обязан перевести `/` в `rw`, атомарно обновить файлы, проконтролировать свободную память и вернуть `/` в `ro` с обработкой сигналов (`trap`), как это реализовано в `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/setup.sh`.
