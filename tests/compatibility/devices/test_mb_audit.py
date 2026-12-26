"""Terminal-screen classification for the private mb-audit runner."""
import runpy
import unittest
from pathlib import Path


outcome = runpy.run_path(str(Path(__file__).with_name("mb-audit.py")))["outcome"]


class AuditTests(unittest.TestCase):
    def test_intermediate(self):
        for row in ("Press CTRL+RESET (ESC to skip)", "Reset tests passed",
                    "Tone: A:123,B:456", "Test warning:", "All tests passed (total=$"):
            self.assertIsNone(outcome([row]))

    def test_terminal(self):
        self.assertIs(outcome(["All tests passed (total=$0123EF)"]), True)
        self.assertIs(outcome(["Slot #4 :Mockingboard failed test:6522"]), False)

    def test_conflict(self):
        with self.assertRaises(ValueError):
            outcome(["Mockingboard failed test:", "All tests passed (total=$001234)"])
