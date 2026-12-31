"""Device IDs and pre-1.1 compatibility for the debug protocol."""
import struct
import unittest
from unittest.mock import Mock, call

from gs2debug import (
    Client, DEVICE_ID_DISK_II, DEVICE_ID_ENSONIQ, DEVICE_ID_MOUSE,
    ProtocolError, STATE_GET, STATE_SET,
)
from gs2debug.types import E_INTERNAL


class DeviceStateTests(unittest.TestCase):
    def setUp(self):
        self.client = Client()
        self.client._handshaked = True
        self.client.request = Mock()
        self.unknown = ProtocolError(E_INTERNAL, "unknown device")

    def test_current_ids(self):
        self.assertEqual((DEVICE_ID_DISK_II, DEVICE_ID_MOUSE, DEVICE_ID_ENSONIQ), (9, 16, 21))
        for device in (9, 16, 21):
            self.client.state_get(device)
        self.assertEqual(self.client.request.call_args_list,
                         [call(STATE_GET, struct.pack("<I", i)) for i in (9, 16, 21)])

    def test_legacy_reads(self):
        for current, legacy in ((16, 17), (21, 22)):
            self.client.request.reset_mock()
            self.client.request.side_effect = [self.unknown, b"snapshot"]
            self.assertEqual(self.client.state_get(current), b"snapshot")
            self.assertEqual(self.client.request.call_args_list,
                             [call(STATE_GET, struct.pack("<I", i)) for i in (current, legacy)])

    def test_legacy_mouse_write(self):
        self.client.request.side_effect = [self.unknown, b""]
        self.client.state_set(16, b"motion")
        self.assertEqual(self.client.request.call_args_list,
                         [call(STATE_SET, struct.pack("<I", i) + b"motion") for i in (16, 17)])

    def test_no_retry_on_other_errors_or_devices(self):
        for device, error in ((16, TimeoutError()), (16, ProtocolError(E_INTERNAL, "unsupported op")),
                              (9, self.unknown), (21, self.unknown)):
            self.client.request.reset_mock()
            self.client.request.side_effect = error
            with self.assertRaises(type(error)):
                self.client.state_set(device, b"data")
            self.client.request.assert_called_once()
