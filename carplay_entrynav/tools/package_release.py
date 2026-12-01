#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Package carplay-entrynav release tar archive with MD5SUMS and SHA256."""

import argparse
import hashlib
import subprocess
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def md5_file(path: Path) -> str:
    h = hashlib.md5()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def build_package(version: str, allow_missing_arm: bool = False) -> Path:
    dist = ROOT / "dist"
    stage = dist / f"carplay-entrynav-{version}"
    opt_cp = stage / "opt" / "cp"
    opt_plugin = stage / "opt" / "hmi" / "data" / "ro" / "Plugins" / "CPEntryNav"
    opt_cp.mkdir(parents=True, exist_ok=True)
    opt_plugin.mkdir(parents=True, exist_ok=True)

    # Generate reproducible HMI databases
    subprocess.run([sys.executable, str(ROOT / "hmiapp" / "make_db.py"), str(opt_plugin)], check=True)
    for name in ("CPEntryNav.manifest", "CPEntryNav.xml"):
        (opt_plugin / name).write_bytes((ROOT / "hmiapp" / name).read_bytes())

    # Copy ARM binaries if built
    arm_bins = [
        (ROOT / "cp-entrynav", opt_cp / "cp-entrynav"),
        (ROOT / "cp-trial", opt_cp / "cp-trial"),
        (ROOT / "hmiapp" / "libCPEntryNav.so", opt_plugin / "libCPEntryNav.so"),
    ]
    for src, dst in arm_bins:
        if src.exists():
            dst.write_bytes(src.read_bytes())
        elif not allow_missing_arm:
            raise SystemExit(f"Missing ARM binary: {src} (pass --assets-only for PC dry packaging)")

    (opt_cp / "VERSION").write_bytes((version + "\n").encode("utf-8"))
    setup_bytes = (ROOT / "tools" / "setup.sh").read_bytes().replace(b"\r\n", b"\n")
    (opt_cp / "setup.sh").write_bytes(setup_bytes)
    (stage / "setup.sh").write_bytes(setup_bytes)

    md5_lines = []
    for p in sorted(stage.rglob("*")):
        if p.is_file() and p.name != "MD5SUMS":
            rel = p.relative_to(stage).as_posix()
            md5_lines.append(f"{md5_file(p)}  {rel}\n")
    (stage / "MD5SUMS").write_bytes("".join(md5_lines).encode("utf-8"))

    tar_path = dist / f"carplay-entrynav-{version}-armhf.tar"
    with tarfile.open(tar_path, "w") as tf:
        tf.add(stage, arcname=stage.name)
    (tar_path.with_suffix(".tar.sha256")).write_bytes(
        f"{sha256_file(tar_path)}  {tar_path.name}\n".encode("utf-8")
    )
    return tar_path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", default="0.1.0")
    ap.add_argument("--assets-only", action="store_true")
    args = ap.parse_args()
    out = build_package(args.version, allow_missing_arm=args.assets_only)
    print(f"Packaged {out}")


if __name__ == "__main__":
    main()
