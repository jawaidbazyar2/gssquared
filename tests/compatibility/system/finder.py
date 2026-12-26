"""Measure post-BYE IWM activity on the stock or control copy of GSHD1."""
import csv
import os
from pathlib import Path

from framework.model import ROOT, digest
from framework.worker import Missing
from system.issue125 import poll


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    disk = ctx.inputs["boot"]
    disabled = ctx.manifest["disabled"]
    if disabled:
        cp2 = Path(os.environ.get("CP2", ROOT.parent / "cp2_1.0.5_osx-x64_sc/cp2"))
        if not cp2.is_file():
            raise Missing("Set CP2 to the CiderPress II command")
        poll.prepare(cp2, disk, disabled)
        ctx.event("disable", paths=disabled, sha256=digest(disk), tool=digest(cp2))
    ctx.data["settings"] = dict(disabled=disabled, minimum_samples=14, renderer="software")
    rom = ctx.build / "resources/roms/apple2gs/main.rom"
    with ctx.emulator("-s", f"-ds7d1={disk}", rom=rom) as c:
        if c.get_status().platform_id != 5:
            raise ValueError("expected ROM 01")
        poll.boot(c)
        ctx.screenshot("basic")
        try:
            verdict = poll.measure(c, ctx.work, 14, False)
        finally:
            path = ctx.work / "samples.csv"
            if path.exists():
                with path.open() as stream:
                    ctx.event("finder-polling", samples=list(csv.DictReader(stream)))
        ctx.event("review", title="Finder after ProDOS 8", milestone=f"Observed {verdict} after BYE")
        if verdict == "inconclusive":
            raise ValueError("no stable polling classification")
        ctx.observe("activity", verdict)
