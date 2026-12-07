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


class SymbolIdentityTests(unittest.TestCase):
    def test_discards_readelf_location_columns(self) -> None:
        left = "   17: 00001234    48 FUNC    GLOBAL DEFAULT   10 OMX_GetHandle"
        right = "  904: 44c3ae8c   948 FUNC    GLOBAL DEFAULT   10 OMX_GetHandle"
        self.assertEqual(INVENTORY.symbol_identity(left), "OMX_GetHandle")
        self.assertEqual(INVENTORY.symbol_identity(left), INVENTORY.symbol_identity(right))

    def test_keeps_demangled_signature_for_overloads(self) -> None:
        row = (
            "  100: 000015b4   100 FUNC    GLOBAL DEFAULT   10 "
            "android_mct::MSOMXPlugin::makeComponentInstance(char const*, "
            "OMX_CALLBACKTYPE const*, void*, OMX_COMPONENTTYPE**)"
        )
        self.assertEqual(
            INVENTORY.symbol_identity(row),
            "android_mct::MSOMXPlugin::makeComponentInstance(char const*, "
            "OMX_CALLBACKTYPE const*, void*, OMX_COMPONENTTYPE**)",
        )

    def test_rejects_non_symbol_rows(self) -> None:
        self.assertIsNone(INVENTORY.symbol_identity("Symbol table '.dynsym' contains 10 entries:"))


if __name__ == "__main__":
    unittest.main()
