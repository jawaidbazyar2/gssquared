import runpy
from pathlib import Path
import unittest

decode = runpy.run_path(str(Path(__file__).with_name("run.py")))["decode"]


class CpuCyclesTest(unittest.TestCase):
    def setUp(self):
        page = bytearray([2]*256)
        page[0xdb] = 0
        self.data = page*5

    def test_failure_is_mode_specific(self):
        self.data[0x2ff] = 0x87
        results = dict(decode(self.data))
        self.assertEqual(results["mx10"], {"FF": 7})
        self.assertEqual(sum(map(len, results.values())), 1)

    def test_incomplete(self):
        self.data[0] = 0
        for data in (self.data, self.data[:-1]):
            with self.assertRaises(ValueError):
                list(decode(data))
