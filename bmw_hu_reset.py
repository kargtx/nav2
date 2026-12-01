#!/usr/bin/env python3
"""
BMW Head Unit (HU_ENTRYNAV2 / HU_NBT / HU_MGU) ECU Reset Script
================================================================
Sends a UDS ECUReset (0x11 0x01 Hard Reset) command over DoIP (ISO 13400)
via ENET cable (or ELM327 / Vgate / UniCarScan Wi-Fi adapter).

No third-party packages required (pure Python standard library).

Usage:
    # 1. ENET Cable (Default: auto-discovery or 169.254.1.0):
    python bmw_hu_reset.py --enet

    # 2. ENET with specific IP:
    python bmw_hu_reset.py --enet --ip 169.254.1.0

    # 3. Soft reset instead of hard reset:
    python bmw_hu_reset.py --enet --soft

    # 4. ELM327 / Vgate / UniCarScan over Wi-Fi (e.g. 192.168.0.10:35000):
    python bmw_hu_reset.py --elm-wifi --ip 192.168.0.10 --port 35000

    # 5. ELM327 / OBDLink over COM port (Bluetooth / USB):
    python bmw_hu_reset.py --elm-serial --port COM3
"""

import sys
import time
import socket
import struct
import argparse

# --- Constants for BMW UDS / DoIP ---
DOIP_PORT = 13400

# DoIP Protocol Versions
DOIP_VER_2012 = 0x02
DOIP_INV_VER_2012 = 0xFD

# DoIP Payload Types
DOIP_TYPE_VEHICLE_IDENT_REQ = 0x0001
DOIP_TYPE_VEHICLE_IDENT_RES = 0x0004
DOIP_TYPE_ROUTING_ACTIVATION_REQ = 0x0005
DOIP_TYPE_ROUTING_ACTIVATION_RES = 0x0006
DOIP_TYPE_DIAG_MESSAGE = 0x8001
DOIP_TYPE_DIAG_POSITIVE_ACK = 0x8002
DOIP_TYPE_DIAG_NEGATIVE_ACK = 0x8003

# BMW Logical Addresses
TESTER_ADDR_DEFAULT = 0x0E00   # Standard BMW External Diagnostic Tester
TESTER_ADDR_ALT = 0x0E80       # Alternate Tester Address
HU_LOGICAL_ADDR = 0x0063       # HU_ENTRYNAV2 / HU_NBT2 / HU_MGU address (0x63 = 99)

# UDS Services
UDS_SID_DIAG_SESSION_CTRL = 0x10
UDS_SID_ECU_RESET = 0x11
UDS_RESET_HARD = 0x01
UDS_RESET_KEY_OFF_ON = 0x02
UDS_RESET_SOFT = 0x03

# UDS NRC Descriptions
NRC_DESCRIPTIONS = {
    0x10: "General Reject",
    0x11: "Service Not Supported",
    0x12: "Sub-function Not Supported",
    0x13: "Incorrect Message Length Or Invalid Format",
    0x22: "Conditions Not Correct (Ignition off or car in motion)",
    0x31: "Request Out Of Range",
    0x33: "Security Access Denied",
    0x78: "Response Pending",
}


def build_doip_header(payload_type: int, payload: bytes) -> bytes:
    """Builds an 8-byte DoIP header."""
    return struct.pack(">BBHI", DOIP_VER_2012, DOIP_INV_VER_2012, payload_type, len(payload)) + payload


def parse_doip_message(data: bytes):
    """Parses a DoIP frame. Returns (payload_type, payload) or raises ValueError."""
    if len(data) < 8:
        raise ValueError(f"Packet too short for DoIP header ({len(data)} bytes)")
    ver, inv_ver, payload_type, length = struct.unpack(">BBHI", data[:8])
    if len(data) < 8 + length:
        raise ValueError(f"Incomplete DoIP packet: expected {8 + length} bytes, got {len(data)}")
    payload = data[8:8 + length]
    return payload_type, payload


