"""Offline checks for stock compatibility collectors."""
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
sys.path.insert(0, str(HERE.parents[2] / "clients/python/src"))
from compatibility.floppy import collector, packages
from framework.model import validate


class FloppyTests(unittest.TestCase):
    def test_registration_without_media(self):
        specs = {}

        def accept(root, spec, collector_path):
            validate(spec)
            self.assertTrue((HERE.parent / collector_path).is_file())
            self.assertIn("private", spec["tags"])
            for item in spec["inputs"].values():
                self.assertFalse(item["writable"])
            specs[spec["id"]] = spec

        packages.register(None, Path("missing"), accept)
        self.assertEqual(len(specs), 29)
        self.assertEqual(sum(len(spec["checks"]) for spec in specs.values()), 7)
        self.assertEqual(specs["iwm-45"]["slot"], 6)
        self.assertEqual(specs["floppy-alienmind"]["slot"], 5)
        self.assertEqual(Path(specs["boot13-05"]["inputs"]["boot"]["path"]).name, "06.woz")
        self.assertEqual(Path(specs["boot13-05"]["inputs"]["second"]["path"]).name, "05.woz")

    def test_swap_stops_on_unmount_error(self):
        ctx, c = Mock(), Mock()
        c.unmount.return_value = 1
        with self.assertRaises(ValueError):
            collector.swap(ctx, c)
        c.mount.assert_not_called()
        c.tap_key.assert_not_called()

    def test_protection_rejection(self):
        from gs2debug.types import STOP_BP_EXEC
        ctx, c = Mock(), Mock()
        ctx.remaining.return_value = 90
        c.bp_set.side_effect = [1, 2]
        c.wait_stopped.return_value = Mock(reason=STOP_BP_EXEC, bp_id=2, pc=0x093F)
        with patch.object(collector.time, "sleep"):
            collector.protection(ctx, c, "flux")
        ctx.observe.assert_called_once_with("branch", "$093F")
        self.assertEqual([a.args[0] for a in ctx.unresolved.call_args_list], ["payload", "menu"])
        c.read_mem.assert_not_called()

    def test_benchmark_records_first_motor_stop_and_peak(self):
        ctx, c = Mock(), Mock()
        ctx.remaining.return_value = 90
        def state(cycles, motor, track):
            data = bytearray(60)
            data[0], data[5], data[28], data[38] = 1, motor, track * 4, 1
            data[20:28] = cycles.to_bytes(8, "little")
            return data
        c.state_get.side_effect = [state(2, 0, 0), state(4, 1, 25), state(6, 0, 11),
                                   state(8, 1, 7), state(24_000_100, 0, 1)]
        with patch.object(collector.time, "sleep"):
            collector.benchmark(ctx, c)
        ctx.event.assert_called_with("benchmark", first_off=6, peak_track=25, last_cycles=24_000_100)
        ctx.observe.assert_not_called()
