"""Isolated checks for guest result interpretation."""
from pathlib import Path
import runpy
import unittest
import zlib

HERE = Path(__file__).resolve().parent


def read(name):
    return runpy.run_path(str(HERE / (name+".py")))


class MemoryTest(unittest.TestCase):
    def test_truegs_quick_mode(self):
        decode = read("truegs-check")["decode"]
        rows = [""]*24
        rows[0] = "TrueGS :: krue :: 2021.07.29"
        rows[18] = "00      Tech Note #201         0000 0001"
        rows[19] = "01      SHR Linearization      0038 0000"
        rows[21] = "        Total                  0038 0001"
        rows[23] = "Running Quick Mode tests..."
        self.assertIsNone(decode(rows))
        rows[23] = "Result: Emulator detected."
        self.assertEqual(decode(rows), ((0, 1), (56, 0)))
        rows[21] = "        Total                  0038 0000"
        with self.assertRaises(ValueError):
            decode(rows)

    def test_audit(self):
        decode = read("a2audit")["decode"]
        rows = [""]*24
        rows[0] = "APPLE II AUDIT 1.07"
        rows[2:4] = ["MEMORY:128K", "APPLE IIE (ENHANCED)"]
        rows[5] = "LANGUAGE CARD TESTS SUCCEEDED"
        rows[8] = "LANGUAGE CARD TESTS FAILED"
        rows[9] = "AUXMEM TESTS NOT STARTED"
        rows[12] = "PRESS 'Y', 'N', SPACE, OR ESC"
        self.assertEqual(dict(decode(rows)), {"main-lc": True, "aux-lc": False})

    def test_inverse_ram(self):
        decode = read("plus-diag")["decode"]
        chars = bytearray(960)
        for row, label, start in ((2, "E", 4), (5, "D", 3), (8, "C", 3)):
            for n in range(start, 11):
                addr = row*40 + 4*n - 7
                name = label + str(n)
                chars[addr:addr+len(name)] = bytes(ord(s) | 128 for s in name)
        self.assertEqual(decode(chars), [])
        chars[205:207] = bytes([4, 51])
        self.assertEqual(decode(chars), ["D3"])
        chars[205] = 0
        with self.assertRaises(ValueError):
            decode(chars)

    def test_packet_transport(self):
        packet = read("mmuprobe")["packet"]
        raw = b"MMU1\x01\x00\x03\x00\x44\x00" + bytes(54)
        data = raw + zlib.crc32(raw).to_bytes(4, "little")
        self.assertEqual(packet(data+bytes(30), 3), data)
        for buf, rev in [(data, 1), (data[:-1], 3), (data[:-4]+bytes(4), 3)]:
            with self.assertRaises(ValueError):
                packet(buf, rev)

    def test_mmu_comparison(self):
        compare = read("compare_mmu")["compare"]
        a = dict(rom_revision=1, profiles=[dict(section="aux", observations=[3, 4])])
        b = dict(rom_revision=1, profiles=[dict(section="aux", observations=[1, 4])])
        self.assertEqual(compare(a, b), {"aux": dict(cases=2, different=1)})
        b["rom_revision"] = 3
        with self.assertRaises(ValueError):
            compare(a, b)

    def test_comprehensive(self):
        counts = read("full")["counts"]
        rows = [""]*24
        rows[0] = "TrueGS :: krue :: 2021.07.29"
        rows[18] = "00      Tech Note #201         0001 0000"
        rows[19] = "01      SHR Linearization      7FFF 0001"
        rows[21] = "        Total                  8000 0001"
        rows[23] = "Running Comprehensive Mode tests..."
        self.assertIsNone(counts(rows, 32768))
        rows[23] = "Result: Emulator detected."
        self.assertEqual(counts(rows, 32768), ((1, 0), (32767, 1)))
        with self.assertRaises(ValueError):
            counts(rows, 56)

    def test_rom_names(self):
        phase = read("plus-rom")["phase"]
        for name in ("APPLESOFT D0 ROM", "AUTOSTART MONITOR"):
            self.assertEqual(phase([" NOW TESTING "+name+".  "]), name)
        self.assertIsNone(phase(["MOTHERBOARD ROM TEST"]))