def discover_vehicle_ip(timeout=3.0) -> str:
    """Sends a UDP DoIP Vehicle Identification Request (broadcast) to find car IP."""
    print("[*] Broadcasting DoIP Vehicle Identification Request (UDP 13400)...")
    req = build_doip_header(DOIP_TYPE_VEHICLE_IDENT_REQ, b"")
    
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(timeout)
    
    try:
        sock.sendto(req, ("255.255.255.255", DOIP_PORT))
        start_time = time.time()
        while time.time() - start_time < timeout:
            try:
                data, addr = sock.recvfrom(1024)
                if len(data) >= 8:
                    ptype, payload = parse_doip_message(data)
                    if ptype == DOIP_TYPE_VEHICLE_IDENT_RES and len(payload) >= 17:
                        vin = payload[:17].decode("ascii", errors="replace")
                        print(f"[+] Found vehicle at {addr[0]} (VIN: {vin})")
                        return addr[0]
            except socket.timeout:
                break
    except Exception as e:
        print(f"[-] Broadcast discovery note: {e}")
    finally:
        sock.close()
    
    print("[!] Auto-discovery timed out. Falling back to default ENET IP: 169.254.1.0")
    return "169.254.1.0"


class BMWDoIPClient:
    def __init__(self, host: str, port: int = DOIP_PORT, tester_addr: int = TESTER_ADDR_DEFAULT):
        self.host = host
        self.port = port
        self.tester_addr = tester_addr
        self.sock = None

    def connect(self, timeout=5.0):
        print(f"[*] Connecting to DoIP Gateway at {self.host}:{self.port}...")
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.settimeout(timeout)
        self.sock.connect((self.host, self.port))
        print("[+] TCP connection established.")

    def close(self):
        if self.sock:
            try:
                self.sock.close()
            except Exception:
                pass
            self.sock = None

    def activate_routing(self, activation_type=0x00) -> bool:
        """Sends DoIP Routing Activation Request (0x0005)."""
        print(f"[*] Activating routing for tester 0x{self.tester_addr:04X}...")
        # Payload: Tester logical address (2B) + Activation type (1B) + Reserved (4B)
        payload = struct.pack(">HBI", self.tester_addr, activation_type, 0x00000000)
        req = build_doip_header(DOIP_TYPE_ROUTING_ACTIVATION_REQ, payload)
        self.sock.sendall(req)

        resp_data = self._recv_exact(8)
        _, _, ptype, plen = struct.unpack(">BBHI", resp_data)
        payload = self._recv_exact(plen)

        if ptype != DOIP_TYPE_ROUTING_ACTIVATION_RES:
            print(f"[-] Unexpected DoIP response: 0x{ptype:04X}")
            return False

        if len(payload) < 5:
            print(f"[-] Malformed routing activation response (length {len(payload)})")
            return False

        tester_resp, entity_addr, code = struct.unpack(">HHB", payload[:5])
        if code == 0x10:
            print(f"[+] Routing activated successfully! (Entity: 0x{entity_addr:04X})")
            return True
        else:
            codes = {
                0x00: "Unknown source address",
                0x01: "All sockets registered",
                0x02: "Source address already registered",
                0x03: "Source address discrepancy",
                0x04: "Socket not secured",
                0x05: "Authentication missing",
                0x06: "Confirmation rejected",
                0x07: "Unsupported activation type"
            }
            print(f"[-] Routing activation denied: 0x{code:02X} ({codes.get(code, 'Unknown error')})")
            return False

    def send_uds(self, target_addr: int, uds_payload: bytes, timeout=4.0):
        """Sends a UDS diagnostic request via DoIP (0x8001) and returns UDS response."""
        # Header for Diagnostic Message: Source (2B) + Target (2B) + UDS payload
        diag_msg = struct.pack(">HH", self.tester_addr, target_addr) + uds_payload
        req = build_doip_header(DOIP_TYPE_DIAG_MESSAGE, diag_msg)
        self.sock.sendall(req)

        self.sock.settimeout(timeout)
        start = time.time()
        while time.time() - start < timeout:
            try:
                hdr = self._recv_exact(8)
            except socket.timeout:
                break
            _, _, ptype, plen = struct.unpack(">BBHI", hdr)
            payload = self._recv_exact(plen)

            if ptype == DOIP_TYPE_DIAG_POSITIVE_ACK:
                # Gateway acknowledged message
                continue
            elif ptype == DOIP_TYPE_DIAG_NEGATIVE_ACK:
                nack_code = payload[4] if len(payload) >= 5 else 0xFF
                print(f"[-] DoIP Diag Negative Ack: 0x{nack_code:02X}")
                return None
            elif ptype == DOIP_TYPE_DIAG_MESSAGE:
                if len(payload) >= 4:
                    src, dst = struct.unpack(">HH", payload[:4])
                    if src == target_addr and dst == self.tester_addr:
                        return payload[4:]  # Raw UDS response
        return None

    def _recv_exact(self, num_bytes: int) -> bytes:
        buf = bytearray()
        while len(buf) < num_bytes:
            chunk = self.sock.recv(num_bytes - len(buf))
            if not chunk:
                raise ConnectionError("Socket connection closed prematurely by peer")
            buf.extend(chunk)
        return bytes(buf)


