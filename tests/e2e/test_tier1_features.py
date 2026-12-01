"""Tier 1 E2E Tests: Feature Coverage (50 tests: T1-F1-01 .. T1-F10-05)."""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

try:
    from . import e2e_support as sup
except ImportError:
    import e2e_support as sup


class _Tier1Base(unittest.TestCase):
    @property
    def root(self) -> Path:
        return sup.get_target_root()


class TestTier1F1RootFilesystem(_Tier1Base):
    def test_T1_F1_01_reports_exist_and_have_headings(self) -> None:
        readme = sup.require_file(self.root / "README.md", "README.md")
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md", "01_FILESYSTEM_AND_OS.md")
        self.assertTrue(sup.has_markdown_headings(readme, 2), "README.md lacks Markdown headings")
        self.assertTrue(sup.has_markdown_headings(doc01, 2), "01_FILESYSTEM_AND_OS.md lacks Markdown headings")

    def test_T1_F1_02_all_10_root_dirs_documented(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        scp = self.root / "scpfiles"
        missing = sup.check_root_dir_coverage(doc01, scp if scp.is_dir() else None)
        self.assertEqual(missing, [], f"Missing root directories in 01_FILESYSTEM_AND_OS.md: {missing}")

    def test_T1_F1_03_dereferenced_symlinks_and_runtime_absent_dirs(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        self.assertRegex(doc01, r"(?i)(?:dereferenc|symlink|символическ\w*\s+ссылк|разыменован)")
        for rdir in sup.EXPECTED_RUNTIME_ABSENT_DIRS:
            self.assertRegex(doc01, rf"(?:/|\b){rdir}\b", f"Missing runtime/absent dir /{rdir}")

    def test_T1_F1_04_empty_directories_documented(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        for empty_dir in ("navd", "navid", "xdrive", "pal"):
            self.assertIn(empty_dir, doc01, f"Missing empty dir documentation: {empty_dir}")

    def test_T1_F1_05_doc01_cited_scpfiles_paths_resolve(self) -> None:
        doc01_path = self.root / "docs" / "01_FILESYSTEM_AND_OS.md"
        sup.require_file(doc01_path)
        scp = self.root / "scpfiles"
        self.assertTrue(scp.is_dir(), f"scpfiles dir missing: {scp}")
        ok, errs, count = sup.audit_scpfiles_citations([doc01_path], scp)
        self.assertGreater(count, 0, "Expected >=1 positive scpfiles citation in 01_FILESYSTEM_AND_OS.md")
        self.assertTrue(ok, f"Broken citations in 01_FILESYSTEM_AND_OS.md: {errs}")


class TestTier1F2OsKernelBoot(_Tier1Base):
    def test_T1_F2_01_distro_and_kernel_version(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        self.assertIn("Alpine EntryEvo Sample Distro 1.5.1", doc01)
        self.assertIn("3.12.25-FR21.0", doc01)

    def test_T1_F2_02_soc_armhf_and_glibc(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        self.assertRegex(doc01, r"(?i)(?:DRA7|J6|Jacinto\s*6)")
        self.assertRegex(doc01, r"(?i)(?:armhf|armv7|ARM)")
        self.assertIn("2.15", doc01)
        self.assertRegex(doc01, r"(?i)glibc|eglibc|libc")

    def test_T1_F2_03_two_stage_init_sequence(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        self.assertIn("earlystarter", doc01)
        self.assertIn("systemd", doc01)
        self.assertRegex(doc01, r"(?i)(?:winston|bootwart-daemon)")

    def test_T1_F2_04_systemd_targets_and_paths(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        for unit in (
            "platform.target",
            "focussed.target",
            "unfocussed.target",
            "lazy.target",
            "multi-user.target",
            "navigation.path",
            "connectivity.path",
        ):
            self.assertIn(unit, doc01, f"Missing systemd unit: {unit}")

    def test_T1_F2_05_storage_and_mount_layout(self) -> None:
        doc01 = sup.require_file(self.root / "docs" / "01_FILESYSTEM_AND_OS.md")
        errs = sup.validate_report_f2(self.root)
        self.assertEqual(errs, [], f"F2 report validation failed: {errs}")


class TestTier1F3NetworkFirewallSsh(_Tier1Base):
    def test_T1_F3_01_net_init_vbr0_bridge(self) -> None:
        doc02 = sup.require_file(self.root / "docs" / "02_NETWORK_SSH_AND_SECURITY.md")
        for tok in ("net-init.sh", "vbr0", "192.168.11.11", "eth0", "icec0"):
            self.assertIn(tok, doc02, f"Missing network token {tok}")

    def test_T1_F3_02_vlans_73_77_80(self) -> None:
        doc02 = sup.require_file(self.root / "docs" / "02_NETWORK_SSH_AND_SECURITY.md")
        for vlan in ("73", "77", "80"):
            self.assertRegex(doc02, rf"(?i)(?:vbr0\.{vlan}|\bVLAN\s*{vlan}\b|\b{vlan}\b)")
        self.assertRegex(doc02, r"(?i)SOME/?IP")
        self.assertRegex(doc02, r"(?i)IPv6")
        self.assertRegex(doc02, r"(?i)SIP|RTP")

    def test_T1_F3_03_iptables_drop_and_firewall_dir(self) -> None:
        doc02 = sup.require_file(self.root / "docs" / "02_NETWORK_SSH_AND_SECURITY.md")
        self.assertIn("iptables.rules", doc02)
        self.assertIn("DROP", doc02)
        self.assertIn("iptables-firewall", doc02)
        self.assertIn("/etc/firewall", doc02)

    def test_T1_F3_04_shadow_odp_run_backdoor_gate(self) -> None:
        doc02 = sup.require_file(self.root / "docs" / "02_NETWORK_SSH_AND_SECURITY.md")
        for tok in ("shadow-odp", "/run/backdoor", "sshd.rules", "22"):
            self.assertIn(tok, doc02)

    def test_T1_F3_05_sshd_socket_config_and_sftp(self) -> None:
        errs = sup.validate_report_f3(self.root)
        self.assertEqual(errs, [], f"F3 report validation failed: {errs}")


class TestTier1F4IpcAndOptSubsystems(_Tier1Base):
    def test_T1_F4_01_core_ipc_and_dlt(self) -> None:
        doc03 = sup.require_file(self.root / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md")
        self.assertRegex(doc03, r"(?i)D-?Bus")
        self.assertRegex(doc03, r"(?i)SOME/?IP")
        self.assertRegex(doc03, r"(?i)vMOST")
        self.assertRegex(doc03, r"(?i)\bICEC\b|icecd")
        self.assertRegex(doc03, r"(?i)\bDLT\b|dlt-daemon|a15_dlt_manager")

    def test_T1_F4_02_persistency_and_browserd(self) -> None:
        doc03 = sup.require_file(self.root / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md")
        self.assertRegex(doc03, r"(?i)PersistencyManager|PersisMgr")
        self.assertIn("/Data/mnt-c", doc03)
        self.assertIn("/var/local/data/pcl", doc03)
        self.assertRegex(doc03, r"(?i)browserd")
        self.assertRegex(doc03, r"(?i)AppFS|NetFront")

    def test_T1_F4_03_opt_speech_ids_iba(self) -> None:
        doc03 = sup.require_file(self.root / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md")
        self.assertIn("speech", doc03)
        self.assertRegex(doc03, r"(?i)Nuance|NATP")
        self.assertIn(".ids", doc03)
        self.assertIn("iba_swe1.bigfile", doc03)

    def test_T1_F4_04_opt_all_8_dirs_documented(self) -> None:
        doc03 = sup.require_file(self.root / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md")
        scp = self.root / "scpfiles"
        missing = sup.check_opt_dir_coverage(doc03, scp if scp.is_dir() else None)
        self.assertEqual(missing, [], f"Missing /opt subdirectories in 03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md: {missing}")

    def test_T1_F4_05_data_and_var_local_data(self) -> None:
        errs = sup.validate_report_f4(self.root)
        self.assertEqual(errs, [], f"F4 report validation failed: {errs}")


class TestTier1F5HmiAndPlugins(_Tier1Base):
    def test_T1_F5_01_hmimain3d_stack_not_qt(self) -> None:
        doc04 = sup.require_file(self.root / "docs" / "04_HMI_AND_MENU_PLUGINS.md")
        self.assertIn("HmiMain3D", doc04)
        hits = sum(1 for t in ("C++", "OpenGL", "Lua", "Protobuf") if re.search(re.escape(t), doc04, re.IGNORECASE))
        self.assertGreaterEqual(hits, 3)

    def test_T1_F5_02_plugin_app_info_abi(self) -> None:
        doc04 = sup.require_file(self.root / "docs" / "04_HMI_AND_MENU_PLUGINS.md")
        for tok in ("pluginAppInfo", "apiVersion", "libAppFramework.A.so", "libCoreFramework.A.so"):
            self.assertIn(tok, doc04)
        self.assertRegex(doc04, r"create_app.*destroy_app|destroy_app.*create_app|create_app")

    def test_T1_F5_03_manifest_xml_and_zip_dbs(self) -> None:
        doc04 = sup.require_file(self.root / "docs" / "04_HMI_AND_MENU_PLUGINS.md")
        self.assertIn(".manifest", doc04)
        self.assertIn("Etch", doc04)
        self.assertIn("entryButton", doc04)
        self.assertRegex(doc04, r"(?i)\.zip|ZIP")

    def test_T1_F5_04_all_5_plugins_documented(self) -> None:
        doc04 = sup.require_file(self.root / "docs" / "04_HMI_AND_MENU_PLUGINS.md")
        for plug in sup.EXPECTED_PLUGINS:
            self.assertIn(plug, doc04, f"Missing plugin in 04_HMI_AND_MENU_PLUGINS.md: {plug}")

    def test_T1_F5_05_engine_codes_transport_and_sxdriveg_placeholder(self) -> None:
        errs = sup.validate_report_f5(self.root)
        self.assertEqual(errs, [], f"F5 report validation failed: {errs}")


class TestTier1F6R4GapAndDesign(_Tier1Base):
    def test_T1_F6_01_confirmed_diagnostic_transport(self) -> None:
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        for tok in ("vbr0", "6811", "DIAGADR10", "6801", "HSFZ", "UDS"):
            self.assertIn(tok, doc05)

    def test_T1_F6_02_sxdriveg_existing_ui_skeleton(self) -> None:
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        for tok in ("SXDriveG.manifest", "SXDriveG.xml", "libSXDriveG.so"):
            self.assertIn(tok, doc05)

    def test_T1_F6_03_explicit_missing_vtg_lmv_uds_gap(self) -> None:
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        self.assertRegex(doc05, r"\b(?:VTG|LMV)\b")
        self.assertRegex(
            doc05,
            r"(?i)(?:absent|missing|not\s+present|not\s+found|отсутств|не\s+найден|не\s+обнаружен|нет\s+.*команд)",
        )

    def test_T1_F6_04_m_car_cmdrivetwo2_inapplicable(self) -> None:
        doc05 = sup.require_file(self.root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md")
        self.assertIn("CM_DriveTwo2", doc05)

    def test_T1_F6_05_externalized_profile_and_safety_guard(self) -> None:
        errs = sup.validate_report_f6(self.root)
        self.assertEqual(errs, [], f"F6 report validation failed: {errs}")


class TestTier1F7PathAndCoverageAudit(_Tier1Base):
    def test_T1_F7_01_every_report_has_positive_scpfiles_citations(self) -> None:
        for rel in sup.REPORT_DOCS:
            p = self.root / rel
            txt = sup.require_file(p, rel)
            ext = sup.extract_scpfiles_citations(txt)
            self.assertGreater(len(ext.positive), 0, f"No positive scpfiles citations in {rel}")

    def test_T1_F7_02_all_cited_scpfiles_paths_exist(self) -> None:
        scp = self.root / "scpfiles"
        self.assertTrue(scp.is_dir(), f"Missing scpfiles dir: {scp}")
        report_paths = [self.root / rel for rel in sup.ALL_REPORT_FILES]
        for p in report_paths:
            sup.require_file(p)
        ok, errs, total = sup.audit_scpfiles_citations(report_paths, scp)
        self.assertGreater(total, 0)
        self.assertTrue(ok, f"Broken scpfiles citations: {errs}")

    def test_T1_F7_03_10_of_10_root_dirs_covered(self) -> None:
        scp = self.root / "scpfiles"
        combined = "\n".join(sup.require_file(self.root / rel, rel) for rel in sup.ALL_REPORT_FILES)
        missing = sup.check_root_dir_coverage(combined, scp if scp.is_dir() else None)
        self.assertEqual(missing, [], f"Root dirs missing across reports: {missing}")

    def test_T1_F7_04_8_of_8_opt_dirs_covered(self) -> None:
        scp = self.root / "scpfiles"
        combined = "\n".join(sup.require_file(self.root / rel, rel) for rel in sup.ALL_REPORT_FILES)
        missing = sup.check_opt_dir_coverage(combined, scp if scp.is_dir() else None)
        self.assertEqual(missing, [], f"/opt dirs missing across reports: {missing}")

    def test_T1_F7_05_checklist_doc06_valid_and_complete(self) -> None:
        errs = sup.validate_report_f7(self.root)
        self.assertEqual(errs, [], f"F7 audit failed: {errs}")


class TestTier1F8SxdrivePluginScaffold(_Tier1Base):
    def test_T1_F8_01_manifest_and_xml_valid(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        errs = sup.validate_sxdrive_manifest_and_xml(sx)
        self.assertEqual(errs, [], f"Manifest/XML errors: {errs}")

    def test_T1_F8_02_plugin_json_version_and_frameworks_md5(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        errs = sup.validate_sxdrive_json_and_frameworks(sx, self.root / "scpfiles")
        self.assertEqual(errs, [], f"plugin.json/VERSION/frameworks.md5 errors: {errs}")

    def test_T1_F8_03_firewall_rules_valid(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        errs = sup.validate_sxdrive_firewall_rules(sx)
        self.assertEqual(errs, [], f"Firewall rules errors: {errs}")

    def test_T1_F8_04_md5sums_and_setup_sh_valid(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        errs = sup.validate_sxdrive_md5sums(sx)
        self.assertEqual(errs, [], f"MD5SUMS errors: {errs}")
        setup_sh = sup.find_single(sx, "setup.sh")
        self.assertIsNotNone(setup_sh, "Missing setup.sh under sxdrive/")
        ok, msg = sup.check_sh_syntax(setup_sh)
        self.assertTrue(ok, msg)
        sh_text = sup.read_utf8_text(setup_sh)
        for cmd in ("check", "install", "status", "gateway", "tidy", "uninstall"):
            self.assertIn(cmd, sh_text, f"setup.sh missing command handler: {cmd}")

    def test_T1_F8_05_cpp_plugin_abi_and_unconfigured_guard(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        errs = sup.scan_no_invented_uds_commands(sx)
        self.assertEqual(errs, [], f"C++ ABI/guard errors: {errs}")


class TestTier1F9WindowsInstaller(_Tier1Base):
    def test_T1_F9_01_installer_files_and_ps1_ast(self) -> None:
        inst = self.root / "installer"
        ps1 = inst / "install_sxdrive.ps1"
        cmd = inst / "install_sxdrive.cmd"
        readme = inst / "README_INSTALL.md"
        sup.require_file(ps1, "install_sxdrive.ps1")
        sup.require_file(cmd, "install_sxdrive.cmd")
        sup.require_file(readme, "README_INSTALL.md")
        ast = sup.parse_ps1_ast(ps1)
        self.assertEqual(ast["errors"], [], f"PowerShell syntax errors: {ast['errors']}")

    def test_T1_F9_02_ps1_parameter_contract(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        ast = sup.parse_ps1_ast(ps1)
        self.assertEqual(ast["errors"], [])
        by_name = {p["name"].lower(): p for p in ast["params"]}
        for req in ("targethost", "user", "port", "action", "keypath", "dryrun", "mockroot"):
            self.assertIn(req, by_name, f"Missing parameter -{req} in install_sxdrive.ps1")
        user_def = (by_name["user"].get("default") or "").strip("'\"")
        self.assertEqual(user_def, "root", f"Expected User default 'root', got {user_def!r}")
        port_def = str(by_name["port"].get("default") or "").strip()
        self.assertEqual(port_def, "22", f"Expected Port default 22, got {port_def!r}")
        actions = {v.lower() for v in by_name["action"].get("validateSet", [])}
        self.assertTrue(
            {"check", "install", "uninstall", "status", "gateway"}.issubset(actions),
            f"Incomplete Action ValidateSet: {actions}",
        )

    def test_T1_F9_03_dry_run_check_prints_plan_zero_writes(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t1_f9_03_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", scpfiles_ref=self.root / "scpfiles")
            before = sup.snapshot_tree(mock)
            proc = sup.run_ps1_script(
                ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "check", "-DryRun", "-MockRoot", str(mock)],
            )
            after = sup.snapshot_tree(mock)
            self.assertEqual(proc.returncode, 0, f"-DryRun failed: {proc.stderr}\n{proc.stdout}")
            self.assertEqual(before, after, "-DryRun modified MockRoot!")
            combined = proc.stdout + "\n" + proc.stderr
            self.assertRegex(combined, r"(?i)backdoor|22|tmp|setup\.sh|check")

    def test_T1_F9_04_mock_install_deploys_plugin_and_rules(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        ps1_txt = sup.require_file(ps1, "install_sxdrive.ps1")
        # Verify /tmp staging is used (not executing binaries from /var/local) via DryRun + script inspection
        self.assertIn("/tmp", ps1_txt, "install_sxdrive.ps1 must stage archive via /tmp")
        setup_sh = sup.find_single(self.root / "sxdrive", "setup.sh")
        if setup_sh is not None:
            self.assertNotRegex(
                sup.read_utf8_text(setup_sh),
                r"(?m)^[^#\n]*/var/local/[^\s]*(?:\.so|worker|bin)",
                "setup.sh must not execute binaries from /var/local",
            )
        with tempfile.TemporaryDirectory(prefix="nav2_t1_f9_04_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", scpfiles_ref=self.root / "scpfiles")
            dry = sup.run_ps1_script(
                ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-DryRun", "-MockRoot", str(mock)],
            )
            self.assertEqual(dry.returncode, 0, f"-DryRun install failed: {dry.stderr}\n{dry.stdout}")
            self.assertRegex(dry.stdout + "\n" + dry.stderr, r"(?i)/tmp|stage")

            proc = sup.run_ps1_script(
                ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)],
            )
            self.assertEqual(proc.returncode, 0, f"Mock install failed: {proc.stderr}\n{proc.stdout}")
            plug_dst = mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
            self.assertTrue((plug_dst / "SXDriveG.manifest").is_file(), "SXDriveG.manifest not deployed")
            self.assertTrue((plug_dst / "SXDriveG.xml").is_file(), "SXDriveG.xml not deployed")
            self.assertTrue(
                (mock / "etc" / "firewall" / "entrynav-sxdrive.rules").is_file(),
                "entrynav-sxdrive.rules not deployed",
            )
            var_local_bins = [
                p for p in (mock / "var" / "local").rglob("*")
                if p.is_file() and (p.suffix in (".so", ".sh") or p.name in ("sxdrive-worker", "ena-gateway"))
            ]
            self.assertEqual(var_local_bins, [], f"Executable artifacts placed under noexec /var/local: {var_local_bins}")

    def test_T1_F9_05_mock_status_and_uninstall(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t1_f9_05_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", scpfiles_ref=self.root / "scpfiles")
            inst = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)])
            self.assertEqual(inst.returncode, 0, inst.stderr)
            st = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "status", "-MockRoot", str(mock)])
            self.assertEqual(st.returncode, 0, st.stderr)
            un = sup.run_ps1_script(ps1, ["-TargetHost", "192.168.11.11", "-Action", "uninstall", "-MockRoot", str(mock)])
            self.assertEqual(un.returncode, 0, un.stderr)
            self.assertFalse((mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG").exists())
            self.assertFalse((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").exists())


class TestTier1F10StaticAndUnitTests(_Tier1Base):
    def test_T1_F10_01_unit_tests_dir_discoverable(self) -> None:
        unit_dir = self.root / "tests" / "unit"
        self.assertTrue(unit_dir.is_dir(), f"Missing tests/unit directory: {unit_dir}")
        test_files = sorted(unit_dir.glob("test_*.py"))
        self.assertGreater(len(test_files), 0, "No test_*.py files in tests/unit/")

    def test_T1_F10_02_unit_suite_passes(self) -> None:
        unit_dir = self.root / "tests" / "unit"
        self.assertTrue(unit_dir.is_dir(), f"Missing tests/unit directory: {unit_dir}")
        proc = subprocess.run(
            [sys.executable, "-m", "unittest", "discover", "-s", str(unit_dir), "-p", "test_*.py", "-v"],
            cwd=str(self.root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=60,
        )
        self.assertEqual(proc.returncode, 0, f"Unit tests failed:\n{proc.stdout}\n{proc.stderr}")
        self.assertRegex(proc.stderr + proc.stdout, r"Ran\s+[1-9]\d*\s+test")

    def test_T1_F10_03_all_installer_ps1_parse_cleanly(self) -> None:
        inst = self.root / "installer"
        ps1s = sorted(inst.glob("*.ps1")) if inst.is_dir() else []
        self.assertGreater(len(ps1s), 0, f"No .ps1 files under {inst}")
        for ps1 in ps1s:
            ast = sup.parse_ps1_ast(ps1)
            self.assertEqual(ast["errors"], [], f"AST errors in {ps1.name}: {ast['errors']}")

    def test_T1_F10_04_setup_sh_syntax_passes(self) -> None:
        sx = self.root / "sxdrive"
        setup_sh = sup.find_single(sx, "setup.sh") if sx.is_dir() else None
        self.assertIsNotNone(setup_sh, "Missing setup.sh under sxdrive/")
        ok, msg = sup.check_sh_syntax(setup_sh)
        self.assertTrue(ok, msg)

    def test_T1_F10_05_cpp_syntax_and_zips_pass(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        ok, msg = sup.check_cpp_syntax(sx)
        self.assertTrue(ok, msg)
        zip_errs = sup.validate_sxdrive_zips(sx)
        self.assertEqual(zip_errs, [], f"ZIP validation errors: {zip_errs}")
