"""Offline coverage of the VidModes display and verification rules."""
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from accuracy.arekkusu.vidmodes.collector import BEAM, IRQ, decode
from accuracy.arekkusu.vidmodes.verify import ROOT, irq_disk_source


class VidModesTests(unittest.TestCase):
    def test_beampos(self):
        rows = [
            "TEST C02E:NTSC C02F@56 ACTIVE...  PASS  ",
            "TEST C02E:PAL  C02F@3  R BORD...  PASS  ",
            "TEST C02F:SEQUENCING...           PASS  ",
            "TEST C019:ALIGNMENTS...           FAIL  ",
            "                           HPOS ERR -1  ",
        ]
        self.assertEqual([(k, v) for k, v, _ in decode(rows, False)], [
            ("ntsc-active", "PASS"), ("pal-right", "PASS"),
            ("sequence", "PASS"), ("alignment", "FAIL")])

    def test_irq_row_and_flashing_failure(self):
        rows = [" C023:40,40", " C047:FF,00            PASS",
                "TESTING QTR IRQS...    PASS", "TESTING SEC IRQS...    FAIL`D@pq"]
        results = list(decode(rows, True))
        self.assertEqual([(k, v) for k, v, _ in results],
                         [("softswitches", "PASS"), ("qtr", "PASS"), ("sec", "FAIL")])
        self.assertEqual(results[-1][2]["detail"], "D@01")

    def test_partial_or_misplaced_verdict(self):
        self.assertEqual(list(decode(["TESTING SEC IRQS...    FAIL`D@p",
                                      "TESTING SCB IRQS...    PAS", "PASS"], True)), [])
        self.assertEqual(list(decode(["TEST C019:ALIGNMENTS... PASS"], False)), [])

    def test_profile_check_sets(self):
        for name, keys in [("irqtest", IRQ), ("beampos", BEAM), ("beampos-iie", ["alignment"])]:
            manifest = json.loads((ROOT / name / "manifest.json").read_bytes())
            self.assertEqual(set(manifest["checks"]), set(keys))

    def test_reconstruction_is_revision_specific(self):
        original = (ROOT / "src/IRQTEST.S").read_text()
        modified = irq_disk_source(original)
        self.assertIn("BMI fail2\t; fail 9@XX", modified)
        self.assertIn("LDA #$01\n\tJSR waitMG2", modified)
        with self.assertRaises(ValueError):
            irq_disk_source(modified)
