"""Static validation and packaging unit tests for d:\\projects\\nav2\\sxdrive\\."""

from __future__ import annotations

import hashlib
import json
import pathlib
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
SXDRIVE_DIR = REPO_ROOT / "sxdrive"
SCPFILES_DIR = REPO_ROOT / "scpfiles"
GIT_SH = pathlib.Path(r"C:\Program Files\Git\bin\sh.exe")


def md5_file(path: pathlib.Path) -> str:
    return hashlib.md5(path.read_bytes()).hexdigest()


class TestSxdrivePackaging(unittest.TestCase):
    def test_manifest_matches_entryevo_etch_contract(self) -> None:
        manifest_path = SXDRIVE_DIR / "SXDriveG.manifest"
        self.assertTrue(manifest_path.is_file())
        root = ET.parse(manifest_path).getroot()
        self.assertEqual(root.tag, "plugin")
        self.assertEqual(root.findtext("name"), "SXDriveG")
        self.assertEqual(root.findtext("type"), "App")
        self.assertEqual(root.findtext("file"), "{pluginDir}/SXDriveG")
        self.assertEqual(root.findtext("config/autoStart"), "yes")
        self.assertEqual(root.findtext(".//pluginAppConnector/type"), "Etch")
        self.assertEqual(root.findtext(".//pluginAppConnector/id"), "212")
        self.assertEqual(root.findtext(".//parameters/DescFile"), "{pluginDir}/SXDriveG.xml")
        self.assertEqual(root.findtext(".//parameters/TextDBFile"), "{pluginDir}/SXDriveG_ALL_Texts.zip")
        self.assertEqual(root.findtext(".//parameters/ImageDBFile"), "{pluginDir}/SXDriveG_ALL_Images.zip")

    def test_xml_matches_custom_plugin_layout(self) -> None:
        xml_path = SXDRIVE_DIR / "SXDriveG.xml"
        self.assertTrue(xml_path.is_file())
        root = ET.parse(xml_path).getroot()
        self.assertEqual(root.tag, "pluginApps")
        app = root.find("pluginApp")
        self.assertIsNotNone(app)
        assert app is not None
        self.assertEqual(app.attrib.get("applicationType"), "VehicleInformation")
        self.assertEqual(app.attrib.get("applicationWeight"), "210")
        self.assertIsNotNone(app.find("entryButton"))

        action_ids = {el.attrib.get("id") for el in app.findall("./actions/*")}
        self.assertEqual(action_ids, {"2", "21", "23", "25"})
        data_model_ids = {el.attrib.get("id") for el in app.findall("./models/raDataModel")}
        self.assertEqual(data_model_ids, {"40", "41"})
        state_ids = {el.attrib.get("id") for el in app.findall("./hmiStates/hmiState")}
        self.assertEqual(state_ids, {"10", "12"})

    def test_plugin_json_version_and_frameworks_md5(self) -> None:
        pjson = json.loads((SXDRIVE_DIR / "plugin.json").read_text(encoding="utf-8"))
        self.assertEqual(pjson["schema"], 1)
        self.assertEqual(pjson["id"], "sxdrive")
        self.assertEqual(pjson["name"], "sxDrive")
        self.assertEqual(pjson["version"], "0.1.0")
        self.assertEqual(pjson["installed_in"], "/opt/hmi/data/ro/Plugins/SXDriveG")

        ver_bytes = (SXDRIVE_DIR / "VERSION").read_bytes()
        self.assertNotIn(b"\r\n", ver_bytes)
        self.assertEqual(ver_bytes.decode("utf-8").strip(), "0.1.0")

        fw_bytes = (SXDRIVE_DIR / "frameworks.md5").read_bytes()
        self.assertNotIn(b"\r\n", fw_bytes)
        lines = [ln for ln in fw_bytes.decode("utf-8").splitlines() if ln.strip()]
        self.assertEqual(len(lines), 2)
        expected = {
            "/opt/hmi/lib/libAppFramework.A.so": "14fcb3e553d14e6ad1d181f976909b33",
            "/opt/hmi/lib/libCoreFramework.A.so": "696a67f44edc0c781a86c11c28bda0e4",
        }
        for ln in lines:
            digest, fpath = ln.split("  ", 1)
            self.assertEqual(digest, expected[fpath])
            scp_lib = SCPFILES_DIR / fpath.lstrip("/")
            if scp_lib.is_file():
                self.assertEqual(md5_file(scp_lib), digest)

    def test_firewall_rules_lf_and_marker(self) -> None:
        rules_path = SXDRIVE_DIR / "entrynav-sxdrive.rules"
        raw = rules_path.read_bytes()
        self.assertNotIn(b"\r\n", raw)
        lines = raw.decode("utf-8").splitlines()
        self.assertEqual(
            lines[0],
            "# EntryNav-Apps sxDrive: lets it reach the car's diagnostic gateway.",
        )
        body = "\n".join(lines)
        self.assertIn("/usr/sbin/iptables -A OUTPUT -o vbr0 -p tcp --dport 6801 -j ACCEPT", body)
        self.assertIn("/usr/sbin/iptables -A OUTPUT -o vbr0 -p udp --dport 6811 -j ACCEPT", body)
        self.assertIn("/usr/sbin/iptables -A INPUT -i vbr0 -p udp --sport 6811 -j ACCEPT", body)

    def test_zip_archives_valid_and_complete(self) -> None:
        img_zip = SXDRIVE_DIR / "SXDriveG_ALL_Images.zip"
        txt_zip = SXDRIVE_DIR / "SXDriveG_ALL_Texts.zip"
        with zipfile.ZipFile(img_zip, "r") as zf:
            self.assertIsNone(zf.testzip())
            names = sorted(zf.namelist())
            self.assertEqual(names, ["56001.png", "56002.png", "56003.png", "56004.png"])
            for n in names:
                data = zf.read(n)
                self.assertTrue(data.startswith(b"\x89PNG\r\n\x1a\n"))
                w, h = struct.unpack(">II", data[16:24])
                self.assertEqual((w, h), (63, 54))

        with zipfile.ZipFile(txt_zip, "r") as zf:
            self.assertIsNone(zf.testzip())
            self.assertEqual(sorted(zf.namelist()), ["de.txt", "en-US.txt", "ru.txt"])
            en_text = zf.read("en-US.txt").decode("utf-8")
            for tid in ("100000=", "1=", "10=", "12=", "13=", "14=", "15=", "20=", "21=", "22="):
                self.assertIn(tid, en_text)

    def test_md5sums_root_and_stage(self) -> None:
        for base in (SXDRIVE_DIR, SXDRIVE_DIR / "dist" / "sxdrive-stage"):
            md5_path = base / "MD5SUMS"
            self.assertTrue(md5_path.is_file(), f"Missing {md5_path}")
            raw = md5_path.read_bytes()
            self.assertNotIn(b"\r\n", raw)
            lines = [ln for ln in raw.decode("utf-8").splitlines() if ln.strip()]
            self.assertGreater(len(lines), 0)
            for ln in lines:
                digest, rel = ln.split("  ", 1)
                target = base / rel
                self.assertTrue(target.is_file(), f"Missing target {target}")
                self.assertEqual(md5_file(target), digest, f"MD5 mismatch for {target}")

    def test_frameworks_md5_stage_and_tar_placement(self) -> None:
        root_md5_rels = {
            ln.split("  ", 1)[1]
            for ln in (SXDRIVE_DIR / "MD5SUMS").read_text(encoding="utf-8").splitlines()
            if ln.strip()
        }
        self.assertIn("frameworks.md5", root_md5_rels)

        stage_dir = SXDRIVE_DIR / "dist" / "sxdrive-stage"
        self.assertTrue((stage_dir / "frameworks.md5").is_file())
        self.assertFalse(
            (stage_dir / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG" / "frameworks.md5").exists(),
            "frameworks.md5 must NOT be placed inside plugin_dir",
        )

        stage_md5_rels = {
            ln.split("  ", 1)[1]
            for ln in (stage_dir / "MD5SUMS").read_text(encoding="utf-8").splitlines()
            if ln.strip()
        }
        self.assertIn("frameworks.md5", stage_md5_rels)
        self.assertNotIn(
            "opt/hmi/data/ro/Plugins/SXDriveG/frameworks.md5",
            stage_md5_rels,
        )

        tar_path = SXDRIVE_DIR / "dist" / "sxdrive-0.1.0-scaffold.tar.gz"
        with tarfile.open(tar_path, "r:gz") as tf:
            names = set(tf.getnames())
        self.assertIn("frameworks.md5", names)
        self.assertNotIn("opt/hmi/data/ro/Plugins/SXDriveG/frameworks.md5", names)

    def test_setup_sh_stage_and_verify_dir_with_nonmatching_frameworks(self) -> None:
        wsl = shutil.which("wsl.exe") or shutil.which("wsl")
        if not wsl:
            self.skipTest("WSL not available on host")

        tar_win = (SXDRIVE_DIR / "dist" / "sxdrive-0.1.0-scaffold.tar.gz").resolve()
        setup_win = (SXDRIVE_DIR / "setup.sh").resolve()
        tar_drive = tar_win.drive.rstrip(":").lower()
        tar_wsl = f"/mnt/{tar_drive}/{tar_win.as_posix().split(':', 1)[1].lstrip('/')}"
        setup_drive = setup_win.drive.rstrip(":").lower()
        setup_wsl = f"/mnt/{setup_drive}/{setup_win.as_posix().split(':', 1)[1].lstrip('/')}"

        sh_script = f"""set -eu
WORK=$(mktemp -d)
cleanup() {{ chmod -R u+rwx "$WORK" 2>/dev/null || true; rm -rf "$WORK"; }}
trap cleanup EXIT
mkdir -p "$WORK/src"
tar -xzf "{tar_wsl}" -C "$WORK/src"
find "$WORK/src" -type f -exec chmod 0666 {{}} +
sed '/^# ---- main/q' "{setup_wsl}" > "$WORK/funcs.sh"
. "$WORK/funcs.sh"
SRC="$WORK/src"
NEW="$WORK/new"
LOG="$WORK/setup.log"
record_frameworks() {{
    printf 'deadbeefdeadbeefdeadbeefdeadbeef  /opt/hmi/lib/libAppFramework.A.so\\n' >"$NEW/frameworks.md5"
    printf 'cafebabecafebabecafebabecafebabe  /opt/hmi/lib/libCoreFramework.A.so\\n' >>"$NEW/frameworks.md5"
}}
stage
verify_dir "$NEW/MD5SUMS" "$SOURCE" "$NEW"
MODE_SETUP=$(stat -c '%a' "$NEW/setup.sh")
MODE_XML=$(stat -c '%a' "$NEW/SXDriveG.xml")
[ "$MODE_SETUP" = "755" ]
[ "$MODE_XML" = "644" ]
grep -q deadbeef "$NEW/frameworks.md5"
echo "STAGE_AND_VERIFY_OK"
"""
        proc = subprocess.run(
            [wsl, "sh", "-s"],
            input=sh_script.replace("\r\n", "\n").encode("utf-8"),
            capture_output=True,
            timeout=30,
        )
        out = proc.stdout.decode("utf-8", errors="replace") + proc.stderr.decode("utf-8", errors="replace")
        self.assertEqual(proc.returncode, 0, out)
        self.assertIn("STAGE_AND_VERIFY_OK", out)

    def test_setup_sh_syntax_and_subcommands(self) -> None:
        setup_path = SXDRIVE_DIR / "setup.sh"
        raw = setup_path.read_bytes()
        self.assertNotIn(b"\r\n", raw)
        text = raw.decode("utf-8")
        self.assertTrue(text.startswith("#!/bin/sh\n"))
        self.assertIn("ID=sxdrive", text)
        self.assertIn("APP=SXDriveG", text)
        for subcmd in ("check)", "install)", "status)", "gateway)", "tidy | uninstall)"):
            self.assertIn(subcmd, text)

        self.assertTrue(GIT_SH.is_file(), f"Missing Git sh.exe at {GIT_SH}")
        ok = subprocess.run(
            [str(GIT_SH), "-n", str(setup_path)],
            capture_output=True,
            text=True,
            timeout=20,
        )
        self.assertEqual(ok.returncode, 0, ok.stderr)

        # Verify stage() explicitly enforces 0755 on setup.sh/binaries and 0644 on regular files
        self.assertIn('chmod 0755 "$NEW"', text)
        self.assertIn('setup.sh | "$WORKER" | ena-gateway', text)
        self.assertIn('chmod 0755 "$_item"', text)
        self.assertIn('chmod 0644 "$_item"', text)

        with tempfile.TemporaryDirectory(prefix="nav2_sh_neg_") as tmp:
            bad_sh = pathlib.Path(tmp) / "broken.sh"
            bad_sh.write_bytes(b"#!/bin/sh\nif [ 1 -eq 1 ]; then\n  echo oops\n")
            bad = subprocess.run(
                [str(GIT_SH), "-n", str(bad_sh)],
                capture_output=True,
                text=True,
                timeout=20,
            )
            self.assertNotEqual(bad.returncode, 0, "sh -n failed to catch missing fi")

    def test_package_sxdrive_runs_into_temp_out_dir_without_mutating_source(self) -> None:
        tracked = [
            SXDRIVE_DIR / "MD5SUMS",
            SXDRIVE_DIR / "SXDriveG_ALL_Images.zip",
            SXDRIVE_DIR / "SXDriveG_ALL_Texts.zip",
        ]
        before = {p: (p.stat().st_mtime_ns, p.read_bytes()) for p in tracked}

        with tempfile.TemporaryDirectory(prefix="nav2_pkg_") as tmp:
            out_dir = pathlib.Path(tmp) / "dist"
            proc = subprocess.run(
                ["python", str(SXDRIVE_DIR / "package_sxdrive.py"), "--out-dir", str(out_dir)],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertTrue((out_dir / "sxdrive-stage" / "MD5SUMS").is_file())
            tar_path = out_dir / "sxdrive-0.1.0-scaffold.tar.gz"
            self.assertTrue(tar_path.is_file())
            # Honest scaffold: must NOT fabricate fake libSXDriveG.so placeholders;
            # if real ARMhf binary was compiled in build-armhf/, verify it is a real ELF.
            built_so = SXDRIVE_DIR / "build-armhf" / "libSXDriveG.so"
            staged_so = out_dir / "sxdrive-stage" / "opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so"
            if built_so.is_file():
                self.assertTrue(staged_so.is_file())
                self.assertEqual(staged_so.read_bytes()[:4], b"\x7fELF")
            else:
                self.assertFalse(staged_so.exists())

            # Verify tar permissions: dirs=0o755, setup.sh/executables=0o755, other files=0o644
            with tarfile.open(tar_path, "r:gz") as tf:
                members = tf.getmembers()
                self.assertGreater(len(members), 0)
                for m in members:
                    if m.isdir():
                        self.assertEqual(m.mode & 0o777, 0o755, f"Dir {m.name} mode={oct(m.mode)}")
                    elif pathlib.PurePosixPath(m.name).name in ("setup.sh", "sxdrive-worker", "ena-gateway"):
                        self.assertEqual(m.mode & 0o777, 0o755, f"Exec {m.name} mode={oct(m.mode)}")
                    else:
                        self.assertEqual(m.mode & 0o777, 0o644, f"File {m.name} mode={oct(m.mode)}")

        for p, (old_mtime, old_bytes) in before.items():
            self.assertEqual(p.stat().st_mtime_ns, old_mtime, f"--out-dir mutated {p.name} mtime")
            self.assertEqual(p.read_bytes(), old_bytes, f"--out-dir mutated {p.name} content")

    def test_cpp_syntax_and_abi_declarations(self) -> None:
        gpp = shutil.which("g++.exe") or shutil.which("g++")
        self.assertIsNotNone(gpp, "MinGW g++ not found")
        src_dir = SXDRIVE_DIR / "src"
        cpp_files = sorted(src_dir.glob("*.cpp"))
        self.assertGreaterEqual(len(cpp_files), 4)
        for src in cpp_files:
            proc = subprocess.run(
                [str(gpp), "-fsyntax-only", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(src_dir), str(src)],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(proc.returncode, 0, f"{src.name}: {proc.stderr}")

        with tempfile.TemporaryDirectory(prefix="nav2_obj_") as tmp:
            obj_out = pathlib.Path(tmp) / "libSXDriveG.o"
            obj_proc = subprocess.run(
                [str(gpp), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-c", "-I", str(src_dir), str(src_dir / "libSXDriveG.cpp"), "-o", str(obj_out)],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(obj_proc.returncode, 0, obj_proc.stderr)

        abi_hpp = (src_dir / "plugin_abi.hpp").read_text(encoding="utf-8")
        self.assertIn("sizeof(PluginAppInfo) == 24", abi_hpp)
        self.assertIn("sizeof(RHMIInterfaceVersion) == 4", abi_hpp)
        plugin_cpp = (src_dir / "libSXDriveG.cpp").read_text(encoding="utf-8")
        self.assertIn("bmw::PluginApp* create_app(", plugin_cpp)
        self.assertIn("void destroy_app(bmw::PluginApp*", plugin_cpp)
        self.assertIn("PluginAppInfo pluginAppInfo", plugin_cpp)
        self.assertIn('"SXDriveG"', plugin_cpp)
        self.assertIn("&create_app", plugin_cpp)
        self.assertIn("&destroy_app", plugin_cpp)

        makefile_txt = (SXDRIVE_DIR / "Makefile").read_text(encoding="utf-8")
        self.assertIn("-lAppFramework.A -lCoreFramework.A", makefile_txt)

    def test_r4_no_invented_ecu_or_uds_commands(self) -> None:
        conf_example = (SXDRIVE_DIR / "sxdrive-profile.conf.example").read_text(encoding="utf-8")
        self.assertIn("PROFILE_ENABLED=0", conf_example)
        self.assertIn("ECU_TARGET_ADDR=UNCONFIGURED", conf_example)

        scan_dirs = [SXDRIVE_DIR / "src", REPO_ROOT / "installer"]
        forbidden = (
            re.compile(r"CM_DriveTwo2"),
            re.compile(r"\{\s*0x31\s*,\s*0x01\b"),
            re.compile(r"\b(?:VTG_ECU_ADDR|LMV_ECU_ADDR|XDRIVE_DISABLE_DID|XDRIVE_DISABLE_ROUTINE)\s*=\s*0x"),
        )
        for root in scan_dirs:
            for p in root.rglob("*"):
                if p.is_file() and p.suffix.lower() in {".cpp", ".hpp", ".ps1", ".cmd", ".sh"}:
                    text = p.read_text(encoding="utf-8", errors="replace")
                    for pat in forbidden:
                        self.assertIsNone(pat.search(text), f"Forbidden R4 pattern {pat.pattern} in {p}")


if __name__ == "__main__":
    unittest.main()
