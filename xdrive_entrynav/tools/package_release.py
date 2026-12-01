#!/usr/bin/env python3
"""
Packages xDrive Control into a deployable EntryNav2 release archive:
xdrive-entrynav-<version>-armhf.tar
"""

import os
import sys
import hashlib
import tarfile
import argparse
from pathlib import Path

def compute_md5(file_path: Path) -> str:
    h = hashlib.md5()
    with open(file_path, "rb") as f:
        while chunk := f.read(65536):
            h.update(chunk)
    return h.hexdigest()

def compute_sha256(file_path: Path) -> str:
    h = hashlib.sha256()
    with open(file_path, "rb") as f:
        while chunk := f.read(65536):
            h.update(chunk)
    return h.hexdigest()

def package_release(root_dir: Path, version: str = "0.1.0"):
    dist_dir = root_dir / "dist"
    staging_dir = dist_dir / f"xdrive-entrynav-{version}"
    dist_dir.mkdir(parents=True, exist_ok=True)

    if staging_dir.exists():
        import shutil
        shutil.rmtree(staging_dir)
    staging_dir.mkdir(parents=True)

    # 1. Ensure plugin assets exist
    sys.path.insert(0, str(root_dir / "plugin"))
    import build_plugin_assets
    build_plugin_assets.build_assets(root_dir / "plugin")

    # 2. Prepare directory tree inside staging
    opt_xdrive_bin = staging_dir / "opt" / "xdrive" / "bin"
    opt_plugin = staging_dir / "opt" / "hmi" / "data" / "ro" / "Plugins" / "XDriveG"
    opt_xdrive_bin.mkdir(parents=True, exist_ok=True)
    opt_plugin.mkdir(parents=True, exist_ok=True)

    # 3. Copy files
    # setup.sh & docs
    import shutil
    shutil.copy2(root_dir / "setup.sh", staging_dir / "setup.sh")
    shutil.copy2(root_dir / "INSTALLATION.md", staging_dir / "INSTALLATION.md")

    # Version file
    (staging_dir / "opt" / "xdrive" / "VERSION").write_text(version + "\n", encoding="utf-8")

    # Plugin descriptors and assets
    shutil.copy2(root_dir / "plugin" / "XDriveG.manifest", opt_plugin / "XDriveG.manifest")
    shutil.copy2(root_dir / "plugin" / "XDriveG.xml", opt_plugin / "XDriveG.xml")
    shutil.copy2(root_dir / "plugin" / "XDriveG_ALL_Texts.zip", opt_plugin / "XDriveG_ALL_Texts.zip")
    shutil.copy2(root_dir / "plugin" / "XDriveG_ALL_Images.zip", opt_plugin / "XDriveG_ALL_Images.zip")

    # Binaries (if ARM binaries exist in build/arm, copy them; otherwise copy placeholders or host binaries for mock)
    arm_cli = root_dir / "build" / "arm" / "xdrive_cli"
    arm_so = root_dir / "build" / "arm" / "libXDriveG.so"

    if arm_cli.exists():
        shutil.copy2(arm_cli, opt_xdrive_bin / "xdrive_cli")
    else:
        # Fallback / placeholder binary
        print("Note: build/arm/xdrive_cli not found; creating bootstrap placeholder binary.")
        (opt_xdrive_bin / "xdrive_cli").write_bytes(b"#!/bin/sh\necho 'xdrive_cli armhf'\n")

    if arm_so.exists():
        shutil.copy2(arm_so, opt_plugin / "libXDriveG.so")
    else:
        print("Note: build/arm/libXDriveG.so not found; creating bootstrap placeholder library.")
        (opt_plugin / "libXDriveG.so").write_bytes(b"\x7fELFplaceholder")

    # 4. Generate MD5SUMS
    print("Generating MD5SUMS...")
    md5_entries = []
    for p in sorted(staging_dir.rglob("*")):
        if p.is_file() and p.name != "MD5SUMS":
            rel_path = p.relative_to(staging_dir).as_posix()
            md5_val = compute_md5(p)
            md5_entries.append(f"{md5_val}  {rel_path}\n")

    (staging_dir / "MD5SUMS").write_text("".join(md5_entries), encoding="utf-8")

    # 5. Pack tar archive
    tar_filename = f"xdrive-entrynav-{version}-armhf.tar"
    tar_path = dist_dir / tar_filename
    print(f"Packaging {tar_path}...")

    with tarfile.open(tar_path, "w") as tar:
        tar.add(staging_dir, arcname=f"xdrive-entrynav-{version}")

    # 6. Generate SHA256 checksum file
    sha256_val = compute_sha256(tar_path)
    (dist_dir / f"{tar_filename}.sha256").write_text(f"{sha256_val}  {tar_filename}\n", encoding="utf-8")

    print(f"Archive successfully generated: {tar_path}")
    print(f"SHA-256: {sha256_val}")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Package xDrive Control for EntryNav2")
    parser.add_argument("--version", default="0.1.0", help="Release version")
    args = parser.parse_args()

    project_root = Path(__file__).parent.parent.resolve()
    package_release(project_root, args.version)
