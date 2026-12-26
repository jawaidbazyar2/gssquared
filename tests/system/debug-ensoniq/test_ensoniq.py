import runpy
import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, call

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "clients/python/src"))
from gs2debug import ProtocolError

runner = runpy.run_path(str(Path(__file__).with_name("run.py")))


class EnsoniqTests(unittest.TestCase):
    def test_client_failure_does_not_hide_snapshot(self):
        ctx, client = Mock(), Mock()
        client.state_get.side_effect = [ProtocolError(6, "unknown device"), bytes([1]) + bytes(783)]
        runner["check_device"](ctx, client)
        self.assertEqual(ctx.observe.call_args_list[0].args, ("client", False))
        ctx.observe.assert_has_calls([call("size", 784), call("version", 1)])
        ctx.event.assert_called_once_with("ensoniq", oscillators=0, output_rate_hz=0)

    def test_short_reply_has_no_version(self):
        ctx = Mock()
        runner["snapshot"](ctx, b"\x01")
        ctx.observe.assert_called_once_with("size", 1)
        ctx.unresolved.assert_called_once()
        ctx.event.assert_not_called()

    def test_unknown_version_does_not_decode_fields(self):
        ctx = Mock()
        runner["snapshot"](ctx, bytes([2]) + bytes(783))
        ctx.observe.assert_any_call("version", 2)
        ctx.event.assert_not_called()
