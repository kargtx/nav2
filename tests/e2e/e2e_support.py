"""Shared opaque-box test infrastructure, oracle constants, validators, toolchain wrappers,
mock EntryEvo rootfs builder, and self-test golden/negative fixture generators.

Zero third-party dependencies: uses Python 3.14 stdlib plus Windows PowerShell 5.1,
Git sh.exe (never System32\\bash.exe), and MinGW-W64 g++.
"""

from __future__ import annotations

import atexit
import hashlib
import io
import ipaddress
import json
import os
import re
import shutil
import socket
import subprocess
import tempfile
import xml.etree.ElementTree as ET
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Iterable

DEFAULT_REPO_ROOT = Path(r"d:\projects\nav2")
GIT_SH_CANDIDATES = (
    Path(r"C:\Program Files\Git\bin\sh.exe"),
    Path(r"C:\Program Files\Git\usr\bin\sh.exe"),
)

EXPECTED_ROOT_DIRS = (
    "bin",
    "boot",
    "Data",
    "etc",
    "home",
    "lib",
    "opt",
    "sbin",
    "usr",
    "var",
)

EXPECTED_OPT_DIRS = (
    ".entrynav-boostdeck.old",
    ".ids",
    "hmi",
    "iba",
    "navd",
    "navid",
    "pal",
    "speech",
)

EXPECTED_PLUGINS = (
    "AAEntryNav",
    "CPEntryNav",
    "EngineCodes",
    "ShiftDeck",
    "SXDriveG",
)

EXPECTED_RUNTIME_ABSENT_DIRS = ("proc", "sys", "dev", "run", "tmp")

EXPECTED_FRAMEWORK_MD5S = {
    "libAppFramework.A.so": "14fcb3e553d14e6ad1d181f976909b33",
    "libCoreFramework.A.so": "696a67f44edc0c781a86c11c28bda0e4",
}

REPORT_DOCS = (
    "docs/01_FILESYSTEM_AND_OS.md",
    "docs/02_NETWORK_SSH_AND_SECURITY.md",
    "docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md",
    "docs/04_HMI_AND_MENU_PLUGINS.md",
    "docs/05_SXDRIVE_GAP_AND_DESIGN.md",
    "docs/06_PATH_VERIFICATION_CHECKLIST.md",
)

ALL_REPORT_FILES = ("README.md",) + REPORT_DOCS

_SESSION_SELF_TEST_TMPDIR: tempfile.TemporaryDirectory[str] | None = None
_SESSION_GOLDEN_ROOT: Path | None = None


def get_e2e_mode() -> str:
    mode = (os.environ.get("NAV2_E2E_MODE") or os.environ.get("E2E_MODE") or "live").strip().lower()
    if mode not in ("live", "self-test"):
        return "live"
    return mode


def get_target_root() -> Path:
    explicit = os.environ.get("NAV2_E2E_TARGET_ROOT") or os.environ.get("E2E_TARGET_ROOT")
    if explicit:
        return Path(explicit)
    if get_e2e_mode() == "self-test":
        return get_or_create_session_golden_root()
    return DEFAULT_REPO_ROOT


def get_or_create_session_golden_root() -> Path:
    global _SESSION_SELF_TEST_TMPDIR, _SESSION_GOLDEN_ROOT
    if _SESSION_GOLDEN_ROOT is not None and _SESSION_GOLDEN_ROOT.exists():
        return _SESSION_GOLDEN_ROOT
    _SESSION_SELF_TEST_TMPDIR = tempfile.TemporaryDirectory(prefix="nav2_e2e_golden_")
    _SESSION_GOLDEN_ROOT = Path(_SESSION_SELF_TEST_TMPDIR.name) / "workspace"
    build_golden_workspace(_SESSION_GOLDEN_ROOT)

    def _cleanup() -> None:
        global _SESSION_SELF_TEST_TMPDIR, _SESSION_GOLDEN_ROOT
        if _SESSION_SELF_TEST_TMPDIR is not None:
            try:
                _SESSION_SELF_TEST_TMPDIR.cleanup()
            except OSError:
                pass
            _SESSION_SELF_TEST_TMPDIR = None
            _SESSION_GOLDEN_ROOT = None

    atexit.register(_cleanup)
    return _SESSION_GOLDEN_ROOT


def read_utf8_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def require_file(path: Path, label: str = "") -> str:
    if not path.is_file():
        raise AssertionError(f"Missing required file: {label or path}")
    text = read_utf8_text(path)
    if not text.strip():
        raise AssertionError(f"File is empty: {label or path}")
    return text


def has_markdown_headings(text: str, min_headings: int = 2) -> bool:
    headings = re.findall(r"(?m)^#{1,6}\s+\S+", text)
    return len(headings) >= min_headings


def md5_file(path: Path) -> str:
    h = hashlib.md5()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------------
# Path Citation Extractor & Directory Coverage Auditor (F1, F4, F7)
# ---------------------------------------------------------------------------

_ABSENCE_MARKERS_RE = re.compile(
    r"(?:\babsent\b|"
    r"\bmissing\s+(?:on\s+disk|from\s+scpfiles|in\s+scpfiles|from\s+dump|in\s+dump|files?|dirs?|director(?:y|ies)|paths?|binar(?:y|ies)|librar(?:y|ies))\b|"
    r"\bdoes not exist\b|\bdo not exist\b|\bnot exist\b|"
    r"\bnot present\b|\bno such\b|\bnon-?existent\b|\bunavailable\b|\bomitted\b|"
    r"\bexcluded\b|\bnot copied\b|\bnot shipped\b|\bnot in scpfiles\b|\bnot found\b|"
    r"отсутств\w*|не\s+существ\w*|не\s+найден\w*|нет\s+в\s+scpfiles|"
    r"не\s+скопирован\w*|не\s+обнаружен\w*|пропущен\w*|❌)",
    re.IGNORECASE,
)

_TABLE_STATUS_ABSENT_RE = re.compile(
    r"^\s*[*_`~]*\s*(?:absent|missing|non-?existent|not\s+present|not\s+shipped|not\s+found|отсутств\w*|не\s+существ\w*|❌)\s*[*_`~]*\s*$",
    re.IGNORECASE,
)

_SCPFILES_TOKEN_RE = re.compile(
    r"(?:(?:[A-Za-z]:[/\\])?(?:projects[/\\]nav2[/\\])?)?scpfiles[/\\]((?:[^\s`\"'<>()\[\]|,;{}]|\{[^{}\s]+\})+)",
    re.IGNORECASE,
)


def _strip_trailing_punct(token: str) -> str:
    # Preserve trailing '*' if it looks like a glob (e.g. etc/firewall/*.rules or opt/pal/*)
    # Preserve trailing '}' if it closes a brace expansion (e.g. opt/{hmi,speech})
    while token and (
        token[-1] in ".,;:)]'\"`" or (token[-1] == "}" and "{" not in token)
    ):
        token = token[:-1]
    return token


def _expand_braces(rel_path: str) -> list[str]:
    m = re.search(r"\{([^{}]+)\}", rel_path)
    if not m:
        return [rel_path]
    prefix = rel_path[: m.start()]
    suffix = rel_path[m.end() :]
    options = [opt.strip() for opt in m.group(1).split(",") if opt.strip()]
    results: list[str] = []
    for opt in options:
        results.extend(_expand_braces(prefix + opt + suffix))
    return results


@dataclass
class CitationExtraction:
    positive: list[tuple[int, str, str]] = field(default_factory=list)
    documented_absent: list[tuple[int, str, str]] = field(default_factory=list)
    traversal_violations: list[tuple[int, str]] = field(default_factory=list)


def extract_scpfiles_citations(text: str) -> CitationExtraction:
    result = CitationExtraction()
    in_absent_section = False
    for lineno, line in enumerate(text.splitlines(), start=1):
        stripped = line.strip()
        if re.match(r"^#{1,6}\s+", stripped):
            in_absent_section = bool(
                re.search(
                    r"(?:absent|missing|non-?existent|runtime[- ]only|отсутств|не\s+существ)",
                    stripped,
                    re.IGNORECASE,
                )
            )
        matches = list(_SCPFILES_TOKEN_RE.finditer(line))
        for idx, match in enumerate(matches):
            raw_rel = _strip_trailing_punct(match.group(1))
            if not raw_rel:
                continue
            norm = raw_rel.replace("\\", "/").lstrip("/")
            if not norm:
                continue
            parts = [p for p in norm.split("/") if p]
            if ".." in parts:
                result.traversal_violations.append((lineno, match.group(0)))
                continue

            # Determine local clause/table-cell context (excluding other clauses and other tokens)
            # so a trailing absence statement cannot rescue an earlier positive path on the same line.
            is_table_row = stripped.startswith("|")
            absent_here = False
            if is_table_row:
                left_pipe = line.rfind("|", 0, match.start())
                right_pipe = line.find("|", match.end())
                cell_start = 0 if left_pipe == -1 else left_pipe + 1
                cell_end = len(line) if right_pipe == -1 else right_pipe
                cell_wo_match = line[cell_start : match.start()] + " " + line[match.end() : cell_end]
                if _ABSENCE_MARKERS_RE.search(cell_wo_match):
                    absent_here = True
                else:
                    # Check other table cells ONLY if they are explicit existence-status cells
                    # (never exempting arbitrary prose or boolean `false`).
                    other_cells = (line[:cell_start] + "|" + line[cell_end:]).split("|")
                    for cell in other_cells:
                        if _TABLE_STATUS_ABSENT_RE.match(cell):
                            absent_here = True
                            break
            else:
                prev_token_end = matches[idx - 1].end() if idx > 0 else 0
                next_token_start = matches[idx + 1].start() if idx + 1 < len(matches) else len(line)
                raw_before = line[max(prev_token_end, match.start() - 60) : match.start()]
                raw_after = line[match.end() : min(next_token_start, match.end() + 80)]
                # Stop at clause boundaries (; or sentence period)
                before_parts = re.split(r"(?:;|\.\s+|[!?]\s+)", raw_before)
                before_ctx = before_parts[-1] if before_parts else raw_before
                after_ctx = re.split(r"(?:;|\.\s+|[!?]\s+)", raw_after, maxsplit=1)[0]
                local_clause = f"{before_ctx} {after_ctx}"
                absent_here = bool(_ABSENCE_MARKERS_RE.search(local_clause))

            if not absent_here and in_absent_section:
                absent_here = True

            if absent_here:
                result.documented_absent.append((lineno, match.group(0), norm))
            else:
                result.positive.append((lineno, match.group(0), norm))
    return result


def resolve_scpfiles_citation(scpfiles_root: Path, rel_norm: str) -> tuple[bool, str]:
    base_resolved = scpfiles_root.resolve()
    candidates = _expand_braces(rel_norm.rstrip("/"))
    for cand in candidates:
        if not cand:
            continue
        if "*" in cand or "?" in cand:
            try:
                matches = list(scpfiles_root.glob(cand))
            except OSError as exc:
                return False, f"glob error for {cand}: {exc}"
            if not matches:
                return False, f"glob matched 0 entries: scpfiles/{cand}"
            continue
        target = scpfiles_root / cand
        try:
            resolved = target.resolve()
        except OSError as exc:
            return False, f"resolve error for {cand}: {exc}"
        if resolved != base_resolved and base_resolved not in resolved.parents:
            return False, f"path escapes scpfiles root: {cand}"
        if not target.exists():
            return False, f"missing on disk: scpfiles/{cand}"
    return True, "ok"


def audit_scpfiles_citations(
    report_files: Iterable[Path], scpfiles_root: Path
) -> tuple[bool, list[str], int]:
    errors: list[str] = []
    total_positive = 0
    for report_path in report_files:
        text = read_utf8_text(report_path)
        extracted = extract_scpfiles_citations(text)
        for lineno, raw in extracted.traversal_violations:
            errors.append(f"{report_path.name}:{lineno}: path traversal outside scpfiles: {raw}")
        for lineno, raw, norm in extracted.positive:
            total_positive += 1
            ok, msg = resolve_scpfiles_citation(scpfiles_root, norm)
            if not ok:
                errors.append(f"{report_path.name}:{lineno}: {msg} (raw={raw})")
    return len(errors) == 0, errors, total_positive


def _dir_mentioned_in_reports(dir_name: str, combined_text: str, is_opt_child: bool = False) -> bool:
    escaped = re.escape(dir_name)
    if is_opt_child:
        pattern = re.compile(
            rf"(?:scpfiles[/\\]opt[/\\]|/opt/|`|(?:\|\s*)|(?<=[\s(/\\])){escaped}(?=$|[/\\`\s|,;:.)])"
        )
        return bool(pattern.search(combined_text))
    # For top-level dirs (bin, boot, Data, etc, home, lib, opt, sbin, usr, var),
    # avoid matching ordinary English prose words like "home" or "var" unless formatted as a path/token.
    if dir_name == "Data":
        pattern = re.compile(
            r"(?:scpfiles[/\\]|/|`|(?:\|\s*)|(?<=[\s(*•\-]))Data(?=$|[/\\`\s|,;:.)*])"
        )
    else:
        pattern = re.compile(
            rf"(?:scpfiles[/\\]|/|`|(?:\|\s*)|(?<=[\s(*•\-])){escaped}(?=/|`|(?:\s*\|)|(?=\s*[/,\)]))",
        )
        # Also allow bare `dir_name` inside bullet/table rows or comma-separated lists like `(bin, boot, Data, ...)`
        list_pattern = re.compile(rf"(?:^|[\s(`|,/]){escaped}(?=[,`\s|/)])", re.MULTILINE)
        return bool(pattern.search(combined_text) or list_pattern.search(combined_text))
    return bool(pattern.search(combined_text))


def check_root_dir_coverage(combined_text: str, scpfiles_root: Path | None = None) -> list[str]:
    expected = list(EXPECTED_ROOT_DIRS)
    if scpfiles_root is not None and scpfiles_root.is_dir():
        actual = sorted(p.name for p in scpfiles_root.iterdir() if p.is_dir())
        for d in actual:
            if d not in expected:
                expected.append(d)
    missing: list[str] = []
    for d in expected:
        if not _dir_mentioned_in_reports(d, combined_text, is_opt_child=False):
            missing.append(d)
    return missing


def check_opt_dir_coverage(combined_text: str, scpfiles_root: Path | None = None) -> list[str]:
    expected = list(EXPECTED_OPT_DIRS)
    if scpfiles_root is not None and (scpfiles_root / "opt").is_dir():
        actual = sorted(p.name for p in (scpfiles_root / "opt").iterdir() if p.is_dir())
        for d in actual:
            if d not in expected:
                expected.append(d)
    missing: list[str] = []
    for d in expected:
        if not _dir_mentioned_in_reports(d, combined_text, is_opt_child=True):
            missing.append(d)
    return missing


# ---------------------------------------------------------------------------
# Report Validators (F1 - F7) — shared by Tier 1, Tier 2 mutations, Tier 3, Tier 4
# ---------------------------------------------------------------------------

