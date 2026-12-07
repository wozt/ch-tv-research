"""Tests for the offline parser of retained VDEC debug text."""

import unittest

from scripts.analyze_stock_vdec_trace import parse_trace


class StockVdecTraceTests(unittest.TestCase):
    def test_explicit_tokens_are_matched_without_inventing_lifecycle(self):
        trace = [
            "[    1.000000] [_MApi_VDEC_EX_V2_IsTaskSecureMode] bSecureModeEnable = 0",
            "[    1.000010] [Utopia][VDEC]: [NDec] GetFreeStream Fail: Not Support Multi Main Stream. i:0",
            "[    1.000020] [Utopia][VDEC]: MApi_VDEC_EX_V2_Init u8Idx:0 eSrcMode:2 CodecType:11 FB[9c00000,ac00000] ES[8c00000,800000] VPU[87c0000,300000] Setting:0x7800",
            "[    1.000030] [NDec][HAL_VPU_EX_TaskCreate][2515] create task : id 0x4040, cmd 0x40102, arg 0x100000, bbuID 0, offset 0",
            "[    1.000040] [_MApi_VDEC_EX_V2_GetNextDispFrame 20998] pts=100, u32Idx = 0x50000 u32PriData= 7",
            "[    1.000050] [_MApi_VDEC_EX_V2_GetNextDispFrame 20998] pts=200, u32Idx = 0x50001 u32PriData= 8",
            "[    1.000060] [_MApi_VDEC_EX_V2_ReleaseFrame 16535] u32PriData u32Idx = 0x50000 u32PriData= 7",
            "[    1.000070] [_MApi_VDEC_EX_V2_ReleaseFrame 16535] u32PriData u32Idx = 0x50001 u32PriData= 8",
            "[    1.000080] [_MApi_VDEC_EX_V2_ReleaseFrame 16535] u32PriData u32Idx = 0x50001 u32PriData= 6",
            "[    1.000090] [Utopia][VDEC]: _MApi_VDEC_EX_V2_Exit  Exit Done  eRet:1",
        ]
        sessions = parse_trace(trace)
        self.assertEqual(len(sessions), 1)
        result = sessions[0].summary()
        self.assertEqual(result["secure_mode"], 0)
        self.assertEqual(result["get_count"], 2)
        self.assertEqual(result["release_count"], 3)
        self.assertEqual(result["matched_get_count"], 2)
        self.assertEqual(result["unmatched_get_count"], 0)
        self.assertEqual(result["unmatched_release_count"], 1)
        self.assertEqual(result["task"]["id"], "0x4040")
        self.assertEqual(len(result["admission_failures"]), 1)


if __name__ == "__main__":
    unittest.main()
