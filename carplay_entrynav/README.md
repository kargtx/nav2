# CarPlay-EntryNav (Wired Apple CarPlay for BMW EntryNav2)

Автономная реализация проводного Apple CarPlay для головных устройств **BMW EntryNav2 (ENAVEVO / DRA72x)** без заводского Wi-Fi (либо с отключённым беспроводным CarPlay), построенная по архитектуре [`AA-EntryNav`](../AA-EntryNav).

## Архитектура

- **`core/`** — независимый от железа стек CarPlay:
  - `cp_usb_protocol.hpp`: Apple Vendor `0x05AC`, USB Role Switch (`0x40 / 0x51`), парсер дескрипторов CDC NCM и iAP2 HID/Vendor.
  - `iap2_link` + `iap2_messages`: канальный уровень iAP2 (`FF 5A`, контрольные суммы, SYN/ACK/DATA) и Control Session (`40 40`: MFi auth, `IdentificationInformation`, `StartHID`, `AccessoryHIDReport`).
  - `mfi_auth`: провайдеры Apple MFi Authentication Coprocessor — встроенный драйвер `/dev/i2c-0..9` (`0x10`/`0x11` CP2.0C/3.0), прокси-сокет `unix:...`, и `MockMfiAuthProvider` для тестов.
  - `cp_crypto`: автономные реализации SHA-512, HKDF-SHA512, X25519 (RFC 7748), ChaCha20-Poly1305 AEAD (RFC 8439) и TLV8 (т.к. штатный OpenSSL 1.0.0 на ГУ не содержит X25519 и ChaCha20-Poly1305).
  - `cp_plist`: кодек Apple Binary Plist (`bplist00`) и XML Plist.
  - `carplay_rtsp`: HTTP/RTSP-сервер (`/info`, `/pair-setup`, `/pair-verify`, `/fp-setup`, `SETUP`, `RECORD`, `SET_PARAMETER`, `TEARDOWN`, `/command`) с шифрованием HAP после `pair-verify`.
  - `carplay_video_stream` + `carplay_audio_stream`: парсинг 128-байтных заголовков видеопотока, конвертация `avcC`/AVCC в Annex B для `libxsvideo`, и приём RTP PCM/ALSA.
  - `carplay_hid`: HID-дескрипторы и отчёты тачскрина и контроллера iDrive.
  - `carplay_session`: единый оркестратор сессии.
- **`platform/`** — интеграция с BMW EntryNav2:
  - `usb_carplay`: обнаружение iPhone, udev-правило `/run/udev/rules.d/99-zz-cp-entrynav-usb.rules`, Role Switch и захват интерфейса iAP2.
  - `evo_irq_guard`: изоляция IRQ/RPS для TI DRA72x (`IRQ 104` BT UART -> `CPU 0`, `IRQ 108/109` USB DWC3 и `usb0` RPS -> `CPU 1`), безопасная приостановка `AuxInUCM`, аварийный сброс BT по GPIO 219 и сканер/патчер ELF-паттерна `OpenWifiIAP` (`-6722`).
  - `evo_video`, `evo_audio`, `evo_touch`, `evo_knob`, `evo_control`, `evo_pill`, `service_app`, `main.cpp`.
- **`hmiapp/`** — нативный плагин iDrive (`libCPEntryNav.so`, `CPEntryNav.xml`, `CPEntryNav.manifest`, `make_db.py`).
- **`tools/`** — супервизор `cp-trial`, диагностика `cp-check`, установщик `setup.sh` (атомарное переименование с `ro`-защитой, как в `AA-EntryNav`), упаковщик `package_release.py`.

## Сборка и проверка на ПК

```sh
# Сборка и прогон всех модульных тестов на хосте (Windows/Linux g++ + Python):
make test-host

# Сборка ассетов и тестового архива (без ARM-компилятора):
make package

# Кросс-компиляция под EntryNav2 ARMv7 (внутри docker-образа toolchain из AA-EntryNav):
make all dev-tools
```
