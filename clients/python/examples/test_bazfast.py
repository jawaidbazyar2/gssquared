#!/usr/bin/env python3
"""Run a disposable IIgs and test BazFast through real 65816 bus writes.

From the repo root: python3 clients/python/examples/test_bazfast.py build/GSSquared
"""
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from gs2debug import Client, MEDIA_OK, MEM_MAIN, REG_DB, REG_E, REG_P, REG_PB, REG_PC


def send(c, data, words=True):
    # 8-bit STZ RESET, then LDA immediate / STA FIFO pairs, then STZ EXECUTE.
    code = bytearray.fromhex("9c f0 c0")
    instructions = 1
    if words:
        assert len(data) % 2 == 0
        code += bytes.fromhex("c2 20")  # REP #$20
        instructions += 1
    width = 2 if words else 1
    for i in range(0, len(data), width):
        code += b"\xa9" + data[i:i+width] + bytes([0x8d, 0xf6 if words else 0xf1, 0xc0])
        instructions += 2
    code += bytes.fromhex("e2 20 9c f2 c0")
    # Capture the three result bytes with real 65816 loads.
    code += bytes.fromhex("ad f3 c0 8f 00 11 02 c2 20 ad f4 c0 8f 01 11 02")
    instructions += 5
    c.write_mem(MEM_MAIN, 0x21000, code)
    c.set_regs(REG_PC | REG_PB | REG_DB | REG_E | REG_P,
               pb=2, pc=0x1000, db=0, e=0, p=0x34)
    c.step_into(instructions + 2)
    c.wait_stopped()
    pc = int.from_bytes(c.get_regs()[16:18], "little")
    assert pc == 0x1000 + len(code), hex(pc)
    return struct.unpack("<BH", c.read_mem(MEM_MAIN, 0x21100, 3))


def status(c, unit, code):
    c.write_mem(MEM_MAIN, 0x800, struct.pack("<BI", 0x40, 0x22000))
    c.write_mem(MEM_MAIN, 0x22000, struct.pack("<BBIB", 3, unit, 0x22100, code))
    err, size = send(c, bytes([2, 0, 8, 10]), words=False)
    assert err == 0 and size, (err, size)
    return c.read_mem(MEM_MAIN, 0x22100, size)


def exercise(c, disk, source):
    # The socket starts before the IIgs firmware configures the slots.
    # Wait until the card ROM is visible before taking over the CPU.
    for _ in range(200):
        if c.read_mem(MEM_MAIN, 0xc700, 8) == bytes.fromhex("a2 20 a9 00 a2 03 a9 00"):
            break
        time.sleep(.05)
    else:
        raise TimeoutError("slot 7 ROM did not become visible")
    c.pause()
    c.wait_stopped()
    dib = status(c, 1, 3)
    assert len(dib) == 26 and dib[6:14] == b"BAZFAST3", dib
    assert int.from_bytes(dib[24:], "little") >= 0x301
    address = 0x38000
    size = 0x10200  # cross both a bank and the 64 KiB host staging boundary

    def packet(cmd=1, unit=1, addr=address, block=7, count=size):
        return struct.pack("<BBHIII", 3, cmd, unit, addr, block, count)

    assert send(c, packet()) == (0, 129)
    for i in range(0, size, 0x8000):
        n = min(size - i, 0x8000)
        assert c.read_mem(MEM_MAIN, address+i, n) == source[3584+i:3584+i+n]
    assert send(c, packet(2, block=500), words=False) == (0, 129)
    assert disk.read_bytes()[500*512:629*512] == source[3584:3584+size]
    before = disk.read_bytes()
    assert send(c, packet(2, block=2047)) == (0x2d, 0)
    assert send(c, packet(2, count=513)) == (0x2c, 0)
    assert send(c, packet(2, addr=0xffff00)) == (0x22, 0)
    assert send(c, packet(2, unit=257)) == (0x28, 0)
    assert send(c, packet(2, unit=32)) == (0x2f, 0)
    assert send(c, packet(2)[:-2]) == (0x22, 0)
    assert send(c, packet(2) + b'xx') == (0x22, 0)
    assert send(c, packet(4)) == (0x20, 0)
    assert send(c, packet(block=2047, count=512)) == (0, 1)
    assert disk.read_bytes() == before

    # Attach another unit to the same icon. Pending changes must prevent
    # writes until acknowledged, and ejecting unit 2 removes both units.
    sibling = disk.with_name("second.po")
    sibling.write_bytes(source)
    assert c.mount(7, 0, str(sibling)) == MEDIA_OK
    assert send(c, packet(2, unit=2)) == (0x2e, 0)
    assert sibling.read_bytes() == source
    assert status(c, 2, 0)[0] & 0x11 == 0x11
    assert send(c, packet(unit=2)) == (0, 129)
    c.write_mem(MEM_MAIN, 0x800, struct.pack("<BI", 0x44, 0x22000))
    c.write_mem(MEM_MAIN, 0x22000, struct.pack("<BBIB", 3, 2, 0x22100, 4))
    assert send(c, bytes([2, 0, 8, 10]), words=False) == (0, 0)
    for unit in (1, 2):
        assert status(c, unit, 0)[0] & 0x11 == 1
        assert status(c, unit, 0)[0] & 0x11 == 0
        assert send(c, packet(unit=unit)) == (0x2f, 0)


def main(binary):
    with tempfile.TemporaryDirectory() as tmp:
        disk = Path(tmp) / "scratch.po"
        source = bytes(i % 251 for i in range(1024 * 1024))
        disk.write_bytes(source)
        sock = Path(tmp) / "test.sock"
        proc = subprocess.Popen([binary, "-p", "5", f"-ds7d1={disk}", "--debug",
                                 str(sock), "--no-quit-confirm"], stdout=subprocess.DEVNULL)
        try:
            with Client() as c:
                for _ in range(200):
                    if proc.poll() is not None:
                        raise RuntimeError("emulator exited during startup")
                    if sock.exists():
                        break
                    time.sleep(.05)
                c.connect(str(sock))
                c.hello()
                try:
                    exercise(c, disk, source)
                finally:
                    c.quit()
            assert proc.wait(timeout=10) == 0
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=10)
    print("BazFast v2 status and v3 transfer tests passed")


if __name__ == "__main__":
    main(sys.argv[1])
