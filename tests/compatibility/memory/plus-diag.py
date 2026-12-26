"""Apple II Plus dealer disk motherboard RAM diagnostic, text page two."""
import os


def decode(chars):
    if len(chars) != 960:
        raise ValueError("expected 40 columns on text page two")
    rows = [chars[i:i+40] for i in range(0, 960, 40)]
    values = []
    for row, prefix, start in ((2, "E", 4), (5, "D", 3), (8, "C", 3)):
        for chip in range(start, 11):
            label = prefix + str(chip)
            x = 5 + (chip-3)*4
            field = rows[row][x:x+len(label)]
            if field == bytes(ord(s) | 128 for s in label):
                continue
            if field != bytes(ord(s) & 63 for s in label):
                raise ValueError(f"unrecognized RAM field {label}")
            values.append(label)
    return values


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug import VIDEO_MODE_TEXT40
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2_plus/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 1:
            raise ValueError("wrong machine")

        def read():
            return c.video_text(page=2, mode=VIDEO_MODE_TEXT40)

        def wait(label):
            ctx.wait_for(lambda: label in "\n".join(lines(read())), label, interval=.3)

        wait(">      MOTHERBOARD RAM TEST")
        ctx.screenshot("menu")
        c.tap_key(40, hold_s=.1)
        wait("BEGIN")
        c.tap_key(40, hold_s=.1)
        wait("RETURN  TO  MENU")
        video = read()
        rows = lines(video)
        if "BAD  OR  MISSING  RAMS" not in rows[12] or "LOCATION  E2" not in rows[16]:
            raise ValueError("missing dealer program RAM summary")
        ctx.event("results", screen=rows, raw=video.chars.hex())
        failures = decode(video.chars)
        ctx.observe("ram", not failures, inverse_fields=failures)
        if "LANGUAGE  CARD  IS  GOOD" in rows[18]:
            ctx.observe("e2", True)
        elif "LANGUAGE  CARD  IS  BAD" in rows[18]:
            ctx.observe("e2", False)
        else:
            ctx.unresolved("e2", "ERROR", "unrecognized E2 message")
