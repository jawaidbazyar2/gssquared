"""Run a bounded sequence of Apple IIgs 3.1 diagnostics."""
import os
import time

TESTS = (("mmu", "MMU/ IOU Test", 6), ("rom", "ROM Test", 4),
         ("speed", "System Speed/ Interrupts Test", 5))


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug import VIDEO_MODE_TEXT80
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds5d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")

        def screen():
            return "\n".join(lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT80)))

        def select(key):
            c.tap_key(key, hold_s=.1)
            time.sleep(.45)
            c.tap_key(40, hold_s=.1)

        def menu():
            text = screen()
            return "Apple IIgs Diagnostic, V3.1" in text and "then press RETURN" in text

        ctx.wait_for(menu, "diagnostic menu", interval=.2)
        select(6)
        ctx.wait_for(lambda: "DELETE removes" in screen(), "choose tests")
        for n, (_, title, key) in enumerate(TESTS, 1):
            select(key)
            ctx.wait_for(lambda: f"{n}   {title}" in screen(), title)
        time.sleep(.5)
        ctx.screenshot("selection")
        c.tap_key(41, hold_s=.1)
        ctx.wait_for(menu, "return to menu")
        time.sleep(.45)
        select(5)
        seen = []

        def monitor():
            text = screen()
            if "Executing Test Sequence" in text:
                for key, title, _ in TESTS:
                    if title in text and key not in seen:
                        seen.append(key)
                        ctx.screenshot(key)
                        ctx.event("started", name=key)
            if "Press SPACE to continue" in text:
                if "Testing finished." in text or "Test Failed" in text:
                    return text

        result = ctx.wait_for(monitor, "finished sequence or reported failure", interval=.2)
        ctx.event("terminal", screen=result.splitlines())
        fail = next((key for key, title, _ in TESTS if title+" Failed" in result), None)
        if not fail and "Testing finished." not in result:
            raise ValueError("unrecognized diagnostic result")
        for index, (key, title, _) in enumerate(TESTS):
            if key == fail:
                ctx.observe(key, False, message=title+" Failed")
                for remaining, _, _ in TESTS[index+1:]:
                    ctx.unresolved(remaining, "SKIP", f"stopped on {title}")
                break
            if key not in seen:
                ctx.unresolved(key, "ERROR", "missed test start")
            else:
                ctx.observe(key, True, completion="sequence advanced without a failure report")
