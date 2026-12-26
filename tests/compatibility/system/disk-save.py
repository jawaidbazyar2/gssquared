"""Write a scratch sector through ProDOS, verify both the file and guest readback."""
import os
import struct
import time


def collect(ctx):
    from gs2debug import DISK_SAVE, UNMOUNT, MEDIA_OK, MEDIA_NO_DRIVE, MEDIA_SAVE_FAILED, ProtocolError
    from gs2debug.types import E_BAD_LENGTH
    from system.p8hosttest.__main__ import caller
    from accuracy.arekkusu.memstate.run import PROFILES
    if not __debug__:
        raise RuntimeError("MLI driver checks require assertions")
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    disk = ctx.work / "scratch.po"
    slot, unit, blocks = (5, 0, 1600) if ctx.manifest["id"] == "disk-save-35" else (6, 1, 280)
    original = bytes(blocks * 512)
    disk.write_bytes(original)
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")
        ctx.wait_for(lambda: "RETURN:SELECT" in "".join(c.video_text().as_lines()), "ProDOS menu")
        # Bitsy Bye draws its footer before it finishes scanning the drives.
        time.sleep(3)
        c.pause()
        ctx.screenshot("prodos")
        # ProDOS 8 defines the low accumulator byte. The Host FST harness
        # also checks B preservation by its own shim, outside this test.
        if ctx.platform != 3:
            from gs2debug import REG_PB, REG_DB, REG_E, REG_D
            c.set_regs(REG_PB | REG_DB | REG_E | REG_D, e=1, pb=0, db=0, d=0)
        call, read, write = caller(c)
        ctx.observe("absent", c.disk_save(0, 0) == MEDIA_NO_DRIVE)
        ctx.observe("empty", c.disk_save(slot, unit) == MEDIA_SAVE_FAILED)
        for key, opcode, packet in (
                ("short", DISK_SAVE, bytes(4)), ("unit", DISK_SAVE, struct.pack("<II", 6, 6)),
                ("alias", DISK_SAVE, struct.pack("<II", 65542, 1)),
                ("flag", UNMOUNT, struct.pack("<III", 6, 1, 2))):
            try:
                c.request(opcode, packet)
            except ProtocolError as exc:
                ctx.observe(key, exc.code == E_BAD_LENGTH, code=exc.code)
            else:
                ctx.observe(key, False)

        def mount():
            if c.mount(slot, unit, str(disk)) != MEDIA_OK:
                raise RuntimeError("scratch mount failed")

        def eject():
            if c.unmount(slot, unit) != MEDIA_OK:
                raise RuntimeError("scratch eject failed")

        mount()
        params = [3, (unit << 7) | (slot << 4), 0, 0x20, 17, 0]  # Buffer $2000, block 17
        pattern = bytes(range(256)) * 2
        write(0x2000, pattern)
        call(0x81, params)
        eject()
        ctx.observe("discard", disk.read_bytes() == original)
        mount()
        write(0x2000, pattern)
        call(0x81, params)
        status = c.disk_save(slot, unit)
        ctx.observe("save", status == MEDIA_OK, status=status)
        ctx.observe("mounted", c.disk_save(slot, unit) == MEDIA_OK)
        eject()
        ctx.observe("file", disk.read_bytes() == original[:17*512] + pattern + original[18*512:])
        mount()
        write(0x2000, bytes(512))
        call(0x80, params)
        ctx.observe("read", read(0x2000, 512) == pattern)
        eject()

        mount()
        write(0x2000, pattern[::-1])
        call(0x81, params)
        # Force a writeback error without relying on host permission semantics.
        moved = disk.with_suffix(".held")
        disk.rename(moved)
        try:
            status = c.unmount(slot, unit, save=True)
            ctx.observe("failed", status == MEDIA_SAVE_FAILED, status=status)
        finally:
            moved.rename(disk)
        status = c.unmount(slot, unit, save=True)
        ctx.observe("retry", status == MEDIA_OK, status=status)
        ctx.observe("ejected", c.disk_save(slot, unit) == MEDIA_SAVE_FAILED)
        ctx.observe("saved-file", disk.read_bytes() == original[:17*512] + pattern[::-1] + original[18*512:])
        mount()
        write(0x2000, bytes(512))
        call(0x80, params)
        ctx.observe("saved-read", read(0x2000, 512) == pattern[::-1])
        eject()
