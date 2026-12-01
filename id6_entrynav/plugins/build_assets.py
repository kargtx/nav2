#!/usr/bin/env python3
"""
Generates FaultCodes_ALL_Texts.zip, FaultCodes_ALL_Images.zip,
BoostDeck_ALL_Texts.zip, and BoostDeck_ALL_Images.zip for EntryNav2 HMI.
"""

import struct
import zipfile
import zlib
from pathlib import Path

LANGS = ["de", "en-UK", "en-US", "es-ES", "es-US", "fr-FR", "fr-CA", "it", "pt", "ru"]

FAULT_TEXTS = {
    "en": {
        1: "Fault Codes",
        10: "Read DME Faults",
        11: "Read Gearbox (EGS) Faults",
        12: "Clear DME Faults",
    },
    "ru": {
        1: "Коды ошибок",
        10: "Прочитать ошибки DME",
        11: "Прочитать ошибки АКПП (EGS)",
        12: "Стереть ошибки DME",
    },
}

BOOST_TEXTS = {
    "en": {
        1: "BoostDeck",
        10: "Start / Pause Live",
        11: "Refresh Now",
        12: "Reset Peak Boost",
    },
    "ru": {
        1: "BoostDeck (Буст)",
        10: "Старт / Пауза Live",
        11: "Обновить сейчас",
        12: "Сбросить пиковый буст",
    },
}


def make_png(width: int, height: int, r: int, g: int, b: int, border_r: int, border_g: int, border_b: int) -> bytes:
    sig = b"\x89PNG\r\n\x1a\n"
    ihdr_data = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    ihdr = struct.pack(">I", len(ihdr_data)) + b"IHDR" + ihdr_data + struct.pack(">I", zlib.crc32(b"IHDR" + ihdr_data) & 0xFFFFFFFF)

    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            if x < 3 or x >= width - 3 or y < 3 or y >= height - 3:
                row.extend((border_r, border_g, border_b, 255))
            else:
                row.extend((r, g, b, 255))
        rows.append(bytes(row))
    raw = b"".join(rows)
    comp = zlib.compress(raw)
    idat = struct.pack(">I", len(comp)) + b"IDAT" + comp + struct.pack(">I", zlib.crc32(b"IDAT" + comp) & 0xFFFFFFFF)
    iend = struct.pack(">I", 0) + b"IEND" + struct.pack(">I", zlib.crc32(b"IEND") & 0xFFFFFFFF)
    return sig + ihdr + idat + iend


def build_plugin_zips(plugin_dir: Path, prefix: str, texts_map: dict, icon_id: str, rgb: tuple, border_rgb: tuple):
    texts_zip = plugin_dir / f"{prefix}_ALL_Texts.zip"
    with zipfile.ZipFile(texts_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for lang in LANGS:
            t = texts_map["ru"] if lang == "ru" else texts_map["en"]
            lines = ["100000=" + ("Russian" if lang == "ru" else "English")]
            for k in sorted(t):
                lines.append(f"{k}={t[k]}")
            zf.writestr(f"{lang}.txt", "\n".join(lines) + "\n")

    images_zip = plugin_dir / f"{prefix}_ALL_Images.zip"
    png_bytes = make_png(63, 54, *rgb, *border_rgb)
    with zipfile.ZipFile(images_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr(f"{icon_id}.png", png_bytes)


def main():
    root = Path(__file__).parent.resolve()
    build_plugin_zips(root / "FaultCodes", "FaultCodes", FAULT_TEXTS, "57001", (180, 48, 36), (255, 190, 60))
    build_plugin_zips(root / "BoostDeck", "BoostDeck", BOOST_TEXTS, "58001", (20, 105, 195), (100, 210, 255))
    print("Built FaultCodes and BoostDeck HMI asset zips.")


if __name__ == "__main__":
    main()
