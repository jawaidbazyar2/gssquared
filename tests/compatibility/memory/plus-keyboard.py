"""Exercise the II Plus dealer diagnostic's character and control-key grid."""
import os
import time

# ESC, left, Return and right have special placeholders in this diagnostic.
SPECIAL = {91: 41, 92: 80, 93: 40, 95: 79}
CONTROL = set(range(1, 27)) - {8, 13, 21}
PRINTABLE = set(range(33, 91)) | {94}


def grid(chars):
    targets = [(i, value) for i, value in enumerate(chars[:840]) if value != 160]
    expected = CONTROL | {value+128 for value in PRINTABLE | SPECIAL.keys()}
    if len(targets) != len(expected) or {v for _, v in targets} != expected:
        raise ValueError("unexpected II Plus keyboard chart")
    return targets


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines
    from gs2debug import VIDEO_MODE_TEXT40, KMOD_LCTRL, KMOD_LSHIFT
    from gs2debug.keys import ascii_to_key
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms/apple2_plus/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 1:
            raise ValueError("wrong machine")

        def screen():
            return c.video_text(page=2, mode=VIDEO_MODE_TEXT40)

        def wait(label):
            ctx.wait_for(lambda: label in "\n".join(lines(screen())), label, interval=.15)

        wait("DEALER SERVICE PROGRAMS")
        time.sleep(.55)
        for _ in range(3):
            c.tap_key(41, hold_s=.1)
            time.sleep(.45)
        wait(">         KEYBOARD TEST")
        c.tap_key(40, hold_s=.1)
        wait("PRESS ANY KEY TO BEGIN")
        c.tap_key(44, hold_s=.1)
        wait("WHEN ALL KEYS ARE GONE")
        time.sleep(.3)
        targets = grid(screen().chars)
        ctx.screenshot("grid")
        records = {key: [] for key in ctx.manifest["checks"]}
        for index, value in targets:
            mod = 0
            if value < 32:
                group, code, mod = "control", value+3, KMOD_LCTRL
            elif value-128 in SPECIAL:
                group, code = "special", SPECIAL[value-128]
            else:
                group = "printable"
                code, shift = ascii_to_key(chr(value-128).lower())
                if shift:
                    mod = KMOD_LSHIFT
            before = screen().chars[index]
            c.tap_key(code, mod, hold_s=.08)
            time.sleep(.26)
            after = screen().chars[index]
            records[group].append(dict(index=index, value=value, code=code, mod=mod,
                                       before=before, after=after))
        ctx.screenshot("keys")
        for group, evidence in records.items():
            missing = [v["value"] for v in evidence
                       if v["before"] != v["value"] or v["after"] not in (0x60, 0xa0)]
            ctx.observe(group, not missing, keys=evidence, missing=missing)
