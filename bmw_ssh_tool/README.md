# BMW ENET SSH Activator (`bmw_ssh_tool`)

Утилита автоматизированной активации SSH на головных устройствах **BMW EntryNav2 / NBT Evo** (платформа Alpine Linux / TI DRA72x) через диагностический шлюз BMW ENET (порт **6801**).

Разработана на основе анализа дампа Wireshark (`feature_success.pcapng`).

---

## Возможности

1. **Полная автоматизация FSM:** Прохождение всех 5 фаз активации (идентификация, очистка DTC, SecurityAccess Level 0x13/0x14, привязка VIN, Routine 0xA0F6/0xA109, две промежуточные перезагрузки ECUReset).
2. **Экстрактор ключей из Wireshark (`.pcap` / `.pcapng`):** Автоматическое извлечение VIN, Seed, Firmware и 132-байтного криптографического токена/ключа.
3. **Автономность:** Написан строго на стандартной библиотеке Python 3.10+ (без внешних зависимостей типа Scapy, PySerial или Requests).
4. **Безопасность:** Проверка NRC (Negative Response Code) на каждом этапе и защита от зависания при ребуте блока.

---

## Структура пакета

```
bmw_ssh_tool/
├── __init__.py           # Версия и метаданные
├── __main__.py           # CLI-интерфейс
├── transport.py          # Сетевой транспорт ENET (кадрирование, ACK, таймауты)
├── uds.py                # Константы UDS (ISO 14229), сборка и парсинг PDU
├── pcap_extractor.py     # Парсер дампов pcapng для извлечения ключей и VIN
└── session.py            # Конечный автомат (FSM) сессии активации и ребутов
```

---

## Примеры использования

### 1. Активация напрямую из дампа Wireshark
Если у вас есть дамп успешной сессии (`.pcapng`):
```bash
python -m bmw_ssh_tool --ip 169.254.1.0 --from-pcap ./feature_success.pcapng
```

### 2. Извлечение и сохранение ключа в файл
```bash
python -m bmw_ssh_tool --from-pcap ./feature_success.pcapng --save-key ./key.bin
```

### 3. Активация с использованием файла ключа
```bash
python -m bmw_ssh_tool --ip 192.168.16.101 --key-file ./key.bin
```

### 4. Чтение паспорта блока (VIN, прошивка, серийные номера)
```bash
python -m bmw_ssh_tool --ip 192.168.16.101 --identify
```

### 5. Получение Seed (для генерации ваучера / кода)
```bash
python -m bmw_ssh_tool --ip 192.168.16.101 --get-seed
```

### 6. Проверка доступности порта 22
```bash
python -m bmw_ssh_tool --ip 169.254.1.0 --check-ssh
```

---

## Подключение по SSH после активации

После завершения работы утилиты OpenSSH слушает на порту 22:
```bash
ssh -o HostKeyAlgorithms=+ssh-rsa root@169.254.1.0
```
Пароль по умолчанию комьюнити EntryEvo: `Entry0?Evo!1`
