"""
Unit tests and mock simulation for BMW G-Series xDrive Control (EntryNav2 / ID6).
Simulates Central Gateway (port 16802) routing to VTG Transfer Box (ECU 0x29).
"""

import socket
import struct
import threading
import time
import unittest

TYPE_DIAGNOSTIC_MSG = 0x0001
TYPE_ACKNOWLEDGE    = 0x0002

ADDR_TESTER = 0xF4
ADDR_VTG    = 0x29

DID_XDRIVE  = 0xDBE1

def make_enet_frame(msg_type: int, payload: bytes) -> bytes:
    return struct.pack(">IH", len(payload), msg_type) + payload

class MockBMWGatewayVTG:
    """Mock BMW Central Gateway + VTG (Transfer Box) ECU emulator."""
    def __init__(self, port: int = 16802):
        self.port = port
        self.running = False
        self.server_sock = None
        self.engine_off = True
        self.diag_mode = True
        self.awd_state = 0x01 # 0x01 = AWD Stock, 0x00 = RWD Disabled
        self.send_response_pending_once = False

    def start(self):
        self.running = True
        self.server_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server_sock.bind(("127.0.0.1", self.port))
        self.server_sock.listen(1)
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def stop(self):
        self.running = False
        if self.server_sock:
            try:
                self.server_sock.close()
            except Exception:
                pass

    def _run(self):
        while self.running:
            try:
                client, _ = self.server_sock.accept()
                self._handle_client(client)
            except Exception:
                break

    def _handle_client(self, client: socket.socket):
        client.settimeout(3.0)
        while self.running:
            try:
                hdr = client.recv(6)
                if not hdr or len(hdr) < 6:
                    break
                length, msg_type = struct.unpack(">IH", hdr)
                payload = client.recv(length) if length > 0 else b""
                if len(payload) < 2:
                    continue

                src, dst = payload[0], payload[1]
                uds = payload[2:]
                sid = uds[0] if uds else 0

                # Send ACK (0x0002) echo
                client.sendall(make_enet_frame(TYPE_ACKNOWLEDGE, payload))

                # Route response back: [src=dst, dst=src]
                resp_routing = bytes([dst, src])

                # Optional 0x78 Response Pending simulation
                if self.send_response_pending_once:
                    self.send_response_pending_once = False
                    pending = bytes([0x7F, sid, 0x78])
                    client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + pending))
                    time.sleep(0.05)

                if dst == ADDR_VTG:
                    if sid == 0x22: # ReadDataByIdentifier
                        did = struct.unpack(">H", uds[1:3])[0]
                        if did == DID_XDRIVE:
                            # Positive response: 0x62 + DID + value
                            resp_uds = bytes([0x62, 0xDB, 0xE1, self.awd_state])
                            client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))
                        else:
                            # NRC 0x31 RequestOutOfRange
                            client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + bytes([0x7F, 0x22, 0x31])))

                    elif sid == 0x2E: # WriteDataByIdentifier
                        did = struct.unpack(">H", uds[1:3])[0]
                        val = uds[3] if len(uds) > 3 else 0
                        if did == DID_XDRIVE:
                            # Check G-series preconditions: engine must be OFF and diagnostic mode active
                            if not self.engine_off or not self.diag_mode:
                                # NRC 0x22 ConditionsNotCorrect
                                resp_uds = bytes([0x7F, 0x2E, 0x22])
                                client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))
                            else:
                                self.awd_state = val
                                # Positive response: 0x6E + DID
                                resp_uds = bytes([0x6E, 0xDB, 0xE1])
                                client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))
                        else:
                            client.sendall(make_enet_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + bytes([0x7F, 0x2E, 0x31])))

            except Exception:
                break


