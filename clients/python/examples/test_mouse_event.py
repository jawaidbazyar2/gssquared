#!/usr/bin/env python3
"""Smoke MOUSEEVENT on a running emulator.

  ./build/GSSquared --debug /tmp/gs2-mouse.sock -p 5 --no-quit-confirm
  PYTHONPATH=clients/python/src python3 clients/python/examples/test_mouse_event.py /tmp/gs2-mouse.sock

Checks the request bounds on any machine.  With --desktop, on a IIgs
already at a GS/OS desktop (Event Manager running, SHR on), it also moves
the pointer across the screen in both window and Event Manager space and
checks that the Event Manager's cursor position ($E1/0190-0193 on ROM 03,
the $E0 screen holes on ROM 01) follows it.

Use --gallery on ROM 01 or ROM 03 after opening HyperCard's Color.Gallery
and clicking the bottom right-arrow button once. This checks issue #269
without clicking or modifying the stack.
"""

from __future__ import annotations

import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

from gs2debug import (
    MEM_MAIN,
    MOUSEEVENT,
    MOUSE_SPACE_EM,
    PLATFORM_APPLE_IIGS,
    Client,
    ProtocolError,
)


def expect_error(c: Client, payload: bytes, what: str) -> None:
    try:
        c.request(MOUSEEVENT, payload)
    except ProtocolError as e:
        print(f"  {what}: ERROR {e.code} ok")
        return
    raise AssertionError(f"{what}: accepted")


def pointer(c: Client, rom03: bool) -> tuple[int, int]:
    if rom03:
        b = c.read_mem(MEM_MAIN, 0xE10190, 4)       # x lo, y lo, x hi, y hi
        return b[0] | b[2] << 8, b[1] | b[3] << 8
    x = c.read_mem(MEM_MAIN, 0xE0047C, 1)[0] | c.read_mem(MEM_MAIN, 0xE0057C, 1)[0] << 8
    y = c.read_mem(MEM_MAIN, 0xE004FC, 1)[0] | c.read_mem(MEM_MAIN, 0xE005FC, 1)[0] << 8
    return x, y


def settle(c: Client, rom03: bool) -> tuple[int, int]:
    last, same = None, 0
    for _ in range(100):
        time.sleep(0.03)
        cur = pointer(c, rom03)
        same = same + 1 if cur == last else 0
        if same >= 10:
            break
        last = cur
    return last


def check_gallery(c: Client, rom03: bool) -> None:
    scbs = c.read_mem(MEM_MAIN, 0xE19D00, 200)
    assert not (scbs[0] & 0x80) and any(v & 0x80 for v in scbs), "Expected mixed SHR with line 0 in 320 mode"
    bounds = struct.unpack("<4H", c.read_mem(MEM_MAIN, 0xE102B8, 8))
    assert bounds == (0, 0, 639, 199), bounds
    for x in (80, 600, 320):
        c.mouse_move(x, 110, space=MOUSE_SPACE_EM)
        for _ in range(100):
            time.sleep(0.04)
            pos = pointer(c, rom03)
            if abs(pos[0] - x) <= 2 and abs(pos[1] - 110) <= 2:
                break
        else:
            raise AssertionError(f"EM target ({x}, 110) reached only {pos}")
        print(f"  mixed-mode EM ({x}, 110) -> {pos}")
    expect_error(c, struct.pack("<IffII", 0, 640, 110, 1, MOUSE_SPACE_EM), "EM x 640")


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    sock = args[0] if args else "/tmp/gs2-mouse.sock"
    with Client() as c:
        c.connect(sock)
        c.hello()
        st = c.get_status()
        iigs = st.platform_id >= PLATFORM_APPLE_IIGS

        expect_error(c, b"\0" * 12, "short payload")
        expect_error(c, struct.pack("<IffI", 3, 0, 0, 1), "kind 3")
        expect_error(c, struct.pack("<IffI", 1, 0, 0, 0), "button 0")
        expect_error(c, struct.pack("<IffI", 2, 0, 0, 6), "button 6")
        expect_error(c, struct.pack("<IffII", 0, 0, 0, 1, 2), "space 2")
        c.mouse_move(10, 10)
        print("  window motion accepted")
        c.mouse_event(0, 20, 20, space=0)
        print("  20-byte window space accepted")

        if iigs:
            expect_error(c, struct.pack("<IffII", 0, 800, 0, 1, MOUSE_SPACE_EM), "EM x 800")
            expect_error(c, struct.pack("<IffII", 0, 0, 400, 1, MOUSE_SPACE_EM), "EM y 400")
            c.mouse_move(40, 20, space=MOUSE_SPACE_EM)
            print("  EM motion accepted")
        else:
            expect_error(c, struct.pack("<IffII", 0, 40, 20, 1, MOUSE_SPACE_EM), "EM on non-IIgs")

        if "--gallery" in sys.argv:
            assert iigs, st
            check_gallery(c, st.platform_id != PLATFORM_APPLE_IIGS)
        elif "--desktop" in sys.argv:
            assert iigs, st
            rom03 = st.platform_id != PLATFORM_APPLE_IIGS
            c.mouse_move(200, 150)
            a = settle(c, rom03)
            c.mouse_move(400, 300)
            b = settle(c, rom03)
            print(f"  window (200,150) -> {a}, (400,300) -> {b}")
            assert b[0] > a[0] and b[1] > a[1], (a, b)
            c.mouse_move(80, 40, space=MOUSE_SPACE_EM)
            a = settle(c, rom03)
            c.mouse_move(400, 120, space=MOUSE_SPACE_EM)
            b = settle(c, rom03)
            print(f"  EM (80,40) -> {a}, (400,120) -> {b}")
            assert b[0] > a[0] and b[1] > a[1], (a, b)
            c.mouse_down(400, 120, space=MOUSE_SPACE_EM)
            c.mouse_up(400, 120, space=MOUSE_SPACE_EM)
            print("  pointer follows MOUSEEVENT; click accepted")
    print("ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
