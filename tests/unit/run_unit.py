#!/usr/bin/env python3
"""Convenience runner for the pure-stdlib unit test suite in tests/unit/."""

from __future__ import annotations

import pathlib
import sys
import unittest


def main() -> int:
    unit_dir = pathlib.Path(__file__).resolve().parent
    loader = unittest.TestLoader()
    suite = loader.discover(start_dir=str(unit_dir), pattern="test_*.py")
    runner = unittest.TextTestRunner(verbosity=2)
    result = runner.run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
