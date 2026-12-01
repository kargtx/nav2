"""Tier 4 E2E Tests: Real-World End-to-End Scenarios (6 tests: T4-01 .. T4-06)."""

from __future__ import annotations

import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

try:
    from . import e2e_support as sup
except ImportError:
    import e2e_support as sup


class TestTier4EndToEndScenarios(unittest.TestCase):
    @property
    def root(self) -> Path:
        return sup.get_target_root()

    def test_T4_01_mock_entryevo_full_lifecycle(self) -> None:
        """Full lifecycle: -DryRun -> check -> install -> status -> gateway -> uninstall preserving EngineCodes."""
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1, "install_sxdrive.ps1")
        ast = sup.parse_ps1_ast(ps1)
        self.assertEqual(ast["errors"], [])
        gw_param = sup.discover_gateway_param(ast)

        with tempfile.TemporaryDirectory(prefix="nav2_t4_01_") as td:
            mock = sup.create_mock_entryevo_rootfs(
                Path(td) / "mock", with_sibling_engine_codes=True, scpfiles_ref=self.root / "scpfiles"
            )
            snap_init = sup.snapshot_tree(mock)

            # 1. DryRun -> 0 changes
            p_dry = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-DryRun", "-MockRoot", str(mock)]
            )
            self.assertEqual(p_dry.returncode, 0, p_dry.stderr)
            self.assertEqual(snap_init, sup.snapshot_tree(mock))

            # 2. Check -> 0
            p_chk = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "check", "-MockRoot", str(mock)]
            )
            self.assertEqual(p_chk.returncode, 0, p_chk.stderr)

            # 3. Install -> deploys plugin + rules + keeps ro
            p_inst = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)]
            )
            self.assertEqual(p_inst.returncode, 0, p_inst.stderr)
            self.assertTrue((mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "SXDriveG.manifest").is_file())
            self.assertTrue((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").is_file())

            # 4. Status -> 0
            p_st = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "status", "-MockRoot", str(mock)]
            )
            self.assertEqual(p_st.returncode, 0, p_st.stderr)

            # 5. Gateway -> saves valid IP
            gw_args = ["-TargetHost", "192.168.11.11", "-Action", "gateway", "-MockRoot", str(mock)]
            gw_args.extend([f"-{gw_param}", "169.254.10.20"] if gw_param else ["169.254.10.20"])
            p_gw = sup.run_ps1_script(ps1, gw_args)
            self.assertEqual(p_gw.returncode, 0, p_gw.stderr)
            self.assertEqual(
                (mock / "var" / "local" / "data" / "EntryNavApps" / "gateway-ip.txt").read_text(encoding="utf-8").strip(),
                "169.254.10.20",
            )

            # 6. Uninstall -> removes SXDriveG & rules, keeps EngineCodes sibling
            p_un = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "uninstall", "-MockRoot", str(mock)]
            )
            self.assertEqual(p_un.returncode, 0, p_un.stderr)
            self.assertFalse((mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG").exists())
            self.assertFalse((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").exists())
            self.assertTrue(
                (mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes" / ".installed-by-entrynav-apps").is_file()
            )

    def test_T4_02_full_independent_audit_of_reports_vs_scpfiles(self) -> None:
        """Full audit of README.md + docs/01..06_*.md against scpfiles: paths, 10/10 root, 8/8 /opt, R4 gap."""
        all_errs: list[str] = []
        for validator in (
            sup.validate_report_f1,
            sup.validate_report_f2,
            sup.validate_report_f3,
            sup.validate_report_f4,
            sup.validate_report_f5,
            sup.validate_report_f6,
            sup.validate_report_f7,
        ):
            all_errs.extend(validator(self.root))
        self.assertEqual(all_errs, [], f"Full report audit failed with {len(all_errs)} error(s): {all_errs}")

    def test_T4_03_no_invented_commands_and_worker_guard_runtime(self) -> None:
        """Compile & execute sxdrive worker against absent, malformed, and valid loopback-TCP profiles."""
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        anti_fab_errs = sup.scan_no_invented_uds_commands(sx)
        self.assertEqual(anti_fab_errs, [], f"Anti-fabrication scan failed: {anti_fab_errs}")

        with tempfile.TemporaryDirectory(prefix="nav2_t4_03_") as td:
            exe = Path(td) / "sxdrive_worker.exe"
            ok, msg = sup.compile_worker_binary(sx, exe)
            self.assertTrue(ok, msg)

            def _run_guarded(prof_path: Path) -> tuple[subprocess.CompletedProcess[str], list[bytes]]:
                guard_received: list[bytes] = []
                stop_evt = threading.Event()
                gsrv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                gsrv.bind(("127.0.0.1", 0))
                gsrv.listen(2)
                gsrv.settimeout(0.05)
                gport = gsrv.getsockname()[1]

                def _guard_loop() -> None:
                    while not stop_evt.is_set():
                        try:
                            conn, _ = gsrv.accept()
                        except socket.timeout:
                            continue
                        except OSError:
                            break
                        with conn:
                            conn.settimeout(0.5)
                            try:
                                data = conn.recv(1024)
                                guard_received.append(data)
                            except OSError:
                                guard_received.append(b"")

                gth = threading.Thread(target=_guard_loop, daemon=True)
                gth.start()
                try:
                    proc = sup.run_worker_with_profile(exe, prof_path, gateway_override=f"127.0.0.1:{gport}")
                finally:
                    stop_evt.set()
                    gth.join(timeout=2.0)
                    gsrv.close()
                return proc, guard_received

            # (a) Absent profile -> UNCONFIGURED_ECU_PROFILE and 0 UDS bytes emitted
            p_abs, abs_rx = _run_guarded(Path(td) / "nonexistent.conf")
            self.assertNotEqual(p_abs.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p_abs.stdout + p_abs.stderr)
            self.assertEqual(abs_rx, [], f"Absent profile emitted bytes: {abs_rx}")

            # (b) Malformed/incomplete profile -> UNCONFIGURED_ECU_PROFILE and 0 UDS bytes emitted
            bad_prof = Path(td) / "bad.conf"
            bad_prof.write_text(
                "PROFILE_ENABLED=0\nECU_ADDRESS=\nECU_TARGET_ADDR=UNCONFIGURED\nTARGET_ECU=\n"
                "UDS_DISABLE_HEX=ZZZZ\nUDS_DISABLE_REQ=\nDISABLE_PDU=ZZZZ\n",
                encoding="utf-8",
            )
            p_bad, bad_rx = _run_guarded(bad_prof)
            self.assertNotEqual(p_bad.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p_bad.stdout + p_bad.stderr)
            self.assertEqual(bad_rx, [], f"Incomplete profile emitted bytes: {bad_rx}")

            # (c) Valid user-supplied profile pointing to a local loopback TCP listener
            # Supporting both raw UDS bytes and standard EntryEvo HSFZ-framed TCP 6801 packets.
            received_frames: list[bytes] = []
            received_raw: list[bytes] = []
            srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            srv.bind(("127.0.0.1", 0))
            srv.listen(1)
            srv.settimeout(5.0)
            port = srv.getsockname()[1]

            def _accept_once() -> None:
                try:
                    conn, _ = srv.accept()
                    with conn:
                        conn.settimeout(3.0)
                        buf = b""
                        while True:
                            chunk = conn.recv(1024)
                            if not chunk:
                                if buf:
                                    received_raw.append(buf)
                                break
                            buf += chunk
                            if len(buf) >= 6 and buf[4:6] in (b"\x00\x01", b"\x00\x12"):
                                frame_len = int.from_bytes(buf[0:4], "big")
                                total_len = 6 + frame_len
                                while len(buf) < total_len:
                                    more = conn.recv(1024)
                                    if not more:
                                        break
                                    buf += more
                                if len(buf) < total_len:
                                    received_raw.append(buf)
                                    break
                                frame = buf[:total_len]
                                buf = buf[total_len:]
                                frame_type = int.from_bytes(frame[4:6], "big")
                                if frame_type == 0x0012:
                                    conn.sendall(b"\x00\x00\x00\x02\x00\x13\x00\xf4")
                                    continue
                                received_frames.append(frame)
                                conn.sendall(b"\x00\x00\x00\x05\x00\x01\x12\xf4\x62\xf1\x90")
                                break
                            else:
                                received_raw.append(buf)
                                conn.sendall(b"\x62\xf1\x90")
                                break
                except OSError:
                    pass

            th = threading.Thread(target=_accept_once, daemon=True)
            th.start()
            try:
                good_prof = Path(td) / "valid.conf"
                good_prof.write_text(
                    sup.build_worker_profile_text(
                        sx, exe, ecu_hex="12", uds_hex="22 F1 90", host="127.0.0.1", port=port
                    ),
                    encoding="utf-8",
                )
                p_good = sup.run_worker_with_profile(exe, good_prof, gateway_override=f"127.0.0.1:{port}")
                th.join(timeout=5.0)
                self.assertEqual(p_good.returncode, 0, f"Worker valid profile failed: {p_good.stdout}\n{p_good.stderr}")
                if received_frames:
                    self.assertEqual(len(received_frames), 1, f"Expected 1 HSFZ frame, got {received_frames}")
                    pkt = received_frames[0]
                    frame_len = int.from_bytes(pkt[0:4], "big")
                    self.assertEqual(len(pkt), 6 + frame_len)
                    self.assertEqual(pkt[4:6], b"\x00\x01", f"Expected HSFZ diag type 0x0001, got {pkt[4:6].hex()}")
                    self.assertEqual(pkt[6], 0xF4, f"Expected HSFZ src 0xF4, got 0x{pkt[6]:02X}")
                    self.assertEqual(pkt[7], 0x12, f"Expected HSFZ dst 0x12, got 0x{pkt[7]:02X}")
                    self.assertEqual(pkt[8:], b"\x22\xf1\x90", f"Unexpected HSFZ UDS payload: {pkt[8:].hex()}")
                else:
                    self.assertEqual(received_raw, [b"\x22\xf1\x90"], f"Unexpected UDS bytes received: {received_raw}")
            finally:
                srv.close()

    def test_T4_04_unreachable_and_locked_down_target_failures(self) -> None:
        """Closed port, missing /run/backdoor, rw rootfs lock, and foreign SXDriveG all fail cleanly."""
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)

        # (a) Closed local TCP port
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            s.bind(("127.0.0.1", 0))
            closed_port = s.getsockname()[1]
        p_closed = sup.run_ps1_script(
            ps1, ["-TargetHost", "127.0.0.1", "-Port", str(closed_port), "-Action", "check"]
        )
        self.assertNotEqual(p_closed.returncode, 0)

        with tempfile.TemporaryDirectory(prefix="nav2_t4_04_") as td:
            base = Path(td)
            # (b) Missing /run/backdoor
            m_nobd = sup.create_mock_entryevo_rootfs(base / "nobd", with_backdoor=False)
            snap = sup.snapshot_tree(m_nobd)
            p_nobd = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(m_nobd)])
            self.assertNotEqual(p_nobd.returncode, 0)
            self.assertEqual(snap, sup.snapshot_tree(m_nobd))

            # (c) rw rootfs lock
            m_rw = sup.create_mock_entryevo_rootfs(base / "rw", root_ro=False)
            snap_rw = sup.snapshot_tree(m_rw)
            p_rw = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(m_rw)])
            self.assertNotEqual(p_rw.returncode, 0)
            self.assertEqual(snap_rw, sup.snapshot_tree(m_rw))

            # (d) Foreign SXDriveG without .installed-by-entrynav-apps
            m_for = sup.create_mock_entryevo_rootfs(base / "foreign", foreign_sxdrive=True)
            snap_for = sup.snapshot_tree(m_for)
            p_for = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(m_for)])
            self.assertNotEqual(p_for.returncode, 0)
            self.assertEqual(snap_for, sup.snapshot_tree(m_for))

    def test_T4_05_full_package_integrity_and_cross_platform_syntax_audit(self) -> None:
        """All static audits: PS1 AST, sh -n, XML, JSON, ZIPs, MD5SUMS, frameworks.md5, g++ -fsyntax-only."""
        sx = self.root / "sxdrive"
        inst = self.root / "installer"
        scp = self.root / "scpfiles"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        self.assertTrue(inst.is_dir(), f"Missing installer directory: {inst}")

        ps1s = sorted(inst.glob("*.ps1"))
        self.assertGreater(len(ps1s), 0)
        for ps1 in ps1s:
            ast = sup.parse_ps1_ast(ps1)
            self.assertEqual(ast["errors"], [], ast["errors"])

        setup_sh = sup.find_single(sx, "setup.sh")
        self.assertIsNotNone(setup_sh)
        ok_sh, msg_sh = sup.check_sh_syntax(setup_sh)
        self.assertTrue(ok_sh, msg_sh)

        self.assertEqual(sup.validate_sxdrive_manifest_and_xml(sx), [])
        self.assertEqual(sup.validate_sxdrive_json_and_frameworks(sx, scp if scp.is_dir() else None), [])
        self.assertEqual(sup.validate_sxdrive_firewall_rules(sx), [])
        self.assertEqual(sup.validate_sxdrive_zips(sx), [])
        self.assertEqual(sup.validate_sxdrive_md5sums(sx), [])

        ok_cpp, msg_cpp = sup.check_cpp_syntax(sx)
        self.assertTrue(ok_cpp, msg_cpp)

    def test_T4_06_self_test_golden_and_negative_mutation_proof(self) -> None:
        """Self-contained proof: golden fixture passes Tiers 1-4 checks; 7 negative mutations all fail."""
        with tempfile.TemporaryDirectory(prefix="nav2_t4_06_") as td:
            base = Path(td)
            golden = base / "golden"
            sup.build_golden_workspace(golden)

            # (a) Golden fixture passes full report + package + static + worker + installer checks
            for fn in (
                sup.validate_report_f1,
                sup.validate_report_f2,
                sup.validate_report_f3,
                sup.validate_report_f4,
                sup.validate_report_f5,
                sup.validate_report_f6,
                sup.validate_report_f7,
            ):
                self.assertEqual(fn(golden), [], f"Golden failed {fn.__name__}")

            sx = golden / "sxdrive"
            self.assertEqual(sup.validate_sxdrive_manifest_and_xml(sx), [])
            self.assertEqual(sup.validate_sxdrive_json_and_frameworks(sx, golden / "scpfiles"), [])
            self.assertEqual(sup.validate_sxdrive_firewall_rules(sx), [])
            self.assertEqual(sup.validate_sxdrive_zips(sx), [])
            self.assertEqual(sup.validate_sxdrive_md5sums(sx), [])
            self.assertEqual(sup.scan_no_invented_uds_commands(sx), [])
            self.assertTrue(sup.check_sh_syntax(sx / "setup.sh")[0])
            self.assertTrue(sup.check_cpp_syntax(sx)[0])
            self.assertEqual(sup.parse_ps1_ast(golden / "installer" / "install_sxdrive.ps1")["errors"], [])

            # Run Tiers 1-3 via real unittest subprocess against golden to prove full suite compatibility
            env = os.environ.copy()
            env["NAV2_E2E_MODE"] = "live"
            env["NAV2_E2E_TARGET_ROOT"] = str(golden)
            env["PYTHONPATH"] = str(Path(__file__).resolve().parents[2])
            proc = subprocess.run(
                [
                    sys.executable,
                    "-m",
                    "unittest",
                    "tests.e2e.test_tier1_features",
                    "tests.e2e.test_tier2_boundaries",
                    "tests.e2e.test_tier3_pairwise",
                ],
                cwd=str(Path(__file__).resolve().parents[2]),
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=120,
            )
            self.assertEqual(proc.returncode, 0, f"Golden Tiers 1-3 failed:\n{proc.stdout}\n{proc.stderr}")
            self.assertIn("Ran 112 tests", proc.stderr + proc.stdout)

            # (b) 7 deterministic negative mutations
            # Mutation 1: broken scpfiles path
            m1 = base / "m1"
            shutil.copytree(golden, m1)
            (m1 / "docs" / "02_NETWORK_SSH_AND_SECURITY.md").write_text(
                sup.read_utf8_text(m1 / "docs" / "02_NETWORK_SSH_AND_SECURITY.md")
                + "\nBroken: `scpfiles/etc/nonexistent_file.conf`.\n",
                encoding="utf-8",
            )
            self.assertGreater(len(sup.validate_report_f7(m1)), 0, "Mutation 1 (broken path) not caught")

            # Mutation 2: omitted /opt/.ids
            m2 = base / "m2"
            shutil.copytree(golden, m2)
            (m2 / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md").write_text(
                sup.read_utf8_text(m2 / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md").replace(".ids", "removed_subsys"),
                encoding="utf-8",
            )
            self.assertGreater(len(sup.validate_report_f4(m2)), 0, "Mutation 2 (omitted /opt/.ids) not caught")

            # Mutation 3: missing frameworks.md5
            m3 = base / "m3"
            shutil.copytree(golden, m3)
            (m3 / "sxdrive" / "frameworks.md5").unlink()
            self.assertGreater(
                len(sup.validate_sxdrive_json_and_frameworks(m3 / "sxdrive")),
                0,
                "Mutation 3 (missing frameworks.md5) not caught",
            )

            # Mutation 4: malformed XML in SXDriveG.manifest
            m4 = base / "m4"
            shutil.copytree(golden, m4)
            (m4 / "sxdrive" / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "SXDriveG.manifest").write_text(
                "<plugin><broken", encoding="utf-8"
            )
            self.assertGreater(
                len(sup.validate_sxdrive_manifest_and_xml(m4 / "sxdrive")),
                0,
                "Mutation 4 (malformed XML) not caught",
            )

            # Mutation 5: unguarded / hardcoded UDS bytes in sxdrive/
            m5 = base / "m5"
            shutil.copytree(golden, m5)
            wcpp = m5 / "sxdrive" / "src" / "sxdrive_worker.cpp"
            wcpp.write_text(
                wcpp.read_text(encoding="utf-8").replace("UNCONFIGURED_ECU_PROFILE", "BYPASSED")
                + "\nstatic const uint8_t bad[] = {0x31, 0x01, 0x00};\n",
                encoding="utf-8",
            )
            self.assertGreater(
                len(sup.scan_no_invented_uds_commands(m5 / "sxdrive")),
                0,
                "Mutation 5 (unguarded UDS bytes) not caught",
            )

            # Mutation 6: missing /run/backdoor during install
            mock_nobd = sup.create_mock_entryevo_rootfs(base / "mock_nobd", with_backdoor=False)
            p_nobd = sup.run_ps1_script(
                golden / "installer" / "install_sxdrive.ps1",
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock_nobd)],
            )
            self.assertNotEqual(p_nobd.returncode, 0, "Mutation 6 (missing /run/backdoor) not caught")

            # Mutation 7: -DryRun mutation leak detected by snapshot comparison
            m7 = base / "m7"
            shutil.copytree(golden, m7)
            leaky_ps1 = m7 / "installer" / "install_sxdrive.ps1"
            leaky_ps1.write_text(
                sup.read_utf8_text(leaky_ps1).replace(
                    "if ($DryRun) {",
                    "if ($DryRun) {\n    if ($MockRoot) { Set-Content -LiteralPath (Join-Path $MockRoot 'tmp\\dryrun_leak.txt') -Value 'leak' }",
                ),
                encoding="utf-8",
            )
            mock_leak = sup.create_mock_entryevo_rootfs(base / "mock_leak")
            before_leak = sup.snapshot_tree(mock_leak)
            sup.run_ps1_script(
                leaky_ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-DryRun", "-MockRoot", str(mock_leak)],
            )
            after_leak = sup.snapshot_tree(mock_leak)
            self.assertNotEqual(before_leak, after_leak, "Mutation 7 (-DryRun leak) detector failed")
