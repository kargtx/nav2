"""
PCAP / PCAPNG Token & Parameter Extractor
==========================================
Extracts VIN, Seed, 132-byte RSA Key blob, and Firmware information
directly from Wireshark dump files without external dependencies.
"""

from pathlib import Path
from typing import Any
import logging

logger = logging.getLogger("bmw_ssh_tool.extractor")


def extract_from_pcap(filepath: str | Path) -> dict[str, Any]:
    """
    Parses a .pcap or .pcapng file and extracts all critical activation parameters.
    Returns:
        {
            "vin": str,
            "seed": bytes,
            "key": bytes,
            "firmware": str,
            "serial": str,
        }
    """
    path = Path(filepath)
    if not path.is_file():
        raise FileNotFoundError(f"File not found: {path}")

    with open(path, "rb") as f:
        data = f.read()

    result: dict[str, Any] = {
        "vin": None,
        "seed": None,
        "key": None,
        "firmware": None,
        "serial": None,
    }

    # 1. Extract VIN (Look for ReadDID response: 62 F1 90 + 17-char ASCII)
    vin_prefix = b"\x62\xf1\x90"
    idx = data.find(vin_prefix)
    while idx != -1:
        cand = data[idx + 3 : idx + 3 + 17]
        try:
            cand_str = cand.decode("ascii")
            if cand_str.isalnum() and len(cand_str) == 17:
                result["vin"] = cand_str
                break
        except UnicodeDecodeError:
            pass
        idx = data.find(vin_prefix, idx + 1)

    # 2. Extract Seed (Look for SecurityAccess Seed response: 67 13 + 8 bytes)
    seed_prefix = b"\x67\x13"
    idx = data.find(seed_prefix)
    while idx != -1:
        # Check context: usually preceded by routing [63 f4]
        if idx >= 2 and data[idx - 2 : idx] in (b"\x63\xf4", b"\x10\xf4"):
            result["seed"] = data[idx + 2 : idx + 2 + 8]
            break
        idx = data.find(seed_prefix, idx + 1)

    # 3. Extract Key (Look for SecurityAccess SendKey: 27 14 + 132 bytes)
    # Framed as [Length 00 00 00 88][Type 00 01][f4 63][27 14][132 bytes key]
    key_framing = bytes.fromhex("000000880001f4632714")
    idx = data.find(key_framing)
    if idx != -1:
        key_start = idx + len(key_framing)
        result["key"] = data[key_start : key_start + 132]
    else:
        # Fallback: search for 27 14 preceded by routing
        idx = data.find(b"\xf4\x63\x27\x14")
        if idx != -1:
            key_start = idx + 4
            result["key"] = data[key_start : key_start + 132]

    # 4. Extract Firmware string (ReadDID response: 62 D0 3F)
    fw_prefix = b"\x62\xd0\x3f"
    idx = data.find(fw_prefix)
    if idx != -1:
        cand = data[idx + 3 : idx + 3 + 120]
        # Find null terminator or readable ASCII slice
        null_idx = cand.find(b"\x00")
        if null_idx != -1:
            cand = cand[:null_idx]
        try:
            result["firmware"] = cand.decode("ascii", errors="replace").strip("\x01 ")
        except Exception:
            pass

    # 5. Extract Serial (ReadDID response: 62 F1 8C)
    ser_prefix = b"\x62\xf1\x8c"
    idx = data.find(ser_prefix)
    if idx != -1:
        cand = data[idx + 3 : idx + 3 + 10]
        try:
            result["serial"] = cand.decode("ascii", errors="replace").strip()
        except Exception:
            pass

    logger.info("Extraction completed for %s: VIN=%s, Seed=%s, KeyLen=%d",
                path.name, result["vin"], result["seed"].hex() if result["seed"] else "None",
                len(result["key"]) if result["key"] else 0)
    return result
