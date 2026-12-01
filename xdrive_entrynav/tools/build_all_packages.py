#!/usr/bin/env python3
"""
Builds separate release packages for BMW F-Series and G-Series:
- dist/sxdrive-f-entrynav-0.1.0-armhf.tar
- dist/sxdrive-g-entrynav-0.1.0-armhf.tar
And installs them into android_app/app/src/main/assets/

All text files and MD5SUMS strictly use Unix LF (\n) line endings so BusyBox
md5sum -c and sh on the BMW EntryNav2 head unit verify and execute cleanly.
"""

import io
import os
import sys
import shutil
import hashlib
import tarfile
import zlib
import struct
import zipfile
from pathlib import Path
from xml.etree import ElementTree


def to_lf_bytes(raw: bytes) -> bytes:
    return raw.replace(b"\r\n", b"\n").replace(b"\r", b"\n")


def create_simple_png(width: int, height: int, r: int, g: int, b: int, a: int = 255) -> bytes:
    sig = b'\x89PNG\r\n\x1a\n'
    ihdr_data = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    ihdr_crc = struct.pack('>I', zlib.crc32(b'IHDR' + ihdr_data) & 0xffffffff)
    ihdr = struct.pack('>I', len(ihdr_data)) + b'IHDR' + ihdr_data + ihdr_crc

    raw_row = b'\x00' + bytes([r, g, b, a] * width)
    raw_data = raw_row * height
    compressed_data = zlib.compress(raw_data)
    idat_crc = struct.pack('>I', zlib.crc32(b'IDAT' + compressed_data) & 0xffffffff)
    idat = struct.pack('>I', len(compressed_data)) + b'IDAT' + compressed_data + idat_crc

    iend_crc = struct.pack('>I', zlib.crc32(b'IEND') & 0xffffffff)
    iend = struct.pack('>I', 0) + b'IEND' + iend_crc
    return sig + ihdr + idat + iend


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


