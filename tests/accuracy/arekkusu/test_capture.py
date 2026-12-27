"""An incomplete table must not be archived as a completed observation."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from accuracy.arekkusu.capture import validate


class CaptureTests(unittest.TestCase):
    def test_switches(self):
        rows = ["READING SOFTSWITCHES...", ""]
        rows += [f"C0{i//2}{'XY'[i%2]} " + "00FF" * 8 for i in range(18)]
        rows += ["]", "", "", ""]
        rows = [row.ljust(40) for row in rows]
        # A constant read leaves the second byte blank.
        rows[2] = rows[2][:5] + "31  " + rows[2][9:]
        for platform in (1, 3):
            validate("switches", rows, platform)
        rows[19] = rows[19][:33].ljust(40)
        for platform in (1, 3):
            with self.assertRaises(ValueError):
                validate("switches", rows, platform)

    def test_slot_tables(self):
        for name, modes, header in [
                ("intc8rom", ["SLOT", "INT3", "INTX"], "C800"),
                ("slotrom", ["SLOT", "INTX", "BANK"], "C800(CFFF)")]:
            rows = [header.ljust(40) * 2]
            for mode in modes:
                rows += [((mode if i == 1 else f"   {i}") + "A" * 36) * 2 for i in range(1, 8)]
            rows += [" " * 80, "]".ljust(80)]
            validate(name, rows, 6)
            rows[21] = rows[21][:40].ljust(80)
            with self.assertRaises(ValueError):
                validate(name, rows, 6)

    def test_expansion_disable(self):
        rows = ["CFFF"] + [("SLOT" if i == 1 else f"   {i}") + "0"*36 for i in range(1, 8)]
        rows += [" INT" + "0"*36, "", "]"] + [""] * 13
        rows = [row.ljust(40) for row in rows]
        validate("clrrom", rows, 3)
        with self.assertRaises(ValueError):
            validate("clrrom", rows, 5)
        rows[10] = " " * 40
        with self.assertRaises(ValueError):
            validate("clrrom", rows, 3)
