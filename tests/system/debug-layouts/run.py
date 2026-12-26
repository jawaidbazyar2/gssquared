"""Run the layouts checks with disposable emulator state."""
import os
import runpy
import sys
import time
from pathlib import Path


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    if not __debug__:
        raise RuntimeError("Example checks require Python assertions")
    try:
        ex = runpy.run_path(str(ctx.inputs["example"]))
    except ModuleNotFoundError as exc:
        if exc.name != "PIL":
            raise
        for check in ctx.manifest["checks"]:
            ctx.unresolved(check, "SKIP", "Install Pillow for IIgs layout pixel checks")
        return
    with ctx.emulator(rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        from gs2debug import MEM_MAIN
        import hashlib

        glyphs = rom.with_name("char.rom").read_bytes()
        ctx.event("character-rom", sha256=hashlib.sha256(glyphs).hexdigest())
        time.sleep(2)
        for lang, (name, display, keys, plain, shifted) in enumerate(ex["CASES"]):
            key = name.lower().replace(" ", "-")
            ex["setup"](c, lang, display, name, keys)
            mismatch = []
            for col, expected in ((ex["PLAIN"], plain), (ex["SHIFT"], shifted)):
                mod = ex["KMOD_LSHIFT"] if col == ex["SHIFT"] else 0
                if mod:
                    c.key_down(ex["SCANCODE_LSHIFT"], mod)
                try:
                    for pos, ch in enumerate(keys):
                        c.tap_key(ex["ascii_to_key"](ch)[0], mod, hold_s=.02)
                        addr = ex["BANK"] + ex["row"](ex["FIRST_ROW"] + pos) + col
                        def echo():
                            value = c.read_mem(MEM_MAIN, addr, 1)[0]
                            return value if value != 0xa0 else None
                        value = ex["wait_for"](echo, f"{name} key {ch}")
                        if value != ord(expected[pos]) | 128:
                            mismatch.append([ch, bool(mod), value, ord(expected[pos]) | 128])
                finally:
                    if mod:
                        c.key_up(ex["SCANCODE_LSHIFT"])
            ctx.observe(key + "-keys", not mismatch, mismatches=mismatch)
            time.sleep(.15)
            ctx.screenshot(key)
            try:
                ex["check_pixels"](ctx.work / (key + ".png"), glyphs, display, plain, shifted)
            except ValueError as exc:
                ctx.observe(key + "-pixels", False, details=str(exc).split("/")[-1])
            else:
                ctx.observe(key + "-pixels", True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-layouts", *sys.argv[1:]]))
