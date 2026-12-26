"""Record each transient motherboard ROM verdict on text page two."""
import os
import time


def phase(rows):
    for row in rows:
        if row.strip().startswith("NOW TESTING "):
            return row.strip()[12:].rstrip(".")


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug import VIDEO_MODE_TEXT40
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2_plus/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 1:
            raise ValueError("wrong machine")

        def rows():
            return lines(c.video_text(page=2, mode=VIDEO_MODE_TEXT40))

        ctx.wait_for(lambda: "DEALER SERVICE PROGRAMS" in rows()[3], "dealer menu")
        time.sleep(.5)
        c.tap_key(41, hold_s=.13)
        ctx.wait_for(lambda: ">      MOTHERBOARD ROM TEST" in rows()[13], "ROM selection")
        c.tap_key(40, hold_s=.13)
        seen = set()
        active = None

        def monitor():
            nonlocal active
            display = rows()
            title = phase(display)
            if seen and "DEALER SERVICE PROGRAMS" in display[3]:
                return True
            if not title:
                return
            for key, spec in ctx.manifest["checks"].items():
                if title != spec["description"] or key in seen:
                    continue
                # Do not transfer the preceding ROM's message to a new ROM.
                if "NO ERRORS ENCOUNTERED." not in "".join(display):
                    active = key
                elif active == key:
                    ctx.screenshot(key)
                    ctx.observe(key, True, message="NO ERRORS ENCOUNTERED.")
                    seen.add(key)

        ctx.wait_for(monitor, "ROM verdicts and return to dealer menu", interval=.15)
        for key in ctx.manifest["checks"]:
            if key not in seen:
                ctx.unresolved(key, "ERROR", "unrecognized or missing ROM verdict")
