"""Unified CLI runner for the opaque-box 4-tier E2E suite (`tests/e2e/`).

Examples:
    python d:\\projects\\nav2\\tests\\e2e\\run_e2e.py --mode self-test -v
    python d:\\projects\\nav2\\tests\\e2e\\run_e2e.py --mode live -v
    python d:\\projects\\nav2\\tests\\e2e\\run_e2e.py --mode all --tier all -v
    python d:\\projects\\nav2\\tests\\e2e\\run_e2e.py --list
"""

from __future__ import annotations

import argparse
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tests.e2e import e2e_support as sup  # noqa: E402

TIER_MODULES = {
    "1": "tests.e2e.test_tier1_features",
    "2": "tests.e2e.test_tier2_boundaries",
    "3": "tests.e2e.test_tier3_pairwise",
    "4": "tests.e2e.test_tier4_scenarios",
}


def _iter_test_cases(suite: unittest.TestSuite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from _iter_test_cases(item)
        else:
            yield item


def load_tier_suite(tier: str) -> unittest.TestSuite:
    loader = unittest.TestLoader()
    if tier == "all":
        modules = [TIER_MODULES[k] for k in ("1", "2", "3", "4")]
    else:
        modules = [TIER_MODULES[tier]]
    suite = unittest.TestSuite()
    for mod in modules:
        suite.addTests(loader.loadTestsFromName(mod))
    return suite


def run_mode(mode: str, tier: str, target_root: str | None, verbosity: int) -> int:
    prev_mode = os.environ.get("NAV2_E2E_MODE")
    prev_root = os.environ.get("NAV2_E2E_TARGET_ROOT")
    tmp_ctx: tempfile.TemporaryDirectory[str] | None = None
    try:
        os.environ["NAV2_E2E_MODE"] = mode
        if mode == "self-test" and not target_root:
            tmp_ctx = tempfile.TemporaryDirectory(prefix="nav2_e2e_selftest_")
            golden_dir = Path(tmp_ctx.name) / "workspace"
            sup.build_golden_workspace(golden_dir)
            os.environ["NAV2_E2E_TARGET_ROOT"] = str(golden_dir)
        elif target_root:
            os.environ["NAV2_E2E_TARGET_ROOT"] = str(Path(target_root).resolve())
        else:
            os.environ.pop("NAV2_E2E_TARGET_ROOT", None)

        print(f"=== E2E Run: mode={mode} tier={tier} target={sup.get_target_root()} ===")
        suite = load_tier_suite(tier)
        runner = unittest.TextTestRunner(verbosity=verbosity)
        result = runner.run(suite)
        return 0 if result.wasSuccessful() else 1
    finally:
        if prev_mode is None:
            os.environ.pop("NAV2_E2E_MODE", None)
        else:
            os.environ["NAV2_E2E_MODE"] = prev_mode
        if prev_root is None:
            os.environ.pop("NAV2_E2E_TARGET_ROOT", None)
        else:
            os.environ["NAV2_E2E_TARGET_ROOT"] = prev_root
        if tmp_ctx is not None:
            tmp_ctx.cleanup()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="BMW EntryEvo & sxdrive Opaque-Box 4-Tier E2E Test Runner")
    parser.add_argument(
        "--mode",
        choices=("live", "self-test", "all"),
        default="live",
        help="Execution mode (default: live)",
    )
    parser.add_argument(
        "--tier",
        choices=("1", "2", "3", "4", "all"),
        default="all",
        help="Test tier to execute (default: all)",
    )
    parser.add_argument(
        "--target-root",
        default=None,
        help="Override target workspace root (default: d:\\projects\\nav2 in live mode)",
    )
    parser.add_argument("--list", action="store_true", help="List all discovered E2E test IDs and exit")
    parser.add_argument("-v", "--verbose", action="store_true", help="Verbose unittest output")
    args = parser.parse_args(argv)

    if args.list:
        suite = load_tier_suite(args.tier)
        cases = list(_iter_test_cases(suite))
        for idx, tc in enumerate(cases, start=1):
            print(f"{idx:03d}. {tc.id()}")
        print(f"Total discovered tests: {len(cases)}")
        return 0

    verbosity = 2 if args.verbose else 1
    modes = ("self-test", "live") if args.mode == "all" else (args.mode,)
    exit_code = 0
    for m in modes:
        rc = run_mode(m, args.tier, args.target_root, verbosity)
        if rc != 0:
            exit_code = rc
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
