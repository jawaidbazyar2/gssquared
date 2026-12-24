"""VIDSYNC controls, capture coverage and timing calculations without a guest."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from accuracy.arekkusu.vidmodes.vidsync.run import label, measure, plan, selected


class VidSyncTests(unittest.TestCase):
    def test_ii_plus_vapor_sweep(self):
        steps = list(plan(1))
        self.assertEqual("".join(key for key, _, _ in steps), "\x15\x08\x08\x15MMMMM")
        self.assertEqual([state for _, state, retain in steps if retain], [
            (60, 0, mode, phase) for mode, phase in
            [(0, 0), (0, 1), (0, -1), (1, 0), (2, 0), (3, 0), (4, 0), (0, 0)]
        ])

    def test_profile_coverage(self):
        for platform in (3, 5, 6):
            gs = platform != 3
            methods = (1, 2, 3, 4) if gs else (0, 1)
            modes = set(range(18 if gs else 12)) - {5}
            expected = {(hz, method, mode, phase)
                        for hz in ((60, 50) if gs else (60,))
                        for method in methods for mode in modes
                        for phase in ((-1, 0, 1) if mode == 0 else (0,))}
            states = [state for _, state, retain in plan(platform) if retain]
            self.assertEqual(states[0], states[-1])
            self.assertEqual(set(states[:-1]), expected)
            self.assertEqual(len(set(map(label, states[:-1]))), len(expected))
            self.assertEqual(len(states), 153 if gs else 27)

    def test_selection_requires_guest_screen_and_arguments(self):
        rows = [""] * 24
        rows[20] = "   (V) SCBIRQ PHASE  -1  (ARROWS)"
        rows[21] = "   (H) 50 HZ"
        rows[23] = "   (M) HGR  B&W SLANTED STRIPES  C050"
        state = (50, 3, 0, -1)
        self.assertTrue(selected(state, bytes([0, 3]), rows))
        self.assertFalse(selected(state, bytes([0, 4]), rows))
        self.assertFalse(selected((60, 3, 0, -1), bytes([0, 3]), rows))
        self.assertFalse(selected((50, 3, 0, 0), bytes([0, 3]), rows))
        self.assertFalse(selected((50, 3, 13, -1), bytes([13, 3]), rows))

    def test_variation_is_evidence(self):
        samples = [SimpleNamespace(h=h, v=6, c14m=t)
                   for h, t in ((0, 100), (0, 239044), (1, 478002))]
        result = measure(samples)
        self.assertEqual(result["intervals"], [238944, 238958])
        self.assertEqual(result["spread"], 14)
        self.assertEqual(result["positions"], 2)
        with self.assertRaises(ValueError):
            measure(samples[::-1])
        samples[1].h = None
        with self.assertRaises(ValueError):
            measure(samples)
