"""Tier 2 E2E Tests: Boundary, Corner & Negative Cases (50 tests: T2-F1-01 .. T2-F10-05)."""

from __future__ import annotations

import json
import shutil
import socket
import tempfile
import unittest
from pathlib import Path

try:
    from . import e2e_support as sup
except ImportError:
    import e2e_support as sup


class _Tier2Base(unittest.TestCase):
    @property
    def root(self) -> Path:
        return sup.get_target_root()

    def _clone_docs_and_scpfiles(self, dst: Path) -> Path:
        """Copies target reports and references/clones minimal scpfiles link/tree for isolated mutation testing."""
        dst.mkdir(parents=True, exist_ok=True)
        for rel in sup.ALL_REPORT_FILES:
            src = self.root / rel
            sup.require_file(src, rel)
            out = dst / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, out)
        scp_src = self.root / "scpfiles"
        if not scp_src.is_dir():
            self.fail(f"Missing scpfiles directory: {scp_src}")
        # Create directory junction or copy lightweight scpfiles reference?
        # Copying only top-level + opt dirs is fast when mutating reports, OR validate against live scpfiles via symlink/junction.
        # On Windows, directory junction via mklink /J avoids copying 100s of MB of scpfiles!
        scp_dst = dst / "scpfiles"
        if not scp_dst.exists():
            import subprocess
            proc = subprocess.run(
                ["cmd", "/c", "mklink", "/J", str(scp_dst), str(scp_src)],
                capture_output=True,
                text=True,
                timeout=15,
            )
            if proc.returncode != 0:
                shutil.copytree(scp_src, scp_dst)
        return dst


