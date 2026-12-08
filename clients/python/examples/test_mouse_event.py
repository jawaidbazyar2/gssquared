#!/usr/bin/env python3
"""Smoke MOUSEEVENT on a running emulator.

  ./build/GSSquared --debug /tmp/gs2-mouse.sock -p 5 --no-quit-confirm
  PYTHONPATH=clients/python/src python3 clients/python/examples/test_mouse_event.py /tmp/gs2-mouse.sock

Checks the request bounds on any machine.  With --desktop, on a IIgs
already at a GS/OS desktop (Event Manager running, SHR on), it also moves
the pointer across the screen and checks that the Event Manager's cursor
position ($E1/0190-0193 on ROM 03, the $E0 screen holes on ROM 01)
follows it.
"""

from __future__ import annotations

import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

from gs2debug import MEM_MAIN, MOUSEEVENT, PLATFORM_APPLE_IIGS, Client, ProtocolError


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


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    sock = args[0] if args else "/tmp/gs2-mouse.sock"
    with Client() as c:
        c.connect(sock)
        c.hello()

        expect_error(c, b"\0" * 12, "short payload")
        expect_error(c, struct.pack("<IffI", 3, 0, 0, 1), "kind 3")
        expect_error(c, struct.pack("<IffI", 1, 0, 0, 0), "button 0")
        expect_error(c, struct.pack("<IffI", 2, 0, 0, 6), "button 6")
        c.mouse_move(10, 10)
        print("  motion accepted")

        if "--desktop" in sys.argv:
            st = c.get_status()
            assert st.platform_id >= PLATFORM_APPLE_IIGS, st
            rom03 = st.platform_id != PLATFORM_APPLE_IIGS
            c.mouse_move(200, 150)
            a = settle(c, rom03)
            c.mouse_move(400, 300)
            b = settle(c, rom03)
            print(f"  window (200,150) -> {a}, (400,300) -> {b}")
            assert b[0] > a[0] and b[1] > a[1], (a, b)
            c.mouse_down(400, 300)
            c.mouse_up(400, 300)
            print("  pointer follows MOUSEEVENT; click accepted")
    print("ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
