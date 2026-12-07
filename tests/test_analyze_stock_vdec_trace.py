"""Tests for ordered parsing of retained VDEC debug text."""

import unittest

from scripts.analyze_stock_vdec_trace import parse_trace


def init(stream=0, secure=None):
    lines = []
    if secure is not None:
        lines.append(f"[    1.000000] [_MApi_VDEC_EX_V2_IsTaskSecureMode] bSecureModeEnable = {secure}")
    lines.append(
        "[    1.000020] [Utopia][VDEC]: MApi_VDEC_EX_V2_Init "
        f"u8Idx:{stream} eSrcMode:2 CodecType:11 FB[9c00000,ac00000] "
        "ES[8c00000,800000] VPU[87c0000,300000] Setting:0x7800"
    )
    return lines


def get(index, token, timestamp="1.000040"):
    return f"[    {timestamp}] [_MApi_VDEC_EX_V2_GetNextDispFrame 20998] pts=100, u32Idx = {index} u32PriData= {token}"


def release(index, token, timestamp="1.000050"):
    return f"[    {timestamp}] [_MApi_VDEC_EX_V2_ReleaseFrame 16535] u32PriData u32Idx = {index} u32PriData= {token}"


def exit_lines(stream=0):
    return [
        f"[    1.000090] [Utopia][VDEC]: _MApi_VDEC_EX_V2_Exit  u8Idx:{stream}  exit",
        "[    1.000100] [Utopia][VDEC]: _MApi_VDEC_EX_V2_Exit  Exit Done  eRet:1",
    ]


class StockVdecTraceTests(unittest.TestCase):
    def summary(self, lines, ordinal=0):
        return parse_trace(lines).summary()["sessions"][ordinal]

    def test_acquisition_then_release_matches_in_order(self):
        result = self.summary(init(secure=0) + [get("0x50000", 7), release("0x50000", 7)] + exit_lines())
        self.assertEqual(result["matched_get_count"], 1)
        self.assertEqual(result["orphan_release_count"], 0)
        self.assertEqual(result["unmatched_get_count"], 0)
        self.assertEqual(result["secure_mode"], 0)

    def test_release_before_acquisition_is_orphan_not_a_match(self):
        result = self.summary(init() + [release("0x50000", 7), get("0x50000", 7)] + exit_lines())
        self.assertEqual(result["matched_get_count"], 0)
        self.assertEqual(result["orphan_release_count"], 1)
        self.assertEqual(result["unmatched_get_count"], 1)

    def test_double_release_is_distinguished_from_orphan(self):
        result = self.summary(init() + [get("0x50000", 7), release("0x50000", 7), release("0x50000", 7)] + exit_lines())
        self.assertEqual(result["matched_get_count"], 1)
        self.assertEqual(result["duplicate_release_count"], 1)
        self.assertEqual(result["orphan_release_count"], 0)

    def test_double_acquisition_before_release_is_detected(self):
        result = self.summary(init() + [get("0x50000", 7), get("0x50000", 7), release("0x50000", 7)] + exit_lines())
        self.assertEqual(result["duplicate_acquisition_count"], 1)
        self.assertEqual(result["matched_get_count"], 1)

    def test_token_reuse_after_release_is_valid(self):
        result = self.summary(init() + [get("0x50000", 7), release("0x50000", 7), get("0x50000", 7), release("0x50000", 7)] + exit_lines())
        self.assertEqual(result["matched_get_count"], 2)
        self.assertEqual(result["duplicate_acquisition_count"], 0)
        self.assertEqual(result["duplicate_release_count"], 0)

    def test_missing_security_does_not_inherit_from_previous_session(self):
        trace = parse_trace(init(secure=1) + exit_lines() + init() + exit_lines()).summary()
        self.assertEqual(len(trace["sessions"]), 2)
        self.assertEqual(trace["sessions"][0]["secure_mode"], 1)
        self.assertIsNone(trace["sessions"][1]["secure_mode"])

    def test_overlapping_sessions_make_unlabelled_frames_ambiguous(self):
        trace = parse_trace(init(0, secure=0) + init(1, secure=0) + [get("0x50000", 7)]).summary()
        self.assertEqual(trace["ambiguous_event_lines"], [5])
        self.assertEqual(trace["sessions"][0]["get_count"], 0)
        self.assertEqual(trace["sessions"][1]["get_count"], 0)
        self.assertEqual(trace["sessions"][0]["overlaps"], [2])

    def test_explicit_stream_routes_an_overlapping_frame(self):
        lines = init(0, secure=0) + init(1, secure=0)
        lines.append(
            "[    1.000040] [_MApi_VDEC_EX_V2_GetNextDispFrame 20998] "
            "u8StreamNum = 1 pts=100, u32Idx = 0x50000 u32PriData= 7"
        )
        trace = parse_trace(lines).summary()
        self.assertEqual(trace["ambiguous_event_lines"], [])
        self.assertEqual(trace["sessions"][0]["get_count"], 0)
        self.assertEqual(trace["sessions"][1]["get_count"], 1)

    def test_truncated_trace_retains_active_frame(self):
        result = self.summary(init() + [get("0x50000", 7)])
        self.assertEqual(result["unmatched_get_count"], 1)
        self.assertIsNone(result["exit_done_time"])

    def test_close_with_active_frame_reports_it(self):
        result = self.summary(init() + [get("0x50000", 7)] + exit_lines())
        self.assertEqual(result["unmatched_get_count"], 1)
        self.assertEqual(len(result["active_frames_at_end"]), 1)
        self.assertIsNotNone(result["exit_done_time"])

    def test_frame_after_close_is_not_assigned_to_a_closed_session(self):
        trace = parse_trace(init() + exit_lines() + [get("0x50000", 7)]).summary()
        self.assertEqual(trace["sessions"][0]["get_count"], 0)
        self.assertEqual(trace["post_close_event_lines"], [4])


if __name__ == "__main__":
    unittest.main()
