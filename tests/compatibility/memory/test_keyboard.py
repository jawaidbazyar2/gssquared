"""Check keyboard coverage and prevent accidental duplicate grid cells."""
from pathlib import Path
import runpy
import unittest


class KeyboardTest(unittest.TestCase):
    def test_ii_plus(self):
        test = runpy.run_path(str(Path(__file__).with_name("plus-keyboard.py")))
        chart = bytearray([160]*960)
        chart[300:363] = bytes(range(161,224))
        chart[700:723] = bytes(n for n in range(1,27) if n not in (8,13,21))
        self.assertEqual(len(test["grid"](chart)), 86)
        chart[300] = chart[301]
        with self.assertRaises(ValueError):
            test["grid"](chart)

    def test_iigs(self):
        test = runpy.run_path(str(Path(__file__).with_name("gs-keyboard.py")))
        keys, cells = [], []
        for y, codes, columns in test["ROWS"].values():
            for key, x in zip(codes, columns, strict=True):
                keys.append(key)
                cells.append(test["offset"](y, x))
        self.assertEqual(sorted(keys), [*range(4,50), *range(51,57), *range(79,83)])
        self.assertEqual(len(set(cells)), 56)
        self.assertEqual(test["offset"](86,4), 0x192c)

    def test_guest_startup_failure(self):
        import os
        import sys
        from types import SimpleNamespace
        from unittest.mock import MagicMock, patch

        root = Path(__file__).resolve().parents[3]
        runner = runpy.run_path(str(Path(__file__).with_name("gs-keyboard.py")))
        ctx = MagicMock(platform=6, build=root, inputs={"boot": "diagnostic.po"})
        c = ctx.emulator.return_value.__enter__.return_value
        c.get_status.return_value.platform_id = 6
        labels = ("then press RETURN", "Keyboard/ Mouse Tests", "ADB Keyboard Test",
                  "1   ADB Keyboard Test", "ADB Keyboard Test Failed   Press SPACE to continue")
        c.video_text.side_effect = [SimpleNamespace(chars=x.ljust(1920).encode(), cols=80)
                                    for x in labels]
        ctx.wait_for.side_effect = lambda f, *args, **kw: f()
        with patch.dict(os.environ), patch("time.sleep"), patch.object(
                sys, "path", [str(root / "tests"), str(root / "clients/python/src"), *sys.path]):
            runner["collect"](ctx)
        ctx.observe.assert_called_once_with("startup", False, message="ADB Keyboard Test Failed")
        self.assertEqual(ctx.unresolved.call_count, 6)
        self.assertTrue(all(call.args[1] == "SKIP" for call in ctx.unresolved.call_args_list))