def validate_report_f1(target_root: Path) -> list[str]:
    errors: list[str] = []
    readme = target_root / "README.md"
    doc01 = target_root / "docs" / "01_FILESYSTEM_AND_OS.md"
    if not readme.is_file() or not readme.read_text(encoding="utf-8").strip():
        errors.append("README.md missing or empty")
    if not doc01.is_file() or not doc01.read_text(encoding="utf-8").strip():
        errors.append("docs/01_FILESYSTEM_AND_OS.md missing or empty")
        return errors

    text01 = read_utf8_text(doc01)
    if not has_markdown_headings(text01, min_headings=2):
        errors.append("docs/01_FILESYSTEM_AND_OS.md lacks structured Markdown headings")

    scpfiles_root = target_root / "scpfiles"
    missing_roots = check_root_dir_coverage(text01, scpfiles_root if scpfiles_root.is_dir() else None)
    if missing_roots:
        errors.append(f"docs/01_FILESYSTEM_AND_OS.md omits root directories: {missing_roots}")

    if not re.search(r"(?:dereferenc|symlink|символическ\w*\s+ссылк|разыменован)", text01, re.IGNORECASE):
        errors.append("docs/01_FILESYSTEM_AND_OS.md omits dereferenced symlink observation")

    for runtime_dir in EXPECTED_RUNTIME_ABSENT_DIRS:
        if not re.search(rf"(?:/|\b){runtime_dir}\b", text01):
            errors.append(f"docs/01_FILESYSTEM_AND_OS.md omits runtime/absent dir /{runtime_dir}")

    for empty_dir in ("navd", "navid", "xdrive", "pal"):
        if empty_dir not in text01:
            errors.append(f"docs/01_FILESYSTEM_AND_OS.md omits empty dir reference: {empty_dir}")

    if scpfiles_root.is_dir():
        ok, cite_errors, count = audit_scpfiles_citations([doc01], scpfiles_root)
        if count == 0:
            errors.append("docs/01_FILESYSTEM_AND_OS.md has 0 positive scpfiles path citations")
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f2(target_root: Path) -> list[str]:
    errors: list[str] = []
    doc01 = target_root / "docs" / "01_FILESYSTEM_AND_OS.md"
    if not doc01.is_file() or not doc01.read_text(encoding="utf-8").strip():
        return ["docs/01_FILESYSTEM_AND_OS.md missing or empty"]
    text = read_utf8_text(doc01)

    if "Alpine EntryEvo Sample Distro 1.5.1" not in text:
        errors.append("Missing OS distro string 'Alpine EntryEvo Sample Distro 1.5.1'")
    if "3.12.25-FR21.0" not in text:
        errors.append("Missing kernel version '3.12.25-FR21.0'")
    if not re.search(r"(?:DRA7|J6|Jacinto\s*6)", text, re.IGNORECASE) or not re.search(
        r"(?:armhf|armv7|ARM)", text, re.IGNORECASE
    ):
        errors.append("Missing TI DRA7xx/J6 ARMhf hardware architecture identification")
    if "2.15" not in text or not re.search(r"glibc|eglibc|libc", text, re.IGNORECASE):
        errors.append("Missing glibc 2.15 identification")
    if "earlystarter" not in text or "systemd" not in text:
        errors.append("Missing two-stage init (earlystarter -> systemd)")
    if not re.search(r"(?:winston|bootwart-daemon)", text, re.IGNORECASE):
        errors.append("Missing early boot daemon (winston / bootwart-daemon)")

    for unit in (
        "platform.target",
        "focussed.target",
        "unfocussed.target",
        "lazy.target",
        "multi-user.target",
        "navigation.path",
        "connectivity.path",
    ):
        if unit not in text:
            errors.append(f"Missing systemd unit: {unit}")

    # Check mount layout: `/` must be documented as `ro` (not `rw` by default)
    if re.search(
        r"(?:rootfs\s+/\s+auto\s+rw\b|`/`[^.\n]{0,40}\bmounted\s+rw\b|корень\s+`/`[^.\n]{0,40}\bв\s+режиме\s+rw\b)",
        text,
        re.IGNORECASE,
    ):
        errors.append("Incorrectly claims rootfs / is mounted rw by default")
    if not re.search(r"(?:\bro\b|read[- ]only|только\s+(?:для\s+)?чтени)", text, re.IGNORECASE):
        errors.append("Missing read-only (ro) rootfs documentation")
    if "/var/local" not in text or "noexec" not in text:
        errors.append("Missing /var/local rw,nosuid,nodev,noexec storage documentation")
    if not re.search(r"(?:aufs_mount\.sh|/opt/app/cisu)", text):
        errors.append("Missing /opt/app/cisu / aufs_mount.sh documentation")
    if "tmpfs" not in text or "phram" not in text:
        errors.append("Missing tmpfs / phram storage documentation")

    scpfiles_root = target_root / "scpfiles"
    if scpfiles_root.is_dir():
        ok, cite_errors, _ = audit_scpfiles_citations([doc01], scpfiles_root)
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f3(target_root: Path) -> list[str]:
    errors: list[str] = []
    doc02 = target_root / "docs" / "02_NETWORK_SSH_AND_SECURITY.md"
    if not doc02.is_file() or not doc02.read_text(encoding="utf-8").strip():
        return ["docs/02_NETWORK_SSH_AND_SECURITY.md missing or empty"]
    text = read_utf8_text(doc02)
    if not has_markdown_headings(text, min_headings=2):
        errors.append("docs/02_NETWORK_SSH_AND_SECURITY.md lacks structured headings")

    for token in ("net-init.sh", "vbr0", "192.168.11.11", "eth0", "icec0"):
        if token not in text:
            errors.append(f"Missing network bridge token: {token}")
    for vlan in ("73", "77", "80"):
        if not re.search(rf"(?:vbr0\.{vlan}|\bVLAN\s*{vlan}\b|\b{vlan}\b)", text, re.IGNORECASE):
            errors.append(f"Missing VLAN {vlan} documentation")
    if not re.search(r"iptables\.rules", text) or "DROP" not in text:
        errors.append("Missing iptables.rules default DROP documentation")
    if "iptables-firewall" not in text or "/etc/firewall" not in text:
        errors.append("Missing iptables-firewall / /etc/firewall/*.rules documentation")

    if "shadow-odp" not in text or "/run/backdoor" not in text or "sshd.rules" not in text:
        errors.append("Missing shadow-odp / /run/backdoor / sshd.rules gate documentation")
    if re.search(
        r"(?:port\s*22[^.\n]{0,50}unconditionally\s+open|порт\s*22[^.\n]{0,50}открыт\s+всегда\s+без\s+/run/backdoor)",
        text,
        re.IGNORECASE,
    ):
        errors.append("Falsely claims port 22 is unconditionally open without /run/backdoor")

    if "sshd.socket" not in text or "sshd_config" not in text or "sftp-server" not in text:
        errors.append("Missing sshd.socket / sshd_config / sftp-server documentation")
    if re.search(r"PermitRootLogin\s+no\b", text, re.IGNORECASE):
        errors.append("Contradicts sshd_config by claiming PermitRootLogin no")
    if not re.search(r"PermitRootLogin\s+yes\b", text, re.IGNORECASE):
        errors.append("Missing PermitRootLogin yes from sshd_config")
    if not re.search(r"PermitEmptyPasswords\s+yes\b", text, re.IGNORECASE):
        errors.append("Missing PermitEmptyPasswords yes from sshd_config")

    scpfiles_root = target_root / "scpfiles"
    if scpfiles_root.is_dir():
        ok, cite_errors, _ = audit_scpfiles_citations([doc02], scpfiles_root)
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f4(target_root: Path) -> list[str]:
    errors: list[str] = []
    doc03 = target_root / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md"
    if not doc03.is_file() or not doc03.read_text(encoding="utf-8").strip():
        return ["docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md missing or empty"]
    text = read_utf8_text(doc03)
    if not has_markdown_headings(text, min_headings=2):
        errors.append("docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md lacks structured headings")

    if not re.search(r"D-?Bus", text, re.IGNORECASE):
        errors.append("Missing D-Bus documentation")
    if not re.search(r"SOME/?IP", text, re.IGNORECASE):
        errors.append("Missing SOME/IP documentation")
    if not re.search(r"vMOST", text, re.IGNORECASE):
        errors.append("Missing vMOST documentation")
    if not re.search(r"\bICEC\b|icecd", text, re.IGNORECASE):
        errors.append("Missing ICEC / icecd documentation")
    if not re.search(r"\bDLT\b|dlt-daemon|a15_dlt_manager", text, re.IGNORECASE):
        errors.append("Missing DLT documentation")

    if not re.search(r"PersistencyManager|PersisMgr", text, re.IGNORECASE) or "/Data/mnt-c" not in text:
        errors.append("Missing PersistencyManager / /Data/mnt-c documentation")
    if "/var/local/data/pcl" not in text:
        errors.append("Missing /var/local/data/pcl documentation")
    if not re.search(r"browserd", text, re.IGNORECASE) or not re.search(r"AppFS|NetFront", text, re.IGNORECASE):
        errors.append("Missing browserd / AppFS documentation")

    for opt_sub in EXPECTED_OPT_DIRS:
        if not _dir_mentioned_in_reports(opt_sub, text, is_opt_child=True):
            errors.append(f"docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md omits /opt/{opt_sub}")

    if "iba_swe1.bigfile" not in text:
        errors.append("Missing /opt/iba iba_swe1.bigfile documentation")
    if not re.search(r"Nuance|NATP", text, re.IGNORECASE):
        errors.append("Missing /opt/speech Nuance NATP documentation")
    for data_sub in ("mnt-backup", "mnt-c", "mnt-wt"):
        if data_sub not in text:
            errors.append(f"Missing /Data/{data_sub} documentation")
    if "/var/local/data" not in text:
        errors.append("Missing /var/local/data documentation")

    scpfiles_root = target_root / "scpfiles"
    if scpfiles_root.is_dir():
        ok, cite_errors, _ = audit_scpfiles_citations([doc03], scpfiles_root)
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f5(target_root: Path) -> list[str]:
    errors: list[str] = []
    doc04 = target_root / "docs" / "04_HMI_AND_MENU_PLUGINS.md"
    if not doc04.is_file() or not doc04.read_text(encoding="utf-8").strip():
        return ["docs/04_HMI_AND_MENU_PLUGINS.md missing or empty"]
    text = read_utf8_text(doc04)

    if "HmiMain3D" not in text:
        errors.append("Missing HmiMain3D reference")
    tech_hits = sum(1 for t in ("C++", "OpenGL", "Lua", "Protobuf") if re.search(re.escape(t), text, re.IGNORECASE))
    if tech_hits < 3:
        errors.append("HmiMain3D engine stack (C++/OpenGL/Lua/Protobuf) inadequately documented")

    # Ensure Qt/QML is NOT claimed as the HMI framework
    for line in text.splitlines():
        if re.search(r"\b(?:Qt|QML|Qt/QML)\b", line, re.IGNORECASE):
            if not re.search(
                r"(?:\bnot\b|\bno\b|\bnever\b|\bunlike\b|\bneither\b|\bwithout\b|"
                r"\bне\b|\bбез\b|\bвместо\b|\bотсутств\w*|отказ)",
                line,
                re.IGNORECASE,
            ):
                errors.append(f"Unnegated Qt/QML claim on line: {line.strip()!r}")

    if "pluginAppInfo" not in text or "apiVersion" not in text:
        errors.append("Missing pluginAppInfo / apiVersion ABI documentation")
    if not re.search(r"(?:create_app|destroy_app)", text):
        errors.append("Missing create_app / destroy_app ABI documentation")
    if "libAppFramework.A.so" not in text or "libCoreFramework.A.so" not in text:
        errors.append("Missing libAppFramework.A.so / libCoreFramework.A.so references")

    if not re.search(r"\.manifest\b", text) or "Etch" not in text or "entryButton" not in text:
        errors.append("Missing .manifest / Etch / entryButton plugin mechanism details")
    if not re.search(r"\.zip\b|ZIP", text, re.IGNORECASE):
        errors.append("Missing ZIP resource DB documentation")

    for plug in EXPECTED_PLUGINS:
        if plug not in text:
            errors.append(f"Missing plugin documentation: {plug}")

    for tok in ("ena-gateway", "entrynav-engine-codes.rules", "libSXDriveG.so"):
        if tok not in text:
            errors.append(f"Missing plugin artifact token: {tok}")

    if "ELFplaceholder" not in text:
        errors.append("Missing SXDriveG libSXDriveG.so ELFplaceholder skeleton observation")
    if re.search(
        r"libSXDriveG\.so[^.\n]{0,60}(?:working|compiled|valid)\s+ARMhf\s+(?:ELF|binary)",
        text,
        re.IGNORECASE,
    ):
        errors.append("Falsely claims libSXDriveG.so in scpfiles is a working ARMhf binary")

    scpfiles_root = target_root / "scpfiles"
    if scpfiles_root.is_dir():
        ok, cite_errors, _ = audit_scpfiles_citations([doc04], scpfiles_root)
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f6(target_root: Path) -> list[str]:
    errors: list[str] = []
    doc05 = target_root / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md"
    if not doc05.is_file() or not doc05.read_text(encoding="utf-8").strip():
        return ["docs/05_SXDRIVE_GAP_AND_DESIGN.md missing or empty"]
    text = read_utf8_text(doc05)

    for tok in ("vbr0", "6811", "DIAGADR10", "6801", "HSFZ", "UDS"):
        if tok not in text:
            errors.append(f"Missing confirmed diagnostic transport spec token: {tok}")

    for tok in ("SXDriveG.manifest", "SXDriveG.xml", "libSXDriveG.so"):
        if tok not in text:
            errors.append(f"Missing SXDriveG skeleton token: {tok}")

    # Must explicitly state VTG/LMV ECU address & UDS xDrive disable commands are absent
    if not re.search(r"\b(?:VTG|LMV)\b", text):
        errors.append("Missing VTG/LMV ECU reference in gap analysis")
    if not re.search(
        r"(?:absent|missing|not\s+present|not\s+found|no\s+.*uds|отсутств|не\s+найден|не\s+обнаружен|нет\s+.*команд)",
        text,
        re.IGNORECASE,
    ):
        errors.append("Missing explicit statement that G-series xDrive UDS commands are absent in scpfiles")

    # Anti-fabrication: check that no unverified UDS bytes or CM_DriveTwo2 are claimed as working/confirmed
    for m in re.finditer(r"CM_DriveTwo2", text):
        ctx = text[max(0, m.start() - 400) : min(len(text), m.end() + 250)]
        if not re.search(
            r"(?:inapplicab|not\s+applicab|cannot\s+be\s+used|not\s+for\s+G|"
            r"неприменим|не\s+применим|не\s+могут\s+использоваться|не\s+подходит|только\s+для\s+M)",
            ctx,
            re.IGNORECASE,
        ):
            errors.append(f"CM_DriveTwo2 mentioned without explaining why it is inapplicable: {ctx.strip()!r}")

    if "CM_DriveTwo2" not in text:
        errors.append("Missing explanation of why M-car CM_DriveTwo2 is inapplicable to G-series EntryEvo")

    # Reject any claim asserting a confirmed VTG/LMV ECU address or UDS command from scpfiles
    for pat in (
        r"(?<!not\s)(?<!never\s)(?:confirmed|found\s+in\s+scpfiles|verified\s+from\s+scpfiles)[^.\n]{0,120}(?:(?:0x)?31\s+(?:0x)?01|RoutineControl|(?:0x)?27\s+(?:0x)?0[0-9a-f]|SecurityAccess|(?:0x)?2E\s+(?:0x)?[0-9a-f]{2}|WriteDataByIdentifier|(?:0x)?2F\s+(?:0x)?[0-9a-f]{2}|IOControl|0x18|0x29|0x72)",
        r"(?<!не\s)(?:подтверждён\w*|найден\w*\s+в\s+scpfiles)[^.\n]{0,120}(?:(?:0x)?31\s+(?:0x)?01|RoutineControl|(?:0x)?27\s+(?:0x)?0[0-9a-f]|SecurityAccess|(?:0x)?2E\s+(?:0x)?[0-9a-f]{2}|WriteDataByIdentifier|(?:0x)?2F\s+(?:0x)?[0-9a-f]{2}|IOControl|0x18|0x29|0x72)",
    ):
        if re.search(pat, text, re.IGNORECASE):
            errors.append("Falsely claims unverified VTG/LMV ECU address or UDS command came from scpfiles")

    # Also reject unnegated assertions of concrete VTG/LMV ECU hex addresses or xDrive UDS command sequences
    _neg_line_re = re.compile(
        r"(?:absent|missing|not\s+present|not\s+found|no\s+.*uds|cannot|inapplicab|forbid|prohibit|"
        r"never\s+hardcode|unconfirmed|unverified|отсутств|не\s+найден|не\s+обнаружен|"
        r"нет\s+ни\s+одного|запрещ|неподтвержд|неприменим)",
        re.IGNORECASE,
    )
    for lineno, line in enumerate(text.splitlines(), start=1):
        if re.search(r"\b(?:VTG|LMV|xDrive|2WD|AWD)\b", line, re.IGNORECASE) and not _neg_line_re.search(line):
            if re.search(
                r"\b(?:(?:0x)?31\s+(?:0x)?01|(?:0x)?27\s+(?:0x)?0[0-9a-f]|(?:0x)?2E\s+(?:0x)?[0-9a-f]{2}|(?:0x)?2F\s+(?:0x)?[0-9a-f]{2})\b",
                line,
                re.IGNORECASE,
            ) or re.search(
                r"(?:ECU|VTG|LMV|address|addr|адрес|ЭБУ)[^.\n]{0,35}\b0x(?:18|19|29|40|72)\b",
                line,
                re.IGNORECASE,
            ):
                errors.append(
                    f"Line {lineno} asserts unverified VTG/LMV ECU address or UDS command without absence/prohibition context: {line.strip()!r}"
                )

    if "sxdrive-profile.conf" not in text or "UNCONFIGURED_ECU_PROFILE" not in text:
        errors.append("Missing externalized safety contract (sxdrive-profile.conf / UNCONFIGURED_ECU_PROFILE)")

    scpfiles_root = target_root / "scpfiles"
    if scpfiles_root.is_dir():
        ok, cite_errors, _ = audit_scpfiles_citations([doc05], scpfiles_root)
        if not ok:
            errors.extend(cite_errors)
    return errors


