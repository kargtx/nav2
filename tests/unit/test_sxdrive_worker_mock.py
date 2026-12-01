"""Unit and synthetic mock-loopback tests for sxdrive-worker and ena-gateway.

# SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU
All HSFZ/UDS bytes used in positive loopback tests below are strictly synthetic
test fixtures (e.g. ECU_TARGET_ADDR=AA, DE AD BE EF -> FE ED FA CE) and do NOT
represent real BMW G-series VTG/LMV ECU addresses or UDS routines.
"""

from __future__ import annotations

import json
import os
import pathlib
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC_DIR = REPO_ROOT / "sxdrive" / "src"


def recv_exact(conn: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise EOFError("unexpected socket EOF")
        buf.extend(chunk)
    return bytes(buf)


def encode_hsfz(msg_type: int, payload: bytes) -> bytes:
    return struct.pack(">IH", len(payload), msg_type) + payload


class TestSxdriveWorkerMock(unittest.TestCase):
    _tmpdir: tempfile.TemporaryDirectory[str]
    _worker_exe: pathlib.Path
    _gateway_exe: pathlib.Path

    @classmethod
    def setUpClass(cls) -> None:
        gpp = shutil.which("g++.exe") or shutil.which("g++")
        if not gpp:
            raise unittest.SkipTest("MinGW g++ not found on host")
        cls._tmpdir = tempfile.TemporaryDirectory(prefix="nav2_worker_unit_")
        tmp = pathlib.Path(cls._tmpdir.name)
        cls._worker_exe = tmp / "sxdrive-worker.exe"
        cls._gateway_exe = tmp / "ena-gateway.exe"

        core = [
            str(SRC_DIR / "profile_config.cpp"),
            str(SRC_DIR / "hsfz_client.cpp"),
        ]
        res1 = subprocess.run(
            [gpp, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(SRC_DIR), *core, str(SRC_DIR / "sxdrive_worker.cpp"), "-o", str(cls._worker_exe), "-lws2_32"],
            capture_output=True,
            text=True,
            timeout=40,
        )
        if res1.returncode != 0:
            raise AssertionError(f"Failed compiling sxdrive_worker.cpp: {res1.stderr}")

        res2 = subprocess.run(
            [gpp, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(SRC_DIR), *core, str(SRC_DIR / "ena_gateway.cpp"), "-o", str(cls._gateway_exe), "-lws2_32"],
            capture_output=True,
            text=True,
            timeout=40,
        )
        if res2.returncode != 0:
            raise AssertionError(f"Failed compiling ena_gateway.cpp: {res2.stderr}")

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmpdir.cleanup()

    def test_help_flag(self) -> None:
        proc = subprocess.run(
            [str(self._worker_exe), "--help"],
            capture_output=True,
            text=True,
            timeout=10,
        )
        self.assertEqual(proc.returncode, 0)
        for flag in ("--profile", "--host", "--port", "--gateway", "--status", "--disable", "--restore", "--json"):
            self.assertIn(flag, proc.stdout)

    def _assert_guard_blocks_network(self, profile_path: pathlib.Path, extra_args: list[str]) -> None:
        connections: list[tuple[str, int]] = []
        stop_evt = threading.Event()
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.bind(("127.0.0.1", 0))
        srv.listen(4)
        srv.settimeout(0.1)
        port = srv.getsockname()[1]

        def accept_loop() -> None:
            while not stop_evt.is_set():
                try:
                    c, addr = srv.accept()
                    connections.append(addr)
                    c.close()
                except TimeoutError:
                    continue

        th = threading.Thread(target=accept_loop, daemon=True)
        th.start()
        try:
            proc_txt = subprocess.run(
                [
                    str(self._worker_exe),
                    "--profile", str(profile_path),
                    "--host", "127.0.0.1",
                    "--port", str(port),
                    *extra_args,
                ],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc_txt.returncode, 10, proc_txt.stdout + proc_txt.stderr)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", proc_txt.stdout)

            proc_json = subprocess.run(
                [
                    str(self._worker_exe),
                    "--profile", str(profile_path),
                    "--host", "127.0.0.1",
                    "--port", str(port),
                    *extra_args,
                    "--json",
                ],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc_json.returncode, 10)
            payload = json.loads(proc_json.stdout.strip())
            self.assertEqual(payload["status"], "UNCONFIGURED_ECU_PROFILE")
            self.assertEqual(connections, [], "Guard must block all socket() connections")
        finally:
            stop_evt.set()
            th.join(timeout=2)
            srv.close()

    def test_unconfigured_guard_missing_disabled_incomplete_and_bad_hex(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_prof_") as tmp:
            tdir = pathlib.Path(tmp)
            # 1. Missing profile
            self._assert_guard_blocks_network(tdir / "missing.conf", ["--disable"])

            # 2. Disabled profile (template default)
            disabled = tdir / "disabled.conf"
            disabled.write_text("PROFILE_ENABLED=0\nECU_TARGET_ADDR=AA\nUDS_DISABLE_REQ=DE AD BE EF\n", encoding="utf-8")
            self._assert_guard_blocks_network(disabled, ["--disable"])

            # 3. Incomplete profile (missing UDS_DISABLE_REQ)
            incomplete = tdir / "incomplete.conf"
            incomplete.write_text("PROFILE_ENABLED=1\nECU_TARGET_ADDR=AA\nUDS_STATUS_REQ=AA BB\n", encoding="utf-8")
            self._assert_guard_blocks_network(incomplete, ["--disable"])

            # 4. Malformed hex in UDS_DISABLE_REQ
            badhex = tdir / "badhex.conf"
            badhex.write_text("PROFILE_ENABLED=1\nECU_TARGET_ADDR=AA\nUDS_DISABLE_REQ=ZZ GG\n", encoding="utf-8")
            self._assert_guard_blocks_network(badhex, ["--disable"])

    def test_synthetic_hsfz_framing_alive_check_and_nrc78_loopback(self) -> None:
        # SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU
        observed: dict[str, object] = {}
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.bind(("127.0.0.1", 0))
        srv.listen(2)
        srv.settimeout(5.0)
        port = srv.getsockname()[1]

        def server_handler() -> None:
            conn, _ = srv.accept()
            with conn:
                conn.settimeout(5.0)
                hdr = recv_exact(conn, 6)
                plen, mtype = struct.unpack(">IH", hdr)
                payload = recv_exact(conn, plen)
                observed["req_type"] = mtype
                observed["req_src"] = payload[0]
                observed["req_dst"] = payload[1]
                observed["req_uds"] = payload[2:]

                # 1. Send HSFZ diagnostic ACK (0x0002)
                conn.sendall(encode_hsfz(0x0002, payload))
                # 2. Send HSFZ alive-check (0x0012) and verify 0x0013 reply
                conn.sendall(encode_hsfz(0x0012, b""))
                ahdr = recv_exact(conn, 6)
                alen, atype = struct.unpack(">IH", ahdr)
                apay = recv_exact(conn, alen)
                observed["alive_reply"] = (atype, apay)
                # 3. Send UDS ResponsePending (0x7F <SID> 0x78)
                conn.sendall(encode_hsfz(0x0001, bytes([0xAA, 0xF4, 0x7F, 0xDE, 0x78])))
                # 4. Send synthetic positive response (FE ED FA CE)
                conn.sendall(encode_hsfz(0x0001, bytes([0xAA, 0xF4, 0xFE, 0xED, 0xFA, 0xCE])))

        th = threading.Thread(target=server_handler, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory(prefix="nav2_hsfz_") as tmp:
                prof = pathlib.Path(tmp) / "synthetic-profile.conf"
                prof.write_text(
                    "# SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU\n"
                    "PROFILE_ENABLED=1\n"
                    "ECU_TARGET_ADDR=AA\n"
                    "ECU_SOURCE_ADDR=F4\n"
                    "UDS_DISABLE_REQ=DE AD BE EF\n"
                    "UDS_POSITIVE_PREFIX=FE ED\n",
                    encoding="utf-8",
                )
                proc = subprocess.run(
                    [
                        str(self._worker_exe),
                        "--profile", str(prof),
                        "--gateway", f"127.0.0.1:{port}",
                        "--disable",
                        "--json",
                    ],
                    capture_output=True,
                    text=True,
                    timeout=15,
                )
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
                data = json.loads(proc.stdout.strip())
                self.assertEqual(data["status"], "OK")
                self.assertEqual(data["operation"], "disable")
                self.assertEqual(data["response"], "FE ED FA CE")

                self.assertEqual(observed["req_type"], 0x0001)
                self.assertEqual(observed["req_src"], 0xF4)
                self.assertEqual(observed["req_dst"], 0xAA)
                self.assertEqual(observed["req_uds"], bytes.fromhex("DEADBEEF"))
                self.assertEqual(observed["alive_reply"], (0x0013, b"\x00\xF4"))
        finally:
            th.join(timeout=5)
            srv.close()

    def test_synthetic_hsfz_negative_nrc_rejected(self) -> None:
        # SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        srv.settimeout(5.0)
        port = srv.getsockname()[1]

        def server_handler() -> None:
            conn, _ = srv.accept()
            with conn:
                hdr = recv_exact(conn, 6)
                plen, _ = struct.unpack(">IH", hdr)
                _ = recv_exact(conn, plen)
                conn.sendall(encode_hsfz(0x0001, bytes([0xAA, 0xF4, 0x7F, 0xDE, 0x22])))

        th = threading.Thread(target=server_handler, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory(prefix="nav2_nrc_") as tmp:
                prof = pathlib.Path(tmp) / "synthetic-nrc.conf"
                prof.write_text(
                    "# SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU\n"
                    "PROFILE_ENABLED=1\n"
                    "ECU_TARGET_ADDR=AA\n"
                    "UDS_STATUS_REQ=DE AD\n",
                    encoding="utf-8",
                )
                proc = subprocess.run(
                    [
                        str(self._worker_exe),
                        "--profile", str(prof),
                        "--host", "127.0.0.1",
                        "--port", str(port),
                        "--status",
                        "--json",
                    ],
                    capture_output=True,
                    text=True,
                    timeout=15,
                )
                self.assertEqual(proc.returncode, 6, proc.stdout + proc.stderr)
                data = json.loads(proc.stdout.strip())
                self.assertEqual(data["status"], "UDS_NEGATIVE_RESPONSE")
        finally:
            th.join(timeout=5)
            srv.close()

    def test_ena_gateway_check_and_discover_loopback(self) -> None:
        tcp_srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        tcp_srv.bind(("127.0.0.1", 0))
        tcp_srv.listen(1)
        tcp_port = tcp_srv.getsockname()[1]

        def accept_one() -> None:
            try:
                c, _ = tcp_srv.accept()
                c.close()
            except OSError:
                pass

        t_tcp = threading.Thread(target=accept_one, daemon=True)
        t_tcp.start()
        try:
            proc_chk = subprocess.run(
                [str(self._gateway_exe), "check", "--host", "127.0.0.1", "--port", str(tcp_port)],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc_chk.returncode, 0, proc_chk.stdout + proc_chk.stderr)
            self.assertIn("answers", proc_chk.stdout)
        finally:
            t_tcp.join(timeout=2)
            tcp_srv.close()

        udp_srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp_srv.bind(("127.0.0.1", 0))
        udp_srv.settimeout(3.0)
        udp_port = udp_srv.getsockname()[1]

        def udp_responder() -> None:
            try:
                pkt, addr = udp_srv.recvfrom(256)
                if pkt == bytes.fromhex("000000000011"):
                    udp_srv.sendto(b"\x00\x00\x00\x00\x00\x12DIAGADR10 127.0.0.1", addr)
            except OSError:
                pass

        t_udp = threading.Thread(target=udp_responder, daemon=True)
        t_udp.start()
        try:
            proc_disc = subprocess.run(
                [str(self._gateway_exe), "discover", "--to", "127.0.0.1", "--port", str(udp_port), "--wait", "600"],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc_disc.returncode, 0, proc_disc.stdout + proc_disc.stderr)
            self.assertIn("127.0.0.1", proc_disc.stdout)
        finally:
            t_udp.join(timeout=2)
            udp_srv.close()

    def test_port_trailing_garbage_and_env_validation(self) -> None:
        for bad_args in (
            ["--port", "6801abc"],
            ["--port", "0"],
            ["--port", "65536"],
            ["--gateway", "127.0.0.1:6801abc"],
            ["--gateway", "127.0.0.1:0"],
        ):
            proc = subprocess.run(
                [str(self._worker_exe), *bad_args],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc.returncode, 2, f"{bad_args}: {proc.stdout} {proc.stderr}")

        for bad_env in ("127.0.0.1:6801abc", "127.0.0.1:0", "127.0.0.1:99999"):
            env = os.environ.copy()
            env["SXDRIVE_GATEWAY"] = bad_env
            proc = subprocess.run(
                [str(self._worker_exe), "--status"],
                capture_output=True,
                text=True,
                env=env,
                timeout=10,
            )
            self.assertEqual(proc.returncode, 2, f"env={bad_env}: {proc.stdout} {proc.stderr}")

        for bad_gw_args in (
            ["discover", "--port", "6811abc"],
            ["check", "--host", "127.0.0.1", "--port", "6801abc"],
        ):
            proc = subprocess.run(
                [str(self._gateway_exe), *bad_gw_args],
                capture_output=True,
                text=True,
                timeout=10,
            )
            self.assertEqual(proc.returncode, 2, f"{bad_gw_args}: {proc.stdout} {proc.stderr}")

    def test_hsfz_ignores_mismatched_source_target_reply(self) -> None:
        # SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        srv.settimeout(5.0)
        port = srv.getsockname()[1]

        def server_handler() -> None:
            conn, _ = srv.accept()
            with conn:
                hdr = recv_exact(conn, 6)
                plen, _ = struct.unpack(">IH", hdr)
                _ = recv_exact(conn, plen)
                # First frame is from wrong ECU address 0xBB -> must be ignored
                conn.sendall(encode_hsfz(0x0001, bytes([0xBB, 0xF4, 0x7F, 0xDE, 0x22])))
                # Second frame matches [dst=0xAA, src=0xF4] -> must be accepted
                conn.sendall(encode_hsfz(0x0001, bytes([0xAA, 0xF4, 0xFE, 0xED, 0x01])))

        th = threading.Thread(target=server_handler, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory(prefix="nav2_addr_") as tmp:
                prof = pathlib.Path(tmp) / "synthetic-addr.conf"
                prof.write_text(
                    "# SYNTHETIC_TEST_FIXTURE_NOT_REAL_BMW_ECU\n"
                    "PROFILE_ENABLED=1\n"
                    "ECU_TARGET_ADDR=AA\n"
                    "ECU_SOURCE_ADDR=F4\n"
                    "UDS_STATUS_REQ=DE AD\n"
                    "UDS_POSITIVE_PREFIX=FE ED\n",
                    encoding="utf-8",
                )
                proc = subprocess.run(
                    [
                        str(self._worker_exe),
                        "--profile", str(prof),
                        "--host", "127.0.0.1",
                        "--port", str(port),
                        "--status",
                        "--json",
                    ],
                    capture_output=True,
                    text=True,
                    timeout=15,
                )
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
                data = json.loads(proc.stdout.strip())
                self.assertEqual(data["status"], "OK")
                self.assertEqual(data["response"], "FE ED 01")
        finally:
            th.join(timeout=5)
            srv.close()


if __name__ == "__main__":
    unittest.main()
