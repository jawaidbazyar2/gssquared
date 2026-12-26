"""Verify the private catalog and sample schedule without private media."""
import runpy
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

import capture
prepare = runpy.run_path(str(Path(__file__).with_name("run.py")))["prepare"]
from framework.model import discover


class CompatibilityTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        prepare(root, root)
        self.packages = discover(root)

    def test_catalog(self):
        _, irq = self.packages.pop("6502irq")
        self.assertEqual(irq["checks"]["count"]["expected"], 1)
        timed = {k for k, (_, s) in self.packages.items()
                 if s["completion"] == "Capture 8, 24 and 48 seconds after connection"}
        self.assertEqual(timed, {"truegs", "textfunk", "crazy-cycles", "crazy-cycles-2", "xmas-demo"} | {f"woz-{i:02}" for i in range(1, 46)})
        for name in timed:
            _, spec = self.packages[name]
            self.assertTrue(spec["capture_only"])
            expected = [2] if name.startswith("woz-") else [3, 5, 6] if name.startswith("crazy-") else [5, 6]
            self.assertEqual(spec["platforms"], expected)
            self.assertFalse(spec["inputs"]["boot"].get("writable", False))

    def test_private_catalog(self):
        for name, (_, spec) in self.packages.items():
            self.assertIn("private", spec["tags"], name)
        self.assertNotIn("truegs-full", self.packages)
        for name, disabled in (("finder", []), ("finder-control", ["System:FinderExtras:ReadOnly"])):
            spec = self.packages[name][1]
            self.assertFalse(spec["capture_only"])
            self.assertEqual(spec["checks"]["activity"]["expected"], "quiet")
            self.assertEqual(spec["disabled"], disabled)
            self.assertTrue(spec["inputs"]["boot"]["writable"])

    def test_host_fixture_matrix(self):
        specs = [s for _, s in self.packages.values() if s["suite"] == "p8host"]
        self.assertEqual(sum(len(s["platforms"]) for s in specs), 42)
        for spec in specs:
            self.assertEqual(set(spec["checks"]), {"scenario"})
            self.assertFalse(spec["inputs"]["boot"].get("writable", False))
        transition = self.packages["p8-transition"][1]
        self.assertEqual(set(transition["inputs"]), {"boot", "drivers", "source"})

    def test_samples(self):
        for name, platform, slot in [("woz-01", 2, 6), ("textfunk", 6, 5), ("crazy-cycles", 5, 6)]:
            ctx = MagicMock(platform=platform, manifest=self.packages[name][1],
                            inputs={"boot": "copy"}, build=Path("build"))
            client = ctx.emulator.return_value.__enter__.return_value
            client.get_status.return_value.platform_id = platform
            client.get_regs.return_value = bytes(40)
            with patch.dict(capture.os.environ), patch.object(capture, "time") as clock:
                clock.monotonic.side_effect = [0, 0, 8, 8, 24, 24, 48]
                capture.collect(ctx)
            self.assertIn(f"-ds{slot}d1=copy", ctx.emulator.call_args.args)
            self.assertEqual([c.args[0] for c in clock.sleep.call_args_list], [8, 16, 24])
            self.assertEqual([c.kwargs["name"] for c in ctx.event.call_args_list[1:]],
                             ["at-8s", "at-24s", "result"])
            self.assertEqual(ctx.screenshot.call_count, 2)
