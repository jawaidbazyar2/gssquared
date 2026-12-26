import json
import runpy
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "clients/python/src"))
from gs2debug import ProtocolError
from gs2debug.types import E_BAD_LENGTH, E_INTERNAL

runner = runpy.run_path(str(Path(__file__).with_name("run.py")))


class LoadTests(unittest.TestCase):
    def exercise(self, platform):
        ctx, client = Mock(), Mock()
        ctx.platform = platform
        client.load_mem.side_effect = [
            4096, 256, 96, 0, 128, ProtocolError(E_INTERNAL), ProtocolError(E_INTERNAL),
            0, ProtocolError(E_BAD_LENGTH), ProtocolError(E_BAD_LENGTH),
            ProtocolError(E_BAD_LENGTH), ProtocolError(E_BAD_LENGTH)]
        client.read_mem.return_value = b"incorrect"
        with tempfile.TemporaryDirectory() as tmp:
            ctx.work = Path(tmp)
            runner["exercise"](ctx, client)
        calls = ctx.observe.call_args_list
        checks = json.loads(Path(__file__).with_name("manifest.json").read_text())["checks"]
        self.assertCountEqual([c.args[0] for c in calls], list(checks))
        return dict(c.args for c in calls)

    def test_wrong_readback_and_error_codes(self):
        actual = self.exercise(3)
        for key in ("whole", "slice", "eof", "raw", "missing", "directory"):
            self.assertFalse(actual[key], key)
        for key in ("empty", "raw-range", "main-range", "offset", "megaii", "doc"):
            self.assertTrue(actual[key], key)

    def test_iigs_must_support_device_domains(self):
        actual = self.exercise(5)
        self.assertFalse(actual["megaii"])
        self.assertFalse(actual["doc"])
