"""Run against a fresh GSSquared --debug SOCKET. Quits the guest on completion."""
from pathlib import Path
import struct
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from gs2debug import Client, GET_SCANNER, SET_SCANNER, ProtocolError, ScannerInfo
from gs2debug.types import E_BAD_LENGTH, STOP_BP_RASTER, STOP_PAUSE, STOP_STEP


def check(c):
    initial = c.get_scanner()
    assert initial == ScannerInfo(False, True, True), initial
    for command, data in [(GET_SCANNER, bytes(4)), (SET_SCANNER, b""),
                          (SET_SCANNER, bytes(5)), (SET_SCANNER, bytes(12)),
                          (SET_SCANNER, struct.pack("<I", 2)),
                          (SET_SCANNER, struct.pack("<II", 1, 2))]:
        try:
            c.request(command, data)
        except ProtocolError as exc:
            assert exc.code == E_BAD_LENGTH, exc
        else:
            raise AssertionError("invalid scanner command accepted")
    assert c.get_scanner() == initial
    # The socket opens before the boot ROM starts executing.
    deadline = time.monotonic() + 5
    while struct.unpack_from("<H", c.get_regs(), 16)[0] == 0:
        if time.monotonic() >= deadline:
            raise TimeoutError("CPU still in reset")
        time.sleep(.02)
    c.pause()
    assert c.wait_stopped().reason == STOP_PAUSE
    enabled = ScannerInfo(True, True, False)
    assert c.set_scanner(True, dimming=False) == enabled
    bp = c.bp_raster(158, 40, ignore_count=2)
    c.continue_()
    stop = c.wait_stopped()
    assert stop.reason == STOP_BP_RASTER and stop.bp_id == bp
    png = c.video_png()
    regs = c.get_regs()
    assert c.get_scanner() == enabled
    assert png == c.video_png() and c.get_regs() == regs
    assert c.set_scanner(False) == ScannerInfo(False, True, False)
    c.video_png()
    assert c.set_scanner(True) == enabled
    assert c.video_png() == png and c.get_regs() == regs
    c.bp_clear(bp)
    c.step_into(5)
    assert c.wait_stopped().reason == STOP_STEP
    assert c.get_scanner() == enabled
    assert c.get_regs() != regs
    assert c.set_scanner(False, dimming=True) == initial
    print("Scanner checks passed on platform", c.get_status().platform_id)


if __name__ == "__main__":
    client = Client()
    client.connect(sys.argv[1])
    client.hello()
    try:
        check(client)
    finally:
        client.quit()
        client.close()
