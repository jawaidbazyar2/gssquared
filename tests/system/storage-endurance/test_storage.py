from pathlib import Path
import runpy
import unittest
from unittest.mock import MagicMock
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "clients/python/src"))
runner = runpy.run_path(str(Path(__file__).with_name("run.py")))


class StorageTests(unittest.TestCase):
    def test_all_patterns_distinct(self):
        blocks = runner["BLOCKS"]
        self.assertEqual(max(blocks), runner["storage"]["SIZE"] // 512 - 1)
        values = {runner["pattern"](i, b) for i in range(1, 5) for b in blocks}
        self.assertEqual(len(values), 24)
        self.assertEqual({len(v) for v in values}, {512})

    def test_driver_uses_both_block_bytes(self):
        client = MagicMock()
        client.read_mem.return_value = bytes(2)
        for block in (255, 256, 2047):
            self.assertTrue(runner["storage"]["driver"](MagicMock(), client, 1, bytes(512), block))
            args = client.write_mem.call_args.args
            self.assertEqual(args[1], 0x42)
            self.assertEqual(args[2], bytes.fromhex("01700020") + block.to_bytes(2, "little"))
