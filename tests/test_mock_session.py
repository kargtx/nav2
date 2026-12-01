"""
Unit test and mock verification for bmw_ssh_tool.
Runs a local mock ECU server on 127.0.0.1:16801 simulating the exact pcap dialogue.
"""

import socket
import struct
import threading
import time
import unittest
from bmw_ssh_tool.transport import TYPE_DIAGNOSTIC_MSG, TYPE_ACKNOWLEDGE
from bmw_ssh_tool.session import ActivationSession
from bmw_ssh_tool.pcap_extractor import extract_from_pcap


def make_frame(msg_type: int, payload: bytes) -> bytes:
    return struct.pack(">IH", len(payload), msg_type) + payload


class MockECUServer:
    def __init__(self, port: int = 16801):
        self.port = port
        self.running = False
        self.server_sock: socket.socket | None = None
        self.reset_count = 0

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
        client.settimeout(4.0)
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

                # Send ACK (0x0002)
                ack = make_frame(TYPE_ACKNOWLEDGE, payload)
                client.sendall(ack)

                # Send Diagnostic response (0x0001) with reversed routing [dst, src]
                resp_routing = bytes([dst, src])

                if sid == 0x22:  # ReadDID
                    did = struct.unpack(">H", uds[1:3])[0]
                    if did == 0xF190:  # VIN
                        resp_uds = bytes([0x62, 0xF1, 0x90]) + b"X4XJC59450WB54480"
                    elif did == 0xD03F:  # Firmware
                        resp_uds = bytes([0x62, 0xD0, 0x3F]) + b"EntryEvo_ID5_1803_Release TestBuild"
                    elif did == 0xF18C:  # Serial
                        resp_uds = bytes([0x62, 0xF1, 0x8C]) + b"0000877530"
                    elif did == 0xF186:  # Active session
                        resp_uds = bytes([0x62, 0xF1, 0x86, 0x01])
                    else:
                        resp_uds = bytes([0x62]) + uds[1:3] + b"\x00"
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))

                elif sid == 0x31:  # RoutineControl
                    sub = uds[1]
                    r_id = struct.unpack(">H", uds[2:4])[0]
                    resp_uds = bytes([0x71, sub]) + struct.pack(">H", r_id) + b"\x02"
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))

                elif sid == 0x14:  # ClearDTC
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + bytes([0x54])))

                elif sid == 0x27:  # SecurityAccess
                    sub = uds[1]
                    if sub == 0x13:  # Request Seed
                        resp_uds = bytes([0x67, 0x13]) + bytes.fromhex("0849d2a65cff94e4")
                    else:  # Send Key (0x14)
                        resp_uds = bytes([0x67, 0x14, 0x00, 0x00, 0x00])
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + resp_uds))

                elif sid == 0x2E:  # WriteDID
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + bytes([0x6E]) + uds[1:3]))

                elif sid == 0x11:  # ECUReset
                    self.reset_count += 1
                    # Respond positive then close connection
                    client.sendall(make_frame(TYPE_DIAGNOSTIC_MSG, resp_routing + bytes([0x51, 0x01])))
                    time.sleep(0.1)
                    client.close()
                    break

            except Exception:
                break


class TestBMWSSHTool(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = MockECUServer(port=16801)
        cls.server.start()
        time.sleep(0.2)

    @classmethod
    def tearDownClass(cls):
        cls.server.stop()

    def test_01_pcap_extraction(self):
        data = extract_from_pcap(r"D:\projects\nav2\feature_success.pcapng")
        self.assertEqual(data["vin"], "X4XJC59450WB54480")
        self.assertEqual(data["seed"].hex(), "0849d2a65cff94e4")
        self.assertEqual(len(data["key"]), 132)
        self.assertIn("EntryEvo_ID5", data["firmware"])
        self.assertEqual(data["serial"], "0000877530")

    def test_02_identification_flow(self):
        session = ActivationSession("127.0.0.1", 16801, timeout=2.0)
        info = session.run_identification()
        self.assertEqual(info["vin"], "X4XJC59450WB54480")
        self.assertIn("EntryEvo", info["firmware"])
        self.assertEqual(info["serial"], "0000877530")

    def test_03_seed_request(self):
        session = ActivationSession("127.0.0.1", 16801, timeout=2.0)
        session.run_identification()
        seed = session.request_seed()
        self.assertEqual(seed.hex(), "0849d2a65cff94e4")

    def test_04_full_activation_flow(self):
        extracted = extract_from_pcap(r"D:\projects\nav2\feature_success.pcapng")
        key = extracted["key"]
        
        session = ActivationSession(
            "127.0.0.1",
            16801,
            key_blob=key,
            timeout=2.0,
            reboot_timeout=5.0,
        )
        
        # We mock check_ssh_port to return True for local testing
        session.check_ssh_port = lambda timeout=1.0: True
        
        success = session.activate_ssh()
        self.assertTrue(success)
        self.assertGreaterEqual(self.server.reset_count, 2)


if __name__ == "__main__":
    unittest.main()
