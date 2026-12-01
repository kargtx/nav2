#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Build CPEntryNav_ALL_Texts.zip and CPEntryNav_ALL_Images.zip reproducibly using stdlib only."""

import math
import struct
import sys
import xml.etree.ElementTree as ET
import zipfile
import zlib
from pathlib import Path

LANGS = {
    "de": "Deutsch",
    "en-UK": "English (UK)",
    "en-US": "English (US)",
    "es-ES": "Espanol",
    "es-US": "Espanol (US)",
    "fr-FR": "Francais",
    "fr-CA": "Francais (CA)",
    "it": "Italiano",
    "pt": "Portugues",
    "ru": "Russian",
}

TEXTS = {
    1: "CarPlay",
    2: "CarPlay",
    3: "CarPlay",
    10: "Start CarPlay",
    11: "Stop CarPlay",
    13: "Connecting to iPhone...",
    14: "Open CarPlay",
    15: "Start automatically",
    16: "Help",
    17: "Plug in iPhone USB cable",
    18: "Reset Bluetooth / USB",
    20: "NAV: CarPlay Maps",
    21: "MEDIA: CarPlay Now Playing",
    22: "COM / steering wheel phone button: CarPlay Phone",
    23: "MENU: iDrive - OPTION: this menu - BACK: back",
    24: "Wired Apple CarPlay over USB (MFi + NCM)",
    30: " ",
}

LANG_TEXTS = {
    "ru": {
        1: "CarPlay",
        2: "CarPlay",
        3: "CarPlay",
        10: "Запустить CarPlay",
        11: "Остановить CarPlay",
        13: "Подключение к iPhone...",
        14: "Открыть CarPlay",
        15: "Автозапуск",
        16: "Справка",
        17: "Подключите iPhone по USB",
        18: "Сбросить Bluetooth / USB",
        20: "NAV: Карты CarPlay",
        21: "MEDIA: Музыка CarPlay",
        22: "COM / кнопка телефона на руле: Телефон CarPlay",
        23: "MENU: iDrive - OPTION: это меню - BACK: назад",
        24: "Проводной Apple CarPlay по USB (MFi + NCM)",
    },
    "de": {
        2: "CarPlay",
        3: "CarPlay",
        10: "CarPlay starten",
        11: "CarPlay beenden",
        13: "Verbindung zum iPhone...",
        14: "CarPlay oeffnen",
        15: "Automatisch starten",
        16: "Hilfe",
        17: "iPhone per USB-Kabel anschliessen",
        18: "Bluetooth / USB zuruecksetzen",
        20: "NAV: CarPlay Karten",
        21: "MEDIA: CarPlay Medien",
        22: "COM / Telefontaste: CarPlay Telefon",
        23: "MENU: iDrive - OPTION: dieses Menue - BACK: zurueck",
        24: "Kabelgebundenes Apple CarPlay ueber USB (MFi + NCM)",
    },
    "fr-FR": {
        2: "CarPlay",
        3: "CarPlay",
        10: "Demarrer CarPlay",
        11: "Arreter CarPlay",
        13: "Connexion a l'iPhone...",
        14: "Ouvrir CarPlay",
        15: "Demarrage automatique",
        16: "Aide",
        17: "Branchez le cable USB de l'iPhone",
        18: "Reinitialiser Bluetooth / USB",
        20: "NAV : Plans CarPlay",
        21: "MEDIA : Musique CarPlay",
        22: "COM / bouton volant : Telephone CarPlay",
        23: "MENU : iDrive - OPTION : ce menu - BACK : retour",
        24: "Apple CarPlay filaire par USB (MFi + NCM)",
    },
}
LANG_TEXTS["fr-CA"] = LANG_TEXTS["fr-FR"]
FIXED_DATE = (2026, 11, 24, 0, 0, 0)


def add_zip_member(archive, name, data):
    info = zipfile.ZipInfo(name, FIXED_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(info, data)


def encode_png_rgba(width, height, rgba_rows):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + row for row in rgba_rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def solid_or_icon_png(width, height, mode):
    rows = []
    cx, cy = width / 2.0, height / 2.0
    rad = min(width, height) * 0.40
    for y in range(height):
        row = bytearray(width * 4)
        for x in range(width):
            idx = x * 4
            if mode == "transparent":
                continue
            dx, dy = x - cx, y - cy
            d = math.hypot(dx, dy)
            if d <= rad:
                # CarPlay signature blue/cyan badge with white play triangle
                in_tri = (dx >= -rad * 0.25) and (abs(dy) <= (rad * 0.45 - (dx + rad * 0.25) * 0.65)) and (dx <= rad * 0.45)
                if in_tri:
                    row[idx : idx + 4] = b"\xff\xff\xff\xff"
                else:
                    row[idx : idx + 4] = b"\x0a\x84\xff\xff"
            elif d <= rad + 1.5:
                row[idx : idx + 4] = b"\x5a\xc8\xfa\xa0"
        rows.append(bytes(row))
    return encode_png_rgba(width, height, rows)


def spinner_png(size, frame):
    rows = []
    cx, cy = size / 2.0, size / 2.0
    angle0 = (frame / 8.0) * 2.0 * math.pi
    for y in range(size):
        row = bytearray(size * 4)
        for x in range(size):
            dx, dy = x - cx, y - cy
            r = math.hypot(dx, dy)
            if size * 0.28 <= r <= size * 0.44:
                a = (math.atan2(dy, dx) - angle0) % (2.0 * math.pi)
                alpha = int(max(30, min(255, 255 * (1.0 - a / (2.0 * math.pi)))))
                idx = x * 4
                row[idx : idx + 4] = bytes((0x0A, 0x84, 0xFF, alpha))
        rows.append(bytes(row))
    return encode_png_rgba(size, size, rows)


def check_xml_texts(xml_path):
    named = {int(m.get("textId")) for m in ET.parse(xml_path).getroot().iter("textIdModel")}
    missing = sorted(named - set(TEXTS))
    if missing:
        raise SystemExit(f"FAIL: {xml_path.name} references missing textIds: {missing}")


def build_assets(out_dir):
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    xml_path = Path(__file__).resolve().parent / "CPEntryNav.xml"
    check_xml_texts(xml_path)

    texts_zip = out_dir / "CPEntryNav_ALL_Texts.zip"
    with zipfile.ZipFile(texts_zip, "w") as arc:
        for lang, lang_name in LANGS.items():
            t = dict(TEXTS)
            t.update(LANG_TEXTS.get(lang, {}))
            body = f"100000={lang_name}\n" + "".join(f"{k}={v}\n" for k, v in sorted(t.items()))
            add_zip_member(arc, f"{lang}.txt", body.encode("utf-8"))

    imgs_zip = out_dir / "CPEntryNav_ALL_Images.zip"
    here = Path(__file__).resolve().parent
    e1 = here / "emblem_56001.png"
    e2 = here / "emblem_56002.png"
    with zipfile.ZipFile(imgs_zip, "w") as arc:
        add_zip_member(arc, "56001.png", e1.read_bytes() if e1.exists() else solid_or_icon_png(63, 54, "icon"))
        add_zip_member(arc, "56002.png", e2.read_bytes() if e2.exists() else solid_or_icon_png(549, 484, "preview"))
        add_zip_member(arc, "56003.png", solid_or_icon_png(549, 484, "transparent"))
        for i in range(8):
            add_zip_member(arc, f"{56010 + i}.png", spinner_png(63, i))


if __name__ == "__main__":
    target = sys.argv[1] if len(sys.argv) > 1 else str(Path(__file__).resolve().parent)
    build_assets(target)
