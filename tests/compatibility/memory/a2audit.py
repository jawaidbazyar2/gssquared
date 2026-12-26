"""Capture the language card, auxiliary memory and switch verdicts."""
import os


def decode(rows):
    if rows[0].strip() != "APPLE II AUDIT 1.07" or "PRESS 'Y', 'N', SPACE, OR ESC" not in rows[12]:
        return
    if "APPLE IIE (ENHANCED)" not in rows[3] or "MEMORY:128K" not in rows[2]:
        raise ValueError("unexpected machine identification")
    for key, n, title in (("main-lc", 5, "LANGUAGE CARD"), ("aux-lc", 8, "LANGUAGE CARD"),
                          ("aux", 9, "AUXMEM"), ("switches", 11, "SOFTSWITCH")):
        value = rows[n].strip()
        if value in (title + " TESTS SUCCEEDED", title + " TESTS FAILED"):
            yield key, value.endswith("SUCCEEDED")


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug import VIDEO_MODE_TEXT40
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2e_enh/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 3:
            raise ValueError("wrong machine")

        def terminal():
            rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
            if "PRESS 'Y', 'N', SPACE, OR ESC" in rows[12]:
                return rows

        rows = ctx.wait_for(terminal, "Apple II Audit interactive prompt", interval=.2)
        ctx.event("audit", screen=rows)
        results = dict(decode(rows))
        for key in ctx.manifest["checks"]:
            if key in results:
                ctx.observe(key, results[key])
            else:
                ctx.unresolved(key, "ERROR", "unrecognized Audit verdict")