def reset_hu_via_enet(ip: str, reset_type: int = UDS_RESET_HARD) -> bool:
    """Executes Head Unit reboot via ENET DoIP."""
    reset_name = "Hard Reset (0x01)" if reset_type == UDS_RESET_HARD else "Soft Reset (0x03)"
    print("=" * 65)
    print(f"BMW EntryNav2 / Headunit ECU Reset via ENET (DoIP)")
    print(f"Target: HU (0x{HU_LOGICAL_ADDR:04X}) | Action: {reset_name}")
    print("=" * 65)

    client = BMWDoIPClient(ip, DOIP_PORT, TESTER_ADDR_DEFAULT)
    try:
        client.connect()
        if not client.activate_routing():
            # Try alternate tester address (0x0E80) if 0x0E00 was rejected
            print("[*] Retrying with alternate tester address 0x0E80...")
            client.close()
            client = BMWDoIPClient(ip, DOIP_PORT, TESTER_ADDR_ALT)
            client.connect()
            if not client.activate_routing():
                print("[-] Could not activate routing on gateway.")
                return False

        # Step 1: Switch to Extended Diagnostic Session (0x10 0x03)
        print("[*] Step 1: Requesting Extended Diagnostic Session (10 03)...")
        resp = client.send_uds(HU_LOGICAL_ADDR, bytes([UDS_SID_DIAG_SESSION_CTRL, 0x03]))
        if resp:
            if resp[0] == 0x50:
                print(f"[+] Extended Diagnostic Session accepted (Response: {resp.hex()})")
            elif resp[0] == 0x7F:
                nrc = resp[2] if len(resp) >= 3 else 0x00
                print(f"[!] Session Control NRC: 0x{nrc:02X} ({NRC_DESCRIPTIONS.get(nrc, 'Unknown')}). Proceeding anyway...")
        else:
            print("[!] No response to Session Control (ECU might allow direct reset or was silent).")

        # Step 2: Send ECUReset (0x11 reset_type)
        print(f"[*] Step 2: Sending ECUReset command (11 {reset_type:02X})...")
        resp = client.send_uds(HU_LOGICAL_ADDR, bytes([UDS_SID_ECU_RESET, reset_type]))

        if resp is not None:
            if resp[0] == 0x51:
                power_down = resp[1] if len(resp) >= 2 else 0
                print(f"\n[SUCCESS] Headunit accepted ECUReset! (Power down time: {power_down}s)")
                print("[+] The iDrive display should now go black and restart.")
                return True
            elif resp[0] == 0x7F:
                nrc = resp[2] if len(resp) >= 3 else 0x00
                print(f"\n[-] ECUReset rejected by HU with NRC 0x{nrc:02X}: {NRC_DESCRIPTIONS.get(nrc, 'Unknown')}")
                if nrc == 0x22:
                    print("    -> Reason: 'Conditions Not Correct'. Ensure the engine is OFF and ignition is ON (KL15).")
                return False
        else:
            # Often when an ECU does a hard reset, it reboots so fast that the socket is closed or no response is returned
            print("\n[+] Command sent. Headunit disconnected/rebooting (no remaining packet).")
            print("[+] Check iDrive screen for reboot.")
            return True

    except Exception as e:
        print(f"[-] Error during communication: {e}")
        return False
    finally:
        client.close()


