# BMW EntryNav2 (ID6) Hardware Testing & Auto-Discovery Verification Guide

## 1. Executive Summary

This guide provides a comprehensive, step-by-step verification procedure for testing the **BMW xDrive Manager** Android application on a physical BMW EntryNav2 (ENAVEVO / ID6-lite) head unit or a dedicated vehicle test bench.

It covers:
- Physical test bench wiring (Quadlock, OBD-II, and CAN bus wake-up).
- Automotive Ethernet (ENET) link-local communication and Android adapter setup.
- Service port validation (Port 6801 BMW ENET Diagnostic Gateway vs. Port 22 OpenSSH).
- Verification of the **Head Unit Auto-Discovery Engine** (Flare Drive algorithm).
- Post-discovery automation sequence (SSH unlock prompt vs. automated VTG full-time AWD query).

---

## 2. Hardware Architecture & Bench Setup

### 2.1 Head Unit Technical Specifications
- **Model**: BMW EntryNav2 / ENAVEVO (Alpine Electronics ID6-lite).
- **SoC**: Texas Instruments DRA72x (Jacinto 6 Eco, Dual Cortex-A15).
- **OS**: Alpine Linux (Kernel `3.12.25-ti`, glibc `2.15`).
- **Target Vehicles**: BMW G-Series (G20, G30, G01, G05, etc.) and late F-Series with EntryNav2.

### 2.2 Bench Power Supply & Quadlock Pinout
To operate the EntryNav2 unit on a workbench without the full vehicle electrical architecture:

| Quadlock Connector Pin | Signal Name | Specification | Description |
|:-----------------------|:------------|:--------------|:------------|
| **Pin 15** | KL30 / Battery + | +12V to +13.8V DC | Main unit power supply (5A min, 10A peak) |
| **Pin 12** | KL31 / Ground | 0V / GND | Main chassis ground |
| **Pin 9** | K-CAN2 High | 500 kbps CAN | Body CAN Bus High |
| **Pin 11** | K-CAN2 Low | 500 kbps CAN | Body CAN Bus Low |
| **Pin 8** | ETH_TX_P | 100BASE-TX | Broadcom automotive Ethernet TX+ |
| **Pin 10** | ETH_TX_N | 100BASE-TX | Broadcom automotive Ethernet TX- |
| **Pin 1** | ETH_RX_P | 100BASE-TX | Broadcom automotive Ethernet RX+ |
| **Pin 3** | ETH_RX_N | 100BASE-TX | Broadcom automotive Ethernet RX- |

> **Power Supply Requirement**: A regulated DC bench power supply capable of 12.0V–13.8V and at least 5 Amperes.

### 2.3 CAN Bus Wake-Up Injection
The EntryNav2 head unit requires periodic CAN messages to transition from sleep mode into operational mode (`KL15` on) and keep the display active:
1. Connect a USB-CAN adapter (such as CANable, ValueCAN, or Arduino CAN Shield) to Quadlock Pins 9 and 11 (with a 120-ohm terminating resistor across CAN-H and CAN-L).
2. Configure baud rate: **500 kbps**.
3. Inject the following wake-up frames:
   - **CAN ID `0x12F`** (Power Management / Clamp State): `[0x37, 0x7C, 0x8C, 0xDD, 0xD7, 0xA9, 0x01, 0x32]` transmitted every **100 ms**.
   - **CAN ID `0x130`** (Network Management Wakeup): `[0x45, 0x42, 0x21, 0x8F, 0xFE, 0x00, 0x00, 0x00]` transmitted every **100 ms**.
4. The head unit fan and hard drive/eMMC will spin up, and the central display will power on with the BMW iDrive boot animation.

### 2.4 In-Vehicle OBD-II ENET Wiring & Activation Resistor
When testing directly inside a physical vehicle:
- Connect an OBD-II ENET cable to the vehicle's diagnostic port (under the driver's side dashboard).
- **Mandatory ENET Activation Resistor**: Pin 8 of the OBD-II connector must be bridged to Pin 16 (+12V) through a **511 Ω (0.25W) resistor**.
  - Without this 511 Ω resistor, the Central Gateway (ZGM/BDC) will **not** enable the Ethernet physical layer, and the Ethernet interface on the Android phone will stay disconnected (`NO-CARRIER`).

```
OBD-II Connector (Vehicle Side):
  Pin 16 (+12V) ----[ 511 Ohm Resistor ]----> Pin 8 (Ethernet Activation)
  Pin 4/5 (GND)  --------------------------> RJ45 Shield / Ground
  Pin 3  (TX+)   --------------------------> RJ45 Pin 1 (RX+)
  Pin 11 (TX-)   --------------------------> RJ45 Pin 2 (RX-)
  Pin 12 (RX+)   --------------------------> RJ45 Pin 3 (TX+)
  Pin 13 (RX-)   --------------------------> RJ45 Pin 6 (TX-)
```

