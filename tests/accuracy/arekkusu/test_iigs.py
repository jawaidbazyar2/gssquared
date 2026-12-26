"""Offline fixtures for the IIgs programs on Arekkusu's MemState disk."""
import unittest

from bankmap import run as bankmap
from mustbe0 import run as mustbe0
from shadow import run as shadow


class RegisterTests(unittest.TestCase):
    def test_screen_and_bytes_must_agree(self):
        rows = ["RESERVED BITS", "", ""] + [
            f"C0{x:02X}:00 00 00 PASS" for x in mustbe0.REGISTERS]
        data = bytearray(48)
        data[16] = data[22] = 255
        result = mustbe0.decode(rows, data)
        self.assertEqual(len(result), 12)
        self.assertTrue(all(v[0] for v in result.values()))
        data[37] = 63
        with self.assertRaises(ValueError):
            mustbe0.decode(rows, data)
        rows[8] = rows[8].replace("PASS", "FAIL")
        self.assertFalse(mustbe0.decode(rows, data)["c031"][0])
        data[16] = 0
        rows[3] = rows[3].replace("PASS", "FAIL")
        self.assertFalse(mustbe0.decode(rows, data)["c021"][0])


class ShadowTests(unittest.TestCase):
    def test_failure_in_each_section(self):
        rows = [""] * 24
        rows[0], rows[11], rows[22] = "C035", "C029", " " * 74 + "PASS"
        data = bytearray(1316)
        data[1024:1264] = bytes([1, 2]) * 120
        data[1312:] = bytes.fromhex("0e e0 0e e1")
        self.assertFalse(any(shadow.decode(rows, data).values()))
        with self.assertRaises(ValueError):
            shadow.decode(rows, data[:-1])
        rows[22] = " " * 74 + "FAIL"
        for name, offset in (("matrix", 1023), ("banks", 1264), ("linear", 1311), ("iolc", 1315)):
            modified = data.copy()
            modified[offset] ^= 128
            result = shadow.decode(rows, modified)
            self.assertEqual([k for k, v in result.items() if v], [name])


class BankMapTests(unittest.TestCase):
    def test_dispatch_and_romdisk_bounds(self):
        rows = [""] * 24
        rows[20], rows[21] = "    ROM 3", "    PASS   8320 KB RAM"
        data = bytearray(768)
        data[0xe1] = data[0x2e1] = 0x5c
        data[0xf0] = 0x92
        data[0xf7] = 3
        self.assertFalse(bankmap.decode(rows, data, 3)["failed_banks"])
        data[0xf8] = 3
        data[0xe1] = data[0x2e1] = 0
        with self.assertRaises(ValueError):
            bankmap.decode(rows, data, 3)
        rows[21] = rows[21].replace("PASS", "FAIL")
        self.assertEqual(bankmap.decode(rows, data, 3)["failed_banks"], [0xe1, 0xf8])
