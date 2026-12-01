import hashlib
import subprocess
import sys
import tarfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class TestPackagingAndAssets(unittest.TestCase):
    def test_make_db_reproducible_and_valid(self):
        out1 = ROOT / "dist" / "_test_assets_1"
        out2 = ROOT / "dist" / "_test_assets_2"
        subprocess.run([sys.executable, str(ROOT / "hmiapp" / "make_db.py"), str(out1)], check=True)
        subprocess.run([sys.executable, str(ROOT / "hmiapp" / "make_db.py"), str(out2)], check=True)

        for name in ("CPEntryNav_ALL_Texts.zip", "CPEntryNav_ALL_Images.zip"):
            b1 = (out1 / name).read_bytes()
            b2 = (out2 / name).read_bytes()
            self.assertEqual(b1, b2, f"{name} must be byte-reproducible")

        with zipfile.ZipFile(out1 / "CPEntryNav_ALL_Texts.zip") as zt:
            names = set(zt.namelist())
            self.assertIn("en-US.txt", names)
            self.assertIn("ru.txt", names)
            ru = zt.read("ru.txt").decode("utf-8")
            self.assertIn("1=CarPlay", ru)

        with zipfile.ZipFile(out1 / "CPEntryNav_ALL_Images.zip") as zi:
            names = set(zi.namelist())
            self.assertIn("56001.png", names)
            self.assertIn("56002.png", names)
            self.assertIn("56003.png", names)
            self.assertIn("56010.png", names)
            self.assertTrue(zi.read("56001.png").startswith(b"\x89PNG\r\n\x1a\n"))

    def test_package_release_assets_only(self):
        subprocess.run(
            [sys.executable, str(ROOT / "tools" / "package_release.py"), "--version", "0.1.0-test", "--assets-only"],
            check=True,
        )
        tar_path = ROOT / "dist" / "carplay-entrynav-0.1.0-test-armhf.tar"
        sha_path = ROOT / "dist" / "carplay-entrynav-0.1.0-test-armhf.tar.sha256"
        self.assertTrue(tar_path.exists())
        self.assertTrue(sha_path.exists())
        digest = hashlib.sha256(tar_path.read_bytes()).hexdigest()
        self.assertIn(digest, sha_path.read_text(encoding="utf-8"))
        with tarfile.open(tar_path, "r") as tf:
            members = tf.getnames()
            self.assertTrue(any(m.endswith("setup.sh") for m in members))
            self.assertTrue(any(m.endswith("MD5SUMS") for m in members))
            self.assertTrue(any(m.endswith("CPEntryNav.xml") for m in members))


if __name__ == "__main__":
    unittest.main()
