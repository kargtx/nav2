#!/usr/bin/env python3
"""
Builds XDriveG_ALL_Texts.zip and XDriveG_ALL_Images.zip for EntryNav2 HMI Plugin
"""

import os
import zlib
import struct
import zipfile
from pathlib import Path

def create_simple_png(width: int, height: int, r: int, g: int, b: int, a: int = 255) -> bytes:
    """Creates a basic RGBA PNG image without external dependencies (PIL/Pillow)."""
    # 8-byte PNG signature
    sig = b'\x89PNG\r\n\x1a\n'
    
    # IHDR chunk: width, height, bit depth=8, color type=6 (RGBA), compression=0, filter=0, interlace=0
    ihdr_data = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    ihdr_crc = struct.pack('>I', zlib.crc32(b'IHDR' + ihdr_data) & 0xffffffff)
    ihdr = struct.pack('>I', len(ihdr_data)) + b'IHDR' + ihdr_data + ihdr_crc

    # IDAT chunk: raw image scanlines with filter byte 0
    raw_row = b'\x00' + bytes([r, g, b, a] * width)
    raw_data = raw_row * height
    compressed_data = zlib.compress(raw_data)
    idat_crc = struct.pack('>I', zlib.crc32(b'IDAT' + compressed_data) & 0xffffffff)
    idat = struct.pack('>I', len(compressed_data)) + b'IDAT' + compressed_data + idat_crc

    # IEND chunk
    iend_crc = struct.pack('>I', zlib.crc32(b'IEND') & 0xffffffff)
    iend = struct.pack('>I', 0) + b'IEND' + iend_crc

    return sig + ihdr + idat + iend

def build_assets(output_dir: Path):
    texts_dir = output_dir / "texts"
    images_dir = output_dir / "images"
    images_dir.mkdir(parents=True, exist_ok=True)

    # 1. Build Texts Zip
    texts_zip_path = output_dir / "XDriveG_ALL_Texts.zip"
    print(f"Creating {texts_zip_path}...")
    with zipfile.ZipFile(texts_zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for txt_file in texts_dir.glob("*.txt"):
            print(f"  Adding text: {txt_file.name}")
            zf.write(txt_file, arcname=txt_file.name)

    # 2. Generate PNG images if not present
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

    # 3. Build Images Zip
    images_zip_path = output_dir / "XDriveG_ALL_Images.zip"
    print(f"Creating {images_zip_path}...")
    with zipfile.ZipFile(images_zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for img_file in images_dir.glob("*.png"):
            print(f"  Adding image: {img_file.name}")
            zf.write(img_file, arcname=img_file.name)

    print("Plugin assets generated successfully!")

if __name__ == "__main__":
    plugin_dir = Path(__file__).parent.resolve()
    build_assets(plugin_dir)
