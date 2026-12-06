#!/usr/bin/env python3
"""Unit tests for the read-only ELF middleware inventory helper."""

import importlib.util
import unittest
from pathlib import Path


MODULE = Path(__file__).parents[1] / "scripts" / "elf_middleware_inventory.py"
SPEC = importlib.util.spec_from_file_location("elf_middleware_inventory", MODULE)
assert SPEC and SPEC.loader
INVENTORY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(INVENTORY)


class ParseDynamicTests(unittest.TestCase):
    def test_extracts_needed_and_search_paths(self) -> None:
        output = """
 0x00000001 (NEEDED)                     Shared library: [libmmp.so]
 0x0000000f (RPATH)                      Library rpath: [/vendor/lib]
 0x0000001d (RUNPATH)                    Library runpath: [$ORIGIN]
"""
        self.assertEqual(
            INVENTORY.parse_dynamic(output),
            {"NEEDED": ["libmmp.so"], "RPATH": ["/vendor/lib"], "RUNPATH": ["$ORIGIN"]},
        )


if __name__ == "__main__":
    unittest.main()