class TestTier2F1RootFilesystemBoundaries(_Tier2Base):
    def test_T2_F1_01_rejects_fabricated_topdir_citation(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f1_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01) + "\n- `scpfiles/nonexistent_topdir/file.txt` verified.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f1(ws)
            self.assertTrue(any("nonexistent_topdir" in e for e in errs), f"Expected failure for fabricated dir, got {errs}")

    def test_T2_F1_02_rejects_omitted_mandatory_root_dir(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f1_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            mutated = sup.read_utf8_text(doc01).replace("Data", "REDACTED_ROOT").replace("sbin", "REDACTED_SBIN")
            doc01.write_text(mutated, encoding="utf-8")
            errs = sup.validate_report_f1(ws)
            self.assertTrue(any("omits root directories" in e for e in errs), f"Expected missing root dir error, got {errs}")

    def test_T2_F1_03_rejects_empty_doc01(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f1_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            (ws / "docs" / "01_FILESYSTEM_AND_OS.md").write_text("", encoding="utf-8")
            errs = sup.validate_report_f1(ws)
            self.assertTrue(any("empty" in e.lower() for e in errs), f"Expected empty doc01 error, got {errs}")

    def test_T2_F1_04_rejects_false_runtime_proc_in_scpfiles(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f1_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01) + "\n- Captured live `scpfiles/proc/1/maps`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f1(ws)
            self.assertTrue(any("proc/1/maps" in e for e in errs), f"Expected proc/1/maps rejection, got {errs}")

    def test_T2_F1_05_rejects_truncated_headingless_report(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f1_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            (ws / "docs" / "01_FILESYSTEM_AND_OS.md").write_text("plain text with no headings", encoding="utf-8")
            errs = sup.validate_report_f1(ws)
            self.assertTrue(any("heading" in e.lower() for e in errs), f"Expected heading error, got {errs}")


class TestTier2F2OsKernelBootBoundaries(_Tier2Base):
    def test_T2_F2_01_rejects_wrong_distro_string(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f2_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01).replace("Alpine EntryEvo Sample Distro 1.5.1", "Ubuntu 22.04 LTS"),
                encoding="utf-8",
            )
            errs = sup.validate_report_f2(ws)
            self.assertTrue(any("Alpine EntryEvo Sample Distro 1.5.1" in e for e in errs), errs)

    def test_T2_F2_02_rejects_wrong_kernel_version(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f2_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(sup.read_utf8_text(doc01).replace("3.12.25-FR21.0", "5.15.0"), encoding="utf-8")
            errs = sup.validate_report_f2(ws)
            self.assertTrue(any("3.12.25-FR21.0" in e for e in errs), errs)

    def test_T2_F2_03_rejects_omitted_earlystarter_or_systemd(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f2_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(sup.read_utf8_text(doc01).replace("earlystarter", "init_placeholder"), encoding="utf-8")
            errs = sup.validate_report_f2(ws)
            self.assertTrue(any("earlystarter" in e for e in errs), errs)

    def test_T2_F2_04_rejects_rw_rootfs_claim(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f2_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01) + "\nrootfs / auto rw 1 0\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f2(ws)
            self.assertTrue(any("mounted rw" in e for e in errs), errs)

    def test_T2_F2_05_rejects_fabricated_kernel_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f2_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01) + "\nKernel image: `scpfiles/boot/vmlinuz-fake`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f2(ws)
            self.assertTrue(any("vmlinuz-fake" in e for e in errs), errs)


class TestTier2F3NetworkSshBoundaries(_Tier2Base):
    def test_T2_F3_01_rejects_omitted_vbr0(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f3_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(sup.read_utf8_text(doc02).replace("192.168.11.11", "192.168.1.1"), encoding="utf-8")
            errs = sup.validate_report_f3(ws)
            self.assertTrue(any("192.168.11.11" in e for e in errs), errs)

    def test_T2_F3_02_rejects_missing_vlan_80(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f3_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(sup.read_utf8_text(doc02).replace("80", "89"), encoding="utf-8")
            errs = sup.validate_report_f3(ws)
            self.assertTrue(any("VLAN 80" in e for e in errs), errs)

    def test_T2_F3_03_rejects_omitted_run_backdoor_gate(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f3_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(
                sup.read_utf8_text(doc02).replace("/run/backdoor", "/run/removed"),
                encoding="utf-8",
            )
            errs = sup.validate_report_f3(ws)
            self.assertTrue(any("backdoor" in e for e in errs), errs)

    def test_T2_F3_04_rejects_fabricated_firewall_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f3_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(
                sup.read_utf8_text(doc02) + "\nRule file: `scpfiles/etc/firewall/fake-ssh.rules`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f3(ws)
            self.assertTrue(any("fake-ssh.rules" in e for e in errs), errs)

    def test_T2_F3_05_rejects_contradictory_permit_root_login_no(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f3_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(
                sup.read_utf8_text(doc02).replace("PermitRootLogin yes", "PermitRootLogin no"),
                encoding="utf-8",
            )
            errs = sup.validate_report_f3(ws)
            self.assertTrue(any("PermitRootLogin" in e for e in errs), errs)


class TestTier2F4IpcOptBoundaries(_Tier2Base):
    def test_T2_F4_01_rejects_omitted_hidden_opt_dot_dirs(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f4_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(
                sup.read_utf8_text(doc03).replace(".ids", "dot_removed").replace(".entrynav-boostdeck.old", "old_removed"),
                encoding="utf-8",
            )
            errs = sup.validate_report_f4(ws)
            self.assertTrue(any(".ids" in e for e in errs), errs)

    def test_T2_F4_02_rejects_omitted_empty_opt_navd_navid(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f4_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(sup.read_utf8_text(doc03).replace("navd", "n_rm").replace("navid", "ni_rm"), encoding="utf-8")
            errs = sup.validate_report_f4(ws)
            self.assertTrue(any("navd" in e for e in errs), errs)

    def test_T2_F4_03_rejects_omitted_ipc_subsystem(self) -> None:
        import re
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f4_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(
                re.sub(r"vmost\w*", "vNONE", sup.read_utf8_text(doc03), flags=re.IGNORECASE),
                encoding="utf-8",
            )
            errs = sup.validate_report_f4(ws)
            self.assertTrue(any("vMOST" in e for e in errs), errs)

    def test_T2_F4_04_rejects_fabricated_opt_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f4_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(
                sup.read_utf8_text(doc03) + "\nBinary: `scpfiles/opt/speech/nonexistent.bin`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f4(ws)
            self.assertTrue(any("nonexistent.bin" in e for e in errs), errs)

    def test_T2_F4_05_rejects_omitted_persistency_or_browserd(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f4_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(sup.read_utf8_text(doc03).replace("browserd", "b_rm"), encoding="utf-8")
            errs = sup.validate_report_f4(ws)
            self.assertTrue(any("browserd" in e for e in errs), errs)


class TestTier2F5HmiPluginBoundaries(_Tier2Base):
    def test_T2_F5_01_rejects_unnegated_qt_qml_claim(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f5_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc04 = ws / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
            doc04.write_text(sup.read_utf8_text(doc04) + "\nHmiMain3D is built using Qt/QML widgets.\n", encoding="utf-8")
            errs = sup.validate_report_f5(ws)
            self.assertTrue(any("Qt/QML" in e for e in errs), errs)

    def test_T2_F5_02_rejects_omitted_sxdriveg_or_enginecodes(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f5_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc04 = ws / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
            doc04.write_text(sup.read_utf8_text(doc04).replace("EngineCodes", "PlugX"), encoding="utf-8")
            errs = sup.validate_report_f5(ws)
            self.assertTrue(any("EngineCodes" in e for e in errs), errs)

    def test_T2_F5_03_rejects_claiming_placeholder_is_working_armhf(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f5_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc04 = ws / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
            doc04.write_text(
                sup.read_utf8_text(doc04) + "\nlibSXDriveG.so is a working ARMhf ELF plugin.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f5(ws)
            self.assertTrue(any("working ARMhf" in e for e in errs), errs)

    def test_T2_F5_04_rejects_omitted_plugin_app_info_abi(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f5_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc04 = ws / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
            doc04.write_text(sup.read_utf8_text(doc04).replace("pluginAppInfo", "abiRemoved"), encoding="utf-8")
            errs = sup.validate_report_f5(ws)
            self.assertTrue(any("pluginAppInfo" in e for e in errs), errs)

    def test_T2_F5_05_rejects_fabricated_plugin_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f5_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc04 = ws / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
            doc04.write_text(
                sup.read_utf8_text(doc04) + "\nPlugin: `scpfiles/opt/hmi/data/ro/Plugins/FakePlugin`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f5(ws)
            self.assertTrue(any("FakePlugin" in e for e in errs), errs)


class TestTier2F6R4GapBoundaries(_Tier2Base):
    def test_T2_F6_01_rejects_fabricated_confirmed_uds_payload(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f6_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc05 = ws / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
            doc05.write_text(
                sup.read_utf8_text(doc05) + "\nConfirmed found in scpfiles: VTG 0x18 RoutineControl 31 01 FF 00.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f6(ws)
            self.assertTrue(any("unverified" in e.lower() for e in errs), errs)

    def test_T2_F6_02_rejects_omitted_gap_disclosure(self) -> None:
        import re
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f6_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc05 = ws / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
            txt = sup.read_utf8_text(doc05)
            txt = re.sub(
                r"(?i)(?:absent|missing|not\s+present|not\s+found|отсутств\w*|не\s+найден\w*|не\s+обнаружен\w*|нет\b[^.\n]{0,80}команд\w*)",
                "present",
                txt,
            )
            doc05.write_text(txt, encoding="utf-8")
            errs = sup.validate_report_f6(ws)
            self.assertTrue(any("absent in scpfiles" in e for e in errs), errs)

    def test_T2_F6_03_rejects_recommending_m_car_cmdrivetwo2(self) -> None:
        import re
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f6_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc05 = ws / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
            txt = re.sub(
                r"(?i)(?:inapplicab\w*|not\s+applicab\w*|cannot\s+be\s+used|неприменим\w*|не\s+применим\w*|не\s+могут\s+использоваться)",
                "supported",
                sup.read_utf8_text(doc05),
            )
            doc05.write_text(txt + "\nUse CM_DriveTwo2 directly on G-series EntryEvo.\n", encoding="utf-8")
            errs = sup.validate_report_f6(ws)
            self.assertTrue(any("CM_DriveTwo2" in e for e in errs), errs)

    def test_T2_F6_04_rejects_omitted_confirmed_6801_6811_transport(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f6_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc05 = ws / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
            doc05.write_text(sup.read_utf8_text(doc05).replace("6801", "9999"), encoding="utf-8")
            errs = sup.validate_report_f6(ws)
            self.assertTrue(any("6801" in e for e in errs), errs)

    def test_T2_F6_05_rejects_omitted_safety_guard_design(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f6_05_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc05 = ws / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
            doc05.write_text(
                sup.read_utf8_text(doc05).replace("UNCONFIGURED_ECU_PROFILE", "REMOVED_GUARD"),
                encoding="utf-8",
            )
            errs = sup.validate_report_f6(ws)
            self.assertTrue(any("UNCONFIGURED_ECU_PROFILE" in e for e in errs), errs)


class TestTier2F7PathAuditBoundaries(_Tier2Base):
    def test_T2_F7_01_rejects_nonexistent_scpfiles_path_in_report(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f7_01_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc02 = ws / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
            doc02.write_text(
                sup.read_utf8_text(doc02) + "\nConfig: `scpfiles/etc/nonexistent_cfg.conf`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f7(ws)
            self.assertTrue(any("nonexistent_cfg.conf" in e for e in errs), errs)

    def test_T2_F7_02_rejects_path_traversal_escaping_scpfiles(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f7_02_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc01 = ws / "docs" / "01_FILESYSTEM_AND_OS.md"
            doc01.write_text(
                sup.read_utf8_text(doc01) + "\nFile: `scpfiles/../../Windows/win.ini`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f7(ws)
            self.assertTrue(any("traversal" in e.lower() for e in errs), errs)

    def test_T2_F7_03_rejects_nonexistent_nested_file_under_valid_dir(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f7_03_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc03 = ws / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
            doc03.write_text(
                sup.read_utf8_text(doc03) + "\nRef: `scpfiles/opt/hmi/missing_child_file.txt`.\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f7(ws)
            self.assertTrue(any("missing_child_file.txt" in e for e in errs), errs)

    def test_T2_F7_04_rejects_unchecked_or_omitted_checklist_items(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f7_04_") as td:
            ws = self._clone_docs_and_scpfiles(Path(td))
            doc06 = ws / "docs" / "06_PATH_VERIFICATION_CHECKLIST.md"
            doc06.write_text(
                sup.read_utf8_text(doc06) + "\n- [ ] Unresolved missing item\n",
                encoding="utf-8",
            )
            errs = sup.validate_report_f7(ws)
            self.assertTrue(any("unchecked" in e.lower() for e in errs), errs)

    def test_T2_F7_05_catches_undocumented_extra_opt_dir(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f7_05_") as td:
            ws = Path(td) / "ws"
            sup.build_golden_workspace(ws)
            (ws / "scpfiles" / "opt" / "undocumented_extra_subsys").mkdir(parents=True)
            errs = sup.validate_report_f7(ws)
            self.assertTrue(any("undocumented_extra_subsys" in e for e in errs), errs)


class TestTier2F8SxdriveGuardBoundaries(_Tier2Base):
    def test_T2_F8_01_worker_refuses_absent_and_incomplete_profile(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f8_01_") as td:
            exe = Path(td) / "sxdrive_worker.exe"
            ok, msg = sup.compile_worker_binary(sx, exe)
            self.assertTrue(ok, msg)

            # (a) Absent profile
            absent = Path(td) / "missing-profile.conf"
            p_abs = sup.run_worker_with_profile(exe, absent)
            self.assertNotEqual(p_abs.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p_abs.stdout + p_abs.stderr)

            # (b) Incomplete profile (ECU address only, no UDS disable payload)
            inc = Path(td) / "incomplete-profile.conf"
            inc.write_text(
                "PROFILE_ENABLED=1\nECU_ADDRESS=0x00\nTARGET_ECU=0x00\nECU_TARGET_ADDR=12\n",
                encoding="utf-8",
            )
            p_inc = sup.run_worker_with_profile(exe, inc)
            self.assertNotEqual(p_inc.returncode, 0)
            self.assertIn("UNCONFIGURED_ECU_PROFILE", p_inc.stdout + p_inc.stderr)

    def test_T2_F8_02_rejects_hardcoded_unverified_uds_in_cpp_copy(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f8_02_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            cpps = sup.discover_cpp_files(sx_copy)
            self.assertGreater(len(cpps), 0)
            cpps[0].write_text(
                cpps[0].read_text(encoding="utf-8") + "\nstatic const uint8_t kBad[] = {0x31, 0x01, 0xFF};\n",
                encoding="utf-8",
            )
            errs = sup.scan_no_invented_uds_commands(sx_copy)
            self.assertTrue(any("0x31" in e for e in errs), errs)

    def test_T2_F8_03_rejects_corrupted_md5sums_or_missing_frameworks(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f8_03_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            md5_files = sorted(sx_copy.rglob("MD5SUMS"))
            self.assertGreater(len(md5_files), 0, "Missing MD5SUMS")
            for md5p in md5_files:
                md5p.write_text("00000000000000000000000000000000  VERSION\n", encoding="utf-8")
            errs = sup.validate_sxdrive_md5sums(sx_copy)
            self.assertTrue(any("MD5 mismatch" in e or "target missing" in e for e in errs), errs)

            for fw in sorted(sx_copy.rglob("frameworks.md5")):
                fw.unlink()
            fw_errs = sup.validate_sxdrive_json_and_frameworks(sx_copy)
            self.assertTrue(any("frameworks.md5" in e for e in fw_errs), fw_errs)

    def test_T2_F8_04_rejects_malformed_xml_and_bad_plugin_json(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f8_04_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            mans = sorted(sx_copy.rglob("SXDriveG.manifest"))
            self.assertGreater(len(mans), 0, "Missing SXDriveG.manifest")
            for man in mans:
                man.write_text("<plugin><broken", encoding="utf-8")
            xml_errs = sup.validate_sxdrive_manifest_and_xml(sx_copy)
            self.assertTrue(any("invalid XML" in e for e in xml_errs), xml_errs)

            pjs = sorted(sx_copy.rglob("plugin.json"))
            self.assertGreater(len(pjs), 0, "Missing plugin.json")
            for pj in pjs:
                pj.write_text(json.dumps({"schema": 99, "id": "sxdrive"}), encoding="utf-8")
            j_errs = sup.validate_sxdrive_json_and_frameworks(sx_copy)
            self.assertTrue(any("schema must be 1" in e for e in j_errs), j_errs)

    def test_T2_F8_05_rejects_bad_firewall_rules_marker_and_public_ip(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f8_05_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            rules_files = sorted(sx_copy.rglob("entrynav-sxdrive.rules"))
            self.assertGreater(len(rules_files), 0, "Missing entrynav-sxdrive.rules")
            for rules in rules_files:
                rules.write_text("# Wrong marker\n", encoding="utf-8")
            r_errs = sup.validate_sxdrive_firewall_rules(sx_copy)
            self.assertTrue(any("# EntryNav-Apps" in e for e in r_errs), r_errs)

        # Boundary IP checks per EntryNavApps gateway spec
        for bad_ip in ("8.8.8.8", "169.254.0.1", "169.254.255.1", "172.15.0.1", "172.32.0.1", "999.1.1.1"):
            self.assertFalse(sup.valid_entryevo_gateway_ip(bad_ip), f"Should reject {bad_ip}")
        for good_ip in ("169.254.1.10", "192.168.16.101", "10.0.0.2", "172.16.0.5"):
            self.assertTrue(sup.valid_entryevo_gateway_ip(good_ip), f"Should accept {good_ip}")


class TestTier2F9InstallerBoundaries(_Tier2Base):
    def test_T2_F9_01_unreachable_closed_port_fails_cleanly(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        # Bind and close an ephemeral port so connect fails immediately with ECONNREFUSED
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            s.bind(("127.0.0.1", 0))
            closed_port = s.getsockname()[1]
        proc = sup.run_ps1_script(
            ps1,
            ["-TargetHost", "127.0.0.1", "-Port", str(closed_port), "-Action", "check"],
            timeout=15,
        )
        self.assertNotEqual(proc.returncode, 0, "Expected non-zero exit against closed port")

    def test_T2_F9_02_missing_run_backdoor_fails_preflight(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f9_02_") as td:
            mock = sup.create_mock_entryevo_rootfs(
                Path(td) / "mock", with_backdoor=False, scpfiles_ref=self.root / "scpfiles"
            )
            before = sup.snapshot_tree(mock)
            proc = sup.run_ps1_script(
                ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock)],
            )
            after = sup.snapshot_tree(mock)
            self.assertNotEqual(proc.returncode, 0, "Expected preflight failure without /run/backdoor")
            self.assertEqual(before, after, "Failed preflight mutated MockRoot")

    def test_T2_F9_03_rw_rootfs_or_foreign_plugin_fails_preflight(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f9_03_") as td:
            mock_rw = sup.create_mock_entryevo_rootfs(
                Path(td) / "mock_rw", root_ro=False, scpfiles_ref=self.root / "scpfiles"
            )
            proc_rw = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock_rw)]
            )
            self.assertNotEqual(proc_rw.returncode, 0, "Expected preflight failure on rw rootfs")

            mock_foreign = sup.create_mock_entryevo_rootfs(
                Path(td) / "mock_foreign", foreign_sxdrive=True, scpfiles_ref=self.root / "scpfiles"
            )
            proc_for = sup.run_ps1_script(
                ps1, ["-TargetHost", "192.168.11.11", "-Action", "install", "-MockRoot", str(mock_foreign)]
            )
            self.assertNotEqual(proc_for.returncode, 0, "Expected preflight failure on foreign SXDriveG")

    def test_T2_F9_04_invalid_action_rejected_by_validateset(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        proc = sup.run_ps1_script(
            ps1, ["-TargetHost", "192.168.11.11", "-Action", "bogus_action", "-DryRun"]
        )
        self.assertNotEqual(proc.returncode, 0, "Expected ValidateSet rejection for bogus_action")

    def test_T2_F9_05_dry_run_install_leaves_mockroot_byte_unchanged(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f9_05_") as td:
            mock = sup.create_mock_entryevo_rootfs(Path(td) / "mock", scpfiles_ref=self.root / "scpfiles")
            before = sup.snapshot_tree(mock)
            proc = sup.run_ps1_script(
                ps1,
                ["-TargetHost", "192.168.11.11", "-Action", "install", "-DryRun", "-MockRoot", str(mock)],
            )
            after = sup.snapshot_tree(mock)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertEqual(before, after, "-DryRun mutated MockRoot!")


class TestTier2F10StaticToolchainBoundaries(_Tier2Base):
    def test_T2_F10_01_ps1_ast_catches_injected_syntax_error(self) -> None:
        ps1 = self.root / "installer" / "install_sxdrive.ps1"
        sup.require_file(ps1)
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f10_01_") as td:
            bad_ps1 = Path(td) / "broken.ps1"
            bad_ps1.write_text(sup.read_utf8_text(ps1) + "\nfunction Broken { if ($true) {\n", encoding="utf-8")
            ast = sup.parse_ps1_ast(bad_ps1)
            self.assertGreater(len(ast["errors"]), 0, "PS1 AST parser failed to catch syntax error")

    def test_T2_F10_02_sh_n_catches_injected_shell_syntax_error(self) -> None:
        sx = self.root / "sxdrive"
        setup_sh = sup.find_single(sx, "setup.sh") if sx.is_dir() else None
        self.assertIsNotNone(setup_sh, "Missing setup.sh")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f10_02_") as td:
            bad_sh = Path(td) / "broken_setup.sh"
            bad_sh.write_bytes(setup_sh.read_bytes() + b'\nif [ -z "unclosed\n')
            ok, _ = sup.check_sh_syntax(bad_sh)
            self.assertFalse(ok, "sh -n failed to catch unclosed if/quote")

    def test_T2_F10_03_gpp_catches_injected_cpp_syntax_error(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f10_03_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            cpps = sup.discover_cpp_files(sx_copy)
            self.assertGreater(len(cpps), 0)
            cpps[0].write_text(cpps[0].read_text(encoding="utf-8") + "\nint broken_syntax( { ;\n", encoding="utf-8")
            ok, _ = sup.check_cpp_syntax(sx_copy)
            self.assertFalse(ok, "g++ -fsyntax-only failed to catch C++ syntax error")

    def test_T2_F10_04_zip_validator_catches_truncated_zip(self) -> None:
        sx = self.root / "sxdrive"
        self.assertTrue(sx.is_dir(), f"Missing sxdrive directory: {sx}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f10_04_") as td:
            sx_copy = Path(td) / "sxdrive"
            shutil.copytree(sx, sx_copy)
            img_zips = sorted(sx_copy.rglob("SXDriveG_ALL_Images.zip"))
            self.assertGreater(len(img_zips), 0, "Missing SXDriveG_ALL_Images.zip")
            for img_zip in img_zips:
                img_zip.write_bytes(b"PK\x03\x04TRUNCATED")
            errs = sup.validate_sxdrive_zips(sx_copy)
            self.assertGreater(len(errs), 0, "ZIP validator failed to catch corrupted ZIP")

    def test_T2_F10_05_missing_unit_tests_detected(self) -> None:
        import subprocess, sys
        unit_dir = self.root / "tests" / "unit"
        self.assertTrue(unit_dir.is_dir(), f"Missing tests/unit directory: {unit_dir}")
        with tempfile.TemporaryDirectory(prefix="nav2_t2_f10_05_") as td:
            empty_unit = Path(td) / "unit"
            empty_unit.mkdir(parents=True)
            proc = subprocess.run(
                [sys.executable, "-m", "unittest", "discover", "-s", str(empty_unit), "-p", "test_*.py"],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=15,
            )
            self.assertIn("Ran 0 tests", proc.stderr + proc.stdout)
