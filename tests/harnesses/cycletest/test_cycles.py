"""Check the summary contract without requiring a native build."""
import runpy
import unittest
from pathlib import Path
from unittest.mock import Mock, call

collect = runpy.run_path(str(Path(__file__).with_name("run.py")))["collect"]
FAILURE = "ADC # 16  [3] 0 00 10 1000: ADC  #$00 FAILED [2, should be 3]"


class CycleTests(unittest.TestCase):
    def test_one_result_per_cpu(self):
        ctx = Mock()
        ctx.native.side_effect = [(0, "Failed tests: 0\n"), (1, FAILURE + "\r\nFailed tests: 1\r\n"),
                                  (0, "Failed tests: 0\n")]
        collect(ctx)
        self.assertEqual(ctx.native.call_args_list, [
            call("cycletest", "6502"), call("cycletest", "65c02"), call("cycletest816")])
        self.assertEqual(ctx.observe.call_args_list, [
            call("6502", 0, mismatches=[]), call("65c02", 1, mismatches=[FAILURE]),
            call("65816", 0, mismatches=[])])

    def test_contradictory_or_missing_output(self):
        for code, output in [(0, ""), (1, "Failed tests: 0"), (1, "Failed tests: 1"),
                             (0, "Failed tests: 0\nFailed tests: 0"),
                             (0, FAILURE + "\nFailed tests: 1"),
                             (0, FAILURE + "\nFailed tests: 0")]:
            ctx = Mock()
            ctx.native.return_value = (code, output)
            with self.subTest(output=output), self.assertRaises(ValueError):
                collect(ctx)
            ctx.observe.assert_not_called()
