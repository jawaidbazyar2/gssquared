"""Exercise ADB keyboard SRQ polling through the guest ADBTEST program."""
import os
import time


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug.keys import SCANCODE_ESCAPE, ascii_to_key

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator("-s", f"-ds7d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")

        def screen():
            return lines(c.video_text())

        def prompt(text):
            ctx.wait_for(lambda: any(text in line for line in screen()), text)

            ctx.event("prompt", text=text, rows=screen())

        prompt("PRODOS BASIC")
        prompt("]")
        time.sleep(.3)
        c.type_text("-ADBTEST\n", delay_s=.08)
        prompt("KEY  WAS  NOW  MOD")
        time.sleep(.3)
        ctx.screenshot("start")
        for key in ("a", "b", "1"):
            c.tap_key(ascii_to_key(key)[0], hold_s=.15)
            time.sleep(.25)
            ctx.event("key", key=key, rows=screen())
            ctx.screenshot("key-" + key)
        c.tap_key(SCANCODE_ESCAPE, hold_s=.15)
        prompt("Back to BASIC.")
        ctx.event("exit", rows=screen())
