"""Exercise the IRQ collector with a synthetic loaded binary and monitor."""
import hashlib
import os
from pathlib import Path
import runpy
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import MagicMock, patch

ROOT = Path(__file__).resolve().parents[2]
collect = runpy.run_path(str(Path(__file__).with_name("irq.py")))["collect"]


class IRQTest(unittest.TestCase):
    def attempt(self, count, bad=False):
        ctx = MagicMock(platform=3, build=Path("."), inputs={"boot": "boot.po"})
        ctx.remaining.return_value = 10
        c = ctx.emulator.return_value.__enter__.return_value
        c.get_status.return_value.platform_id = 3
        c.video_text.return_value = SimpleNamespace(chars=b" " * 960, cols=40)
        code = bytes.fromhex("78584c69ff0000")
        c.read_mem.side_effect = [b"" if bad else code, count.to_bytes(2, "little")]
        c.bp_set.return_value = 1
        mb = "MBTEST", len(code), hashlib.sha256(code).hexdigest()
        with patch.dict(os.environ), patch.dict(collect.__globals__, MB=mb), patch.object(
                sys, "path", [str(ROOT / "tests"), str(ROOT / "clients/python/src"), *sys.path]):
            from gs2debug.types import STOP_BP_EXEC
            c.wait_stopped.return_value = SimpleNamespace(reason=STOP_BP_EXEC, bp_id=1, pc=0x802)
            collect(ctx)
        return ctx.observe.call_args.args

    def test_zero_single_and_repeated_irq(self):
        for count in (0, 1, 256):
            self.assertEqual(self.attempt(count), ("count", count))

    def test_mismatched_binary(self):
        with self.assertRaisesRegex(ValueError, "unexpected MBTEST"):
            self.attempt(1, bad=True)
