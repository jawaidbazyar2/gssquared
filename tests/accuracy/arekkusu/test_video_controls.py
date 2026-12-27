"""Coverage for the controls on the unmodified VidModes release disk."""
import sys
import unittest
from itertools import product
from pathlib import Path
from unittest.mock import Mock, call

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from accuracy.arekkusu.vidmodes.live import capture_scanner, resume_scanout
from accuracy.arekkusu.vidmodes.visual import language, language_plan


class VideoControls(unittest.TestCase):
    def test_live_capture_waits_for_three_frames_after_breakpoints(self):
        ctx, client = Mock(), Mock()
        start = 0xfffffff0
        client.get_regs.side_effect = [
            (start + delta).to_bytes(8, "little") + bytes(32)
            for delta in (0, 51089, 51090)
        ]

        def wait(ready, description, interval):
            self.assertFalse(ready())
            self.assertTrue(ready())

        ctx.wait_for.side_effect = wait
        resume_scanout(ctx, client, [3, 7])
        self.assertEqual(client.method_calls, [
            call.bp_clear(3), call.bp_clear(7), call.get_regs(),
            call.continue_(), call.get_regs(), call.get_regs(),
        ])

    def test_scanner_restores_state_after_capture_error(self):
        ctx, client = Mock(), Mock()
        client.get_scanner.return_value = Mock(enabled=False, dimming=True)
        ctx.screenshot.side_effect = RuntimeError("capture failed")
        with self.assertRaisesRegex(RuntimeError, "capture failed"):
            capture_scanner(ctx, client, "result")
        ctx.screenshot.assert_called_once_with("scanner-result")
        self.assertEqual(client.set_scanner.call_args_list, [
            call(True, dimming=False), call(False, dimming=True),
        ])

    def test_language_display(self):
        rows = [""] * 16 + ["(L)ang: 0 English (USA)     (P)rimary: 1", "(H) Hz: 60"]
        self.assertEqual(language(rows), (0, 1, 60))
        rows[16] = "(L)ANG: 7 SWEDISH           (P)RIMARY: 0"
        rows[17] = "(H) HZ: 50"
        self.assertEqual(language(rows), (7, 0, 50))
        rows[17] = ""
        with self.assertRaises(ValueError):
            language(rows)

    def test_language_controls(self):
        states = set(product(range(8), range(2), (50, 60)))
        for initial in states:
            steps = list(language_plan(initial))
            self.assertEqual(steps[0], ("", initial))
            self.assertEqual(steps[-1], ("H", initial))
            self.assertEqual(set(state for _, state in steps), states)
            for (_, prev), (key, cur) in zip(steps, steps[1:]):
                self.assertEqual([i for i in range(3) if prev[i] != cur[i]], ["LPH".index(key)])
