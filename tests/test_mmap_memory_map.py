"""Offline tests for the conservative MStar MMAP parser."""

import importlib.util
import tempfile
import unittest
from pathlib import Path


MODULE = Path(__file__).parents[1] / "scripts" / "mmap_memory_map.py"
SPEC = importlib.util.spec_from_file_location("mmap_memory_map", MODULE)
MMAP = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MMAP)

DISPATCH_MODULE = Path(__file__).parents[1] / "scripts" / "extract_mmsdk_mmap_ids.py"
DISPATCH_SPEC = importlib.util.spec_from_file_location("extract_mmsdk_mmap_ids", DISPATCH_MODULE)
DISPATCH = importlib.util.module_from_spec(DISPATCH_SPEC)
DISPATCH_SPEC.loader.exec_module(DISPATCH)

DT_MODULE = Path(__file__).parents[1] / "scripts" / "dt_buf_tag_inventory.py"
DT_SPEC = importlib.util.spec_from_file_location("dt_buf_tag_inventory", DT_MODULE)
DT = importlib.util.module_from_spec(DT_SPEC)
DT_SPEC.loader.exec_module(DT)


class MmapMemoryMapTests(unittest.TestCase):
    def test_parses_metadata_and_reports_same_miu_overlap(self):
        text = """
#define E_MMAP_ID_ALPHA_LAYER 1
#define E_MMAP_ID_ALPHA_ADR 0x1000 //Alignment 0x1000
#define E_MMAP_ID_ALPHA_LEN 0x2000
#define E_MMAP_ID_ALPHA_MEMORY_TYPE (MIU0 | UNCACHE | CMA)
#define E_MMAP_ID_ALPHA_CMA_HID 7
#define E_MMAP_ID_BETA_LAYER 2
#define E_MMAP_ID_BETA_ADR 0x2000 //Alignment 0x1000
#define E_MMAP_ID_BETA_LEN 0x1000
#define E_MMAP_ID_BETA_MEMORY_TYPE (MIU0 | CACHE)
#define E_MMAP_ID_GAMMA_ADR 0x2000 //Alignment 0x1000
#define E_MMAP_ID_GAMMA_LEN 0x1000
#define E_MMAP_ID_GAMMA_MEMORY_TYPE (MIU1 | UNCACHE)
"""
        entries = MMAP.parse_mmap(text, "fixture")
        alpha = next(item for item in entries if item["name"] == "E_MMAP_ID_ALPHA")
        self.assertEqual(alpha["adr"], 0x1000)
        self.assertEqual(alpha["alignment"], 0x1000)
        self.assertEqual(alpha["miu"], 0)
        self.assertTrue(alpha["cma_flag"])
        overlaps = MMAP.find_overlaps(entries)
        self.assertEqual(len(overlaps), 1)
        self.assertEqual(overlaps[0]["left"], "E_MMAP_ID_ALPHA")
        self.assertEqual(overlaps[0]["right"], "E_MMAP_ID_BETA")

    def test_keeps_zero_length_reservation_but_never_calls_it_an_overlap(self):
        text = """
#define E_MMAP_ID_EMPTY_ADR 0x1000 //Alignment 0
#define E_MMAP_ID_EMPTY_LEN 0
#define E_MMAP_ID_EMPTY_MEMORY_TYPE (MIU0 | UNCACHE)
"""
        entries = MMAP.parse_mmap(text)
        self.assertEqual(len(entries), 1)
        self.assertEqual(entries[0]["len"], 0)
        self.assertEqual(MMAP.find_overlaps(entries), [])

    def test_arm_branch_decoder_is_pure_and_requires_an_unconditional_branch(self):
        # ARM B with an immediate of zero branches to PC+8.
        self.assertEqual(DISPATCH.arm_branch_target(0x1000, 0xEA000000), 0x1008)
        with self.assertRaises(ValueError):
            DISPATCH.arm_branch_target(0x1000, 0xE1A00000)

    def test_device_tree_buf_tag_inventory_keeps_metadata_separate_from_addresses(self):
        with tempfile.TemporaryDirectory() as temporary:
            node = Path(temporary) / "buf_tag" / "vdec_es"
            node.mkdir(parents=True)
            (node / "name").write_bytes(b"vdec_es\0")
            (node / "max_size").write_bytes((0x1000000).to_bytes(8, "big"))
            (node / "miu").write_bytes((0).to_bytes(4, "big"))
            rows = DT.inventory(Path(temporary))
        self.assertEqual(rows, [{"node": "vdec_es", "name": "vdec_es",
                                 "max_size": 0x1000000, "miu": 0}])


if __name__ == "__main__":
    unittest.main()
