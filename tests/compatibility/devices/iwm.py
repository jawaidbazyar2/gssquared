"""Capture the two IIgs IWM probe reports on disposable disks."""
import os
import time
import zlib


def collect(ctx):
    write = ctx.manifest["id"] == "iwm-write"
    from accuracy.arekkusu.memstate.run import lines

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    blank = ctx.inputs["blank"].read_bytes()
    if blank[:4] != b"WOZ2" or blank[12:16] != b"INFO":
        raise ValueError("Expected WOZ2 with INFO")
    protected = ctx.work / "protected.woz"
    data = bytearray(blank)
    data[22] = 1
    data[8:12] = zlib.crc32(data[12:]).to_bytes(4, "little")
    protected.write_bytes(data)
    protected.chmod(0o444)
    second = ctx.work / "second.woz"
    second.write_bytes(blank)
    boot = ctx.inputs["boot"]
    slot = 7 if write else 6
    ctx.event("configuration", boot_slot=slot, protected_35=True, drive2="blank")
    with ctx.emulator("-s", f"-ds{slot}d1={boot}", f"-ds5d1={protected}",
                      f"-ds5d2={second}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")

        def prompt(text):
            def read():
                rows = lines(c.video_text())
                return rows if any(text in row for row in rows) else None
            ctx.wait_for(read, text, interval=.15)
            ctx.event("prompt", text=text)

        prompt("Ensure there is a write-protected")
        ctx.screenshot("setup")
        c.paste_text(" ")
        if write:
            prompt("Eject the disk")
            if c.unmount(5, 0) != 0:
                raise RuntimeError("Eject failed")
            prompt("Insert a writeable disk")
            scratch = ctx.work / "scratch.woz"
            scratch.write_bytes(blank)
            if c.mount(5, 0, str(scratch)) != 0:
                raise RuntimeError("Scratch mount failed")
            c.paste_text(" ")
            prompt("Y TO PROCEED")
            ctx.screenshot("warning")
            c.paste_text("Y")
        prompt("PHOTO NOW. RESET TO FINISH.")
        time.sleep(.3)
        rows = lines(c.video_text())
        if not any(("IWM PROBE 2" if write else "IWM PROBE 1") in r for r in rows):
            raise ValueError("Missing probe identity")
        ctx.event("report", rows=rows)
