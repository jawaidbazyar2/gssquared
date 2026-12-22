import runpy
import unittest
from pathlib import Path

matches = runpy.run_path(str(Path(__file__).with_name("run.py")))["matches"]


class MenuTests(unittest.TestCase):
    def test_requires_identity_and_both_entries(self):
        rows = [""] * 24
        rows[0] = "SYSTEM ID:06E003"
        rows[4] = "(2) MEMSTATE"
        self.assertFalse(matches(rows, "06E003"))
        rows[7] = "(5) INTC8ROM"
        self.assertTrue(matches(rows, "06E003"))
        self.assertFalse(matches(rows, "06E001"))
        rows[4] = ""
        self.assertFalse(matches(rows, "06E003"))