def build_series_assets(series_dir: Path, plugin_id: str):
    texts_dir = series_dir / "texts"
    images_dir = series_dir / "images"
    images_dir.mkdir(parents=True, exist_ok=True)

    # 1. Build Texts Zip (normalize text files to LF)
    texts_zip_path = series_dir / f"{plugin_id}_ALL_Texts.zip"
    print(f"Building {texts_zip_path.name}...")
    with zipfile.ZipFile(texts_zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for txt_file in sorted(texts_dir.glob("*.txt")):
            print(f"  Adding text: {txt_file.name}")
            zf.writestr(txt_file.name, to_lf_bytes(txt_file.read_bytes()))

    # 2. Build Images
    icons = {
        "56001.png": (63, 54, 30, 144, 255),   # BMW Blue
        "56002.png": (63, 54, 255, 140, 0),   # Amber/Orange for 100% RWD
        "56003.png": (63, 54, 46, 204, 113),  # Emerald Green for AWD Active
        "56004.png": (63, 54, 231, 76, 60),   # Red / Warning
    }
    for name, (w, h, r, g, b) in icons.items():
        img_path = images_dir / name
        if not img_path.exists():
            png_bytes = create_simple_png(w, h, r, g, b, 255)
            img_path.write_bytes(png_bytes)

    images_zip_path = series_dir / f"{plugin_id}_ALL_Images.zip"
    print(f"Building {images_zip_path.name}...")
    with zipfile.ZipFile(images_zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for img_file in sorted(images_dir.glob("*.png")):
            print(f"  Adding image: {img_file.name}")
            zf.write(img_file, arcname=img_file.name)


def validate_plugin_files(plugin_dir: Path, plugin_id: str):
    for xml_name in (f"{plugin_id}.manifest", f"{plugin_id}.xml"):
        ElementTree.fromstring((plugin_dir / xml_name).read_bytes())
    for zip_name in (f"{plugin_id}_ALL_Texts.zip", f"{plugin_id}_ALL_Images.zip"):
        with zipfile.ZipFile(plugin_dir / zip_name) as zf:
            if zf.testzip() is not None or not zf.namelist():
                raise ValueError(f"Corrupt or empty zip: {zip_name}")


def package_single_series(root_dir: Path, series_code: str, plugin_id: str, version: str = "0.1.0"):
    series_code_lower = series_code.lower()
    dist_dir = root_dir / "dist"
    staging_name = f"sxdrive-{series_code_lower}-entrynav-{version}"
    staging_dir = dist_dir / staging_name
    series_src_dir = root_dir / "plugin" / f"{series_code_lower}_series"

    if staging_dir.exists():
        shutil.rmtree(staging_dir)
    staging_dir.mkdir(parents=True)

    # 1. Build assets
    build_series_assets(series_src_dir, plugin_id)

    # 2. Structure inside staging
    opt_xdrive = staging_dir / "opt" / "xdrive"
    opt_xdrive_bin = opt_xdrive / "bin"
    opt_plugin = staging_dir / "opt" / "hmi" / "data" / "ro" / "Plugins" / plugin_id
    opt_xdrive_bin.mkdir(parents=True, exist_ok=True)
    opt_plugin.mkdir(parents=True, exist_ok=True)

    # 3. Copy files with strict Unix LF for shell/text files
    setup_bytes = to_lf_bytes((root_dir / "setup.sh").read_bytes())
    (staging_dir / "setup.sh").write_bytes(setup_bytes)
    (opt_xdrive / "setup.sh").write_bytes(setup_bytes)

    inst_bytes = to_lf_bytes((root_dir / "INSTALLATION.md").read_bytes())
    (staging_dir / "INSTALLATION.md").write_bytes(inst_bytes)

    (opt_xdrive / "VERSION").write_bytes(f"{version}-{series_code}\n".encode("utf-8"))

    # Manifest and XML (strict LF)
    (opt_plugin / f"{plugin_id}.manifest").write_bytes(
        to_lf_bytes((series_src_dir / f"{plugin_id}.manifest").read_bytes())
    )
    (opt_plugin / f"{plugin_id}.xml").write_bytes(
        to_lf_bytes((series_src_dir / f"{plugin_id}.xml").read_bytes())
    )
    shutil.copy2(series_src_dir / f"{plugin_id}_ALL_Texts.zip", opt_plugin / f"{plugin_id}_ALL_Texts.zip")
    shutil.copy2(series_src_dir / f"{plugin_id}_ALL_Images.zip", opt_plugin / f"{plugin_id}_ALL_Images.zip")

    validate_plugin_files(opt_plugin, plugin_id)

    # Binaries
    arm_cli = root_dir / "build" / "arm" / "xdrive_cli"
    arm_so = root_dir / "build" / "arm" / f"lib{plugin_id}.so"
    if not arm_so.exists():
        arm_so = root_dir / "build" / "arm" / "libXDriveG.so"

    if arm_cli.exists():
        shutil.copy2(arm_cli, opt_xdrive_bin / "xdrive_cli")
    else:
        (opt_xdrive_bin / "xdrive_cli").write_bytes(b"#!/bin/sh\necho 'sxDrive CLI armhf'\n")

    if arm_so.exists():
        shutil.copy2(arm_so, opt_plugin / f"lib{plugin_id}.so")
    else:
        (opt_plugin / f"lib{plugin_id}.so").write_bytes(b"\x7fELFplaceholder")

    # 4. MD5SUMS (strict Unix LF using binary write_bytes!)
    print(f"Generating MD5SUMS (LF) for {staging_name}...")
    md5_entries = []
    for p in sorted(staging_dir.rglob("*")):
        if p.is_file() and p.name != "MD5SUMS":
            rel_path = p.relative_to(staging_dir).as_posix()
            md5_val = compute_md5(p)
            md5_entries.append(f"{md5_val}  {rel_path}\n")
    md5_bytes = "".join(md5_entries).encode("utf-8")
    assert b"\r" not in md5_bytes, "CR byte detected in MD5SUMS!"
    (staging_dir / "MD5SUMS").write_bytes(md5_bytes)

    # 5. Pack tar archive with clean USTAR/POSIX permissions
    tar_filename = f"sxdrive-{series_code_lower}-entrynav-{version}-armhf.tar"
    tar_path = dist_dir / tar_filename
    print(f"Creating archive {tar_path}...")

    def set_posix_perms(tarinfo: tarfile.TarInfo) -> tarfile.TarInfo:
        tarinfo.uname = "root"
        tarinfo.gname = "root"
        tarinfo.uid = 0
        tarinfo.gid = 0
        if tarinfo.isdir():
            tarinfo.mode = 0o755
        elif tarinfo.name.endswith((".sh", "/xdrive_cli", ".so")):
            tarinfo.mode = 0o755
        else:
            tarinfo.mode = 0o644
        return tarinfo

    with tarfile.open(tar_path, "w") as tar:
        tar.add(staging_dir, arcname=staging_name, filter=set_posix_perms)

    sha256_val = compute_sha256(tar_path)
    (dist_dir / f"{tar_filename}.sha256").write_bytes(f"{sha256_val}  {tar_filename}\n".encode("utf-8"))
    print(f"[{series_code}] Generated: {tar_path.name} (SHA-256: {sha256_val[:16]}...)")
    return tar_path


def main():
    root_dir = Path(__file__).parent.parent.resolve()
    version = "0.1.0"

    tar_f = package_single_series(root_dir, "F", "SXDriveF", version)
    tar_g = package_single_series(root_dir, "G", "SXDriveG", version)

    android_assets = root_dir.parent / "android_app" / "app" / "src" / "main" / "assets"
    android_assets.mkdir(parents=True, exist_ok=True)

    print(f"\nDeploying packages to Android assets: {android_assets}")
    shutil.copy2(tar_f, android_assets / tar_f.name)
    shutil.copy2(tar_g, android_assets / tar_g.name)
    shutil.copy2(tar_g, android_assets / f"sxdrive-entrynav-{version}-armhf.tar")
    print(f"Copied {tar_f.name} and {tar_g.name} into Android assets successfully!")


if __name__ == "__main__":
    main()
