"""Exercise the ROM verdict parser without any firmware."""
from pathlib import Path
import runpy
import unittest

decode = runpy.run_path(str(Path(__file__).with_name("run.py")))["decode"]


def screen(message):
    return bytes(ord(c) | 128 for c in message.center(40).ljust(960))


class DiagnosticTest(unittest.TestCase):
    def test_machine_specific(self):
        self.assertEqual(decode(3, screen("System OK")), (True, "System OK"))
        self.assertIsNone(decode(5, screen("System OK")))
        for platform in (5, 6):
            self.assertEqual(decode(platform, screen("System Good")), (True, "System Good"))
            self.assertIsNone(decode(platform, screen("System Bad: 0301")))
            message = "System Bad: 03011500"
            self.assertEqual(decode(platform, screen(message)), (False, message))

    def test_failure(self):
        self.assertEqual(decode(3, screen("ROM:E8")), (False, "ROM:E8"))

    def test_nonterminal(self):
        for message in ("", "System", "System OK?", "Boot System Good"):
            self.assertIsNone(decode(3, screen(message)))
            self.assertIsNone(decode(5, screen(message)))
        with self.assertRaises(ValueError):
            decode(3, b"System OK")
