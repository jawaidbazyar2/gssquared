"""Explicit multi-hour TrueGS run. Excluded from both ordinary --all selections."""
import json
import os
from pathlib import Path
import re
import sys
import tempfile

HERE = Path(__file__).resolve().parent
COUNT = 0xa000 - 0x2000


def counts(rows, expected):
    if rows[0].strip() != "TrueGS :: krue :: 2021.07.29" or not rows[-1].startswith("Result:"):
        return
    result = []
    for row, label in zip((rows[18], rows[19], rows[21]),
                          ("00      Tech Note #201", "01      SHR Linearization", "        Total")):
        match = re.fullmatch(re.escape(label) + r" +([0-9A-F]{4}) ([0-9A-F]{4})", row)
        if not match:
            raise ValueError("malformed TrueGS counters")
        result.append(tuple(int(v, 16) for v in match.groups()))
    tech, linear, total = result
    if sum(tech) != 1 or sum(linear) != expected or tuple(map(sum, zip(tech, linear))) != total:
        raise ValueError("incomplete TrueGS totals")
    return tech, linear


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines, PROFILES
    from gs2debug import VIDEO_MODE_TEXT40
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds5d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")

        def screen():
            return lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))

        ctx.wait_for(lambda: counts(screen(), 56), "TrueGS quick results", interval=.25)
        ctx.screenshot("quick")
        c.tap_key(44, hold_s=.13)
        ctx.wait_for(lambda: screen()[-1].startswith("Running Comprehensive Mode tests"),
                     "TrueGS comprehensive mode", interval=.25)
        ctx.screenshot("comprehensive")
        milestone = 2048

        def finished():
            nonlocal milestone
            rows = screen()
            if counts(rows, COUNT):
                return rows
            match = re.fullmatch(r"01 +SHR Linearization +([0-9A-F]{4}) ([0-9A-F]{4})", rows[19])
            if match and sum(int(x, 16) for x in match.groups()) >= milestone:
                ctx.event("progress", counters=rows[19])
                ctx.screenshot(f"progress-{milestone}")
                milestone += 2048

        rows = ctx.wait_for(finished, "comprehensive TrueGS results", interval=2)
        ctx.event("full", screen=rows)
        for key, (passed, failed) in zip(("tn201", "linear"), counts(rows, COUNT)):
            ctx.observe(key, failed == 0, passed=passed, failed=failed)


if __name__ == "__main__":
    sys.path.insert(0, str(HERE.parents[1]))
    from framework.runner import main
    from framework.model import ROOT
    from compatibility.run import package_for
    spec = json.loads((HERE / "truegs-check.json").read_text())
    spec.update(id="truegs-full", timeout=28800,
                completion="Comprehensive mode terminal counters for 32,768 SHR addresses and TN201")
    spec["tags"].extend(["slow", "private"])
    for check in spec["checks"].values():
        check["source"] = check["source"].replace("quick mode", "comprehensive mode")
    spec["inputs"]["boot"]["path"] = str(ROOT.parent / spec["inputs"]["boot"]["path"])
    with tempfile.TemporaryDirectory(prefix="gs2-truegs-") as tmp:
        package_for(Path(tmp), spec, "memory/full.py")
        raise SystemExit(main(root=Path(tmp)))
