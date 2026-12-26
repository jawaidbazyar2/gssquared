"""Offline checks with the final historical capture, 20261218-01."""
import json
import sys
import unittest
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.append(str(HERE.parents[1]))
from framework.model import score, summarize
from iwm import decode
from run import protect


class IWMTests(unittest.TestCase):
    def setUp(self):
        self.manifest = json.loads((HERE / "manifest.json").read_text())
        self.data = (HERE / "fixtures/results.bin").read_bytes()
        self.tables = (HERE / "fixtures/tables.bin").read_bytes()
        self.screen = (HERE / "fixtures/complete.txt").read_text()

    def test_final_capture(self):
        case = dict(observations=decode(self.manifest, self.data, self.tables, self.screen))
        score(self.manifest, case)
        self.assertEqual(summarize([case])["passed"], 61)
        self.assertEqual({c["id"] for c in case["checks"] if c["verdict"] == "FAIL"},
                         {f"iwmtest.status-08.{i}" for i in range(3, 7)} |
                         {"iwmtest.status-0d.1", "iwmtest.status-0f.1"})

    def test_screen_disagreement(self):
        for row, column, wrong in [(10, 19, "X"), (11, 19, "D"), (13, 59, "E")]:
            lines = self.screen.splitlines()
            lines[row] = lines[row][:column] + wrong + lines[row][column+1:]
            with self.assertRaisesRegex(ValueError, "screen"):
                decode(self.manifest, self.data, self.tables, "\n".join(lines))

    def test_truncated_and_incompatible_inputs(self):
        for values in [(self.data[:-1], self.tables, self.screen),
                       (self.data, self.tables[:-1], self.screen),
                       (self.data, self.tables, "Test Results:")]:
            with self.assertRaises(ValueError):
                decode(self.manifest, *values)
        self.manifest["checks"]["status-00.1"]["range"] = [0, 255]
        with self.assertRaisesRegex(ValueError, "manifest"):
            decode(self.manifest, self.data, self.tables, self.screen)

    def test_media_roles(self):
        self.assertTrue(self.manifest["inputs"]["boot"]["writable"])
        original = (HERE.parents[2] / "assets/floppyimages/blank-35-prodos.woz").read_bytes()
        protected = protect(original)
        self.assertEqual(original[22], 0)
        self.assertEqual(protected[22], 1)
        self.assertEqual(int.from_bytes(protected[8:12], "little"), zlib.crc32(protected[12:]))
        self.assertEqual(protected[23:], original[23:])


if __name__ == "__main__":
    unittest.main()
