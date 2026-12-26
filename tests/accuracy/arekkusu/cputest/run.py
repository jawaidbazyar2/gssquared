"""Capture the five CPUCYCLES result pages produced by the release disk."""
import os
import re
import sys
from pathlib import Path

MODES = ("mx00", "mx01", "mx10", "mx11", "emu")
SUMMARY = re.compile(r"Verified +timing: +(\d+) tests +(\d+) errors +(PASS|FAIL)")


def decode(data):
    """Each byte is a measured count. Bit 7 marks the first timing mismatch."""
    if len(data) != 1280:
        raise ValueError("incomplete CPUCYCLES pages")
    for i, mode in enumerate(MODES):
        page = data[256*i:256*(i+1)]
        if page[0xdb] or page.count(0) != 1:
            raise ValueError(f"unexpected {mode} opcode coverage")
        yield mode, {f"{op:02X}": n & 127 for op, n in enumerate(page) if n & 128}


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected machine")
        seen = set()

        def result():
            rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT80))
            if not rows[0].startswith("65816 instruction cycles"):
                boot = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                if "HPOS SANITY TEST FAILED" in "".join(boot):
                    raise ValueError("guest HPOS calibration failed")
                return
            if "80XX SAFETY CHECK FAILED" in "".join(rows):
                raise ValueError("guest safety check failed")
            if "errors" in rows[20] and rows[20].strip().endswith("..."):
                mode = rows[0].strip()[-3:]
                if mode not in seen:
                    seen.add(mode)
                    ctx.screenshot(f"pause-{mode[0]}")
                    c.paste_text(" ")
            match = SUMMARY.fullmatch(rows[20].strip())
            if match and rows[22].startswith("]"):
                return match.groups()

        total, errors, verdict = ctx.wait_for(result, "CPUCYCLES return to BASIC", interval=.2)
        pages = c.read_mem(MEM_MAIN, 0x4000, 1280)
        ctx.event("timing", total=int(total), errors=int(errors), verdict=verdict, pages=pages.hex())
        decoded = list(decode(pages))
        failed = sum(len(values) for _, values in decoded)
        if int(total) != 2840 or (verdict == "FAIL") != bool(int(errors)) or bool(failed) != bool(int(errors)):
            raise ValueError("inconsistent CPUCYCLES results")
        for mode, failures in decoded:
            ctx.observe(mode, not failures, failing_opcodes=failures)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["cpu-cycles", *sys.argv[1:]]))
