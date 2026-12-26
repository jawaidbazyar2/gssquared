"""Run the thunderclock checks with disposable emulator state."""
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
    ex = runpy.run_path(str(ctx.inputs["example"]))
    with ctx.emulator(str(ctx.inputs["config"]), rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        from gs2debug import STOP_PAUSE
        time.sleep(1.5)
        c.pause()
        if c.wait_stopped(timeout=3).reason != STOP_PAUSE:
            raise ValueError("Expected debugger pause")
        for name in ctx.manifest["checks"]:
            try:
                ex["check_" + name](c)
            except AssertionError as exc:
                ctx.observe(name, False, details=str(exc))
            else:
                ctx.observe(name, True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-thunderclock", *sys.argv[1:]]))
