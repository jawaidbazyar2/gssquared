"""Decode TrueGS quick-mode terminal counters in hexadecimal."""
import os
import re


def decode(rows):
    if rows[0].strip() != "TrueGS :: krue :: 2021.07.29" or not rows[-1].startswith("Result:"):
        return
    groups = []
    for row, label in zip((rows[18], rows[19], rows[21]),
                          ("00      Tech Note #201", "01      SHR Linearization", "        Total")):
        m = re.fullmatch(re.escape(label) + r" +([0-9A-F]{4}) ([0-9A-F]{4})", row)
        if not m:
            raise ValueError("malformed TrueGS result")
        groups.append(tuple(int(x, 16) for x in m.groups()))
    tech, linear, total = groups
    if sum(tech) != 1 or sum(linear) != 56 or tuple(map(sum, zip(tech, linear))) != total:
        raise ValueError("incomplete TrueGS counts")
    return tech, linear


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines, PROFILES
    from gs2debug import VIDEO_MODE_TEXT40
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds5d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")

        def result():
            rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
            if decode(rows):
                return rows

        rows = ctx.wait_for(result, "TrueGS quick-mode results", interval=.25)
        ctx.event("quick", screen=rows)
        for key, (passed, failed) in zip(("tn201", "linear"), decode(rows)):
            ctx.observe(key, failed == 0, passed=passed, failed=failed)