class PythonVtgClient:
    """Python reference implementation of the C++ VtgClient for verification."""
    def __init__(self, host: str = "127.0.0.1", port: int = 16802, timeout: float = 3.0):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.sock = None

    def connect(self):
        self.close()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.settimeout(self.timeout)
        self.sock.connect((self.host, self.port))

    def close(self):
        if self.sock:
            try:
                self.sock.close()
            except Exception:
                pass
            self.sock = None

    def send_uds(self, target: int, source: int, uds_pdu: bytes):
        payload = bytes([source, target]) + uds_pdu
        frame = make_enet_frame(TYPE_DIAGNOSTIC_MSG, payload)
        self.sock.sendall(frame)

    def recv_uds(self, expected_sid: int, timeout: float = 3.0):
        start = time.time()
        while time.time() - start < timeout:
            hdr = self.sock.recv(6)
            if not hdr:
                raise ConnectionError("Connection severed")
            length, msg_type = struct.unpack(">IH", hdr)
            payload = self.sock.recv(length) if length > 0 else b""
            if msg_type == TYPE_ACKNOWLEDGE:
                continue
            if msg_type == TYPE_DIAGNOSTIC_MSG and len(payload) >= 3:
                uds = payload[2:]
                sid = uds[0]
                if sid == 0x7F:
                    nrc = uds[2] if len(uds) > 2 else 0
                    if nrc == 0x78:
                        continue
                    return False, sid, nrc, uds[3:]
                if sid == (expected_sid + 0x40):
                    return True, sid, 0, uds[1:]
        raise TimeoutError("Timed out waiting for UDS response")

    def query_status(self):
        self.send_uds(ADDR_VTG, ADDR_TESTER, bytes([0x22, 0xDB, 0xE1]))
        ok, sid, nrc, data = self.recv_uds(0x22)
        if ok and len(data) >= 3 and data[0] == 0xDB and data[1] == 0xE1:
            state_val = data[2]
            state_str = "RWD" if state_val == 0x00 else ("AWD" if state_val == 0x01 else "UNKNOWN")
            return {"success": True, "state": state_str, "nrc": 0}
        return {"success": False, "state": "UNKNOWN", "nrc": nrc}

    def set_awd(self, enable: bool):
        val = 0x01 if enable else 0x00
        # Single Frame: 2E DB E1 <val>
        self.send_uds(ADDR_VTG, ADDR_TESTER, bytes([0x2E, 0xDB, 0xE1, val]))
        ok, sid, nrc, data = self.recv_uds(0x2E)
        if ok and len(data) >= 2 and data[0] == 0xDB and data[1] == 0xE1:
            return {"success": True, "state": "AWD" if enable else "RWD", "nrc": 0}
        
        msg = f"NRC 0x{nrc:02X}"
        if nrc == 0x22:
            msg = "ConditionsNotCorrect: заглушите двигатель и включите режим диагностики (3x Start без тормоза)!"
        return {"success": False, "state": "UNKNOWN", "nrc": nrc, "error": msg}


class TestXDriveGDiagnostics(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = MockBMWGatewayVTG(port=16802)
        cls.server.start()
        time.sleep(0.1)

    @classmethod
    def tearDownClass(cls):
        cls.server.stop()

    def setUp(self):
        self.client = PythonVtgClient(port=16802)
        self.client.connect()
        # Reset server state
        self.server.awd_state = 0x01
        self.server.engine_off = True
        self.server.diag_mode = True
        self.server.send_response_pending_once = False

    def tearDown(self):
        self.client.close()

    def test_01_query_stock_status(self):
        """Verify initial AWD status query from VTG (DID 0xDBE1)."""
        res = self.client.query_status()
        self.assertTrue(res["success"])
        self.assertEqual(res["state"], "AWD")

    def test_02_disable_awd_success(self):
        """Verify disabling AWD on G-series (Write DID 0xDBE1 = 0x00) -> 100% RWD."""
        res = self.client.set_awd(enable=False)
        self.assertTrue(res["success"])
        self.assertEqual(res["state"], "RWD")

        # Confirm status change
        st = self.client.query_status()
        self.assertTrue(st["success"])
        self.assertEqual(st["state"], "RWD")

    def test_03_enable_awd_restore(self):
        """Verify restoring AWD on G-series (Write DID 0xDBE1 = 0x01)."""
        # First set to RWD
        self.client.set_awd(enable=False)
        # Now restore to AWD
        res = self.client.set_awd(enable=True)
        self.assertTrue(res["success"])
        self.assertEqual(res["state"], "AWD")

        st = self.client.query_status()
        self.assertTrue(st["success"])
        self.assertEqual(st["state"], "AWD")

    def test_04_nrc22_conditions_not_correct(self):
        """Verify rejection with NRC 0x22 when engine is running on G-series."""
        self.server.engine_off = False # Engine running!
        res = self.client.set_awd(enable=False)
        self.assertFalse(res["success"])
        self.assertEqual(res["nrc"], 0x22)
        self.assertIn("ConditionsNotCorrect", res["error"])

    def test_05_response_pending_handled(self):
        """Verify that NRC 0x78 (Response Pending) waits for final positive response."""
        self.server.send_response_pending_once = True
        res = self.client.set_awd(enable=False)
        self.assertTrue(res["success"])
        self.assertEqual(res["state"], "RWD")


if __name__ == "__main__":
    unittest.main()
