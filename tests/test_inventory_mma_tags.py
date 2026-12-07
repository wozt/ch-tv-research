#!/usr/bin/env python3
"""Offline regression tests for the literal MMA-tag inventory."""

import importlib.util
import io
import pathlib
import tempfile
import unittest


SCRIPT = pathlib.Path(__file__).parents[1] / "scripts" / "inventory_mma_tags.py"
SPEC = importlib.util.spec_from_file_location("inventory_mma_tags", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class TagInventoryTests(unittest.TestCase):
    def test_scans_literals_across_chunk_boundary(self):
        tag = b"vdec_es"
        payload = b"x" * (MODULE.CHUNK_SIZE - 3) + tag + b"!" + tag
        matches = list(MODULE.scan_stream(io.BytesIO(payload), (tag,)))
        self.assertEqual(matches, [("vdec_es", MODULE.CHUNK_SIZE - 3),
                                   ("vdec_es", MODULE.CHUNK_SIZE + len(tag) - 2)])

    def test_classifies_elf_and_text(self):
        self.assertEqual(MODULE.artifact_kind(b"\x7fELFxxxx", "object"), "elf")
        self.assertEqual(MODULE.artifact_kind(b"plain text", "notes.txt"), "text")

    def test_scans_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "fixture.bin"
            path.write_bytes(b"first vdec_fb then vdec_es")
            rows = list(MODULE.scan_file(str(path), (b"vdec_fb", b"vdec_es")))
        self.assertEqual([(row[2], row[3]) for row in rows],
                         [("vdec_fb", 6), ("vdec_es", 19)])


if __name__ == "__main__":
    unittest.main()