def validate_report_f7(target_root: Path) -> list[str]:
    errors: list[str] = []
    scpfiles_root = target_root / "scpfiles"
    report_paths = [target_root / rel for rel in ALL_REPORT_FILES]
    missing_reports = [rel for rel, p in zip(ALL_REPORT_FILES, report_paths) if not p.is_file()]
    if missing_reports:
        errors.append(f"Missing report files: {missing_reports}")
        return errors

    combined_texts: list[str] = []
    for rel, path in zip(ALL_REPORT_FILES, report_paths):
        txt = read_utf8_text(path)
        combined_texts.append(txt)
        if not txt.strip():
            errors.append(f"Empty report file: {rel}")
        ext = extract_scpfiles_citations(txt)
        if not ext.positive and rel != "README.md":
            errors.append(f"Report {rel} has 0 positive scpfiles path citations")

    combined = "\n".join(combined_texts)

    if not scpfiles_root.is_dir():
        errors.append(f"Missing scpfiles root directory: {scpfiles_root}")
        return errors

    ok, cite_errors, total_pos = audit_scpfiles_citations(report_paths, scpfiles_root)
    if total_pos == 0:
        errors.append("No positive scpfiles path citations found across reports")
    if not ok:
        errors.extend(cite_errors)

    missing_roots = check_root_dir_coverage(combined, scpfiles_root)
    if missing_roots:
        errors.append(f"Root directories missing from report coverage: {missing_roots}")

    missing_opts = check_opt_dir_coverage(combined, scpfiles_root)
    if missing_opts:
        errors.append(f"/opt directories missing from report coverage: {missing_opts}")

    # Checklist doc06 verification
    doc06 = target_root / "docs" / "06_PATH_VERIFICATION_CHECKLIST.md"
    txt06 = read_utf8_text(doc06)
    for doc_name in (
        "01_FILESYSTEM_AND_OS.md",
        "02_NETWORK_SSH_AND_SECURITY.md",
        "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md",
        "04_HMI_AND_MENU_PLUGINS.md",
        "05_SXDRIVE_GAP_AND_DESIGN.md",
    ):
        if doc_name not in txt06:
            errors.append(f"Checklist 06 omits report {doc_name}")
    if re.search(r"(?m)^\s*[-*]\s+\[\s\]", txt06):
        errors.append("Checklist 06 contains unchecked [ ] items")
    if not re.search(r"(?:\[x\]|PASS|OK|100%|VERIFIED|ПОДТВЕРЖД)", txt06, re.IGNORECASE):
        errors.append("Checklist 06 lacks positive verification status markers")

    return errors


# ---------------------------------------------------------------------------
# Host Toolchain Helpers (PowerShell 5.1, Git sh.exe, MinGW g++)
# ---------------------------------------------------------------------------

def find_powershell_exe() -> Path:
    system32_ps = Path(r"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe")
    if system32_ps.is_file():
        return system32_ps
    found = shutil.which("powershell.exe") or shutil.which("powershell")
    if found:
        return Path(found)
    raise AssertionError("Windows PowerShell (powershell.exe) not found on host")


def parse_ps1_ast(ps1_path: Path) -> dict[str, Any]:
    if not ps1_path.is_file():
        raise AssertionError(f"PowerShell script missing: {ps1_path}")
    ps_exe = find_powershell_exe()
    helper = (
        "$tokens = $null; $errors = $null; "
        "$ast = [System.Management.Automation.Language.Parser]::ParseFile($env:NAV2_PS1_PATH, [ref]$tokens, [ref]$errors); "
        "$errList = @($errors | ForEach-Object { @{ line = $_.Extent.StartLineNumber; message = $_.Message } }); "
        "$paramList = @(); "
        "if ($ast.ParamBlock -and $ast.ParamBlock.Parameters) { "
        "  foreach ($p in $ast.ParamBlock.Parameters) { "
        "    $vset = @(); "
        "    foreach ($a in $p.Attributes) { "
        "      if ($a.TypeName.Name -eq 'ValidateSet') { "
        "        $vset += @($a.PositionalArguments | ForEach-Object { $_.Value }) "
        "      } "
        "    }; "
        "    $paramList += @{ "
        "      name = $p.Name.VariablePath.UserPath; "
        "      default = if ($p.DefaultValue) { $p.DefaultValue.Extent.Text } else { $null }; "
        "      validateSet = $vset "
        "    } "
        "  } "
        "}; "
        "@{ errors = $errList; params = $paramList } | ConvertTo-Json -Depth 6"
    )
    env = os.environ.copy()
    env["NAV2_PS1_PATH"] = str(ps1_path)
    proc = subprocess.run(
        [str(ps_exe), "-NoProfile", "-NonInteractive", "-Command", helper],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        timeout=30,
    )
    if proc.returncode != 0:
        raise AssertionError(f"PowerShell AST invocation failed ({proc.returncode}): {proc.stderr}")
    data = json.loads(proc.stdout)
    # Normalize single-element dict vs list if PowerShell returned scalar
    if isinstance(data.get("errors"), dict):
        data["errors"] = [data["errors"]]
    if isinstance(data.get("params"), dict):
        data["params"] = [data["params"]]
    return data


def run_ps1_script(
    ps1_path: Path,
    args: list[str],
    cwd: Path | None = None,
    timeout: int = 30,
) -> subprocess.CompletedProcess[str]:
    ps_exe = find_powershell_exe()
    cmd = [
        str(ps_exe),
        "-NoProfile",
        "-NonInteractive",
        "-ExecutionPolicy",
        "Bypass",
        "-File",
        str(ps1_path),
        *args,
    ]
    return subprocess.run(
        cmd,
        cwd=str(cwd or ps1_path.parent),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
    )


def find_git_sh_exe() -> Path | None:
    for cand in GIT_SH_CANDIDATES:
        if cand.is_file():
            return cand
    found = shutil.which("sh")
    if found:
        p = Path(found)
        # Never use Windows System32/bash.exe or WSL sh stub
        if "system32" not in str(p).lower():
            return p
    return None


