"""Scanner request layout and strict state decoding."""
import struct
import unittest
from unittest.mock import Mock, call

from gs2debug import Client, GET_SCANNER, SET_SCANNER, ProtocolError, ScannerInfo


class ScannerTests(unittest.TestCase):
    def test_commands(self):
        c = Client()
        with self.assertRaises(RuntimeError):
            c.get_scanner()
        with self.assertRaises(RuntimeError):
            c.set_scanner(True)
        c._handshaked = True
        c.request = Mock(return_value=struct.pack("<III", 1, 1, 0))
        expected = ScannerInfo(True, True, False)
        self.assertEqual(c.get_scanner(), expected)
        self.assertEqual(c.set_scanner(True), expected)
        self.assertEqual(c.set_scanner(True, dimming=False), expected)
        self.assertEqual(c.request.call_args_list, [
            call(GET_SCANNER, b""), call(SET_SCANNER, struct.pack("<I", 1)),
            call(SET_SCANNER, struct.pack("<II", 1, 0))])

    def test_invalid(self):
        c = Client()
        c._handshaked = True
        for data in (bytes(8), bytes(13), struct.pack("<III", 1, 2, 0)):
            c.request = Mock(return_value=data)
            with self.assertRaises(ProtocolError):
                c.get_scanner()
        with self.assertRaises(TypeError):
            c.set_scanner(1)
        with self.assertRaises(TypeError):
            c.set_scanner(False, dimming="false")