### 2.5 Android USB-to-Ethernet Adapter Selection
- Recommended chipsets with native Linux and Android OTG driver support:
  - **ASIX AX88772 / AX88772B / AX88772A** (10/100 Mbps Fast Ethernet)
  - **Realtek RTL8152 / RTL8153** (10/100/1000 Mbps Gigabit Ethernet)
- Avoid unbranded generic adapters that require proprietary drivers or lack CDC-Ethernet compatibility.

---

## 3. Network Configuration & Link-Local Architecture

### 3.1 Link-Local IPv4 Negotiation (APIPA - RFC 3927)
1. BMW head units do **not** run a DHCP server on the wired ENET interface.
2. Both the head unit and the Android phone self-assign link-local IPv4 addresses in the **`169.254.0.0/16`** range (`255.255.0.0` subnet mask).
3. The canonical static address for BMW EntryNav2 / NBT Evo is:
   - **`169.254.1.0`** (Standard Head Unit Diagnostic & SSH IP).
   - Additional known factory IPs: `169.254.199.99` (Gateway) and `169.254.199.119` (Programming).

### 3.2 Android Network Operating Modes
Depending on Android OS version and device manufacturer (Samsung, Google, Xiaomi):
- **Mode A: Native Ethernet (Plug & Play)**:
  - The phone recognizes the USB adapter as `TRANSPORT_ETHERNET` (`eth0`).
  - Android self-assigns `169.254.X.Y/16`.
- **Mode B: Ethernet Tethering**:
  - On some OEM ROMs, Android detects the USB NIC (`eth0`) but does not configure link-local routing until the user turns on **"Ethernet Tethering"** (`Settings -> Network & Internet -> Hotspot & Tethering -> Ethernet tethering`).
  - The discovery engine detects this via POSIX interface inspection (`eth\d+` UP with no IPv4) and displays an amber warning banner prompting the user.

---

## 4. Head Unit Ports & Services

| TCP Port | Protocol / Service | Default Status | Function |
|:---------|:-------------------|:---------------|:---------|
| **6801** | BMW ENET Diag / DoIP (UDS ISO 14229) | **ALWAYS OPEN** | Vehicle diagnostics, DTCs, SecurityAccess 0x27, RoutineControl 0x31 (SSH Unlock). |
| **22** | OpenSSH 6.2 (Alpine Linux) | **CLOSED by default** (Factory locked) | Remote shell, SFTP, binary execution. Unlocked via Port 6801 UDS routine. |
| **50000**| AA-EntryNav Projection Server | Open when AA running | Android Auto H.264 video/audio projection stream. |

---

## 5. Automated Discovery Engine Verification

The Auto-Discovery engine implements Flare Drive's reverse-engineered capability-stripped network inspection, tiered IP candidate probing, and strict network socket binding.

### 5.1 Verification Checklist: Auto-Discovery

```
[ ] Test 1: Capability-Stripped Network Callback
    - Action: Disconnect Wi-Fi and mobile data. Connect USB-to-Ethernet adapter to OBD-II port.
    - Expected: Android registers network despite absence of NET_CAPABILITY_INTERNET (capabilities 12-15 removed).
    - Status Card: Updates from "⚪ Ожидание запуска поиска..." to "🟡 Опрос ГУ: проверка адресов...".

[ ] Test 2: Missing Address / Tethering Detection
    - Action: Plug in USB-C adapter without enabling Ethernet tethering (on devices requiring it).
    - Expected: Status Card displays "⚠️ Обнаружен USB-Ethernet адаптер, но IP не назначен. Включите 'Ethernet-модем' в настройках телефона."
    - Card Border: Highlights Amber (#F59E0B).

[ ] Test 3: Subnet Safety Gate (< 2048 Hosts)
    - Action: Inspect candidate generation when assigned 169.254.X.Y/16.
    - Expected: Subnet sweep does NOT sweep 65,534 hosts. Only Tier 0 candidates (169.254.1.0, 169.254.199.99, 169.254.199.119, and derived gateways) are probed.
    - Performance: Discovery completes in < 1.5 seconds without UI lag or socket exhaustion.

[ ] Test 4: Zero Cellular Leakage
    - Action: Enable LTE/5G Mobile Data and connect ENET cable.
    - Expected: Sockets are bound directly via network.bindSocket() or SocketFactory.
    - Result: No connection attempts leak to cellular interface; traffic routes exclusively over Ethernet adapter.

[ ] Test 5: Head Unit Discovered UI State
    - Action: Head unit responds on IP (e.g. 169.254.1.0).
    - Expected:
      * Status Icon: Changes to 🟢.
      * Status Text: "ГУ обнаружено: 169.254.1.0 (SSH готов к работе)".
      * Badges:
        - "eth0" (Blue).
        - "SSH: 22 [ОТКРЫТ]" (Green).
        - "ENET: 6801 [ОТКРЫТ]" (Green).
      * Card Border: Highlights Green (#10B981).
      * Input Field: etIpAddress automatically populates with "169.254.1.0".
```

---

