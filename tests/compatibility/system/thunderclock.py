"""ThunderClock disk-level checks in separate isolated Apple IIe sessions."""
import os
import runpy
import time


def collect(ctx):
    from gs2debug import MEM_MAIN, MEDIA_OK
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2e_enh/main.rom"
    helpers = runpy.run_path(str(ctx.inputs["example"]))
    with ctx.emulator(str(ctx.inputs["config"]), rom=rom) as c:
        if c.get_status().platform_id != 3:
            raise ValueError("unexpected ThunderClock profile")
        time.sleep(1.5)
        if c.mount(6, 0, str(ctx.inputs["boot"])) != MEDIA_OK:
            raise RuntimeError("unable to mount ThunderClock disk")
        c.reset(cold_start=True)
        if ctx.manifest["id"] == "clock-prodos":
            # Wait for the ProDOS MLI before reading the clock vector and MACHID.
            ctx.wait_for(lambda: c.read_mem(MEM_MAIN, 0xbf00, 1) == b"\x4c", "ProDOS MLI", interval=.2)
            time.sleep(3)
            machid = c.read_mem(MEM_MAIN, 0xbf98, 1)[0]
            ctx.observe("recognized", bool(machid & 1), machid=machid)
            ctx.observe("vector", c.read_mem(MEM_MAIN, 0xbf06, 1)[0])
            return

        wait = helpers["wait_for_screen"]
        boot = wait(c, ("THUNDERCLOCK IN SLOT", "NO THUNDERCLOCK FOUND", "THUNDERCLOCK PLUS",
                        "CURRENT THUNDERCLOCK", "LAST BOOTED"), 80)
        ctx.observe("recognized", "NO THUNDERCLOCK FOUND" not in boot.upper(), screen=boot)
        ctx.screenshot("lastboot")
        helpers["control_reset"](c)
        time.sleep(8)
        c.type_text("RUN TEST\n", delay_s=.08)
        wait(c, ("ENTER THUNDERCLOCK SLOT",), 40)
        c.type_text("5\n", delay_s=.1)
        text = wait(c, ("APPEARS TO BE OK", "NOT OPERATING", "HAS A PROBLEM"), 50)
        ctx.observe("test", "APPEARS TO BE OK" in text.upper(), screen=text)
