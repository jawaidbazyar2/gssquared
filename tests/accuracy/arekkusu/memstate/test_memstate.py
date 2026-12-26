"""Offline checks for the MemState guest interface."""
import unittest
from types import SimpleNamespace

from run import decode, finished, lines


def matrix(gs):
    data = bytearray(1420 if gs else 706)
    for start in ([0, 704] if gs else [0]):
        for row in (0, 3, 12, 17):
            data[start + row * 32] = 128
    return data


class MemStateTests(unittest.TestCase):
    def test_language_card(self):
        data = matrix(False)
        data[-2:] = bytes([3, 15])
        self.assertEqual(decode(3, data)[:2], (True, True))
        data[-2] = 2
        self.assertEqual(decode(3, data)[:2], (False, True))
        data = matrix(True)
        data[-4:] = bytes([3, 15, 3, 15])
        self.assertEqual(decode(5, data)[:2], (True, False))

    def test_rombank(self):
        data = matrix(True)
        data[1408:] = bytes.fromhex("1122 3344 1122 3344 030f0307")
        self.assertTrue(decode(5, data)[2]["irq_match"])
        self.assertFalse(decode(6, data)[2]["irq_match"])
        data[1412:1414] = data[1410:1412]
        self.assertTrue(decode(6, data)[2]["irq_match"])
        self.assertFalse(decode(5, data)[2]["irq_match"])

    def test_partial_matrix(self):
        with self.assertRaises(ValueError):
            decode(3, matrix(False)[:-1])
        data = matrix(True)
        data[704] = 0
        with self.assertRaises(ValueError):
            decode(5, data)

    def test_terminal(self):
        for width in (40, 80):
            screen = bytearray(b" " * (24 * width))
            screen[:21] = b"ALTZP INTCX LCRO LCRW"
            video = SimpleNamespace(cols=width, chars=screen)
            screen[-5:-1] = b"PASS"
            self.assertIsNone(finished(lines(video), width))
            screen[-width] = ord("]")
            self.assertEqual(finished(lines(video), width), "PASS")
            screen[-5:-1] = bytes(c & 31 for c in b"FAIL")
            self.assertEqual(finished(lines(video), width), "FAIL")
            screen[:5] = b" " * 5
            with self.assertRaises(ValueError):
                finished(lines(video), width)
