"""Tier 3 E2E Tests: Cross-Feature Pairwise Integration (12 tests: T3-01 .. T3-12)."""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

try:
    from . import e2e_support as sup
except ImportError:
    import e2e_support as sup


class TestTier3PairwiseIntegration(unittest.TestCase):
    @property
    def root(self) -> Path:
        return sup.get_target_root()

    def test_T3_01_readme_links_all_6_docs_and_aligns_with_doc05(self) -> None:
        readme = sup.require_file(self.root / "README.md", "README.md")
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        for doc_rel in sup.REPORT_DOCS:
            doc_name = Path(doc_rel).name
            self.assertIn(doc_name, readme, f"README.md does not link {doc_name}")
            sup.require_file(self.root / doc_rel, doc_rel)
        # No contradiction on R4 feasibility: both README and doc05 state gap/missing UDS commands
        gap_re = r"(?i)(?:absent|missing|not\s+present|not\s+found|отсутств|не\s+найден|не\s+обнаружен|не\s+хватает)"
        self.assertRegex(readme, gap_re, "README.md summary omits R4 gap status")
        self.assertRegex(doc05, gap_re, "05_SXDRIVE_GAP_AND_DESIGN.md omits R4 gap status")

    def test_T3_02_doc06_checklist_crosschecked_against_live_scpfiles(self) -> None:
        errs = sup.validate_report_f7(self.root)
        self.assertEqual(errs, [], f"Checklist/path cross-check failed: {errs}")

    def test_T3_03_sxdrive_manifest_xml_match_scpfiles_ids_and_enginecodes_layout(self) -> None:
        sx = self.root / "sxdrive"
        scp = self.root / "scpfiles"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        self.assertTrue(scp.is_dir(), f"Missing scpfiles directory: {scp}")

        ref_manifest = scp / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "SXDriveG.manifest"
        ref_xml = scp / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "SXDriveG.xml"
        self.assertTrue(ref_manifest.is_file(), f"Missing reference manifest: {ref_manifest}")
        self.assertTrue(ref_xml.is_file(), f"Missing reference xml: {ref_xml}")

        ref_id = ET.parse(ref_manifest).getroot().findtext(".//pluginAppConnector/id", "").strip()
        cand_manifest = sup.find_single(sx, "SXDriveG.manifest")
        self.assertIsNotNone(cand_manifest)
        cand_id = ET.parse(cand_manifest).getroot().findtext(".//pluginAppConnector/id", "").strip()
        self.assertEqual(cand_id, ref_id, f"Etch connector ID mismatch: {cand_id} != {ref_id}")

        ref_type = ET.parse(ref_xml).getroot().find("pluginApp").attrib.get("applicationType")
        cand_xml = sup.find_single(sx, "SXDriveG.xml")
        self.assertIsNotNone(cand_xml)
        cand_type = ET.parse(cand_xml).getroot().find("pluginApp").attrib.get("applicationType")
        self.assertEqual(cand_type, ref_type)

        self.assertEqual(sup.validate_sxdrive_manifest_and_xml(sx), [])
        self.assertEqual(sup.validate_sxdrive_json_and_frameworks(sx, scp), [])
        self.assertEqual(sup.validate_sxdrive_md5sums(sx), [])

    def test_T3_04_doc05_profile_contract_matches_sxdrive_sources(self) -> None:
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        self.assertIn("/var/local/data/EntryNavApps/sxdrive-profile.conf", doc05)
        self.assertIn("UNCONFIGURED_ECU_PROFILE", doc05)

        cpp_texts = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in sup.discover_cpp_files(sx))
        self.assertIn("sxdrive-profile.conf", cpp_texts)
        self.assertIn("UNCONFIGURED_ECU_PROFILE", cpp_texts)

    def test_T3_05_worker_compiled_refuses_absent_and_partial_profile(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t3_05_") as td:
            exe = Path(td) / "worker.exe"
            ok, msg = sup.compile_worker_binary(sx, exe)
            self.assertTrue(ok, msg)

            p1 = sup.run_worker_with_profile(exe, Path(td) / "absent.conf")
            self.assertNotEqual(p1.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p1.stdout + p1.stderr)

            partial = Path(td) / "partial.conf"
            partial.write_text(
                "GATEWAY_HOST=127.0.0.1\nGW_HOST=127.0.0.1\nGATEWAY_PORT=6801\nHSFZ_PORT=6801\n",
                encoding="utf-8",
            )
            p2 = sup.run_worker_with_profile(exe, partial)
            self.assertNotEqual(p2.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p2.stdout + p2.stderr)

    def test_T3_06_firewall_rules_harmonize_with_scpfiles_iptables(self) -> None:
        sx = self.root / "sxdrive"
        scp = self.root / "scpfiles"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        self.assertEqual(sup.validate_sxdrive_firewall_rules(sx), [])
        ipt_rules = sup.require_file(scp / "etc" / "sysconfig" / "iptables.rules")
        fw_script = sup.require_file(scp / "usr" / "local" / "bin" / "iptables-firewall")
        self.assertIn("DROP", ipt_rules)
        self.assertIn("/etc/firewall", fw_script)

    def test_T3_07_setup_sh_respects_ro_root_and_noexec_var_local(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        setup_sh = sup.find_single(sx, "setup.sh")
        self.assertIsNotNone(setup_sh)
        ok, msg = sup.check_sh_syntax(setup_sh)
        self.assertTrue(ok, msg)
        txt = sup.read_utf8_text(setup_sh)
        self.assertIn("/opt/hmi/data/ro/Plugins", txt)
        self.assertIn("/var/local/data/EntryNavApps", txt)
        # Must not execute binaries from /var/local
        self.assertNotRegex(txt, r"(?m)^[^#\n]*/var/local/[^\s]*(?:\.so|worker|bin)")

    def test_T3_08_installer_preflight_aligns_with_sshd_rules_and_config(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        scp = self.root / "scpfiles"
        ps1_txt = sup.require_file(ps1, "install_sxdrive.ps1")
        sshd_rules = sup.require_file(scp / "etc" / "firewall" / "sshd.rules")
        sshd_cfg = sup.require_file(scp / "etc" / "ssh" / "sshd_config")
        self.assertIn("/run/backdoor", sshd_rules)
        self.assertIn("PermitRootLogin yes", sshd_cfg)
        self.assertIn("backdoor", ps1_txt)
        ast = sup.parse_ps1_ast(ps1)
        by_name = {p["name"].lower(): p for p in ast["params"]}
        self.assertEqual((by_name["user"]["default"] or "").strip("'\""), "root")
        self.assertEqual(str(by_name["port"]["default"]), "22")

    def test_T3_09_mock_install_stages_tmp_deploys_plugin_and_preserves_ro(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        ps1_txt = sup.require_file(ps1, "install_sxdrive.ps1")
        self.assertIn("/tmp", ps1_txt, "install_sxdrive.ps1 must stage via /tmp")
        with tempfile.TemporaryDirectory(prefix="nav2_t3_09_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", root_ro=True, scpfiles_ref=self.root / "scpfiles")
            dry = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-DryRun", "-MockRoot", str(mock)]
            )
            self.assertEqual(dry.returncode, 0, dry.stderr)
            self.assertRegex(dry.stdout + "\n" + dry.stderr, r"(?i)/tmp|stage")

            proc = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)])
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertTrue((mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "SXDriveG.manifest").is_file())
            self.assertTrue((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").is_file())
            mounts = sup.read_utf8_text(mock / "proc" / "mounts")
            self.assertRegex(mounts, r"(?m)^[^\n]* / [^\n]*\bro\b")

    def test_T3_10_mock_gateway_validates_private_vs_public_ip(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        ast = sup.parse_ps1_ast(ps1)
        gw_param = sup.discover_gateway_param(ast)
        with tempfile.TemporaryDirectory(prefix="nav2_t3_10_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", scpfiles_ref=self.root / "scpfiles")
            good_args = ["-TargetHost", "192.168.11.11", "-Action", "gateway", "-MockRoot", str(mock)]
            good_args.extend([f"-{gw_param}", "192.168.16.101"] if gw_param else ["192.168.16.101"])

            ok_proc = sup.run_ps1_script(ps1, good_args)
            self.assertEqual(ok_proc.returncode, 0, f"gateway valid IP failed: {ok_proc.stderr}\n{ok_proc.stdout}")
            gw_file = mock / "var" / "local" / "data" / "EntryNavApps" / "gateway-ip.txt"
            self.assertTrue(gw_file.is_file(), "gateway-ip.txt not created")
            self.assertEqual(gw_file.read_text(encoding="utf-8").strip(), "192.168.16.101")

            for bad_ip in ("8.8.8.8", "169.254.0.1", "169.254.255.1", "172.15.0.1", "172.32.0.1"):
                bad_args = ["-TargetHost", "192.168.11.11", "-Action", "gateway", "-MockRoot", str(mock)]
                bad_args.extend([f"-{gw_param}", bad_ip] if gw_param else [bad_ip])
                bad_proc = sup.run_ps1_script(ps1, bad_args)
                self.assertNotEqual(bad_proc.returncode, 0, f"gateway should reject invalid IP {bad_ip}")
                self.assertEqual(gw_file.read_text(encoding="utf-8").strip(), "192.168.16.101")

    def test_T3_11_mock_uninstall_preserves_sibling_enginecodes(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t3_11_") as td:
            mock = sup.create_mock_entryevo_rootfs(
                Path(td) / "mock", with_sibling_engine_codes=True, scpfiles_ref=self.root / "scpfiles"
            )
            p_inst = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)])
            self.assertEqual(p_inst.returncode, 0, p_inst.stderr)
            p_un = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "uninstall", "-MockRoot", str(mock)])
            self.assertEqual(p_un.returncode, 0, p_un.stderr)
            self.assertFalse((mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG").exists())
            self.assertFalse((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").exists())
            self.assertTrue(
                (mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes" / ".installed-by-entrynav-apps").is_file(),
                "Sibling EngineCodes was damaged during uninstall!",
            )
            self.assertTrue(
                (mock / "etc" / "firewall" / "entrynav-engine-codes.rules").is_file(),
                "Sibling EngineCodes firewall rules removed during uninstall!",
            )

    def test_T3_12_unit_tests_cover_sxdrive_and_installer_cleanly(self) -> None:
        unit_dir = self.root / "tests" / "unit"
        self.assertTrue(unit_dir.is_dir(), f"Missing tests/unit directory: {unit_dir}")
        combined = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in unit_dir.glob("*.py"))
        self.assertIn("sxdrive", combined.lower())
        self.assertTrue("install_sxdrive" in combined or "installer" in combined.lower())
        proc = subprocess.run(
            [sys.executable, "-m", "unittest", "discover", "-s", str(unit_dir), "-p", "test_*.py", "-v"],
            cwd=str(self.root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=60,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + "\n" + proc.stderr)
