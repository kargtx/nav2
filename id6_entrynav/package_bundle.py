#!/usr/bin/env python3
"""
Builds HMI zip assets and packages id6_entrynav_bundle.tar (armhf) for embedding into the Windows .exe installer.
"""

import hashlib
import shutil
import sys
import tarfile
from pathlib import Path


def md5_file(p: Path) -> str:
    h = hashlib.md5()
    with open(p, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def main():
    root = Path(__file__).parent.resolve()
    sys.path.insert(0, str(root / "plugins"))
    import build_assets
    build_assets.main()

    dist_dir = root / "dist"
    staging = dist_dir / "id6_entrynav_bundle"
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir(parents=True)

    # Copy setup.sh with Unix LF line endings
    setup_bytes = (root / "setup.sh").read_text(encoding="utf-8").replace("\r\n", "\n").encode("utf-8")
    (staging / "setup.sh").write_bytes(setup_bytes)

    # Copy daemon binary
    daemon_dst = staging / "opt" / "entrynav_apps" / "bin"
    daemon_dst.mkdir(parents=True)
    shutil.copy2(root / "build" / "arm" / "entrynav_diagd", daemon_dst / "entrynav_diagd")

    # Copy FaultCodes plugin
    fc_dst = staging / "opt" / "hmi" / "data" / "ro" / "Plugins" / "FaultCodes"
    fc_dst.mkdir(parents=True)
    shutil.copy2(root / "plugins" / "FaultCodes" / "FaultCodes.manifest", fc_dst / "FaultCodes.manifest")
    shutil.copy2(root / "plugins" / "FaultCodes" / "FaultCodes.xml", fc_dst / "FaultCodes.xml")
    shutil.copy2(root / "plugins" / "FaultCodes" / "FaultCodes_ALL_Texts.zip", fc_dst / "FaultCodes_ALL_Texts.zip")
    shutil.copy2(root / "plugins" / "FaultCodes" / "FaultCodes_ALL_Images.zip", fc_dst / "FaultCodes_ALL_Images.zip")
    shutil.copy2(root / "build" / "arm" / "libFaultCodes.so", fc_dst / "libFaultCodes.so")

    # Copy BoostDeck plugin
    bd_dst = staging / "opt" / "hmi" / "data" / "ro" / "Plugins" / "BoostDeck"
    bd_dst.mkdir(parents=True)
    shutil.copy2(root / "plugins" / "BoostDeck" / "BoostDeck.manifest", bd_dst / "BoostDeck.manifest")
    shutil.copy2(root / "plugins" / "BoostDeck" / "BoostDeck.xml", bd_dst / "BoostDeck.xml")
    shutil.copy2(root / "plugins" / "BoostDeck" / "BoostDeck_ALL_Texts.zip", bd_dst / "BoostDeck_ALL_Texts.zip")
    shutil.copy2(root / "plugins" / "BoostDeck" / "BoostDeck_ALL_Images.zip", bd_dst / "BoostDeck_ALL_Images.zip")
    shutil.copy2(root / "build" / "arm" / "libBoostDeck.so", bd_dst / "libBoostDeck.so")

    # Generate MD5SUMS
    md5_lines = []
    for p in sorted(staging.rglob("*")):
        if p.is_file() and p.name != "MD5SUMS":
            rel = p.relative_to(staging).as_posix()
            md5_lines.append(f"{md5_file(p)}  {rel}\n")
    (staging / "MD5SUMS").write_bytes("".join(md5_lines).encode("utf-8"))

    # Create tar bundle with Unix permissions
    tar_path = dist_dir / "id6_entrynav_bundle.tar"
    with tarfile.open(tar_path, "w") as tar:
        for p in sorted(staging.rglob("*")):
            arc = p.relative_to(staging).as_posix()
            ti = tar.gettarinfo(str(p), arcname=arc)
            if p.is_file():
                if p.suffix in (".sh", ".so") or p.name == "entrynav_diagd":
                    ti.mode = 0o755
                else:
                    ti.mode = 0o644
            tar.addfile(ti, open(p, "rb") if p.is_file() else None)

    print(f"Packaged {tar_path} ({tar_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
