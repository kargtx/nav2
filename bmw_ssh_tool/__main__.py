"""
BMW SSH Tool - Command Line Interface
=====================================
Usage:
    python -m bmw_ssh_tool --help
"""

import sys
import argparse
import logging
from pathlib import Path
from .session import ActivationSession, ActivationError
from .pcap_extractor import extract_from_pcap


def setup_logging(verbose: bool = False) -> None:
    level = logging.DEBUG if verbose else logging.INFO
    fmt = "%(asctime)s [%(levelname)s] %(message)s"
    logging.basicConfig(level=level, format=fmt, datefmt="%H:%M:%S")


def main() -> int:
    parser = argparse.ArgumentParser(
        prog="python -m bmw_ssh_tool",
        description="BMW EntryNav2 / NBT Evo SSH Activation Tool (via ENET port 6801)",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  # 1. Activate SSH using key extracted directly from Wireshark dump:
  python -m bmw_ssh_tool --ip 192.168.16.101 --from-pcap ./feature_success.pcapng

  # 2. Extract key from pcap and save to binary file:
  python -m bmw_ssh_tool --from-pcap ./feature_success.pcapng --save-key ./key.bin

  # 3. Activate SSH using a pre-saved key file:
  python -m bmw_ssh_tool --ip 169.254.1.0 --key-file ./key.bin

  # 4. Only read ECU info (VIN, firmware, serials):
  python -m bmw_ssh_tool --ip 192.168.16.101 --identify

  # 5. Request SecurityAccess seed (for generating voucher/key):
  python -m bmw_ssh_tool --ip 192.168.16.101 --get-seed

  # 6. Check if SSH port 22 is already open:
  python -m bmw_ssh_tool --ip 169.254.1.0 --check-ssh
        """,
    )

    parser.add_argument("--ip", default="169.254.1.0", help="Target head unit IP address (default: 169.254.1.0)")
    parser.add_argument("--port", type=int, default=6801, help="Diagnostic gateway port (default: 6801)")
    parser.add_argument("--key-file", type=Path, help="Path to binary file containing 132-byte activation key")
    parser.add_argument("--key-hex", type=str, help="132-byte activation key as HEX string")
    parser.add_argument("--from-pcap", type=Path, help="Path to .pcap/.pcapng file to extract key and VIN from")
    parser.add_argument("--save-key", type=Path, help="Save extracted key to specified binary file and exit")
    parser.add_argument("--identify", action="store_true", help="Read and print ECU identification (VIN, FW, serial) only")
    parser.add_argument("--get-seed", action="store_true", help="Request SecurityAccess seed and exit")
    parser.add_argument("--check-ssh", action="store_true", help="Check if SSH port 22 is listening on target")
    parser.add_argument("--timeout", type=float, default=6.0, help="Per-command socket timeout in seconds (default: 6.0)")
    parser.add_argument("--reboot-timeout", type=float, default=50.0, help="Timeout in seconds to wait for reboot (default: 50.0)")
    parser.add_argument("-v", "--verbose", action="store_true", help="Enable verbose debug logging")

    args = parser.parse_args()
    setup_logging(args.verbose)

    # Mode 1: Check SSH only
    if args.check_ssh:
        session = ActivationSession(args.ip, args.port, timeout=args.timeout)
        print(f"[*] Checking SSH (port 22) on {args.ip}...")
        if session.check_ssh_port():
            print(f"[SUCCESS] Port 22 is OPEN on {args.ip}!")
            print(f"Connect with: ssh -o HostKeyAlgorithms=+ssh-rsa root@{args.ip}")
            return 0
        else:
            print(f"[-] Port 22 is closed on {args.ip}")
            return 1

    # Extract key from PCAP if provided
    key_blob: bytes | None = None
    if args.from_pcap:
        print(f"[*] Extracting activation parameters from: {args.from_pcap}...")
        extracted = extract_from_pcap(args.from_pcap)
        print(f"    VIN:      {extracted['vin']}")
        print(f"    Firmware: {extracted['firmware']}")
        print(f"    Serial:   {extracted['serial']}")
        if extracted["seed"]:
            print(f"    Seed:     {extracted['seed'].hex()}")
        if extracted["key"]:
            print(f"    Key:      {len(extracted['key'])} bytes (hex: {extracted['key'].hex()[:32]}...)")
            key_blob = extracted["key"]

        if args.save_key:
            if not key_blob:
                print("[-] No key found in pcap file to save.")
                return 1
            args.save_key.write_bytes(key_blob)
            print(f"[+] Key saved to {args.save_key} ({len(key_blob)} bytes)")
            return 0

    # Read key from file or hex if specified
    if args.key_file:
        if not args.key_file.is_file():
            print(f"[-] Key file not found: {args.key_file}", file=sys.stderr)
            return 1
        key_blob = args.key_file.read_bytes()
        print(f"[*] Loaded key from {args.key_file} ({len(key_blob)} bytes)")
    elif args.key_hex:
        key_blob = bytes.fromhex(args.key_hex.strip())
        print(f"[*] Parsed key from hex string ({len(key_blob)} bytes)")

    # Initialize session
    session = ActivationSession(
        host=args.ip,
        port=args.port,
        key_blob=key_blob,
        timeout=args.timeout,
        reboot_timeout=args.reboot_timeout,
    )

    # Mode 2: Identification only
    if args.identify:
        try:
            info = session.run_identification()
            print("\n=== ECU Identification ===")
            print(f"VIN:      {info['vin']}")
            print(f"Firmware: {info['firmware']}")
            print(f"Serial:   {info['serial']}")
            return 0
        except Exception as e:
            print(f"[-] Identification failed: {e}", file=sys.stderr)
            return 1

    # Mode 3: Get Seed only
    if args.get_seed:
        try:
            session.run_identification()
            seed = session.request_seed()
            print("\n=== SecurityAccess Seed ===")
            print(f"VIN:  {session.vin}")
            print(f"Seed: {seed.hex()}")
            return 0
        except Exception as e:
            print(f"[-] Seed request failed: {e}", file=sys.stderr)
            return 1

    # Mode 4: Full Activation
    print("=" * 65)
    print(f"BMW EntryNav2 / NBT Evo SSH Activator")
    print(f"Target: {args.ip}:{args.port}")
    if key_blob:
        print(f"Key mode: Provided ({len(key_blob)} bytes)")
    else:
        print("Key mode: Direct / Keyless (attempting direct routine activation)")
    print("=" * 65)

    try:
        success = session.activate_ssh()
        if success:
            print("\n" + "=" * 65)
            print("[SUCCESS] SSH service has been permanently activated!")
            print(f"Connect with:")
            print(f"  ssh -o HostKeyAlgorithms=+ssh-rsa root@{args.ip}")
            print("=" * 65)
            return 0
        else:
            print("\n[!] Activation routines finished, but port 22 didn't respond immediately.")
            print(f"Try connecting manually:\n  ssh -o HostKeyAlgorithms=+ssh-rsa root@{args.ip}")
            return 0
    except ActivationError as e:
        print(f"\n[-] Activation failed: {e}", file=sys.stderr)
        return 2
    except ENETConnectionError as e:
        print(f"\n[-] Connection error: {e}", file=sys.stderr)
        return 3
    except KeyboardInterrupt:
        print("\n[!] Aborted by user.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
