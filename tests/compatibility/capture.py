"""Unscored, time-based observations with the stock emulator."""
import os
import time


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    slot = ctx.manifest["slot"]
    model = {2: "apple2e", 3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources" / "roms" / model / "main.rom"
    ctx.data["settings"] = dict(slot=slot, renderer="software", video_driver="dummy")
    ctx.event("review", title=ctx.manifest["title"], milestone=ctx.manifest["milestone"])
    with ctx.emulator("-s", f"-ds{slot}d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected guest profile")
        start = time.monotonic()
        for target in (8, 24, 48):
            time.sleep(max(0, start + target - time.monotonic()))
            name = "result" if target == 48 else f"at-{target}s"
            ctx.event("sample", name=name, elapsed=time.monotonic()-start,
                      cycles=int.from_bytes(c.get_regs()[:8], "little"))
            if name != "result":
                ctx.screenshot(name)