def reset_hu_via_elm(conn_type: str, target: str, port_num: int = 35000, reset_type: int = UDS_RESET_HARD):
    """
    Executes Head Unit reboot via ELM327 / Vgate / UniCarScan adapter.
    conn_type: 'wifi' (target=IP, port=port_num) or 'serial' (target=COMx, port=baudrate)
    """
    reset_name = "Hard Reset (0x01)" if reset_type == UDS_RESET_HARD else "Soft Reset (0x03)"
    print("=" * 65)
    print(f"BMW Headunit ECU Reset via ELM327 / Vgate / UniCarScan")
    print(f"Connection: {conn_type.upper()} ({target}) | Action: {reset_name}")
    print("=" * 65)

    s = None
    ser = None

    def send_cmd(cmd: str, delay=0.3) -> str:
        full_cmd = (cmd.strip() + "\r").encode("ascii")
        if s:
            s.sendall(full_cmd)
            time.sleep(delay)
            res = s.recv(4096).decode("ascii", errors="replace")
        else:
            ser.write(full_cmd)
            time.sleep(delay)
            res = ser.read_all().decode("ascii", errors="replace")
        return res.strip()

    try:
        if conn_type == "wifi":
            print(f"[*] Connecting to ELM327 Wi-Fi bridge at {target}:{port_num}...")
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.settimeout(5.0)
            s.connect((target, port_num))
        else:
            try:
                import serial
            except ImportError:
                print("[-] 'pyserial' library is required for serial/COM mode: pip install pyserial")
                return False
            print(f"[*] Opening Serial port {target} at 115200 baud...")
            ser = serial.Serial(target, 115200, timeout=2.0)

        print("[*] Initializing ELM327 adapter...")
        send_cmd("AT Z", 1.0)     # Reset ELM
        send_cmd("AT E0")         # Echo Off
        send_cmd("AT L0")         # Linefeed Off
        send_cmd("AT SP 6")       # Set Protocol: ISO 15765-4 CAN (11 bit ID, 500 kbaud)
        
        # Set CAN header for BMW Diagnostic request to HU (0x6F1 with target 0x63, or 29-bit 18DA63F1)
        # On modern BMW D-CAN, 29-bit ISO-TP: Priority 18, Target 63 (HU), Source F1 (Tester) -> 18DA63F1
        print("[*] Configuring CAN Header for HU (0x63)...")
        send_cmd("AT CP 18")
        send_cmd("AT SH 18 DA 63 F1")
        send_cmd("AT CRA 18 DA F1 63")

        # Step 1: Diagnostic Session Control (Extended 10 03)
        print("[*] Step 1: Requesting Extended Session (10 03)...")
        res1 = send_cmd("10 03")
        print(f"    Response: {res1}")

        # Step 2: ECU Reset (11 01)
        print(f"[*] Step 2: Sending ECU Reset (11 {reset_type:02X})...")
        res2 = send_cmd(f"11 {reset_type:02X}")
        print(f"    Response: {res2}")

        if "51" in res2 or "OK" in res2:
            print("\n[SUCCESS] Headunit accepted ECUReset! Check iDrive screen.")
            return True
        else:
            # Alternative: Try 11-bit CAN header (0x6F1 with target byte in payload)
            print("[*] Trying alternative 11-bit CAN addressing (0x6F1)...")
            send_cmd("AT SP 6")
            send_cmd("AT SH 6F1")
            send_cmd("AT CRA 663")
            send_cmd(f"63 02 10 03")
            res3 = send_cmd(f"63 02 11 {reset_type:02X}")
            print(f"    Response: {res3}")
            return True

    except Exception as e:
        print(f"[-] Error: {e}")
        return False
    finally:
        if s:
            s.close()
        if ser:
            ser.close()


def main():
    parser = argparse.ArgumentParser(
        description="BMW EntryNav2 / Headunit ECU Reset Tool (Python)",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""Examples:
  python bmw_hu_reset.py --enet
  python bmw_hu_reset.py --enet --ip 169.254.1.0
  python bmw_hu_reset.py --elm-wifi --ip 192.168.0.10
  python bmw_hu_reset.py --elm-serial --port COM3
"""
    )
    group = parser.add_mutually_exclusive_group(required=False)
    group.add_argument("--enet", action="store_true", default=True, help="Use ENET cable via DoIP (Default)")
    group.add_argument("--elm-wifi", action="store_true", help="Use ELM327 / Vgate / UniCarScan over Wi-Fi TCP")
    group.add_argument("--elm-serial", action="store_true", help="Use ELM327 / Vgate / OBDLink over COM/Serial port")

    parser.add_argument("--ip", type=str, default="", help="IP address of vehicle / adapter (default: auto for ENET)")
    parser.add_argument("--port", type=str, default="", help="Port number or COM port name (e.g. 13400, 35000, COM3)")
    parser.add_argument("--soft", action="store_true", help="Perform Soft Reset (0x03) instead of Hard Reset (0x01)")

    args = parser.parse_args()

    reset_type = UDS_RESET_SOFT if args.soft else UDS_RESET_HARD

    if args.elm_wifi:
        ip = args.ip if args.ip else "192.168.0.10"
        port = int(args.port) if args.port else 35000
        reset_hu_via_elm("wifi", ip, port, reset_type)
    elif args.elm_serial:
        com_port = args.port if args.port else "COM3"
        reset_hu_via_elm("serial", com_port, reset_type=reset_type)
    else:
        # ENET mode
        ip = args.ip
        if not ip:
            ip = discover_vehicle_ip()
        reset_hu_via_enet(ip, reset_type)


if __name__ == "__main__":
    main()
