"""Collect static images and timing from the original interactive programs."""
import os
import re

from accuracy.arekkusu.vidmodes.vidsync.run import measure

from accuracy.arekkusu.memstate.run import lines, program

# DASM 'frame' symbols and stable leading bytes of the release binaries.
FRAMES = {
    "vidmodes": ("2", 0x6014, "4ce3634cd0650820"),
    "flashhz": ("4", 0x6015, "4c4e6008200461a9"),
    "langsel": ("5", 0x6007, "4ca16008202d61a0"),
}


def capture(ctx):
    from accuracy.arekkusu.vidmodes.live import capture_scanner, resume_scanout
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    name = ctx.manifest["id"]
    key, address, entry = FRAMES[name]
    if name != "vidmodes" or os.getenv("GS2_VIDMODES_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    ctx.data["settings"] = dict(video_driver=os.getenv("SDL_VIDEO_DRIVER", "default"),
                                renderer=os.getenv("SDL_RENDER_DRIVER", "default"), sweep=1)
    if ctx.platform == 1 and name == "vidmodes":
        ctx.data["settings"]["sweep"] = 2
    with program(ctx, key, name.upper(), vidmodes=True) as c:
        if name == "flashhz":
            def warning():
                text = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                return ("THIS TEST CONTAINS FLASHING LIGHTS" in text[8]
                        and "OR (ESC) TO QUIT" in text[16])

            ctx.wait_for(warning, "FLASHHZ warning", interval=0.2)
            ctx.screenshot("warning")
            c.paste_text(" ")
        bp = c.bp_set(kind=BP_KIND_EXEC, address=address)

        def frame():
            stop = c.wait_stopped(timeout=min(ctx.remaining(), 40))
            if stop.reason != STOP_BP_EXEC or stop.bp_id != bp or stop.pc != address:
                raise ValueError(f"unexpected stop in {name} at {stop.pc:#x}")
            return stop

        def advance():
            c.continue_()
            return frame()

        def rows():
            return lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))

        def record(label, first, **fields):
            samples = [first] + [advance() for _ in range(8)]
            ctx.event("frame", name=label, address=address, **measure(samples), **fields)
            if label != "result":
                ctx.screenshot(label)

        first = frame()
        if c.read_mem(MEM_MAIN, 0x6000, 8).hex() != entry:
            raise ValueError(f"unexpected {name}.B entry")
        gs = ctx.platform in (5, 6)
        if gs and name == "langsel":
            initial = language(rows())
            seen = set()
            for key, state in language_plan(initial):
                if key:
                    c.paste_text(key)
                    for _ in range(6):
                        first = advance()
                        if language(rows()) == state:
                            break
                    else:
                        raise ValueError(f"LANGSEL expected {state}, observed {language(rows())}")
                if state in seen and key != "H":
                    continue
                seen.add(state)
                lang, primary, hz = state
                label = "result" if key == "H" and state == initial else f"{hz}hz-lang{lang}-p{primary}"
                record(label, first, lang=lang, primary=primary, hz=hz)
        elif name == "flashhz":
            for hz in ((60, 50) if gs else (60,)):
                if hz == 50:
                    c.paste_text("H")
                    for _ in range(6):
                        first = advance()
                        if "50 HZ" in rows()[14]:
                            break
                if gs and f"{hz} HZ" not in rows()[14]:
                    raise ValueError(f"FLASHHZ expected {hz} Hz, observed {rows()[14]}")
                record(f"{hz}hz", first, hz=hz)
                c.paste_text("D")
                # FLASHHZ.S getKey patches SMCdec for exactly one frame.
                for _ in range(6):
                    first = advance()
                    if bytes.fromhex("06ee0a") in c.read_mem(MEM_MAIN, address, 32):
                        break
                else:
                    raise ValueError("FLASHHZ delay was not selected")
                before = c.read_mem(MEM_MAIN, 0x300, 35)
                first = advance()
                after = c.read_mem(MEM_MAIN, 0x300, 35)
                record("60hz-delay" if gs and hz == 60 else "result", first,
                       hz=hz, before=before.hex(), after=after.hex())
        else:
            # VIDMODES has no selectable modes. Its pattern alternates
            # softswitches within each frame. Arrows require DB=1 on disk.
            if name == "vidmodes":
                ctx.screenshot("frame1")
                for _ in range(8):
                    advance()
                ctx.screenshot("frame9")
                first = advance()
            record("result", first)
            if ctx.platform == 1 and name == "vidmodes":
                ctx.screenshot("frame18")
                capture_scanner(ctx, c, "result")
                resume_scanout(ctx, c, [bp])


def language(rows):
    match = re.search(r"\(L\)ANG:\s*([0-7]).*\(P\)RIMARY:\s*([01])", rows[16], re.I)
    rate = re.search(r"\(H\) HZ:\s*(50|60)", rows[17], re.I)
    if not (match and rate):
        raise ValueError(f"unexpected LANGSEL display {rows[16:18]}")
    return int(match[1]), int(match[2]), int(rate[1])


def language_plan(initial):
    lang, primary, hz = initial
    yield "", initial
    for key in (("L" * 8 + "P") * 2 + "H") * 2:
        if key == "L":
            lang = (lang + 1) % 8
        elif key == "P":
            primary ^= 1
        else:
            hz = 110 - hz
        state = lang, primary, hz
        yield key, state
