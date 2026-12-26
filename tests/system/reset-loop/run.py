"""Exercise successive cold resets in one offscreen emulator process."""
import os
import time


def matches(rows, system):
    return (rows[0].startswith("SYSTEM ID:" + system)
            and "(2) MEMSTATE" in rows[4] and "(5) INTC8ROM" in rows[7])


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine, system, _, _ = PROFILES[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected machine")

        def menu():
            return matches(lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40)), system)

        ctx.wait_for(menu, "initial MemState menu", interval=0.2)
        ctx.screenshot("boot")
        for iteration in range(1, 4):
            name = f"reset-{iteration}"
            c.pause()
            # A frozen or stale menu must never satisfy the next boot.
            c.write_mem(MEM_MAIN, 0x400, bytes([0xa0]) * 1024)
            if menu():
                raise ValueError("could not clear prior menu")
            ctx.event("reset", iteration=iteration, cold=True)
            start = time.monotonic()
            c.reset(cold_start=True)
            c.continue_()
            ctx.wait_for(menu, name + " fresh menu", interval=0.2)
            ctx.observe(name, True, elapsed=time.monotonic()-start, system=system)
            if iteration != 3:
                ctx.screenshot(name)
