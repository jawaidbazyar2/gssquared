"""Drive the v1.58 quick audit with the enhanced IIe's slot 4 card."""
import os
import re
import time


def outcome(rows):
    """Only an explicit terminal guest message carries a verdict."""
    failed = any("Mockingboard failed test:" in row for row in rows)
    total = re.search(r"All tests passed \(total=\$([0-9A-Fa-f]+)\)", "\n".join(rows))
    if failed and total:
        raise ValueError("Conflicting guest results")
    if failed:
        return False
    if total:
        return True
    return None


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug.keys import SCANCODE_ESCAPE

    if os.getenv("GS2_COMPAT_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2e_enh/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 3:
            raise ValueError("Expected enhanced IIe")

        def rows():
            return [r.strip() for r in lines(c.video_text()) if r.strip()]

        def menu():
            screen = rows()
            return ("MOCKINGBOARD DIAGNOSTICS (V1.58)" in screen
                    and "(A) AUDIT & DIAGNOSTICS - QUICK" in screen and "(F) QUIT" in screen)

        ctx.wait_for(menu, "v1.58 menu")
        ctx.screenshot("menu")
        ctx.event("quick", slot=4, key="A")
        c.paste_text("A")
        reset = tones = False

        def milestone():
            screen = rows()
            if outcome(screen) is not None:
                return "result"
            if not reset and any("Slot #4 :Press CTRL+RESET (ESC to skip)" in r for r in screen):
                return "reset"
            if not tones and any("Tone: A:123,B:456" in r for r in screen):
                return "tones"

        while True:
            stage = ctx.wait_for(milestone, "audit report or prompt", interval=.15)
            # Wait for printing to finish and the guest to install its reset vector.
            time.sleep(.4)
            screen = rows()
            ctx.event(stage, rows=screen)
            if stage == "result":
                verdict = outcome(screen)
                if verdict is None:
                    raise ValueError("Terminal result disappeared")
                if verdict and not (reset and tones and "Reset tests passed" in screen):
                    raise ValueError("Incomplete slot 4 reset and tone sequence")
                ctx.observe("quick", verdict, rows=screen)
                return
            ctx.screenshot(stage)
            if stage == "reset":
                reset = True
                c.reset(cold_start=False)
            else:
                tones = True
                c.tap_key(SCANCODE_ESCAPE, hold_s=.1)
