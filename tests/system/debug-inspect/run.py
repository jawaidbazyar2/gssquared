"""Run the inspect checks with disposable emulator state."""
import os
import struct
import sys
from pathlib import Path


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator(rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        from gs2debug import (MEM_MAIN, REG_A, STOP_PAUSE, VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80,
                              MEDIA_BAD_PATH, MEDIA_MOUNT_FAILED, MEDIA_NO_DRIVE, MEDIA_OK,
                              MOUSEEVENT, MOUSE_SPACE_EM, ProtocolError)
        from gs2debug.types import E_BAD_LENGTH, E_INTERNAL

        c.pause()
        if c.wait_stopped(timeout=5).reason != STOP_PAUSE:
            raise ValueError("Expected debugger pause")
        regs = c.get_regs()
        ctx.observe("registers", len(regs) == 40, size=len(regs))
        original = struct.unpack_from("<H", regs, 18)[0]
        c.set_regs(REG_A, a=0x1234)
        changed = struct.unpack_from("<H", c.get_regs(), 18)[0]
        c.set_regs(REG_A, a=original)
        restored = struct.unpack_from("<H", c.get_regs(), 18)[0]
        ctx.observe("accumulator", changed == 0x1234 and restored == original)

        c.write_mem(MEM_MAIN, 0x300, b"GS2FIND")
        ctx.observe("exact", 0x300 in c.find_mem(MEM_MAIN, 0, 0x1000, b"GS2FIND"))
        ctx.observe("masked", 0x300 in c.find_mem(MEM_MAIN, 0, 0x1000, b"GS2XXXX",
                                                 mask=bytes.fromhex("ffffff00000000")))
        ctx.observe("miss", c.find_mem(MEM_MAIN, 0x300, 7, b"ABSENT!") == [])

        current = c.video_text()
        ctx.observe("current", current.page in (1, 2) and current.cols in (40, 80)
                    and current.rows == len(current.as_lines()) == 24
                    and current.mode in (VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80)
                    and len(current.chars) == 24 * current.cols)
        rows = bytes(range(0xA0, 0xF0))
        c.write_mem(MEM_MAIN, 0x400, rows)
        narrow = c.video_text(1, VIDEO_MODE_TEXT40)
        ctx.observe("page", narrow.page == 1 and narrow.mode == VIDEO_MODE_TEXT40
                    and narrow.cols == 40 and len(narrow.chars) == 960
                    and narrow.chars[:40] + narrow.chars[320:360] == rows)
        wide = c.video_text(1, VIDEO_MODE_TEXT80)
        ctx.observe("wide", wide.page == 1 and wide.mode == VIDEO_MODE_TEXT80
                    and wide.cols == 80 and len(wide.chars) == 1920)

        disk = ctx.work / "scratch.dsk"
        disk.write_bytes(bytes(143360))
        for key, slot, path, expected in (
                ("nodrive", 0, str(disk), MEDIA_NO_DRIVE), ("path", 6, "", MEDIA_BAD_PATH),
                ("mount", 6, str(disk), MEDIA_OK),
                ("missing", 6, str(ctx.work / "missing.dsk"), MEDIA_MOUNT_FAILED),
                ("unmount", 6, None, MEDIA_OK), ("absent", 0, None, MEDIA_NO_DRIVE)):
            status = c.unmount(slot, 0) if path is None else c.mount(slot, 0, path)
            ctx.observe(key, status == expected, status=status, expected_status=expected)

        def mouse(key, packet, expected):
            try:
                reply = c.request(MOUSEEVENT, packet)
            except ProtocolError as exc:
                ctx.observe(key, exc.code == expected, code=exc.code, expected_code=expected)
            else:
                ctx.observe(key, expected is None and reply == b"", accepted=True)

        mouse("short", bytes(12), E_BAD_LENGTH)
        for name, kind, button in (("kind", 3, 1), ("low", 1, 0), ("high", 2, 6)):
            mouse(name, struct.pack("<IffI", kind, 0, 0, button), E_BAD_LENGTH)
        mouse("space", struct.pack("<IffII", 0, 0, 0, 1, 2), E_BAD_LENGTH)
        c.mouse_move(10, 10)
        c.mouse_event(0, 20, 20, space=0)
        ctx.observe("window", True)
        for name, x, y in (("event", 40, 20), ("x", 800, 0), ("y", 0, 400)):
            expected = None if name == "event" else E_BAD_LENGTH
            mouse(name, struct.pack("<IffII", 0, x, y, 1, MOUSE_SPACE_EM),
                  E_INTERNAL if ctx.platform == 3 else expected)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-inspect", *sys.argv[1:]]))