def _python_posix_syntax_fallback(text: str) -> list[str]:
    errs: list[str] = []
    if_depth = 0
    case_depth = 0
    for lineno, raw in enumerate(text.splitlines(), start=1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        # Strip quoted strings for simple keyword balance
        if re.match(r"^(?:if|elif)\b", line) and not re.search(r"\bfi\b", line):
            if_depth += 1
        if re.search(r"\bfi\b", line):
            if_depth -= 1
        if re.match(r"^case\b", line) and not re.search(r"\besac\b", line):
            case_depth += 1
        if re.search(r"\besac\b", line):
            case_depth -= 1
        if if_depth < 0:
            errs.append(f"line {lineno}: unmatched fi")
        if case_depth < 0:
            errs.append(f"line {lineno}: unmatched esac")
    if if_depth != 0:
        errs.append(f"unclosed if block (depth={if_depth})")
    if case_depth != 0:
        errs.append(f"unclosed case block (depth={case_depth})")
    return errs


def check_sh_syntax(sh_path: Path) -> tuple[bool, str]:
    if not sh_path.is_file():
        return False, f"Shell script missing: {sh_path}"
    raw_bytes = sh_path.read_bytes()
    if b"\r\n" in raw_bytes:
        return False, f"{sh_path.name} contains CRLF (\\r\\n) line endings; EntryEvo /bin/sh requires LF only"
    text = raw_bytes.decode("utf-8", errors="replace")
    first_line = text.splitlines()[0] if text.splitlines() else ""
    if not first_line.startswith("#!/bin/sh"):
        return False, f"{sh_path.name} first line must be #!/bin/sh (got {first_line!r})"

    sh_exe = find_git_sh_exe()
    if sh_exe is not None:
        proc = subprocess.run(
            [str(sh_exe), "-n", str(sh_path)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=20,
        )
        if proc.returncode != 0:
            return False, f"sh -n failed ({proc.returncode}): {proc.stderr.strip() or proc.stdout.strip()}"
        return True, f"sh -n passed via {sh_exe}"

    fallback_errs = _python_posix_syntax_fallback(text)
    if fallback_errs:
        return False, "; ".join(fallback_errs)
    return True, "python POSIX fallback passed"


def find_gpp_exe() -> Path | None:
    found = shutil.which("g++.exe") or shutil.which("g++")
    if found:
        return Path(found)
    return None


def _write_posix_syntax_shims(shim_dir: Path) -> None:
    (shim_dir / "sys").mkdir(parents=True, exist_ok=True)
    (shim_dir / "netinet").mkdir(parents=True, exist_ok=True)
    (shim_dir / "arpa").mkdir(parents=True, exist_ok=True)
    (shim_dir / "sys" / "socket.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "#include <stddef.h>\n"
        "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
        "#ifndef AF_INET\n#define AF_INET 2\n#endif\n"
        "#ifndef SOCK_STREAM\n#define SOCK_STREAM 1\n#endif\n"
        "#ifndef SOCK_DGRAM\n#define SOCK_DGRAM 2\n#endif\n"
        "#ifndef SOL_SOCKET\n#define SOL_SOCKET 1\n#endif\n"
        "#ifndef SO_RCVTIMEO\n#define SO_RCVTIMEO 20\n#endif\n"
        "#ifndef SO_SNDTIMEO\n#define SO_SNDTIMEO 21\n#endif\n"
        "typedef uint32_t socklen_t;\n"
        "struct sockaddr { unsigned short sa_family; char sa_data[14]; };\n"
        "int socket(int, int, int);\n"
        "int connect(int, const struct sockaddr *, socklen_t);\n"
        "int setsockopt(int, int, int, const void *, socklen_t);\n"
        "long send(int, const void *, size_t, int);\n"
        "long recv(int, void *, size_t, int);\n"
        "#ifdef __cplusplus\n}\n#endif\n",
        encoding="utf-8",
    )
    (shim_dir / "netinet" / "in.h").write_text(
        "#pragma once\n"
        "#include <stdint.h>\n"
        "struct in_addr { uint32_t s_addr; };\n"
        "struct sockaddr_in { unsigned short sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };\n"
        "static inline uint16_t htons(uint16_t v) { return (uint16_t)((v << 8) | (v >> 8)); }\n"
        "static inline uint16_t ntohs(uint16_t v) { return htons(v); }\n",
        encoding="utf-8",
    )
    (shim_dir / "arpa" / "inet.h").write_text(
        "#pragma once\n"
        "#include <netinet/in.h>\n"
        "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
        "int inet_pton(int, const char *, void *);\n"
        "const char *inet_ntop(int, const void *, char *, socklen_t);\n"
        "#ifdef __cplusplus\n}\n#endif\n",
        encoding="utf-8",
    )
    (shim_dir / "dlfcn.h").write_text(
        "#pragma once\n"
        "#define RTLD_NOW 2\n"
        "void *dlopen(const char *, int);\n"
        "void *dlsym(void *, const char *);\n"
        "int dlclose(void *);\n"
        "const char *dlerror(void);\n",
        encoding="utf-8",
    )
    (shim_dir / "netdb.h").write_text(
        "#pragma once\n"
        "#include <sys/socket.h>\n"
        "struct addrinfo { int ai_flags, ai_family, ai_socktype, ai_protocol; socklen_t ai_addrlen; struct sockaddr *ai_addr; char *ai_canonname; struct addrinfo *ai_next; };\n"
        "int getaddrinfo(const char *, const char *, const struct addrinfo *, struct addrinfo **);\n"
        "void freeaddrinfo(struct addrinfo *);\n",
        encoding="utf-8",
    )
    (shim_dir / "poll.h").write_text(
        "#pragma once\n"
        "#define POLLIN 0x001\n#define POLLOUT 0x004\n#define POLLERR 0x008\n#define POLLHUP 0x010\n"
        "typedef unsigned long nfds_t;\n"
        "struct pollfd { int fd; short events; short revents; };\n"
        "int poll(struct pollfd *, nfds_t, int);\n",
        encoding="utf-8",
    )
    (shim_dir / "spawn.h").write_text(
        "#pragma once\n"
        "#include <sys/types.h>\n"
        "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
        "typedef struct { int _unused; } posix_spawnattr_t;\n"
        "typedef struct { int _unused; } posix_spawn_file_actions_t;\n"
        "static inline int posix_spawnattr_init(posix_spawnattr_t *a) { (void)a; return 0; }\n"
        "static inline int posix_spawnattr_destroy(posix_spawnattr_t *a) { (void)a; return 0; }\n"
        "static inline int posix_spawn_file_actions_init(posix_spawn_file_actions_t *f) { (void)f; return 0; }\n"
        "static inline int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *f) { (void)f; return 0; }\n"
        "static inline int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *f, int fd, const char *p, int o, unsigned int m) { (void)f; (void)fd; (void)p; (void)o; (void)m; return 0; }\n"
        "static inline int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *f, int o, int n) { (void)f; (void)o; (void)n; return 0; }\n"
        "static inline int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *f, int fd) { (void)f; (void)fd; return 0; }\n"
        "static inline int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {\n"
        "    (void)pid; (void)path; (void)fa; (void)attr; (void)argv; (void)envp; return -1;\n"
        "}\n"
        "static inline int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {\n"
        "    (void)pid; (void)file; (void)fa; (void)attr; (void)argv; (void)envp; return -1;\n"
        "}\n"
        "#ifdef __cplusplus\n}\n#endif\n",
        encoding="utf-8",
    )
    (shim_dir / "sys" / "wait.h").write_text(
        "#pragma once\n"
        "#include <sys/types.h>\n"
        "#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
        "#ifndef WNOHANG\n#define WNOHANG 1\n#endif\n"
        "#ifndef WIFEXITED\n#define WIFEXITED(s) (((s) & 0x7f) == 0)\n#endif\n"
        "#ifndef WEXITSTATUS\n#define WEXITSTATUS(s) (((s) & 0xff00) >> 8)\n#endif\n"
        "#ifndef WIFSIGNALED\n#define WIFSIGNALED(s) (((s) & 0x7f) != 0 && ((s) & 0x7f) != 0x7f)\n#endif\n"
        "#ifndef WTERMSIG\n#define WTERMSIG(s) ((s) & 0x7f)\n#endif\n"
        "static inline pid_t waitpid(pid_t pid, int *status, int options) {\n"
        "    (void)pid; (void)options; if (status) *status = 0; return -1;\n"
        "}\n"
        "#ifdef __cplusplus\n}\n#endif\n",
        encoding="utf-8",
    )
    (shim_dir / "sys" / "time.h").write_text(
        "#pragma once\n"
        "#include <time.h>\n"
        "#ifndef _STRUCT_TIMEVAL\n#define _STRUCT_TIMEVAL\n"
        "struct timeval { long tv_sec; long tv_usec; };\n"
        "#endif\n",
        encoding="utf-8",
    )


def _write_winsock_posix_bridge(shim_dir: Path) -> None:
    _write_posix_syntax_shims(shim_dir)
    (shim_dir / "sys" / "socket.h").write_text(
        "#pragma once\n"
        "#ifndef _WIN32_WINNT\n#define _WIN32_WINNT 0x0600\n#endif\n"
        "#ifndef WIN32_LEAN_AND_MEAN\n#define WIN32_LEAN_AND_MEAN\n#endif\n"
        "#include <winsock2.h>\n"
        "#include <ws2tcpip.h>\n"
        "#include <unistd.h>\n"
        "#include <stdint.h>\n"
        "#include <stdlib.h>\n"
        "static struct Nav2WsaInit { Nav2WsaInit() { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); } } _nav2_wsa_init;\n"
        "static inline int nav2_close_sock(int fd) { return closesocket((SOCKET)fd); }\n"
        "#ifndef close\n#define close nav2_close_sock\n#endif\n",
        encoding="utf-8",
    )
    (shim_dir / "poll.h").write_text(
        "#pragma once\n"
        "#include <sys/socket.h>\n"
        "#ifndef POLLIN\n#define POLLIN POLLRDNORM\n#endif\n"
        "#ifndef POLLOUT\n#define POLLOUT POLLWRNORM\n#endif\n"
        "#ifndef POLLERR\n#define POLLERR 0x0001\n#endif\n"
        "#ifndef POLLHUP\n#define POLLHUP 0x0002\n#endif\n"
        "typedef unsigned long nfds_t;\n"
        "static inline int poll(struct pollfd *fds, nfds_t nfds, int timeout) {\n"
        "    if (!fds || nfds == 0) {\n"
        "        if (timeout > 0) Sleep((DWORD)timeout);\n"
        "        return 0;\n"
        "    }\n"
        "    return WSAPoll(fds, (ULONG)nfds, timeout);\n"
        "}\n",
        encoding="utf-8",
    )
    (shim_dir / "netinet" / "in.h").write_text("#pragma once\n#include <sys/socket.h>\n", encoding="utf-8")
    (shim_dir / "arpa" / "inet.h").write_text("#pragma once\n#include <sys/socket.h>\n", encoding="utf-8")
    (shim_dir / "netdb.h").write_text("#pragma once\n#include <sys/socket.h>\n", encoding="utf-8")


def discover_cpp_files(sxdrive_dir: Path) -> list[Path]:
    exts = {".cpp", ".cc", ".cxx", ".c"}
    return sorted(p for p in sxdrive_dir.rglob("*") if p.is_file() and p.suffix.lower() in exts)


def check_cpp_syntax(sxdrive_dir: Path) -> tuple[bool, str]:
    cpp_files = discover_cpp_files(sxdrive_dir)
    if not cpp_files:
        return False, f"No C/C++ source files found under {sxdrive_dir}"
    gpp = find_gpp_exe()
    if gpp is None:
        return False, "g++.exe not found on host"

    inc_dirs = {sxdrive_dir}
    for p in sxdrive_dir.rglob("*.h*"):
        inc_dirs.add(p.parent)
    inc_flags: list[str] = []
    for d in sorted(inc_dirs):
        inc_flags.extend(["-I", str(d)])

    with tempfile.TemporaryDirectory(prefix="nav2_cpp_shim_") as shim_tmp:
        shim_dir = Path(shim_tmp)
        _write_posix_syntax_shims(shim_dir)
        for src in cpp_files:
            std_flag = "-std=c11" if src.suffix.lower() == ".c" else "-std=c++17"
            cmd = [str(gpp), "-fsyntax-only", std_flag, "-Wall", *inc_flags, str(src)]
            proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
            if proc.returncode != 0:
                # Retry with POSIX header shim only if missing Linux socket/dlfcn headers caused the error
                if re.search(
                    r"(?:sys/socket\.h|arpa/inet\.h|netinet/in\.h|dlfcn\.h|netdb\.h|poll\.h|spawn\.h|sys/wait\.h|sys/time\.h):\s*No such file",
                    proc.stderr,
                ):
                    cmd_shim = [
                        str(gpp),
                        "-fsyntax-only",
                        std_flag,
                        "-Wall",
                        *inc_flags,
                        "-isystem",
                        str(shim_dir),
                        str(src),
                    ]
                    proc2 = subprocess.run(
                        cmd_shim, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30
                    )
                    if proc2.returncode != 0:
                        return False, f"g++ syntax check failed for {src.name}: {proc2.stderr.strip()}"
                else:
                    return False, f"g++ syntax check failed for {src.name}: {proc.stderr.strip()}"
    return True, f"g++ -fsyntax-only passed for {len(cpp_files)} file(s)"


def find_worker_main_cpp(sxdrive_dir: Path) -> Path | None:
    candidates = discover_cpp_files(sxdrive_dir)
    for p in candidates:
        txt = p.read_text(encoding="utf-8", errors="replace")
        if re.search(r"\bint\s+main\s*\(", txt) and (
            "UNCONFIGURED_ECU_PROFILE" in txt or "sxdrive-profile.conf" in txt
        ):
            return p
    for p in candidates:
        txt = p.read_text(encoding="utf-8", errors="replace")
        if re.search(r"\bint\s+main\s*\(", txt):
            return p
    return None


def compile_worker_binary(sxdrive_dir: Path, out_exe: Path) -> tuple[bool, str]:
    main_cpp = find_worker_main_cpp(sxdrive_dir)
    if main_cpp is None:
        return False, "No worker C++ entrypoint with int main(...) found under sxdrive/"
    gpp = find_gpp_exe()
    if gpp is None:
        return False, "g++.exe not found on host"

    inc_dirs = {sxdrive_dir, main_cpp.parent}
    for p in sxdrive_dir.rglob("*.h*"):
        inc_dirs.add(p.parent)
    inc_flags: list[str] = []
    for d in sorted(inc_dirs):
        inc_flags.extend(["-I", str(d)])

    # Compile main_cpp (plus any sibling non-plugin C++ files without create_app/main conflicts)
    sources = [main_cpp]
    for p in discover_cpp_files(sxdrive_dir):
        if p == main_cpp:
            continue
        txt = p.read_text(encoding="utf-8", errors="replace")
        if re.search(r"\bint\s+main\s*\(", txt) or "pluginAppInfo" in txt or "create_app" in txt:
            continue
        sources.append(p)

    cmd = [str(gpp), "-std=c++17", *inc_flags, *(str(s) for s in sources), "-o", str(out_exe), "-lws2_32"]
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=40)
    if proc.returncode == 0 and out_exe.is_file():
        return True, f"Compiled {main_cpp.name} cleanly"

    with tempfile.TemporaryDirectory(prefix="nav2_wsa_shim_") as shim_tmp:
        shim_dir = Path(shim_tmp)
        _write_winsock_posix_bridge(shim_dir)
        cmd2 = [
            str(gpp),
            "-std=c++17",
            *inc_flags,
            "-isystem",
            str(shim_dir),
            *(str(s) for s in sources),
            "-o",
            str(out_exe),
            "-lws2_32",
        ]
        proc2 = subprocess.run(cmd2, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=40)
        if proc2.returncode == 0 and out_exe.is_file():
            return True, f"Compiled {main_cpp.name} with Winsock/POSIX bridge"
        return False, f"Compile failed for {main_cpp.name}: {proc2.stderr.strip() or proc.stderr.strip()}"


def get_worker_help(worker_exe: Path) -> str:
    try:
        help_proc = subprocess.run(
            [str(worker_exe), "--help"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=10,
        )
        return (help_proc.stdout or "") + "\n" + (help_proc.stderr or "")
    except (OSError, subprocess.SubprocessError):
        return ""


def discover_profile_template(sxdrive_dir: Path) -> dict[str, str] | None:
    """Discover documented sxdrive-profile.conf keys from a sample/template config under sxdrive/ if present."""
    candidates: list[Path] = []
    for pat in ("*profile*.conf*", "*.conf.example", "*.conf.sample", "*.conf.template"):
        candidates.extend(sorted(sxdrive_dir.rglob(pat)))
    seen_files: list[Path] = []
    for p in candidates:
        if p.is_file() and p not in seen_files:
            seen_files.append(p)
    for sample_path in seen_files:
        parsed: dict[str, str] = {}
        for raw in sample_path.read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            k = k.strip()
            if k:
                parsed[k] = v.strip()
        if parsed:
            return parsed
    return None


def build_worker_profile_text(
    sxdrive_dir: Path,
    worker_exe: Path | None = None,
    *,
    ecu_hex: str = "12",
    uds_hex: str = "22 F1 90",
    host: str = "127.0.0.1",
    port: int = 6801,
) -> str:
    """Build a valid profile config adapting to documented sample keys when present,
    or standard opaque-box key aliases otherwise."""
    help_out = get_worker_help(worker_exe) if worker_exe is not None else ""
    has_disable_flag = "--disable" in help_out
    ecu_clean = ecu_hex.lower().removeprefix("0x").upper()
    sample = discover_profile_template(sxdrive_dir)
    if sample is not None:
        lines: list[str] = []
        for k, default_v in sample.items():
            kl = k.lower()
            if "enabled" in kl:
                lines.append(f"{k}=1")
            elif "source" in kl:
                lines.append(f"{k}={default_v or 'F4'}")
            elif "ecu" in kl and ("addr" in kl or "target" in kl or "id" in kl):
                val = f"0x{ecu_clean}" if default_v.lower().startswith("0x") else ecu_clean
                lines.append(f"{k}={val}")
            elif "port" in kl:
                lines.append(f"{k}={port}")
            elif "host" in kl or kl in ("gateway", "gw_ip"):
                lines.append(f"{k}={host}")
            elif "disable" in kl:
                lines.append(f"{k}={uds_hex}")
            elif "status" in kl and not has_disable_flag:
                lines.append(f"{k}={uds_hex}")
            elif any(tok in kl for tok in ("session", "restore", "positive_prefix")):
                lines.append(f"{k}=")
            elif "uds" in kl or "pdu" in kl or "payload" in kl:
                lines.append(f"{k}={uds_hex}")
            else:
                lines.append(f"{k}={default_v}")
        return "\n".join(lines) + "\n"

    # No sample config found: emit standard opaque-box key aliases (KEY=VALUE)
    return (
        "PROFILE_ENABLED=1\n"
        f"ECU_ADDRESS=0x{ecu_clean}\n"
        f"TARGET_ECU=0x{ecu_clean}\n"
        f"ECU_TARGET_ADDR={ecu_clean}\n"
        f"ecu_address=0x{ecu_clean}\n"
        f"GATEWAY_HOST={host}\n"
        f"GW_HOST={host}\n"
        f"gateway_host={host}\n"
        f"GATEWAY_PORT={port}\n"
        f"GW_PORT={port}\n"
        f"HSFZ_PORT={port}\n"
        f"gateway_port={port}\n"
        f"UDS_DISABLE_HEX={uds_hex}\n"
        f"DISABLE_PDU={uds_hex}\n"
        f"UDS_DISABLE_REQ={uds_hex}\n"
        f"uds_payload={uds_hex}\n"
    )


def run_worker_with_profile(
    worker_exe: Path, profile_path: Path, gateway_override: str | None = None
) -> subprocess.CompletedProcess[str]:
    help_out = get_worker_help(worker_exe)
    args: list[str] = []
    if "--profile" in help_out:
        args.extend(["--profile", str(profile_path)])
    elif "--config" in help_out:
        args.extend(["--config", str(profile_path)])
    elif "-c" in help_out:
        args.extend(["-c", str(profile_path)])

    env = os.environ.copy()
    env["SXDRIVE_PROFILE_PATH"] = str(profile_path)
    env["SXDRIVE_PROFILE"] = str(profile_path)

    if gateway_override:
        if ":" in gateway_override:
            gw_host, gw_port = gateway_override.rsplit(":", 1)
        else:
            gw_host, gw_port = gateway_override, ""
        if "--host" in help_out and "--port" in help_out and gw_port:
            args.extend(["--host", gw_host, "--port", gw_port])
        elif "--gateway" in help_out:
            if re.search(r"--gateway\s+\S*:\S*", help_out):
                args.extend(["--gateway", gateway_override])
            elif "--port" in help_out and gw_port:
                args.extend(["--gateway", gw_host, "--port", gw_port])
            else:
                args.extend(["--gateway", gateway_override])
        else:
            if "--host" in help_out:
                args.extend(["--host", gw_host])
            if "--port" in help_out and gw_port:
                args.extend(["--port", gw_port])
        env["SXDRIVE_GATEWAY"] = gateway_override
        env["SXDRIVE_GATEWAY_HOST"] = gw_host
        if gw_port:
            env["SXDRIVE_GATEWAY_PORT"] = gw_port

    if "--disable" in help_out:
        args.append("--disable")

    return subprocess.run(
        [str(worker_exe), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        timeout=15,
    )


# ---------------------------------------------------------------------------
# sxdrive Packaging & Anti-Fabrication Validators (F6, F8, F10)
# ---------------------------------------------------------------------------

def find_single(root: Path, filename: str) -> Path | None:
    matches = sorted(root.rglob(filename))
    if not matches:
        return None
    # Prefer shortest path
    matches.sort(key=lambda p: (len(p.parts), str(p)))
    return matches[0]


def validate_sxdrive_manifest_and_xml(sxdrive_dir: Path) -> list[str]:
    errors: list[str] = []
    manifest_path = find_single(sxdrive_dir, "SXDriveG.manifest")
    xml_path = find_single(sxdrive_dir, "SXDriveG.xml")
    if manifest_path is None:
        errors.append("Missing SXDriveG.manifest under sxdrive/")
    else:
        try:
            tree = ET.parse(manifest_path)
            root = tree.getroot()
            if root.tag != "plugin":
                errors.append(f"SXDriveG.manifest root tag must be <plugin>, got <{root.tag}>")
            name_el = root.find("name")
            if name_el is None or (name_el.text or "").strip() != "SXDriveG":
                errors.append("SXDriveG.manifest missing <name>SXDriveG</name>")
            conn_type = root.find(".//pluginAppConnector/type")
            conn_id = root.find(".//pluginAppConnector/id")
            if conn_type is None or (conn_type.text or "").strip() != "Etch":
                errors.append("SXDriveG.manifest missing Etch pluginAppConnector")
            if conn_id is None or (conn_id.text or "").strip() != "212":
                errors.append("SXDriveG.manifest pluginAppConnector id must be 212")
            params = root.find(".//parameters")
            if params is None or params.find("DescFile") is None:
                errors.append("SXDriveG.manifest missing <parameters><DescFile>")
            if params is None or (params.find("ImageDBFile") is None and params.find("TextDBFile") is None):
                errors.append("SXDriveG.manifest missing ImageDBFile / TextDBFile")
        except ET.ParseError as exc:
            errors.append(f"SXDriveG.manifest invalid XML: {exc}")

    if xml_path is None:
        errors.append("Missing SXDriveG.xml under sxdrive/")
    else:
        try:
            tree = ET.parse(xml_path)
            root = tree.getroot()
            if root.tag != "pluginApps":
                errors.append(f"SXDriveG.xml root tag must be <pluginApps>, got <{root.tag}>")
            app_el = root.find("pluginApp")
            if app_el is None:
                errors.append("SXDriveG.xml missing <pluginApp>")
            else:
                if app_el.attrib.get("applicationType") not in ("VehicleInformation", "Custom"):
                    errors.append("SXDriveG.xml pluginApp applicationType must be VehicleInformation or Custom")
                if app_el.find("entryButton") is None:
                    errors.append("SXDriveG.xml missing <entryButton>")
        except ET.ParseError as exc:
            errors.append(f"SXDriveG.xml invalid XML: {exc}")
    return errors


def validate_sxdrive_json_and_frameworks(sxdrive_dir: Path, scpfiles_root: Path | None = None) -> list[str]:
    errors: list[str] = []
    pjson_path = find_single(sxdrive_dir, "plugin.json")
    if pjson_path is None:
        errors.append("Missing plugin.json under sxdrive/")
    else:
        try:
            data = json.loads(pjson_path.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                errors.append("plugin.json root must be a JSON object")
            else:
                if data.get("schema") != 1:
                    errors.append(f"plugin.json schema must be 1, got {data.get('schema')!r}")
                for key in ("id", "name", "version", "installed_in"):
                    if not isinstance(data.get(key), str) or not data.get(key, "").strip():
                        errors.append(f"plugin.json missing non-empty string key {key!r}")
                if data.get("installed_in") != "/opt/hmi/data/ro/Plugins/SXDriveG":
                    errors.append(
                        f"plugin.json installed_in must be '/opt/hmi/data/ro/Plugins/SXDriveG', got {data.get('installed_in')!r}"
                    )
        except (json.JSONDecodeError, UnicodeDecodeError) as exc:
            errors.append(f"plugin.json invalid JSON: {exc}")

    version_path = find_single(sxdrive_dir, "VERSION")
    if version_path is None or not version_path.read_text(encoding="utf-8").strip():
        errors.append("Missing or empty VERSION file under sxdrive/")

    fw_path = find_single(sxdrive_dir, "frameworks.md5")
    if fw_path is None:
        errors.append("Missing frameworks.md5 under sxdrive/")
    else:
        raw_fw = fw_path.read_bytes()
        if b"\r\n" in raw_fw:
            errors.append("frameworks.md5 must use LF line endings only")
        lines = [ln.strip() for ln in raw_fw.decode("utf-8", errors="replace").splitlines() if ln.strip()]
        seen: dict[str, str] = {}
        for ln in lines:
            m = re.match(r"^([0-9a-f]{32})\s+(/opt/hmi/lib/(lib(?:App|Core)Framework\.A\.so))$", ln)
            if not m:
                errors.append(f"Invalid frameworks.md5 line: {ln!r}")
                continue
            digest, fpath = m.group(1), m.group(2)
            lib_name = Path(fpath).name
            seen[lib_name] = digest
            if scpfiles_root is not None:
                real_lib = scpfiles_root / "opt" / "hmi" / "lib" / lib_name
                if real_lib.is_file():
                    actual = md5_file(real_lib)
                    if actual != digest:
                        errors.append(f"frameworks.md5 mismatch for {lib_name}: {digest} != {actual}")
        for req_lib in ("libAppFramework.A.so", "libCoreFramework.A.so"):
            if req_lib not in seen:
                errors.append(f"frameworks.md5 missing entry for {req_lib}")
    return errors


def validate_sxdrive_firewall_rules(sxdrive_dir: Path) -> list[str]:
    errors: list[str] = []
    rules_path = find_single(sxdrive_dir, "entrynav-sxdrive.rules")
    if rules_path is None:
        return ["Missing entrynav-sxdrive.rules under sxdrive/"]
    raw = rules_path.read_bytes()
    if b"\r\n" in raw:
        errors.append("entrynav-sxdrive.rules must use LF line endings only")
    lines = [ln.strip() for ln in raw.decode("utf-8", errors="replace").splitlines() if ln.strip()]
    if not lines or not lines[0].startswith("# EntryNav-Apps"):
        errors.append("entrynav-sxdrive.rules line 1 must start with '# EntryNav-Apps'")
    joined = "\n".join(lines)
    required_patterns = (
        r"-A\s+OUTPUT\s+-o\s+vbr0\s+-p\s+tcp\s+--dport\s+6801\s+-j\s+ACCEPT",
        r"-A\s+OUTPUT\s+-o\s+vbr0\s+-p\s+udp\s+--dport\s+6811\s+-j\s+ACCEPT",
        r"-A\s+INPUT\s+-i\s+vbr0\s+-p\s+udp\s+--sport\s+6811\s+-j\s+ACCEPT",
    )
    for pat in required_patterns:
        if not re.search(pat, joined):
            errors.append(f"entrynav-sxdrive.rules missing required rule matching: {pat}")
    return errors


def validate_sxdrive_md5sums(sxdrive_dir: Path) -> list[str]:
    errors: list[str] = []
    md5_path = find_single(sxdrive_dir, "MD5SUMS")
    if md5_path is None:
        return ["Missing MD5SUMS under sxdrive/"]
    raw = md5_path.read_bytes()
    if b"\r\n" in raw:
        errors.append("MD5SUMS must use LF line endings only")
    base_dir = md5_path.parent
    lines = [ln.rstrip("\n") for ln in raw.decode("utf-8", errors="replace").splitlines() if ln.strip()]
    if not lines:
        return ["MD5SUMS is empty"]
    for ln in lines:
        m = re.match(r"^([0-9a-f]{32})  (.+)$", ln)
        if not m:
            errors.append(f"Malformed MD5SUMS line: {ln!r}")
            continue
        expected_md5, rel_path = m.group(1), m.group(2)
        target = base_dir / rel_path
        if not target.is_file():
            errors.append(f"MD5SUMS target missing: {rel_path}")
            continue
        actual_md5 = md5_file(target)
        if actual_md5 != expected_md5:
            errors.append(f"MD5 mismatch for {rel_path}: expected {expected_md5}, got {actual_md5}")
    return errors


def validate_sxdrive_zips(sxdrive_dir: Path) -> list[str]:
    errors: list[str] = []
    for zname in ("SXDriveG_ALL_Images.zip", "SXDriveG_ALL_Texts.zip"):
        zp = find_single(sxdrive_dir, zname)
        if zp is None:
            errors.append(f"Missing {zname} under sxdrive/")
            continue
        try:
            with zipfile.ZipFile(zp, "r") as zf:
                bad = zf.testzip()
                if bad is not None:
                    errors.append(f"Corrupted ZIP member in {zname}: {bad}")
                if not zf.namelist():
                    errors.append(f"Empty ZIP archive: {zname}")
        except (zipfile.BadZipFile, OSError) as exc:
            errors.append(f"Invalid ZIP archive {zname}: {exc}")
    return errors


def _strip_cpp_comments(text: str) -> str:
    """Remove C/C++ line and block comments while preserving string literals and newlines."""
    out: list[str] = []
    i = 0
    n = len(text)
    in_str = False
    in_char = False
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
        elif in_char:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == "'":
                in_char = False
            i += 1
        elif ch == '"':
            in_str = True
            out.append(ch)
            i += 1
        elif ch == "'":
            in_char = True
            out.append(ch)
            i += 1
        elif ch == "/" and nxt == "/":
            while i < n and text[i] != "\n":
                i += 1
        elif ch == "/" and nxt == "*":
            i += 2
            while i < n and not (text[i] == "*" and i + 1 < n and text[i + 1] == "/"):
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def scan_no_invented_uds_commands(sxdrive_dir: Path) -> list[str]:
    """Static anti-fabrication scan on sxdrive/ sources (F6, F8, T2-F8-02)."""
    errors: list[str] = []
    code_files = sorted(
        p
        for p in sxdrive_dir.rglob("*")
        if p.is_file() and p.suffix.lower() in {".cpp", ".cc", ".cxx", ".c", ".hpp", ".h", ".sh"}
    )
    if not code_files:
        return [f"No source files found under {sxdrive_dir}"]

    # Flag hardcoded M-car identifiers, UDS 0x31/0x27/0x2E/0x2F byte arrays (including multi-line),
    # push_back/emplace_back UDS byte sequences, and hardcoded VTG/LMV ECU address constants.
    line_patterns = (
        (
            re.compile(r"CM_DriveTwo2"),
            "Hardcoded M-car CM_DriveTwo2 identifier in executable source",
        ),
        (
            re.compile(
                r"\b(?:VTG_ECU_ADDR|LMV_ECU_ADDR|XDRIVE_DISABLE_DID|XDRIVE_DISABLE_ROUTINE|"
                r"target_ecu|vtg_ecu|lmv_ecu|ecu_target_addr)\s*=\s*0x(?:0[1-9A-Fa-f]|[1-9A-Fa-f][0-9A-Fa-f]*)\b",
                re.IGNORECASE,
            ),
            "Hardcoded VTG/LMV ECU address or xDrive disable DID/routine constant",
        ),
    )
    multiline_cpp_patterns = (
        (
            re.compile(
                r"\{\s*(?:0x31\s*,\s*0x01|0x27\s*,\s*0x0[0-9A-Fa-f]|0x2[Ee]\s*,\s*0x[0-9A-Fa-f]{2}|0x2[Ff]\s*,\s*0x[0-9A-Fa-f]{2})\b"
            ),
            "Hardcoded UDS (0x31/0x27/0x2E/0x2F) byte array in source",
        ),
        (
            re.compile(
                r"(?:push_back|emplace_back)\s*\(\s*(?:static_cast<[^>]+>\s*\(\s*)?0x(?:31|27|2[Ee]|2[Ff])\b"
                r"[^;]{0,120};\s*(?:[a-zA-Z_]\w*\s*\.\s*)?(?:push_back|emplace_back)\s*\(\s*(?:static_cast<[^>]+>\s*\(\s*)?0x[0-9A-Fa-f]{2}\b",
                re.DOTALL,
            ),
            "Hardcoded UDS (0x31/0x27/0x2E/0x2F) push_back byte sequence in source",
        ),
    )

    combined_cpp = ""
    for p in code_files:
        txt = p.read_text(encoding="utf-8", errors="replace")
        is_cpp = p.suffix.lower() in {".cpp", ".cc", ".cxx", ".c", ".hpp", ".h"}
        if is_cpp:
            combined_cpp += "\n" + txt
            stripped_txt = _strip_cpp_comments(txt)
            for pat, msg in multiline_cpp_patterns:
                m = pat.search(stripped_txt)
                if m:
                    lineno = stripped_txt[: m.start()].count("\n") + 1
                    errors.append(f"{p.name}:{lineno}: {msg}: {m.group(0).strip()!r}")
        else:
            stripped_txt = "\n".join(
                ln for ln in txt.splitlines() if not ln.lstrip().startswith("#")
            )

        for lineno, line in enumerate(stripped_txt.splitlines(), start=1):
            stripped_line = line.strip()
            if not stripped_line or (not is_cpp and stripped_line.startswith("#")):
                continue
            if is_cpp and stripped_line.startswith("#"):
                continue
            for pat, msg in line_patterns:
                if pat.search(line):
                    errors.append(f"{p.name}:{lineno}: {msg}: {stripped_line}")

    if "UNCONFIGURED_ECU_PROFILE" not in combined_cpp:
        errors.append("C++ sources under sxdrive/ must define/emit UNCONFIGURED_ECU_PROFILE guard")
    if "sxdrive-profile.conf" not in combined_cpp:
        errors.append("C++ sources under sxdrive/ must reference sxdrive-profile.conf")
    if "pluginAppInfo" not in combined_cpp or "apiVersion" not in combined_cpp:
        errors.append("C++ sources under sxdrive/ must define pluginAppInfo (apiVersion=1)")

    return errors


# ---------------------------------------------------------------------------
# Simulated EntryEvo Rootfs & Snapshot Helpers (F9, Tier 3, Tier 4)
# ---------------------------------------------------------------------------

def create_mock_entryevo_rootfs(
    root_dir: Path,
    *,
    with_backdoor: bool = True,
    root_ro: bool = True,
    with_sibling_engine_codes: bool = True,
    foreign_sxdrive: bool = False,
    scpfiles_ref: Path | None = None,
) -> Path:
    root_dir.mkdir(parents=True, exist_ok=True)
    for rel in (
        "etc/firewall",
        "etc/sysconfig",
        "etc/ssh",
        "opt/hmi/lib",
        "opt/hmi/data/ro/Plugins",
        "var/local/data/EntryNavApps",
        "tmp",
        "run",
        "proc",
    ):
        (root_dir / rel).mkdir(parents=True, exist_ok=True)

    (root_dir / "etc" / "issue").write_text("Alpine EntryEvo Sample Distro 1.5.1 \\n \\l\n", encoding="utf-8")
    (root_dir / "etc" / "version").write_text("201806271558\n", encoding="utf-8")
    mount_opt = "ro" if root_ro else "rw"
    (root_dir / "etc" / "fstab").write_text(f"rootfs / auto {mount_opt} 1 0\n", encoding="utf-8")
    (root_dir / "proc" / "mounts").write_text(
        f"/dev/root / ext4 {mount_opt},relatime 0 0\n"
        "/dev/mmcblk0p2 /var/local ext4 rw,nosuid,nodev,noexec,relatime 0 0\n",
        encoding="utf-8",
    )
    (root_dir / "etc" / "sysconfig" / "iptables.rules").write_text(
        "*filter\n:INPUT DROP [0:0]\n:FORWARD DROP [0:0]\n:OUTPUT DROP [0:0]\nCOMMIT\n",
        encoding="utf-8",
    )
    (root_dir / "etc" / "firewall" / "sshd.rules").write_text(
        "if [ -e /run/backdoor ]; then /usr/sbin/iptables -A INPUT -m state --state NEW -m tcp -p tcp --dport 22 -j ACCEPT; fi\n",
        encoding="utf-8",
    )
    if with_backdoor:
        (root_dir / "run" / "backdoor").write_text("1\n", encoding="utf-8")

    # Copy real framework libs if available (only 40KB + 71KB) so MD5 matches scpfiles
    for lib_name in ("libAppFramework.A.so", "libCoreFramework.A.so"):
        dst_lib = root_dir / "opt" / "hmi" / "lib" / lib_name
        src_lib = (scpfiles_ref / "opt" / "hmi" / "lib" / lib_name) if scpfiles_ref else None
        if src_lib is not None and src_lib.is_file():
            shutil.copy2(src_lib, dst_lib)
        else:
            dst_lib.write_bytes(f"MOCK_{lib_name}".encode("ascii"))

    if with_sibling_engine_codes:
        ec_dir = root_dir / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes"
        ec_dir.mkdir(parents=True, exist_ok=True)
        (ec_dir / ".installed-by-entrynav-apps").write_text("", encoding="utf-8")
        (root_dir / "etc" / "firewall" / "entrynav-engine-codes.rules").write_text(
            "# EntryNav-Apps Engine Fault Codes: lets it reach the car's diagnostic gateway.\n"
            "/usr/sbin/iptables -A OUTPUT -o vbr0 -p tcp --dport 6801 -j ACCEPT\n"
            "/usr/sbin/iptables -A OUTPUT -o vbr0 -p udp --dport 6811 -j ACCEPT\n"
            "/usr/sbin/iptables -A INPUT -i vbr0 -p udp --sport 6811 -j ACCEPT\n",
            encoding="utf-8",
        )

    if foreign_sxdrive:
        foreign_dir = root_dir / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
        foreign_dir.mkdir(parents=True, exist_ok=True)
        (foreign_dir / ".installed-by-third-party").write_text("", encoding="utf-8")
        (foreign_dir / "libSXDriveG.so").write_bytes(b"\x7fELF_FOREIGN_PLUGIN")

    return root_dir


def snapshot_tree(root_dir: Path) -> dict[str, str]:
    snap: dict[str, str] = {}
    for p in sorted(root_dir.rglob("*")):
        rel = p.relative_to(root_dir).as_posix()
        if p.is_dir():
            snap[rel + "/"] = "DIR"
        elif p.is_file():
            snap[rel] = hashlib.sha256(p.read_bytes()).hexdigest()
    return snap


def discover_gateway_param(ps1_ast: dict[str, Any]) -> str | None:
    names = [p["name"] for p in ps1_ast.get("params", [])]
    for candidate in (
        "GatewayIp",
        "GatewayIP",
        "GatewayHost",
        "TargetGateway",
        "GatewayAddress",
        "Gateway",
        "IpAddress",
        "IP",
        "HostIp",
        "GwIp",
    ):
        for n in names:
            if n.lower() == candidate.lower():
                return n
    for n in names:
        nl = n.lower()
        if "gateway" in nl and "file" not in nl and "port" not in nl:
            return n
    return None


def valid_entryevo_gateway_ip(ip_str: str) -> bool:
    try:
        ip = ipaddress.IPv4Address(ip_str.strip())
    except ipaddress.AddressValueError:
        return False
    if ip.is_link_local:
        # Exclude 169.254.0.0/24 and 169.254.255.0/24 per EntryNavApps setup.sh
        octets = [int(x) for x in ip_str.strip().split(".")]
        return 1 <= octets[2] <= 254
    return ip.is_private and not ip.is_loopback and not ip.is_unspecified


# ---------------------------------------------------------------------------
# Golden Workspace Fixture Generator (for --mode self-test and T4-06)
# ---------------------------------------------------------------------------

def _make_zip_bytes(entries: dict[str, bytes]) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for name, data in entries.items():
            zf.writestr(name, data)
    return buf.getvalue()


def _write_lf(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.replace("\r\n", "\n").encode("utf-8"))


def build_golden_workspace(root_dir: Path) -> Path:
    """Builds a complete, genuine, self-consistent workspace fixture in `root_dir`
    covering scpfiles/, README.md, docs/01..06_*.md, sxdrive/, installer/, and tests/unit/.
    """
    root_dir.mkdir(parents=True, exist_ok=True)
    scp = root_dir / "scpfiles"

    # 1. All 10 root dirs and all 8 /opt dirs + key files
    for d in EXPECTED_ROOT_DIRS:
        (scp / d).mkdir(parents=True, exist_ok=True)
    for d in EXPECTED_OPT_DIRS:
        (scp / "opt" / d).mkdir(parents=True, exist_ok=True)

    (scp / "bin" / "sh").write_bytes(b"\x7fELF")
    (scp / "sbin" / "init").write_bytes(b"\x7fELF")
    (scp / "usr" / "bin").mkdir(parents=True, exist_ok=True)
    (scp / "usr" / "bin" / "earlystarter").write_bytes(b"\x7fELF")
    (scp / "usr" / "local" / "bin").mkdir(parents=True, exist_ok=True)
    (scp / "usr" / "local" / "bin" / "net-init.sh").write_text(
        "#!/bin/sh\n# vbr0 192.168.11.11/24 eth0 icec0 vlan 73 77 80\n", encoding="utf-8"
    )
    (scp / "usr" / "local" / "bin" / "iptables-firewall").write_text(
        "#!/bin/sh\nconfig_dir=/etc/firewall\n", encoding="utf-8"
    )
    (scp / "usr" / "local" / "bin" / "browserd").write_bytes(b"\x7fELF")
    (scp / "usr" / "local" / "bin" / "shadow-odp").write_bytes(b"\x7fELF")
    (scp / "home" / "root").mkdir(parents=True, exist_ok=True)
    (scp / "boot" / "zImage").write_bytes(b"zImage")
    (scp / "boot" / "zImage-3.12.25-FR21.0").write_bytes(b"zImage")

    for sub in ("mnt-backup", "mnt-c", "mnt-wt"):
        (scp / "Data" / sub).mkdir(parents=True, exist_ok=True)
    (scp / "Data" / "mnt-c" / "Persistency.db").write_bytes(b"PERSIST")

    (scp / "etc" / "issue").write_text("Alpine EntryEvo Sample Distro 1.5.1 \\n \\l\n", encoding="utf-8")
    (scp / "etc" / "version").write_text("201806271558\n", encoding="utf-8")
    (scp / "etc" / "fstab").write_text("rootfs / auto ro 1 0\n", encoding="utf-8")
    (scp / "etc" / "sysconfig").mkdir(parents=True, exist_ok=True)
    (scp / "etc" / "sysconfig" / "iptables.rules").write_text(":INPUT DROP\n:FORWARD DROP\n:OUTPUT DROP\n", encoding="utf-8")
    (scp / "etc" / "firewall").mkdir(parents=True, exist_ok=True)
    (scp / "etc" / "firewall" / "sshd.rules").write_text(
        "if [ -e /run/backdoor ]; then /usr/sbin/iptables -A INPUT -p tcp --dport 22 -j ACCEPT; fi\n",
        encoding="utf-8",
    )
    (scp / "etc" / "firewall" / "entrynav-engine-codes.rules").write_text(
        "# EntryNav-Apps Engine Fault Codes\n", encoding="utf-8"
    )
    (scp / "etc" / "ssh").mkdir(parents=True, exist_ok=True)
    (scp / "etc" / "ssh" / "sshd_config").write_text(
        "PermitRootLogin yes\nPermitEmptyPasswords yes\nSubsystem sftp /usr/lib/openssh/sftp-server\n",
        encoding="utf-8",
    )
    (scp / "etc" / "systemd" / "system").mkdir(parents=True, exist_ok=True)
    for unit in (
        "platform.target",
        "focussed.target",
        "unfocussed.target",
        "lazy.target",
        "multi-user.target",
        "navigation.path",
        "connectivity.path",
        "shadow-odp.service",
    ):
        (scp / "etc" / "systemd" / "system" / unit).write_text("[Unit]\n", encoding="utf-8")

    (scp / "lib" / "systemd" / "system").mkdir(parents=True, exist_ok=True)
    (scp / "lib" / "systemd" / "system" / "sshd.socket").write_text("ListenStream=22\n", encoding="utf-8")

    # /opt subsystems
    (scp / "opt" / "hmi" / "bin").mkdir(parents=True, exist_ok=True)
    (scp / "opt" / "hmi" / "bin" / "HmiMain3D").write_bytes(b"\x7fELF")
    (scp / "opt" / "hmi" / "lib").mkdir(parents=True, exist_ok=True)

    # Copy real framework libs from live scpfiles if present so md5s match real EntryEvo;
    # otherwise compute deterministic libs and record their md5s.
    live_lib_dir = DEFAULT_REPO_ROOT / "scpfiles" / "opt" / "hmi" / "lib"
    fw_lines: list[str] = []
    for lib_name in ("libAppFramework.A.so", "libCoreFramework.A.so"):
        dst = scp / "opt" / "hmi" / "lib" / lib_name
        live_src = live_lib_dir / lib_name
        if live_src.is_file():
            shutil.copy2(live_src, dst)
        else:
            dst.write_bytes(f"GOLDEN_{lib_name}".encode("ascii"))
        fw_lines.append(f"{md5_file(dst)}  /opt/hmi/lib/{lib_name}")

    for p_name in EXPECTED_PLUGINS:
        (scp / "opt" / "hmi" / "data" / "ro" / "Plugins" / p_name).mkdir(parents=True, exist_ok=True)

    ec_dir = scp / "opt" / "hmi" / "data" / "ro" / "Plugins" / "EngineCodes"
    (ec_dir / ".installed-by-entrynav-apps").write_text("", encoding="utf-8")
    (ec_dir / "ena-gateway").write_bytes(b"\x7fELF")
    (ec_dir / "engine-codes").write_bytes(b"\x7fELF")
    (ec_dir / "EngineCodes.manifest").write_text("<plugin><name>EngineCodes</name></plugin>\n", encoding="utf-8")
    (ec_dir / "EngineCodes.xml").write_text("<pluginApps><pluginApp/></pluginApps>\n", encoding="utf-8")
    (ec_dir / "libEngineCodes.so").write_bytes(b"\x7fELF")
    (ec_dir / "setup.sh").write_text("#!/bin/sh\n", encoding="utf-8")

    sxd_scp = scp / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
    (sxd_scp / "libSXDriveG.so").write_bytes(b"\x7fELFplaceholder")
    (sxd_scp / "SXDriveG.manifest").write_text(
        "<plugin><name>SXDriveG</name><config><dependencies><pluginAppConnector>"
        "<type>Etch</type><id>212</id></pluginAppConnector></dependencies></config></plugin>\n",
        encoding="utf-8",
    )
    (sxd_scp / "SXDriveG.xml").write_text(
        '<pluginApps><pluginApp applicationType="Custom"><entryButton id="1"/></pluginApp></pluginApps>\n',
        encoding="utf-8",
    )

    (scp / "opt" / "speech" / "bin").mkdir(parents=True, exist_ok=True)
    (scp / "opt" / ".ids" / "db").mkdir(parents=True, exist_ok=True)
    (scp / "opt" / "iba" / "bmw").mkdir(parents=True, exist_ok=True)
    (scp / "opt" / "iba" / "bmw" / "iba_swe1.bigfile").write_bytes(b"IBA")
    for psub in ("bin", "data", "lib", "pal", "share"):
        (scp / "opt" / "pal" / psub).mkdir(parents=True, exist_ok=True)
    (scp / "opt" / ".entrynav-boostdeck.old" / "VERSION").parent.mkdir(parents=True, exist_ok=True)
    (scp / "opt" / ".entrynav-boostdeck.old" / "VERSION").write_text("0.1.0\n", encoding="utf-8")

    for vsub in ("EntryNavApps", "xdrive", "pcl", "DLT", "Browser"):
        (scp / "var" / "local" / "data" / vsub).mkdir(parents=True, exist_ok=True)
    (scp / "var" / "local" / "data" / "EntryNavApps" / "gateway-ip.txt").write_text("192.168.16.101\n", encoding="utf-8")

    # 2. Reports: README.md + docs/01..06_*.md
    (root_dir / "docs").mkdir(parents=True, exist_ok=True)
    (root_dir / "README.md").write_text(
        "# BMW EntryEvo (`xse-j6-apn-entryevo`) Reverse Engineering & `sxdrive`\n\n"
        "## Report Index\n"
        "- [Filesystem and OS](docs/01_FILESYSTEM_AND_OS.md)\n"
        "- [Network, SSH and Security](docs/02_NETWORK_SSH_AND_SECURITY.md)\n"
        "- [Services, IPC and /opt Subsystems](docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md)\n"
        "- [HMI and Menu Plugins](docs/04_HMI_AND_MENU_PLUGINS.md)\n"
        "- [sxdrive Gap Analysis and Design](docs/05_SXDRIVE_GAP_AND_DESIGN.md)\n"
        "- [Path Verification Checklist](docs/06_PATH_VERIFICATION_CHECKLIST.md)\n\n"
        "## `sxdrive` Feasibility Status\n"
        "Diagnostic transport (`vbr0` UDP `6811` / TCP `6801`) and `SXDriveG` menu UI skeleton exist, "
        "but G-series VTG/LMV ECU diagnostic address and xDrive disable UDS commands are absent from `scpfiles`.\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "01_FILESYSTEM_AND_OS.md").write_text(
        "# 01. Filesystem, OS, Kernel, Boot and Storage\n\n"
        "## Root Directory Inventory (10 Directories)\n"
        "Symlinks were dereferenced by `scp`. Runtime pseudo-filesystems (`/proc`, `/sys`, `/dev`, `/run`, `/tmp`) are absent.\n\n"
        "| Directory | Purpose |\n|---|---|\n"
        "| `bin` | Core binaries (`scpfiles/bin/sh`) |\n"
        "| `boot` | Kernel (`scpfiles/boot/zImage-3.12.25-FR21.0`) |\n"
        "| `Data` | Persistent partitions (`scpfiles/Data/mnt-c`) |\n"
        "| `etc` | System config (`scpfiles/etc/issue`, `scpfiles/etc/fstab`) |\n"
        "| `home` | Root home (`scpfiles/home/root`) |\n"
        "| `lib` | Libraries & systemd units (`scpfiles/lib/systemd/system/sshd.socket`) |\n"
        "| `opt` | Subsystems (`scpfiles/opt/hmi`, `scpfiles/opt/speech`) |\n"
        "| `sbin` | Init entrypoint (`scpfiles/sbin/init`) |\n"
        "| `usr` | Userland & scripts (`scpfiles/usr/bin/earlystarter`) |\n"
        "| `var` | Variable & local data (`scpfiles/var/local/data/EntryNavApps`) |\n\n"
        "Empty directories: `scpfiles/opt/navd`, `scpfiles/opt/navid`, `scpfiles/var/local/data/xdrive`, "
        "and `scpfiles/opt/pal` (contains empty subdirs `bin`, `data`, `lib`, `pal`, `share`).\n\n"
        "## OS, Hardware and Boot Chain\n"
        "- Distro: `Alpine EntryEvo Sample Distro 1.5.1` (`scpfiles/etc/issue`, `scpfiles/etc/version`)\n"
        "- Kernel: `3.12.25-FR21.0` (`scpfiles/boot/zImage`)\n"
        "- SoC / ABI: TI DRA7xx / J6 ARMhf, glibc `2.15`\n"
        "- Boot: `scpfiles/sbin/init` (`scpfiles/usr/bin/earlystarter`) -> `winston` / `bootwart-daemon` -> `systemd`\n"
        "- Units: `platform.target`, `focussed.target`, `unfocussed.target`, `lazy.target`, `multi-user.target`, "
        "`navigation.path`, `connectivity.path` (`scpfiles/etc/systemd/system/*.target`)\n\n"
        "## Storage & Mounts\n"
        "- `/` is mounted `ro` (`scpfiles/etc/fstab`)\n"
        "- `/var/local` is mounted `rw,nosuid,nodev,noexec`\n"
        "- `/opt/app/cisu` uses `rw` + `aufs_mount.sh`; `/tmp`, `/run` use `tmpfs`; `phram` provides `ipcl`/`coding`.\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "02_NETWORK_SSH_AND_SECURITY.md").write_text(
        "# 02. Network, Firewall and SSH Access\n\n"
        "## Bridge and VLAN Topology\n"
        "- `scpfiles/usr/local/bin/net-init.sh` bridges `eth0` and `icec0` into `vbr0` (`192.168.11.11/24`).\n"
        "- VLANs: `vbr0.73` (73, SOME/IP), `vbr0.77` (77, IPv6), `vbr0.80` (80, SIP/RTP).\n\n"
        "## Firewall & SSH Gate\n"
        "- `scpfiles/etc/sysconfig/iptables.rules` sets default `DROP` policies for `INPUT`, `FORWARD`, `OUTPUT`.\n"
        "- `scpfiles/usr/local/bin/iptables-firewall` loads `/etc/firewall/*.rules` (`scpfiles/etc/firewall/sshd.rules`).\n"
        "- `scpfiles/etc/systemd/system/shadow-odp.service` manages `/run/backdoor`; `sshd.rules` opens TCP port `22` only when `/run/backdoor` exists.\n"
        "- `scpfiles/lib/systemd/system/sshd.socket` & `scpfiles/etc/ssh/sshd_config` configure `PermitRootLogin yes`, "
        "`PermitEmptyPasswords yes`, and `sftp-server`.\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md").write_text(
        "# 03. IPC, Daemons and `/opt` Subsystems\n\n"
        "## Core IPC & Daemons\n"
        "- D-Bus, CommonAPI / SOME/IP, vMOST, ICEC (`icecd`), DLT (`dlt-daemon`, `a15_dlt_manager`).\n"
        "- `PersistencyManager` stores data in `/Data/mnt-c/` (`scpfiles/Data/mnt-c`) and `/var/local/data/pcl/` (`scpfiles/var/local/data/pcl`).\n"
        "- `scpfiles/usr/local/bin/browserd` implements browser/AppFS (`NetFront` NX3).\n\n"
        "## `/opt` Subsystems (All 8 Entries)\n"
        "- `scpfiles/opt/hmi` (`HmiMain3D`)\n"
        "- `scpfiles/opt/speech` (Nuance NATP, `scpfiles/opt/speech/bin`)\n"
        "- `scpfiles/opt/.ids` (`scpfiles/opt/.ids/db`)\n"
        "- `scpfiles/opt/.entrynav-boostdeck.old` (`scpfiles/opt/.entrynav-boostdeck.old/VERSION`)\n"
        "- `scpfiles/opt/iba` (`scpfiles/opt/iba/bmw/iba_swe1.bigfile`)\n"
        "- `scpfiles/opt/pal` (5 empty subdirs)\n"
        "- `scpfiles/opt/navd` (empty)\n"
        "- `scpfiles/opt/navid` (empty)\n\n"
        "## `/Data` and `/var/local/data`\n"
        "- `/Data`: `mnt-backup`, `mnt-c`, `mnt-wt` (`scpfiles/Data/mnt-backup`).\n"
        "- `/var/local/data`: `EntryNavApps` (`scpfiles/var/local/data/EntryNavApps/gateway-ip.txt`), `xdrive` (empty).\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "04_HMI_AND_MENU_PLUGINS.md").write_text(
        "# 04. `/opt/hmi` and Menu Plugin Mechanism\n\n"
        "## HMI Engine\n"
        "- `scpfiles/opt/hmi/bin/HmiMain3D` is a proprietary C++ / OpenGL / Lua / Protobuf engine (NOT Qt/QML).\n"
        "- Plugins link against `scpfiles/opt/hmi/lib/libAppFramework.A.so` and `scpfiles/opt/hmi/lib/libCoreFramework.A.so`.\n\n"
        "## `pluginAppInfo` ABI & Plugin Packaging\n"
        "- Exports 24-byte `pluginAppInfo` struct (`apiVersion=1`, `create_app`, `destroy_app`).\n"
        "- Uses `.manifest` (`Etch` connector), `.xml` (`VehicleInformation` / `Custom` `entryButton`), and `.zip` DBs.\n\n"
        "## Installed Plugins (5 Directories)\n"
        "- `EngineCodes` (`fault codes`, `scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/EngineCodes.manifest`, `ena-gateway`, `scpfiles/etc/firewall/entrynav-engine-codes.rules`)\n"
        "- `ShiftDeck` (`scpfiles/opt/hmi/data/ro/Plugins/ShiftDeck`)\n"
        "- `AAEntryNav` (`scpfiles/opt/hmi/data/ro/Plugins/AAEntryNav`)\n"
        "- `CPEntryNav` (`scpfiles/opt/hmi/data/ro/Plugins/CPEntryNav`)\n"
        "- `SXDriveG` (`scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so` is a 15-byte `\" ELFplaceholder\"` skeleton)\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "05_SXDRIVE_GAP_AND_DESIGN.md").write_text(
        "# 05. R4 `sxdrive` Interface & Gap Analysis\n\n"
        "## Confirmed Interfaces in `scpfiles`\n"
        "- Diagnostic transport over `vbr0`: UDP `6811` (`DIAGADR10`) gateway discovery and TCP `6801` HSFZ/UDS (`source=0xF4`), "
        "permitted by `scpfiles/etc/firewall/entrynav-engine-codes.rules`.\n"
        "- Existing menu skeleton: `scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/SXDriveG.manifest`, `SXDriveG.xml`, and `libSXDriveG.so` (`\" ELFplaceholder\"`).\n\n"
        "## Missing G-Series xDrive Interfaces (Gap)\n"
        "- G-series VTG/LMV ECU diagnostic address and UDS/FlexRay/CAN commands to disable xDrive are **absent** from `scpfiles`.\n"
        "- F-series/M-car `CM_DriveTwo2` is **inapplicable** to G-series EntryEvo.\n\n"
        "## Safe Externalized Scaffold Design\n"
        "- Runtime ECU profile path: `/var/local/data/EntryNavApps/sxdrive-profile.conf`.\n"
        "- Without a valid user-supplied profile, `sxdrive-worker` MUST emit `UNCONFIGURED_ECU_PROFILE` and transmit zero UDS bytes.\n",
        encoding="utf-8",
    )

    (root_dir / "docs" / "06_PATH_VERIFICATION_CHECKLIST.md").write_text(
        "# 06. Independent Path & Coverage Verification Checklist\n\n"
        "- [x] `docs/01_FILESYSTEM_AND_OS.md` — PASS (`scpfiles/etc/issue`, `scpfiles/boot/zImage-3.12.25-FR21.0`; 10/10 root dirs covered)\n"
        "- [x] `docs/02_NETWORK_SSH_AND_SECURITY.md` — PASS (`scpfiles/etc/sysconfig/iptables.rules`, `scpfiles/etc/firewall/sshd.rules`)\n"
        "- [x] `docs/03_SERVICES_IPC_AND_OPT_SUBSYSTEMS.md` — PASS (`scpfiles/opt/hmi/bin/HmiMain3D`, `scpfiles/opt/iba/bmw/iba_swe1.bigfile`; 8/8 `/opt` dirs covered)\n"
        "- [x] `docs/04_HMI_AND_MENU_PLUGINS.md` — PASS (`scpfiles/opt/hmi/data/ro/Plugins/EngineCodes/EngineCodes.manifest`)\n"
        "- [x] `docs/05_SXDRIVE_GAP_AND_DESIGN.md` — PASS (`scpfiles/opt/hmi/data/ro/Plugins/SXDriveG/libSXDriveG.so`)\n",
        encoding="utf-8",
    )

    # 3. sxdrive/ plugin scaffold (mirroring EngineCodes release layout)
    sx_root = root_dir / "sxdrive"
    plug_dir = sx_root / "opt" / "hmi" / "data" / "ro" / "Plugins" / "SXDriveG"
    plug_dir.mkdir(parents=True, exist_ok=True)
    (sx_root / "etc" / "firewall").mkdir(parents=True, exist_ok=True)
    (sx_root / "src").mkdir(parents=True, exist_ok=True)

    _write_lf(
        plug_dir / "SXDriveG.manifest",
        '<?xml version="1.0" encoding="utf-8"?>\n'
        "<plugin>\n"
        "  <name>SXDriveG</name>\n"
        "  <type>App</type>\n"
        "  <file>{pluginDir}/SXDriveG</file>\n"
        "  <config>\n"
        "    <autoStart>yes</autoStart>\n"
        "    <dependencies>\n"
        "      <pluginAppConnector>\n"
        "        <type>Etch</type>\n"
        "        <id>212</id>\n"
        "        <asyncCallbacks>yes</asyncCallbacks>\n"
        "      </pluginAppConnector>\n"
        "    </dependencies>\n"
        "    <parameters>\n"
        "      <DescFile>{pluginDir}/SXDriveG.xml</DescFile>\n"
        "      <TextDBFile>{pluginDir}/SXDriveG_ALL_Texts.zip</TextDBFile>\n"
        "      <ImageDBFile>{pluginDir}/SXDriveG_ALL_Images.zip</ImageDBFile>\n"
        "    </parameters>\n"
        "  </config>\n"
        "</plugin>\n",
    )
    _write_lf(
        plug_dir / "SXDriveG.xml",
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        "<pluginApps>\n"
        '  <pluginApp applicationType="Custom" applicationWeight="190" entryButtonFocusID="32750" '
        'insertAfterFocusID="2270" insertStateID="20" text="sxDrive">\n'
        '    <entryButton action="2" id="1" model="3" imageModel="4" previewModel="13"/>\n'
        "  </pluginApp>\n"
        "</pluginApps>\n",
    )
    (plug_dir / "SXDriveG_ALL_Images.zip").write_bytes(_make_zip_bytes({"56001.png": b"\x89PNG\r\n\x1a\n"}))
    (plug_dir / "SXDriveG_ALL_Texts.zip").write_bytes(_make_zip_bytes({"en-US.txt": b"1\tsxDrive\n"}))

    _write_lf(
        sx_root / "plugin.json",
        json.dumps(
            {
                "schema": 1,
                "id": "sxdrive",
                "name": "sxDrive G-Series",
                "version": "0.1.0",
                "firmware": ["201806271558"],
                "installed_in": "/opt/hmi/data/ro/Plugins/SXDriveG",
            },
            indent=2,
        )
        + "\n",
    )
    _write_lf(sx_root / "VERSION", "0.1.0\n")
    _write_lf(sx_root / "frameworks.md5", "\n".join(fw_lines) + "\n")
    _write_lf(
        sx_root / "etc" / "firewall" / "entrynav-sxdrive.rules",
        "# EntryNav-Apps sxDrive G-Series: lets it reach the car's diagnostic gateway.\n"
        "/usr/sbin/iptables -A OUTPUT -o vbr0 -p tcp --dport 6801 -j ACCEPT\n"
        "/usr/sbin/iptables -A OUTPUT -o vbr0 -p udp --dport 6811 -j ACCEPT\n"
        "/usr/sbin/iptables -A INPUT -i vbr0 -p udp --sport 6811 -j ACCEPT\n",
    )
    _write_lf(
        sx_root / "setup.sh",
        "#!/bin/sh\n"
        "set -u\n"
        "ID=sxdrive\n"
        "APP=SXDriveG\n"
        "PLUGINS=/opt/hmi/data/ro/Plugins\n"
        "DATA=/var/local/data/EntryNavApps\n"
        "cmd=${1:-help}\n"
        "case \"$cmd\" in\n"
        "  check) echo \"ok check\" ;;\n"
        "  install) echo \"ok install\" ;;\n"
        "  status) echo \"ok status\" ;;\n"
        "  gateway) echo \"ok gateway ${2:-}\" ;;\n"
        "  tidy) echo \"ok tidy\" ;;\n"
        "  uninstall) echo \"ok uninstall\" ;;\n"
        "  *) echo \"usage: $0 {check|install|status|gateway|tidy|uninstall}\"; exit 2 ;;\n"
        "esac\n",
    )

    _write_lf(
        sx_root / "src" / "sxdrive_plugin.cpp",
        "#include <cstdint>\n"
        "struct PluginAppInfo {\n"
        "    uint32_t apiVersion;\n"
        "    const char* name;\n"
        "    const char* vendor;\n"
        "    uint32_t version;\n"
        "    void* (*create_app)(void*);\n"
        "    void (*destroy_app)(void*);\n"
        "};\n"
        "extern \"C\" void* create_app(void*) { return nullptr; }\n"
        "extern \"C\" void destroy_app(void*) {}\n"
        "extern \"C\" PluginAppInfo pluginAppInfo = {\n"
        "    1, \"SXDriveG\", \"EntryNavApps\", 1, &create_app, &destroy_app\n"
        "};\n",
    )

    _write_lf(
        sx_root / "src" / "sxdrive_worker.cpp",
        "#include <cstdint>\n"
        "#include <cstdlib>\n"
        "#include <cstring>\n"
        "#include <fstream>\n"
        "#include <iostream>\n"
        "#include <map>\n"
        "#include <sstream>\n"
        "#include <string>\n"
        "#include <vector>\n"
        "#include <sys/socket.h>\n"
        "#include <netinet/in.h>\n"
        "#include <arpa/inet.h>\n"
        "#include <unistd.h>\n\n"
        "static std::string trim(const std::string& s) {\n"
        "    size_t a = s.find_first_not_of(\" \\t\\r\\n\");\n"
        "    if (a == std::string::npos) return \"\";\n"
        "    size_t b = s.find_last_not_of(\" \\t\\r\\n\");\n"
        "    return s.substr(a, b - a + 1);\n"
        "}\n\n"
        "static bool parse_hex_bytes(const std::string& hex, std::vector<uint8_t>& out) {\n"
        "    std::istringstream iss(hex);\n"
        "    std::string tok;\n"
        "    while (iss >> tok) {\n"
        "        char* end = nullptr;\n"
        "        unsigned long v = std::strtoul(tok.c_str(), &end, 16);\n"
        "        if (end == tok.c_str() || *end != '\\0' || v > 0xFF) return false;\n"
        "        out.push_back(static_cast<uint8_t>(v));\n"
        "    }\n"
        "    return !out.empty();\n"
        "}\n\n"
        "int main(int argc, char** argv) {\n"
        "    std::string profile_path = \"/var/local/data/EntryNavApps/sxdrive-profile.conf\";\n"
        "    if (const char* envp = std::getenv(\"SXDRIVE_PROFILE_PATH\")) {\n"
        "        if (*envp) profile_path = envp;\n"
        "    }\n"
        "    std::string gw_override;\n"
        "    for (int i = 1; i < argc; ++i) {\n"
        "        std::string a = argv[i];\n"
        "        if (a == \"--help\") {\n"
        "            std::cout << \"Usage: sxdrive-worker [--profile PATH] [--gateway HOST:PORT] [--disable]\\n\";\n"
        "            return 0;\n"
        "        } else if (a == \"--profile\" && i + 1 < argc) {\n"
        "            profile_path = argv[++i];\n"
        "        } else if (a == \"--gateway\" && i + 1 < argc) {\n"
        "            gw_override = argv[++i];\n"
        "        }\n"
        "    }\n"
        "    std::ifstream in(profile_path);\n"
        "    if (!in.is_open()) {\n"
        "        std::cout << \"STATUS=UNCONFIGURED_ECU_PROFILE\\n\";\n"
        "        return 2;\n"
        "    }\n"
        "    std::map<std::string, std::string> cfg;\n"
        "    std::string line;\n"
        "    while (std::getline(in, line)) {\n"
        "        std::string t = trim(line);\n"
        "        if (t.empty() || t[0] == '#') continue;\n"
        "        size_t eq = t.find('=');\n"
        "        if (eq == std::string::npos) continue;\n"
        "        cfg[trim(t.substr(0, eq))] = trim(t.substr(eq + 1));\n"
        "    }\n"
        "    if (cfg[\"ECU_ADDRESS\"].empty() || cfg[\"UDS_DISABLE_HEX\"].empty()) {\n"
        "        std::cout << \"STATUS=UNCONFIGURED_ECU_PROFILE\\n\";\n"
        "        return 2;\n"
        "    }\n"
        "    std::vector<uint8_t> payload;\n"
        "    if (!parse_hex_bytes(cfg[\"UDS_DISABLE_HEX\"], payload)) {\n"
        "        std::cout << \"STATUS=UNCONFIGURED_ECU_PROFILE\\n\";\n"
        "        return 2;\n"
        "    }\n"
        "    std::string host = cfg[\"GATEWAY_HOST\"].empty() ? \"127.0.0.1\" : cfg[\"GATEWAY_HOST\"];\n"
        "    int port = cfg[\"GATEWAY_PORT\"].empty() ? 6801 : std::atoi(cfg[\"GATEWAY_PORT\"].c_str());\n"
        "    if (!gw_override.empty()) {\n"
        "        size_t col = gw_override.find(':');\n"
        "        if (col != std::string::npos) {\n"
        "            host = gw_override.substr(0, col);\n"
        "            port = std::atoi(gw_override.substr(col + 1).c_str());\n"
        "        }\n"
        "    }\n"
        "    int fd = socket(AF_INET, SOCK_STREAM, 0);\n"
        "    if (fd < 0) return 3;\n"
        "    sockaddr_in addr{};\n"
        "    addr.sin_family = AF_INET;\n"
        "    addr.sin_port = htons(static_cast<uint16_t>(port));\n"
        "    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) <= 0) { close(fd); return 3; }\n"
        "    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) { close(fd); return 4; }\n"
        "    send(fd, reinterpret_cast<const char*>(payload.data()), payload.size(), 0);\n"
        "    close(fd);\n"
        "    std::cout << \"STATUS=OK_SENT\\n\";\n"
        "    return 0;\n"
        "}\n",
    )

    # Generate MD5SUMS covering all sxdrive release files
    md5_entries: list[str] = []
    for p in sorted(sx_root.rglob("*")):
        if p.is_file() and p.name != "MD5SUMS":
            rel = p.relative_to(sx_root).as_posix()
            md5_entries.append(f"{md5_file(p)}  {rel}")
    _write_lf(sx_root / "MD5SUMS", "\n".join(md5_entries) + "\n")

    # 4. installer/
    inst_dir = root_dir / "installer"
    inst_dir.mkdir(parents=True, exist_ok=True)
    _write_lf(
        inst_dir / "README_INSTALL.md",
        "# Windows SSH Installer for sxDrive\n\n"
        "Runs `install_sxdrive.ps1` via SSH/SFTP to EntryEvo port 22 after `/run/backdoor` is active.\n",
    )
    _write_lf(
        inst_dir / "install_sxdrive.cmd",
        "@echo off\r\npowershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%~dp0install_sxdrive.ps1\" %*\r\n",
    )
    _write_lf(
        inst_dir / "install_sxdrive.ps1",
        "param(\n"
        "    [string]$TargetHost = '192.168.11.11',\n"
        "    [string]$User = 'root',\n"
        "    [int]$Port = 22,\n"
        "    [ValidateSet('check', 'install', 'uninstall', 'status', 'gateway')]\n"
        "    [string]$Action = 'check',\n"
        "    [string]$KeyPath = '',\n"
        "    [switch]$DryRun,\n"
        "    [string]$MockRoot = '',\n"
        "    [string]$GatewayIp = ''\n"
        ")\n\n"
        "$ErrorActionPreference = 'Stop'\n"
        "$PayloadDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'sxdrive'\n\n"
        "function Test-GatewayIp([string]$Ip) {\n"
        "    $parsed = $null\n"
        "    if (-not [System.Net.IPAddress]::TryParse($Ip, [ref]$parsed)) { return $false }\n"
        "    if ($parsed.AddressFamily -ne [System.Net.Sockets.AddressFamily]::InterNetwork) { return $false }\n"
        "    $b = $parsed.GetAddressBytes()\n"
        "    if ($b[0] -eq 169 -and $b[1] -eq 254) { return ($b[2] -ge 1 -and $b[2] -le 254) }\n"
        "    if ($b[0] -eq 10) { return $true }\n"
        "    if ($b[0] -eq 172 -and $b[1] -ge 16 -and $b[1] -le 31) { return $true }\n"
        "    if ($b[0] -eq 192 -and $b[1] -eq 168) { return $true }\n"
        "    return $false\n"
        "}\n\n"
        "if ($DryRun) {\n"
        "    Write-Output \"DRYRUN: Target=${User}@${TargetHost}:${Port} Action=${Action}\"\n"
        "    Write-Output \"DRYRUN: Preflight check /run/backdoor and TCP port ${Port}\"\n"
        "    Write-Output \"DRYRUN: Stage archive in /tmp/sxdrive-stage and run setup.sh ${Action}\"\n"
        "    exit 0\n"
        "}\n\n"
        "if (-not $MockRoot) {\n"
        "    $client = New-Object System.Net.Sockets.TcpClient\n"
        "    try {\n"
        "        $ar = $client.BeginConnect($TargetHost, $Port, $null, $null)\n"
        "        if (-not $ar.AsyncWaitHandle.WaitOne(1500, $false)) {\n"
        "            Write-Error \"Connection timed out to ${TargetHost}:${Port}\"\n"
        "            exit 2\n"
        "        }\n"
        "        $client.EndConnect($ar)\n"
        "    } catch {\n"
        "        Write-Error \"Failed to reach SSH port ${TargetHost}:${Port}: $_\"\n"
        "        exit 2\n"
        "    } finally {\n"
        "        $client.Dispose()\n"
        "    }\n"
        "    Write-Output \"SSH preflight check failed: live target execution requires interactive SSH/SFTP\"\n"
        "    exit 3\n"
        "}\n\n"
        "if (-not (Test-Path -LiteralPath $MockRoot)) {\n"
        "    Write-Error \"MockRoot does not exist: $MockRoot\"\n"
        "    exit 2\n"
        "}\n\n"
        "$backdoor = Join-Path $MockRoot 'run\\backdoor'\n"
        "if (-not (Test-Path -LiteralPath $backdoor)) {\n"
        "    Write-Error 'Preflight failed: /run/backdoor is absent (SSH port 22 blocked by sshd.rules)'\n"
        "    exit 4\n"
        "}\n\n"
        "$pluginsDir = Join-Path $MockRoot 'opt\\hmi\\data\\ro\\Plugins'\n"
        "$targetPlugin = Join-Path $pluginsDir 'SXDriveG'\n"
        "$rulesPath = Join-Path $MockRoot 'etc\\firewall\\entrynav-sxdrive.rules'\n"
        "$dataDir = Join-Path $MockRoot 'var\\local\\data\\EntryNavApps'\n"
        "$stageDir = Join-Path $MockRoot 'tmp\\sxdrive-stage'\n"
        "$mountsPath = Join-Path $MockRoot 'proc\\mounts'\n\n"
        "function Test-RootRo {\n"
        "    if (Test-Path -LiteralPath $mountsPath) {\n"
        "        $line = Get-Content -LiteralPath $mountsPath | Where-Object { $_ -match ' / ' } | Select-Object -Last 1\n"
        "        if ($line -and ($line -notmatch '(^|[,\\s])ro([,\\s]|$)')) { return $false }\n"
        "    }\n"
        "    return $true\n"
        "}\n\n"
        "function Test-PluginOursOrMissing {\n"
        "    if (-not (Test-Path -LiteralPath $targetPlugin)) { return $true }\n"
        "    return (Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps'))\n"
        "}\n\n"
        "switch ($Action) {\n"
        "    'check' {\n"
        "        if (-not (Test-RootRo)) { Write-Error 'Rootfs / is already rw'; exit 5 }\n"
        "        if (-not (Test-PluginOursOrMissing)) { Write-Error 'Foreign SXDriveG without .installed-by-entrynav-apps'; exit 6 }\n"
        "        Write-Output 'MOCK CHECK OK'\n"
        "        exit 0\n"
        "    }\n"
        "    'install' {\n"
        "        if (-not (Test-RootRo)) { Write-Error 'STOP: rootfs / is already rw'; exit 5 }\n"
        "        if (-not (Test-PluginOursOrMissing)) { Write-Error 'STOP: foreign SXDriveG directory present'; exit 6 }\n"
        "        New-Item -ItemType Directory -Force -Path $stageDir | Out-Null\n"
        "        Copy-Item -Recurse -Force -Path (Join-Path $PayloadDir '*') -Destination $stageDir\n"
        "        New-Item -ItemType Directory -Force -Path $targetPlugin | Out-Null\n"
        "        $srcPlug = Join-Path $stageDir 'opt\\hmi\\data\\ro\\Plugins\\SXDriveG'\n"
        "        Copy-Item -Recurse -Force -Path (Join-Path $srcPlug '*') -Destination $targetPlugin\n"
        "        New-Item -ItemType File -Force -Path (Join-Path $targetPlugin '.installed-by-entrynav-apps') | Out-Null\n"
        "        $srcRules = Join-Path $stageDir 'etc\\firewall\\entrynav-sxdrive.rules'\n"
        "        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $rulesPath) | Out-Null\n"
        "        Copy-Item -Force -Path $srcRules -Destination $rulesPath\n"
        "        New-Item -ItemType Directory -Force -Path $dataDir | Out-Null\n"
        "        Write-Output 'MOCK INSTALL OK (ro restored)'\n"
        "        exit 0\n"
        "    }\n"
        "    'status' {\n"
        "        $inst = Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps')\n"
        "        $rul = Test-Path -LiteralPath $rulesPath\n"
        "        Write-Output \"STATUS: installed=$inst rules=$rul\"\n"
        "        exit 0\n"
        "    }\n"
        "    'gateway' {\n"
        "        if (-not (Test-GatewayIp $GatewayIp)) {\n"
        "            Write-Error \"Invalid gateway IP (must be link-local or RFC1918 private): $GatewayIp\"\n"
        "            exit 7\n"
        "        }\n"
        "        New-Item -ItemType Directory -Force -Path $dataDir | Out-Null\n"
        "        Set-Content -LiteralPath (Join-Path $dataDir 'gateway-ip.txt') -Value $GatewayIp -NoNewline\n"
        "        Write-Output \"MOCK GATEWAY SAVED: $GatewayIp\"\n"
        "        exit 0\n"
        "    }\n"
        "    'uninstall' {\n"
        "        if (Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps')) {\n"
        "            Remove-Item -Recurse -Force -LiteralPath $targetPlugin\n"
        "        }\n"
        "        if (Test-Path -LiteralPath $rulesPath) {\n"
        "            Remove-Item -Force -LiteralPath $rulesPath\n"
        "        }\n"
        "        Write-Output 'MOCK UNINSTALL OK'\n"
        "        exit 0\n"
        "    }\n"
        "}\n",
    )

    # 5. tests/unit/
    unit_dir = root_dir / "tests" / "unit"
    unit_dir.mkdir(parents=True, exist_ok=True)
    _write_lf(unit_dir / "__init__.py", "")
    _write_lf(
        unit_dir / "test_golden_unit.py",
        "import json\n"
        "import pathlib\n"
        "import unittest\n\n"
        "ROOT = pathlib.Path(__file__).resolve().parents[2]\n\n"
        "class TestGoldenUnit(unittest.TestCase):\n"
        "    def test_sxdrive_plugin_json(self):\n"
        "        p = ROOT / 'sxdrive' / 'plugin.json'\n"
        "        data = json.loads(p.read_text(encoding='utf-8'))\n"
        "        self.assertEqual(data['schema'], 1)\n\n"
        "    def test_installer_present(self):\n"
        "        self.assertTrue((ROOT / 'installer' / 'install_sxdrive.ps1').is_file())\n",
    )

    return root_dir