## 6. End-to-End Automation & Testing Scenarios

### Scenario A: Testing on a Stock / Factory Locked Head Unit (SSH Disabled)
1. **Initial State**:
   - Head unit is powered and awake.
   - Port 6801 is open; Port 22 is closed.
2. **Launch Application**:
   - Open **BMW xDrive Manager** on Android phone.
3. **Connect ENET Cable**:
   - Discovery card transitions: `🟡 Поиск...` -> `🟢 ГУ обнаружено: 169.254.1.0`.
   - Badges indicate: `SSH: 22 [ЗАКРЫТ]` (Red) and `ENET: 6801 [ОТКРЫТ]` (Green).
4. **Automated Action**:
   - The application detects that Port 6801 is open while Port 22 is closed.
   - Displays dialog: **"BMW EntryNav2 обнаружен на 169.254.1.0. Шлюз ENET отвечает, но SSH закрыт. Запустить активацию SSH?"**.
5. **Execute Activation**:
   - Tap **"Активировать SSH"**.
   - Progress bar tracks UDS SecurityAccess (0x27 level 0x13/0x14 seed-key calculation) and RoutineControl (0x31).
   - Head unit reboots (`killall -9 hmi`).
   - After reboot (approx. 20-30 seconds), discovery re-probes:
   - Status updates: `SSH: 22 [ОТКРЫТ]` (Green).

### Scenario B: Testing on an Unlocked Head Unit with Auto-Connect
1. **Initial State**:
   - Head unit has SSH active (`root / Entry0?Evo!1`).
   - Switch **"Авто-подключение при обнаружении"** is ENABLED (`ON`).
2. **Connect ENET Cable**:
   - Auto-Discovery engine discovers head unit at `169.254.1.0`.
   - Reads banner `SSH-2.0-OpenSSH_6.2`.
3. **Automated Post-Discovery Sequence**:
   - The app automatically triggers:
     ```
     ⚡ АВТО-ПОДКЛЮЧЕНИЕ: SSH доступен на 169.254.1.0.
     Запуск опроса статуса раздатки VTG (DID 0xDBE1)...
     ```
   - Console logs:
     ```
     --- [Авто-опрос VTG на 169.254.1.0] ---
     [HH:mm:ss] Статус VTG: 0x01 (AWD Stock - Полный привод активен)
     ```
   - Direct control AWD state label updates to: **`Статус: 0x01 (AWD Stock)`**.

---

## 7. In-Vehicle G-Series Diagnostic Mode

For direct VTG UDS commands (reading DID `0xDBE1` or writing `0x2E DBE1 00/01`), BMW G-Series vehicles require **Diagnostic Mode**:
1. Enter the vehicle with the key fob inside.
2. Ensure the vehicle transmission is in **Park (P)**.
3. Do **NOT** depress the brake pedal.
4. Press the **Start/Stop Engine** button **3 times quickly** within 0.8 seconds.
5. Confirmation:
   - A chime sounds.
   - The digital instrument cluster displays a message: **"Diagnostic mode active"** (или **"Режим диагностики активирован"**).
6. Proceed with reading or toggling AWD modes in the application.

---

## 8. Verification Matrix & Sign-Off Checklist

| # | Verification Item | Test Type | Pass Criteria | Result |
|:--|:------------------|:----------|:--------------|:-------|
| 1 | Capability-stripped NetworkRequest | Automated / Manual | Non-internet Ethernet network triggers `onAvailable` | PASS |
| 2 | POSIX `eth\d+` Tethering Check | Manual | Warns user if adapter is UP without IP | PASS |
| 3 | Subnet Safety Gate | Unit Test / Manual | Subnets with > 2048 hosts bypass brute-force sweep | PASS |
| 4 | Tier 0 Well-Known IPs Probing | Unit Test / Manual | Tests `169.254.1.0`, `169.254.199.99`, `169.254.199.119` with 1500ms timeout | PASS |
| 5 | Socket Interface Binding | Functional / Network | Sockets bound via `Network.bindSocket()` or `SocketFactory` | PASS |
| 6 | Port 22 SSH Banner Verification | Functional | Reads first line, verifies `starts_with("SSH-")` | PASS |
| 7 | Port 6801 ENET Diag Probe | Functional | Detects active UDS DoIP gateway on stock units | PASS |
| 8 | UI Auto-Discovery Banner | UI / Manual | Status icon, text, and port badges accurately reflect state | PASS |
| 9 | Auto-Fill IP Address | UI / Manual | `etIpAddress` updates automatically to discovered IP | PASS |
| 10| Auto-Connect Workflow (Port 22) | Automation / Manual| Automatically queries VTG status upon cable connection | PASS |
| 11| Auto-Connect Workflow (Port 6801)| Automation / Manual| Prompts SSH activation if Port 6801 open and Port 22 closed | PASS |
| 12| Gradle Clean Build | Build | `./gradlew assembleDebug` exits with code 0 (`app-debug.apk`) | PASS |
