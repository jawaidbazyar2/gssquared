"""IIgs ADB diagnostic, standard US keys highlighted on the HGR diagram."""
import os
import time

# SDL scancodes in the order drawn by the US diagnostic. Each tuple
# locates the first interior byte of the corresponding key at scanline y.
ROWS = {
    "numbers": (58, [41, *range(30, 40), 45, 46, 42], range(0, 28, 2)),
    "upper": (72, [43, 20, 26, 8, 21, 23, 28, 24, 12, 18, 19, 47, 48], [0, *range(3, 27, 2)]),
    "home": (86, [4, 22, 7, 9, 10, 11, 13, 14, 15, 51, 52, 40], range(4, 28, 2)),
    "lower": (100, [29, 27, 6, 25, 5, 17, 16, 54, 55, 56], range(5, 25, 2)),
    "bottom": (114, [53, 44, 49, 80, 79, 81, 82], [8, 10, 20, 22, 24, 26, 28]),
}


def offset(y, x):
    return (y & 7)*1024 + ((y >> 3) & 7)*128 + (y >> 6)*40 + x


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines, PROFILES
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT80, KMOD_LCTRL
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds5d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")

        def wait(label):
            ctx.wait_for(lambda: label in "\n".join(lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT80))), label)

        def chart():
            return c.read_mem(MEM_MAIN, 0x2000, 8192)

        wait("then press RETURN")
        time.sleep(.6)
        for key in (6, 40):
            c.tap_key(key, hold_s=.12)
            time.sleep(.55)
        wait("Keyboard/ Mouse Tests")
        for key in (12, 40):
            c.tap_key(key, hold_s=.12)
            time.sleep(.55)
        wait("ADB Keyboard Test")
        c.tap_key(4, hold_s=.12)
        time.sleep(.55)
        c.tap_key(40, hold_s=.12)
        wait("1   ADB Keyboard Test")
        for key in (41, 41, 5, 40):
            time.sleep(.55)
            c.tap_key(key, hold_s=.12)

        def startup():
            text = "\n".join(lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT80)))
            if "ADB Keyboard Test Failed" in text and "Press SPACE to continue" in text:
                return "failure"
            if chart()[offset(58,0):offset(58,26)] == bytes([1,32])*13:
                return "chart"

        outcome = ctx.wait_for(startup, "ADB US chart or diagnostic failure", interval=.2)
        if outcome == "failure":
            ctx.observe("startup", False, message="ADB Keyboard Test Failed")
            for key in (*ROWS, "control"):
                ctx.unresolved(key, "SKIP", "guest failed before drawing the keyboard")
            return
        ctx.observe("startup", True, message="ADB keyboard chart appeared")
        time.sleep(1)
        ctx.screenshot("chart")
        for name, (y, keys, columns) in ROWS.items():
            readings = []
            for code, x in zip(keys, columns, strict=True):
                pos = offset(y, x)
                before = chart()[pos]
                c.tap_key(code, hold_s=.09)
                time.sleep(.12)
                readings.append(dict(code=code, column=x, before=before, after=chart()[pos]))
            ctx.observe(name, all(k["before"] == 1 and k["after"] == 127 for k in readings),
                        scanline=y, keys=readings)
        time.sleep(1.5)
        ctx.screenshot("keys")
        before = chart()[offset(86,0):offset(86,4)]
        c.key_down(224, KMOD_LCTRL)
        c.tap_key(4, KMOD_LCTRL, hold_s=.1)
        c.key_up(224)
        time.sleep(.5)
        final = chart()
        # Control is highlighted on acceptance. The program then darkens
        # Open Apple for the next prompt.
        control = final[offset(86,0):offset(86,4)]
        apple = final[offset(114,4):offset(114,8)]
        ctx.observe("control", control == bytes.fromhex("7f7f7f3f")
                    and apple == bytes.fromhex("01000020") and before != control,
                    before=before.hex(), after=control.hex(), next_key=apple.hex())
