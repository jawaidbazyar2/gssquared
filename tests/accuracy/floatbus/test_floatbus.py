"""Replay dispatcher responses with no emulator or disk writes."""
from contextlib import nullcontext
import json
import os
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
sys.path.insert(0, str(HERE.parents[2] / "clients/python/src"))
from accuracy.floatbus.collector import ENTRY, PR, run
from gs2debug.types import STOP_BP_EXEC


class FloatBusTests(unittest.TestCase):
    def replay(self, platform, sanity=255, mismatch=False, summary=None, bad_mode=False, timeout=False):
        gs = platform in (5, 6)
        test_id = {1: "floatbus-iiplus", 3: "floatbus-iie"}.get(platform, "floatbus")
        manifest = json.loads((HERE / test_id / "manifest.json").read_text())
        ctx = Mock(platform=platform, build=HERE, inputs={"boot": "copy.po"}, data={})
        ctx.remaining.return_value = 30
        ctx.wait_for.side_effect = lambda f, *args, **kw: self.assertTrue(f())
        client = Mock()
        client.get_status.return_value.platform_id = platform
        ctx.emulator.return_value = nullcontext(client)
        client.bp_set.return_value = 2
        client.wait_stopped.return_value = SimpleNamespace(reason=STOP_BP_EXEC, bp_id=2, pc=PR)
        if timeout:
            client.wait_stopped.side_effect = TimeoutError
        data = [ENTRY, bytes(4), bytes.fromhex({1: "eaeaea", 3: "06e000", 5: "06e001", 6: "06e003"}[platform])]
        for mode in range(1, 12 if gs else 10):
            if mode in (1, 2, 3, 4, 10, 11):
                data.append(bytes([128, mode, sanity, 0]))
            data.extend([bytes([0, mode, 0, 0]), bytes([64, mode, 0, 0]),
                         bytes([1, 99 if bad_mode else mode, 3 if mismatch and mode == 1 else 0, 10])])
        client.read_mem.side_effect = data
        text = summary or ("INSPECT SNAPSHOT FAILURES VISUALLY..." if mismatch else "ALL SPOTCHECKS PASSED")
        terminal = SimpleNamespace(cols=40, chars=(text.ljust(40)+"]").encode())
        if platform in (1, 3):
            banner = b"6502  APPLE ][+" if platform == 1 else b"65C02 Apple //e Enhanced"
            client.video_text.side_effect = [SimpleNamespace(cols=40, chars=banner), terminal]
        else:
            client.video_text.return_value = terminal
        with patch.dict(os.environ):
            run(ctx)
        result = {c.args[0]: c for c in ctx.observe.call_args_list}
        self.assertEqual(set(result), set(manifest["checks"]))
        return result

    def test_ii_plus(self):
        result = self.replay(1)
        self.assertEqual(len(result), 10)
        self.assertTrue(all(call.args[1] == "PASS" for call in result.values()))

    def test_dispatch_timeout_reports_guest_error(self):
        with self.assertRaisesRegex(TimeoutError, "phase 0 mode 0: WRITE PROTECTED"):
            self.replay(1, summary="WRITE PROTECTED", timeout=True)

    def test_sanity_failure_does_not_count_as_spot_failure(self):
        result = self.replay(3, sanity=0)
        self.assertEqual(result["sanity"].args[1], "FAIL")
        self.assertEqual(result["sanity"].kwargs["probe"], "C058")
        self.assertEqual(result["hgr"].args[1], "PASS")

    def test_capture_first_failed_spot(self):
        result = self.replay(5, mismatch=True)
        self.assertEqual(result["hgr"].args[1], "FAIL")
        self.assertEqual(result["hgr"].kwargs, {"index": 3, "got": 10})
        self.assertEqual(result["shr-dp"].args[1], "PASS")

    def test_inconsistent_terminal(self):
        with self.assertRaisesRegex(ValueError, "final message"):
            self.replay(6, mismatch=True, summary="ALL SPOTCHECKS PASSED")

    def test_mode_out_of_order(self):
        with self.assertRaisesRegex(ValueError, "expected phase"):
            self.replay(3, bad_mode=True)
