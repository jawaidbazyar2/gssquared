"""Run one serial diagnostic without an external loopback cable."""
import os
import time


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug import VIDEO_MODE_TEXT80
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    name = ctx.manifest["checks"]["serial"]["description"]
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds5d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")

        def screen():
            return "\n".join(lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT80)))

        def wait(label):
            ctx.wait_for(lambda: label in screen(), label, interval=.15)

        def tap(key):
            c.tap_key(key, hold_s=.12)
            time.sleep(.55)

        wait("then press RETURN")
        if "Apple IIgs Diagnostic, V3.1" not in screen():
            raise ValueError("unexpected diagnostic disk")
        tap(6)
        tap(40)
        wait("DELETE removes")
        tap(8)
        tap(40)
        wait("Serial Internal Test")
        tap({"Serial Internal Test": 4, "Serial Crystal Test": 6}[name])
        tap(40)
        wait("1   "+name)
        ctx.screenshot("selection")
        tap(41)
        tap(41)
        wait("then press RETURN")
        tap(5)
        tap(40)
        wait("Executing Test Sequence")
        wait(name)
        ctx.screenshot("executing")
        wait("Press SPACE to continue")
        result = screen()
        if name+" Failed" in result:
            ctx.observe("serial", False, message=name+" Failed")
        elif "Testing finished." in result and "Iterations = 00001" in result:
            ctx.observe("serial", True, message="Testing finished.")
        else:
            raise ValueError("unexpected serial diagnostic result")
