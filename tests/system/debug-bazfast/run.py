"""Run the bazfast checks with disposable emulator state."""
import os
import runpy
import sys
from pathlib import Path


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    if not __debug__:
        raise RuntimeError("Example checks require Python assertions")
    ex = runpy.run_path(str(ctx.inputs["example"]))
    disk = ctx.work / "scratch.po"
    data = bytes(i % 251 for i in range(1024 * 1024))
    disk.write_bytes(data)
    with ctx.emulator(f"-ds7d1={disk}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        import traceback
        try:
            ex["exercise"](c, disk, data)
        except AssertionError as exc:
            frame = traceback.extract_tb(exc.__traceback__)[-1]
            ctx.observe("bus", False, line=frame.lineno, assertion=frame.line, details=str(exc))
        else:
            ctx.observe("bus", True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-bazfast", *sys.argv[1:]]))
