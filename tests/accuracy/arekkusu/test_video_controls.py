"""Coverage for the controls on the unmodified VidModes release disk."""
import sys
import unittest
from itertools import product
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from accuracy.arekkusu.vidmodes.visual import language, language_plan


class VideoControls(unittest.TestCase):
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
