"""Unit and mock-rootfs tests for d:\\projects\\nav2\\installer\\install_sxdrive.ps1."""

from __future__ import annotations

import hashlib
import json
import os
import pathlib
import shutil
import socket
import subprocess
import tempfile
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
PS1_PATH = REPO_ROOT / "installer" / "install_sxdrive.ps1"
CMD_PATH = REPO_ROOT / "installer" / "install_sxdrive.cmd"
SCPFILES_DIR = REPO_ROOT / "scpfiles"
PS_EXE = r"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe"


def run_ps1(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [
            PS_EXE,
            "-NoProfile",
            "-NonInteractive",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(PS1_PATH),
            *args,
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )


def snapshot_tree(root: pathlib.Path) -> dict[str, str]:
    snap: dict[str, str] = {}
    for p in sorted(root.rglob("*")):
        rel = p.relative_to(root).as_posix()
        if p.is_dir():
            snap[rel + "/"] = "DIR"
        elif p.is_file():
            snap[rel] = hashlib.sha256(p.read_bytes()).hexdigest()
    return snap


def make_mock_rootfs(
    root: pathlib.Path,
    *,
    with_backdoor: bool = True,
    root_ro: bool = True,
    mounts_line: str | None = None,
    with_frameworks: bool = True,
    with_engine_codes: bool = True,
    foreign_sxdrive: bool = False,
    foreign_rules: bool = False,
) -> pathlib.Path:
    for rel in (
        "etc/firewall",
        "opt/hmi/lib",
        "opt/hmi/data/ro/Plugins",
        "var/local/data/EntryNavApps",
        "tmp",
        "run",
        "proc",
    ):
        (root / rel).mkdir(parents=True, exist_ok=True)

    opt = "ro" if root_ro else "rw"
    root_mount = mounts_line if mounts_line is not None else f"/dev/root / ext4 {opt},relatime 0 0"
    (root / "proc" / "mounts").write_text(
        f"{root_mount}\n"
        "/dev/mmcblk0p2 /var/local ext4 rw,nosuid,nodev,noexec,relatime 0 0\n",
        encoding="utf-8",
    )
    if with_backdoor:
        (root / "run" / "backdoor").write_text("1\n", encoding="utf-8")

    if with_frameworks:
        for lib_name in ("libAppFramework.A.so", "libCoreFramework.A.so"):
            src_lib = SCPFILES_DIR / "opt" / "hmi" / "lib" / lib_name
            dst_lib = root / "opt" / "hmi" / "lib" / lib_name
            if src_lib.is_file():
                shutil.copy2(src_lib, dst_lib)
            else:
                dst_lib.write_bytes(b"MOCK_FW")

    if with_engine_codes:
        ec = root / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes"
        ec.mkdir(parents=True, exist_ok=True)
        (ec / ".installed-by-entrynav-apps").write_text("", encoding="utf-8")
        (root / "etc" / "firewall" / "entrynav-engine-codes.rules").write_text(
            "# EntryNav-Apps Engine Fault Codes: lets it reach the car's diagnostic gateway.\n",
            encoding="utf-8",
        )

    if foreign_sxdrive:
        fg = root / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
        fg.mkdir(parents=True, exist_ok=True)
        (fg / ".installed-by-xdrive-entrynav").write_text("", encoding="utf-8")
        (fg / "libSXDriveG.so").write_bytes(b"\x7fELFplaceholder")

    if foreign_rules:
        (root / "etc" / "firewall" / "entrynav-sxdrive.rules").write_text(
            "# Foreign firewall rule\n",
            encoding="utf-8",
        )

    return root


class TestInstallerPs1(unittest.TestCase):
    def test_powershell_ast_parse_and_param_contract(self) -> None:
        self.assertTrue(PS1_PATH.is_file())
        self.assertTrue(CMD_PATH.is_file())
        cmd_text = CMD_PATH.read_text(encoding="utf-8")
        self.assertIn("install_sxdrive.ps1", cmd_text)

        ast_script = (
            "$t=$null; $e=$null; "
            "$a=[System.Management.Automation.Language.Parser]::ParseFile($env:PS1,[ref]$t,[ref]$e); "
            "$errs=@($e | ForEach-Object { $_.Message }); "
            "$ps=@{}; "
            "foreach($p in $a.ParamBlock.Parameters){ "
            "  $vs=@(); "
            "  foreach($at in $p.Attributes){ if($at.TypeName.Name -eq 'ValidateSet'){ $vs+=@($at.PositionalArguments | ForEach-Object { $_.Value }) } }; "
            "  $ps[$p.Name.VariablePath.UserPath] = @{ default=if($p.DefaultValue){$p.DefaultValue.Extent.Text}else{$null}; vset=$vs } "
            "}; "
            "@{ errors=$errs; params=$ps } | ConvertTo-Json -Depth 6"
        )
        env = os.environ.copy()
        env["PS1"] = str(PS1_PATH)
        proc = subprocess.run(
            [PS_EXE, "-NoProfile", "-NonInteractive", "-Command", ast_script],
            capture_output=True,
            text=True,
            env=env,
            timeout=20,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        data = json.loads(proc.stdout)
        self.assertEqual(data["errors"], [])
        params = data["params"]
        self.assertEqual(params["TargetHost"]["default"], "'192.168.11.11'")
        self.assertEqual(params["User"]["default"], "'root'")
        self.assertEqual(params["Port"]["default"], "22")
        self.assertEqual(params["Action"]["default"], "'check'")
        self.assertEqual(params["Action"]["vset"], ["check", "install", "uninstall", "status", "gateway"])
        for req in ("KeyPath", "DryRun", "MockRoot", "GatewayIp", "Purge"):
            self.assertIn(req, params)

    def test_dryrun_all_actions_zero_mutations(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_dry_") as tmp:
            mock = make_mock_rootfs(pathlib.Path(tmp) / "rootfs")
            before = snapshot_tree(mock)
            for action in ("check", "install", "status", "gateway", "uninstall"):
                proc = run_ps1("-Action", action, "-DryRun", "-MockRoot", str(mock))
                self.assertEqual(proc.returncode, 0, f"{action}: {proc.stdout} {proc.stderr}")
                self.assertIn("DRYRUN:", proc.stdout)
                self.assertIn("/run/backdoor", proc.stdout)
                self.assertIn("/tmp/sxdrive-stage", proc.stdout)
                self.assertIn("noexec", proc.stdout)
            after = snapshot_tree(mock)
            self.assertEqual(before, after)

    def test_mockroot_full_lifecycle_preserves_siblings(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nav2_mock_") as tmp:
            mock = make_mock_rootfs(pathlib.Path(tmp) / "rootfs", with_engine_codes=True)

            # 0. status before install must report installed=False and rules=False
            st_pre = run_ps1("-Action", "status", "-MockRoot", str(mock))
            self.assertEqual(st_pre.returncode, 0, st_pre.stdout + st_pre.stderr)
            self.assertIn("installed=False", st_pre.stdout)
            self.assertIn("rules=False", st_pre.stdout)

            # 1. check (read-only)
            before_check = snapshot_tree(mock)
            chk = run_ps1("-Action", "check", "-MockRoot", str(mock))
            self.assertEqual(chk.returncode, 0, chk.stdout + chk.stderr)
            self.assertEqual(before_check, snapshot_tree(mock))

            # 2. install
            inst = run_ps1("-Action", "install", "-MockRoot", str(mock))
            self.assertEqual(inst.returncode, 0, inst.stdout + inst.stderr)
            self.assertIn("MOCK INSTALL OK", inst.stdout)
            plug = mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
            self.assertTrue((plug / ".installed-by-entrynav-apps").is_file())
            self.assertTrue((plug / "SXDriveG.manifest").is_file())
            self.assertTrue((plug / "SXDriveG.xml").is_file())
            self.assertTrue((mock / "tmp" / "sxdrive-stage" / "setup.sh").is_file())
            self.assertTrue((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").is_file())
            profile_conf = mock / "var" / "local" / "data" / "EntryNavApps" / "sxdrive-profile.conf"
            self.assertTrue(profile_conf.is_file())
            self.assertIn("PROFILE_ENABLED=0", profile_conf.read_text(encoding="utf-8"))

            # 3. gateway (RFC1918 + link-local)
            for gw_ip in ("192.168.16.101", "169.254.1.10"):
                gw = run_ps1("-Action", "gateway", "-GatewayIp", gw_ip, "-MockRoot", str(mock))
                self.assertEqual(gw.returncode, 0, gw.stdout + gw.stderr)
                gw_file = mock / "var" / "local" / "data" / "EntryNavApps" / "gateway-ip.txt"
                self.assertEqual(gw_file.read_text(encoding="utf-8").strip(), gw_ip)

            # 4. status
            st = run_ps1("-Action", "status", "-MockRoot", str(mock))
            self.assertEqual(st.returncode, 0, st.stdout + st.stderr)
            self.assertIn("installed=True", st.stdout)
            self.assertIn("rules=True", st.stdout)
            self.assertIn("gateway=169.254.1.10", st.stdout)

            # 5. uninstall (preserves sibling EngineCodes and its rules)
            uninst = run_ps1("-Action", "uninstall", "-MockRoot", str(mock), "-Purge")
            self.assertEqual(uninst.returncode, 0, uninst.stdout + uninst.stderr)
            self.assertFalse(plug.exists())
            self.assertFalse((mock / "etc" / "firewall" / "entrynav-sxdrive.rules").exists())
            self.assertFalse(profile_conf.exists())
            self.assertTrue(
                (mock / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes" / ".installed-by-entrynav-apps").is_file()
            )
            self.assertTrue((mock / "etc" / "firewall" / "entrynav-engine-codes.rules").is_file())

            # 6. status after uninstall must report installed=False and rules=False
            st_post = run_ps1("-Action", "status", "-MockRoot", str(mock))
            self.assertEqual(st_post.returncode, 0, st_post.stdout + st_post.stderr)
            self.assertIn("installed=False", st_post.stdout)
            self.assertIn("rules=False", st_post.stdout)

    def test_negative_and_documented_exit_codes(self) -> None:
        # 1. Invalid Action rejected by ValidateSet
        bad_act = run_ps1("-Action", "bogus_action", "-DryRun")
        self.assertNotEqual(bad_act.returncode, 0)

        # 2. Invalid args / missing KeyPath return exit code 2
        self.assertEqual(run_ps1("-TargetHost", "", "-DryRun").returncode, 2)
        self.assertEqual(run_ps1("-Port", "0", "-DryRun").returncode, 2)
        self.assertEqual(run_ps1("-KeyPath", r"C:\nonexistent_key_12345.pem").returncode, 2)

        # 3. Closed ephemeral port in live mode fails cleanly with exit code 2
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.bind(("127.0.0.1", 0))
        closed_port = sock.getsockname()[1]
        sock.close()
        closed = run_ps1("-TargetHost", "127.0.0.1", "-Port", str(closed_port), "-Action", "check")
        self.assertEqual(closed.returncode, 2)

        with tempfile.TemporaryDirectory(prefix="nav2_neg_") as tmp:
            troot = pathlib.Path(tmp)

            # 4. Missing MockRoot directory -> exit 2
            self.assertEqual(run_ps1("-Action", "check", "-MockRoot", str(troot / "missing_root")).returncode, 2)

            # 5. Missing /run/backdoor -> exit 4
            no_bd = make_mock_rootfs(troot / "no_bd", with_backdoor=False)
            snap_bd = snapshot_tree(no_bd)
            res_bd = run_ps1("-Action", "install", "-MockRoot", str(no_bd))
            self.assertEqual(res_bd.returncode, 4, res_bd.stdout + res_bd.stderr)
            self.assertEqual(snap_bd, snapshot_tree(no_bd))

            # 6. rw rootfs rejected -> exit 5 (including when 'ro' appears only in device column)
            rw_root = make_mock_rootfs(troot / "rw_root", root_ro=False)
            snap_rw = snapshot_tree(rw_root)
            for act in ("check", "install"):
                res_rw = run_ps1("-Action", act, "-MockRoot", str(rw_root))
                self.assertEqual(res_rw.returncode, 5, res_rw.stdout + res_rw.stderr)
                self.assertEqual(snap_rw, snapshot_tree(rw_root))

            ro_dev_rw_opts = make_mock_rootfs(
                troot / "ro_dev_rw_opts",
                mounts_line="ro / ext4 rw,relatime 0 0",
            )
            res_col = run_ps1("-Action", "check", "-MockRoot", str(ro_dev_rw_opts))
            self.assertEqual(res_col.returncode, 5, res_col.stdout + res_col.stderr)

            # 7. Foreign SXDriveG & foreign rules -> exit 6 and preserved
            fg_root = make_mock_rootfs(troot / "fg_root", foreign_sxdrive=True)
            snap_fg = snapshot_tree(fg_root)
            for act in ("check", "install", "uninstall"):
                res_fg = run_ps1("-Action", act, "-MockRoot", str(fg_root))
                self.assertEqual(res_fg.returncode, 6, res_fg.stdout + res_fg.stderr)
                self.assertEqual(snap_fg, snapshot_tree(fg_root))

            # -Force replaces foreign SXDriveG directory
            res_fg_force = run_ps1("-Action", "install", "-Force", "-MockRoot", str(fg_root))
            self.assertEqual(res_fg_force.returncode, 0, res_fg_force.stdout + res_fg_force.stderr)
            self.assertTrue(
                (fg_root / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / ".installed-by-entrynav-apps").is_file()
            )
            self.assertFalse(
                (fg_root / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / ".installed-by-xdrive-entrynav").exists()
            )

            fg_rules_root = make_mock_rootfs(troot / "fg_rules_root", foreign_rules=True)
            res_fgr = run_ps1("-Action", "check", "-MockRoot", str(fg_rules_root))
            self.assertEqual(res_fgr.returncode, 6, res_fgr.stdout + res_fgr.stderr)
            st_fgr = run_ps1("-Action", "status", "-MockRoot", str(fg_rules_root))
            self.assertEqual(st_fgr.returncode, 0)
            self.assertIn("rules=False", st_fgr.stdout)

            # 8. Invalid gateway IPs -> exit 7
            ok_root = make_mock_rootfs(troot / "ok_root")
            for bad_ip in ("8.8.8.8", "169.254.0.1", "169.254.255.1", "172.15.0.1", "127.0.0.1", "not-an-ip"):
                res_gw = run_ps1("-Action", "gateway", "-GatewayIp", bad_ip, "-MockRoot", str(ok_root))
                self.assertEqual(res_gw.returncode, 7, f"Should reject {bad_ip} with exit 7")
                self.assertFalse((ok_root / "var" / "local" / "data" / "EntryNavApps" / "gateway-ip.txt").exists())

            # 9. Missing libAppFramework.A.so / libCoreFramework.A.so -> exit 8
            no_fw = make_mock_rootfs(troot / "no_fw", with_frameworks=False)
            res_fw = run_ps1("-Action", "check", "-MockRoot", str(no_fw))
            self.assertEqual(res_fw.returncode, 8, res_fw.stdout + res_fw.stderr)


if __name__ == "__main__":
    unittest.main()
